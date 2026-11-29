#pragma once

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtQmlIntegration/QtQmlIntegration>

#include "Vehicle.h"

class RtlAlertMonitor : public QObject
{
    Q_OBJECT
    QML_UNCREATABLE("")
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool popupVisible READ popupVisible NOTIFY popupVisibleChanged)
    Q_PROPERTY(bool telemetryStale READ telemetryStale NOTIFY telemetryStaleChanged)
    Q_PROPERTY(QString message READ message CONSTANT)
    Q_PROPERTY(QString eventLogPath READ eventLogPath CONSTANT)

public:
    explicit RtlAlertMonitor(QObject* parent = nullptr);

    static RtlAlertMonitor* instance();

    bool active() const { return _active; }
    bool popupVisible() const { return _popupVisible; }
    bool telemetryStale() const { return _telemetryStale; }
    QString message() const { return QStringLiteral("UAV RETURNING TO LAUNCH — UGV COMMUNICATION RELAY MAY BE LOST."); }
    QString eventLogPath() const { return _eventLogPath; }

    Q_INVOKABLE void acknowledge();

signals:
    void activeChanged();
    void popupVisibleChanged();
    void telemetryStaleChanged();

private slots:
    void _uavVehicleChanged(Vehicle* vehicle);
    void _flightModeChanged(const QString& flightMode);
    void _uavDestroyed();

private:
    void _attachVehicle(Vehicle* vehicle);
    void _evaluateMode();
    void _recordEpisode();
    void _setActive(bool active);
    void _setPopupVisible(bool visible);
    void _setTelemetryStale(bool stale);

    QPointer<Vehicle> _uavVehicle;
    QString _eventLogPath;
    bool _active = false;
    bool _popupVisible = false;
    bool _telemetryStale = false;
    bool _episodeActive = false;
};
