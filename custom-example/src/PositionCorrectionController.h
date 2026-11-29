#pragma once

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtQmlIntegration/QtQmlIntegration>

#include "VehicleTypes.h"

class Vehicle;

/// Sends ArduPilot's COMMAND_INT external-position estimate only when the
/// connected vehicle exposes the EKF3 interface used by the pinned firmware.
class PositionCorrectionController : public QObject
{
    Q_OBJECT
    QML_UNCREATABLE("")
    Q_PROPERTY(bool pending READ pending NOTIFY pendingChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)

public:
    explicit PositionCorrectionController(QObject* parent = nullptr);

    static PositionCorrectionController* instance();

    bool pending() const { return _pending; }
    QString status() const { return _status; }

    Q_INVOKABLE bool available(QObject* vehicleObject) const;
    Q_INVOKABLE QString unavailableReason(QObject* vehicleObject) const;
    Q_INVOKABLE bool fixPosition(QObject* vehicleObject, double latitude, double longitude);

signals:
    void pendingChanged();
    void statusChanged();

private:
    static void _commandResult(void* resultHandlerData,
                               int compId,
                               const mavlink_command_ack_t& ack,
                               VehicleTypes::MavCmdResultFailureCode_t failureCode);

    Vehicle* _vehicle(QObject* vehicleObject) const;
    bool _parametersVerifyEkf3(Vehicle* vehicle) const;
    void _setStatus(const QString& status);
    void _setPending(bool pending);

    QPointer<Vehicle> _pendingVehicle;
    bool _pending = false;
    QString _status;

    VehicleTypes::MavCmdAckHandlerInfo_t _ackHandlerInfo{};
};
