#pragma once

#include <QtCore/QAbstractListModel>
#include <QtCore/QDateTime>
#include <QtCore/QString>
#include <QtQmlIntegration/QtQmlIntegration>

class ObstacleModel : public QAbstractListModel
{
    Q_OBJECT
    QML_UNCREATABLE("")
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(QString storagePath READ storagePath CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

public:
    enum Role {
        IdRole = Qt::UserRole + 1,
        LatitudeRole,
        LongitudeRole,
        LabelRole,
        CreatedAtRole,
        ModifiedAtRole,
    };
    Q_ENUM(Role)

    explicit ObstacleModel(QObject* parent = nullptr);

    static ObstacleModel* instance();

    int rowCount(const QModelIndex& parent = QModelIndex()) const final;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const final;
    QHash<int, QByteArray> roleNames() const final;

    QString storagePath() const { return _storagePath; }
    QString lastError() const { return _lastError; }

    Q_INVOKABLE QString addObstacle(double latitude, double longitude, const QString& label = QString());
    Q_INVOKABLE bool updateObstacle(const QString& id, double latitude, double longitude, const QString& label);
    Q_INVOKABLE bool removeObstacle(const QString& id);

signals:
    void countChanged();
    void lastErrorChanged();

private:
    struct Obstacle {
        QString id;
        double latitude = 0;
        double longitude = 0;
        QString label;
        QString createdAt;
        QString modifiedAt;
    };

    bool _validCoordinate(double latitude, double longitude) const;
    int _indexOf(const QString& id) const;
    void _load();
    bool _save();
    void _setError(const QString& error);
    void _clearError();

    QList<Obstacle> _obstacles;
    QString _storagePath;
    QString _lastError;
};
