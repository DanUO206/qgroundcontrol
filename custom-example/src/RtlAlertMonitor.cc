#include "RtlAlertMonitor.h"

#include <QtCore/QApplicationStatic>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QStandardPaths>

#include "MultiVehicleManager.h"
#include "Vehicle.h"
#include "QGCLoggingCategory.h"

QGC_LOGGING_CATEGORY(DuoRtlAlertLog, "DuoGCS.RtlAlertMonitor")

Q_APPLICATION_STATIC(RtlAlertMonitor, _rtlAlertMonitor)

RtlAlertMonitor::RtlAlertMonitor(QObject* parent)
    : QObject(parent)
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(appDataPath);
    _eventLogPath = QDir(appDataPath).filePath(QStringLiteral("events.jsonl"));

    MultiVehicleManager* const manager = MultiVehicleManager::instance();
    (void) connect(manager, &MultiVehicleManager::uavVehicleChanged, this, &RtlAlertMonitor::_uavVehicleChanged);
    _attachVehicle(manager->uavVehicle());
}

RtlAlertMonitor* RtlAlertMonitor::instance()
{
    return _rtlAlertMonitor();
}

void RtlAlertMonitor::_uavVehicleChanged(Vehicle* vehicle)
{
    _attachVehicle(vehicle);
}

void RtlAlertMonitor::_attachVehicle(Vehicle* vehicle)
{
    if (_uavVehicle == vehicle) {
        _evaluateMode();
        return;
    }

    if (_uavVehicle) {
        (void) disconnect(_uavVehicle, nullptr, this, nullptr);
    }

    _uavVehicle = vehicle;
    if (!_uavVehicle) {
        if (_episodeActive) {
            _setTelemetryStale(true);
            _setPopupVisible(false);
            _setActive(true);
        }
        return;
    }

    (void) connect(_uavVehicle, &Vehicle::flightModeChanged, this, &RtlAlertMonitor::_flightModeChanged);
    (void) connect(_uavVehicle, &QObject::destroyed, this, &RtlAlertMonitor::_uavDestroyed);
    _setTelemetryStale(false);
    _evaluateMode();
}

void RtlAlertMonitor::_flightModeChanged(const QString& flightMode)
{
    Q_UNUSED(flightMode);
    _evaluateMode();
}

void RtlAlertMonitor::_uavDestroyed()
{
    _uavVehicle = nullptr;
    if (_episodeActive) {
        _setTelemetryStale(true);
        _setPopupVisible(false);
        _setActive(true);
    }
}

void RtlAlertMonitor::_evaluateMode()
{
    if (!_uavVehicle) {
        return;
    }

    const QString flightMode = _uavVehicle->flightMode();
    const bool isRtl = (flightMode == _uavVehicle->rtlFlightMode())
                    || (flightMode == _uavVehicle->smartRTLFlightMode());
    if (isRtl) {
        _setTelemetryStale(false);
        if (!_episodeActive) {
            _episodeActive = true;
            _recordEpisode();
        }
        _setActive(true);
        _setPopupVisible(true);
        return;
    }

    _episodeActive = false;
    _setTelemetryStale(false);
    _setPopupVisible(false);
    _setActive(false);
}

void RtlAlertMonitor::_recordEpisode()
{
    QFile file(_eventLogPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        qCWarning(DuoRtlAlertLog) << "Unable to append RTL event log" << _eventLogPath << file.errorString();
        return;
    }

    const QJsonObject event{
        {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {QStringLiteral("type"), QStringLiteral("uav_rtl")},
        {QStringLiteral("message"), message()},
        {QStringLiteral("sysid"), 1},
    };
    file.write(QJsonDocument(event).toJson(QJsonDocument::Compact));
    file.write("\n");
}

void RtlAlertMonitor::acknowledge()
{
    _setPopupVisible(false);
}

void RtlAlertMonitor::_setActive(bool active)
{
    if (_active != active) {
        _active = active;
        emit activeChanged();
    }
}

void RtlAlertMonitor::_setPopupVisible(bool visible)
{
    if (_popupVisible != visible) {
        _popupVisible = visible;
        emit popupVisibleChanged();
    }
}

void RtlAlertMonitor::_setTelemetryStale(bool stale)
{
    if (_telemetryStale != stale) {
        _telemetryStale = stale;
        emit telemetryStaleChanged();
    }
}
