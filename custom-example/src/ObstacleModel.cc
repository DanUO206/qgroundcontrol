#include "ObstacleModel.h"

#include <cmath>

#include <QtCore/QApplicationStatic>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QUuid>

#include "QGCLoggingCategory.h"

QGC_LOGGING_CATEGORY(DuoObstacleLog, "DuoGCS.ObstacleModel")

Q_APPLICATION_STATIC(ObstacleModel, _obstacleModel)

ObstacleModel::ObstacleModel(QObject* parent)
    : QAbstractListModel(parent)
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    _storagePath = QDir(appDataPath).filePath(QStringLiteral("obstacles.json"));
    qCDebug(DuoObstacleLog) << "Obstacle storage path:" << _storagePath;
    if (appDataPath.isEmpty() || !QDir().mkpath(appDataPath)) {
        _setError(QStringLiteral("Unable to create obstacle storage directory: %1").arg(appDataPath));
    }
    _load();
}

ObstacleModel* ObstacleModel::instance()
{
    return _obstacleModel();
}

int ObstacleModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : _obstacles.size();
}

QVariant ObstacleModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || (index.row() < 0) || (index.row() >= _obstacles.size())) {
        return {};
    }

    const Obstacle& obstacle = _obstacles.at(index.row());
    switch (role) {
    case IdRole:
        return obstacle.id;
    case LatitudeRole:
        return obstacle.latitude;
    case LongitudeRole:
        return obstacle.longitude;
    case LabelRole:
        return obstacle.label;
    case CreatedAtRole:
        return obstacle.createdAt;
    case ModifiedAtRole:
        return obstacle.modifiedAt;
    default:
        return {};
    }
}

QHash<int, QByteArray> ObstacleModel::roleNames() const
{
    return {
        {IdRole, "obstacleId"},
        {LatitudeRole, "latitude"},
        {LongitudeRole, "longitude"},
        {LabelRole, "label"},
        {CreatedAtRole, "createdAt"},
        {ModifiedAtRole, "modifiedAt"},
    };
}

QString ObstacleModel::addObstacle(double latitude, double longitude, const QString& label)
{
    if (!_validCoordinate(latitude, longitude)) {
        _setError(QStringLiteral("Obstacle coordinate is invalid."));
        return {};
    }

    Obstacle obstacle;
    obstacle.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    obstacle.latitude = latitude;
    obstacle.longitude = longitude;
    obstacle.label = label.trimmed();
    obstacle.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    obstacle.modifiedAt = obstacle.createdAt;

    const int row = _obstacles.size();
    beginInsertRows({}, row, row);
    _obstacles.append(obstacle);
    endInsertRows();
    emit countChanged();
    if (!_save()) {
        beginRemoveRows({}, row, row);
        _obstacles.removeAt(row);
        endRemoveRows();
        emit countChanged();
        return {};
    }
    _clearError();
    return obstacle.id;
}

bool ObstacleModel::updateObstacle(const QString& id, double latitude, double longitude, const QString& label)
{
    if (!_validCoordinate(latitude, longitude)) {
        _setError(QStringLiteral("Obstacle coordinate is invalid."));
        return false;
    }
    const int row = _indexOf(id);
    if (row < 0) {
        _setError(QStringLiteral("Obstacle no longer exists."));
        return false;
    }

    Obstacle& obstacle = _obstacles[row];
    const Obstacle previous = obstacle;
    obstacle.latitude = latitude;
    obstacle.longitude = longitude;
    obstacle.label = label.trimmed();
    obstacle.modifiedAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    emit dataChanged(index(row), index(row), {LatitudeRole, LongitudeRole, LabelRole, ModifiedAtRole});
    if (!_save()) {
        obstacle = previous;
        emit dataChanged(index(row), index(row), {LatitudeRole, LongitudeRole, LabelRole, ModifiedAtRole});
        return false;
    }
    _clearError();
    return true;
}

bool ObstacleModel::removeObstacle(const QString& id)
{
    const int row = _indexOf(id);
    if (row < 0) {
        _setError(QStringLiteral("Obstacle no longer exists."));
        return false;
    }

    const Obstacle previous = _obstacles.at(row);
    beginRemoveRows({}, row, row);
    _obstacles.removeAt(row);
    endRemoveRows();
    emit countChanged();
    if (!_save()) {
        beginInsertRows({}, row, row);
        _obstacles.insert(row, previous);
        endInsertRows();
        emit countChanged();
        return false;
    }
    _clearError();
    return true;
}

bool ObstacleModel::_validCoordinate(double latitude, double longitude) const
{
    return std::isfinite(latitude) && std::isfinite(longitude)
        && (latitude >= -90.0) && (latitude <= 90.0)
        && (longitude >= -180.0) && (longitude <= 180.0);
}

int ObstacleModel::_indexOf(const QString& id) const
{
    for (int i = 0; i < _obstacles.size(); ++i) {
        if (_obstacles.at(i).id == id) {
            return i;
        }
    }
    return -1;
}

void ObstacleModel::_load()
{
    QFile file(_storagePath);
    if (!file.exists()) {
        return;
    }
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        _setError(QStringLiteral("Unable to read obstacle storage: %1").arg(file.errorString()));
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
        _setError(QStringLiteral("Obstacle storage is invalid: %1").arg(parseError.errorString()));
        return;
    }

    for (const QJsonValue& value : document.array()) {
        const QJsonObject object = value.toObject();
        const QString id = object.value(QStringLiteral("id")).toString();
        const double latitude = object.value(QStringLiteral("latitude")).toDouble(qQNaN());
        const double longitude = object.value(QStringLiteral("longitude")).toDouble(qQNaN());
        if (id.isEmpty() || !_validCoordinate(latitude, longitude)) {
            continue;
        }
        const QString createdAt = object.value(QStringLiteral("createdAt")).toString();
        _obstacles.append({id, latitude, longitude, object.value(QStringLiteral("label")).toString(),
                           createdAt, object.value(QStringLiteral("modifiedAt")).toString(createdAt)});
    }
}

bool ObstacleModel::_save()
{
    QJsonArray array;
    for (const Obstacle& obstacle : _obstacles) {
        array.append(QJsonObject{
            {QStringLiteral("id"), obstacle.id},
            {QStringLiteral("latitude"), obstacle.latitude},
            {QStringLiteral("longitude"), obstacle.longitude},
            {QStringLiteral("label"), obstacle.label},
            {QStringLiteral("createdAt"), obstacle.createdAt},
            {QStringLiteral("modifiedAt"), obstacle.modifiedAt},
        });
    }

    QSaveFile file(_storagePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        _setError(QStringLiteral("Unable to write obstacle storage: %1").arg(file.errorString()));
        return false;
    }
    const QByteArray payload = QJsonDocument(array).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size()) {
        _setError(QStringLiteral("Unable to write obstacle storage: %1").arg(file.errorString()));
        return false;
    }
    if (!file.commit()) {
        _setError(QStringLiteral("Unable to commit obstacle storage: %1").arg(file.errorString()));
        return false;
    }
    return true;
}

void ObstacleModel::_setError(const QString& error)
{
    qCWarning(DuoObstacleLog) << error;
    if (_lastError == error) {
        return;
    }
    _lastError = error;
    emit lastErrorChanged();
}

void ObstacleModel::_clearError()
{
    if (_lastError.isEmpty()) {
        return;
    }
    _lastError.clear();
    emit lastErrorChanged();
}
