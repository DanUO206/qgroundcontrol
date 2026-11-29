#include "PositionCorrectionController.h"

#include <cmath>

#include <QtCore/QApplicationStatic>
#include <QtCore/QDateTime>

#include "Fact.h"
#include "ParameterManager.h"
#include "Vehicle.h"
#include "QGCMAVLink.h"

Q_APPLICATION_STATIC(PositionCorrectionController, _positionCorrectionController)

PositionCorrectionController::PositionCorrectionController(QObject* parent)
    : QObject(parent)
{
    _ackHandlerInfo.resultHandler = &PositionCorrectionController::_commandResult;
    _ackHandlerInfo.resultHandlerData = this;
}

PositionCorrectionController* PositionCorrectionController::instance()
{
    return _positionCorrectionController();
}

Vehicle* PositionCorrectionController::_vehicle(QObject* vehicleObject) const
{
    return qobject_cast<Vehicle*>(vehicleObject);
}

bool PositionCorrectionController::_parametersVerifyEkf3(Vehicle* vehicle) const
{
    if (!vehicle || !vehicle->parameterManager()) {
        return false;
    }

    auto* const parameterManager = vehicle->parameterManager();
    if (!parameterManager->parameterExists(ParameterManager::defaultComponentId, QStringLiteral("EK3_ENABLE"))
        || !parameterManager->parameterExists(ParameterManager::defaultComponentId, QStringLiteral("AHRS_EKF_TYPE"))) {
        return false;
    }

    const Fact* const ek3Enable = parameterManager->getParameter(ParameterManager::defaultComponentId, QStringLiteral("EK3_ENABLE"));
    const Fact* const ekfType = parameterManager->getParameter(ParameterManager::defaultComponentId, QStringLiteral("AHRS_EKF_TYPE"));
    return ek3Enable && ekfType
        && ek3Enable->rawValue().toDouble() > 0.0
        && qFuzzyCompare(ekfType->rawValue().toDouble(), 3.0);
}

bool PositionCorrectionController::available(QObject* vehicleObject) const
{
    return unavailableReason(vehicleObject).isEmpty();
}

QString PositionCorrectionController::unavailableReason(QObject* vehicleObject) const
{
    Vehicle* const vehicle = _vehicle(vehicleObject);
    if (!vehicle) {
        return QStringLiteral("UAV is not connected.");
    }
    if (!vehicle->apmFirmware()) {
        return QStringLiteral("Fix Position is available only for ArduPilot.");
    }
    if (!_parametersVerifyEkf3(vehicle)) {
        return QStringLiteral("Waiting for ArduPilot EKF3 (EK3_ENABLE=1, AHRS_EKF_TYPE=3).");
    }
    return {};
}

bool PositionCorrectionController::fixPosition(QObject* vehicleObject, double latitude, double longitude)
{
    Vehicle* const vehicle = _vehicle(vehicleObject);
    if (!available(vehicleObject)) {
        _setStatus(unavailableReason(vehicleObject));
        return false;
    }
    if (!std::isfinite(latitude) || !std::isfinite(longitude)
        || latitude < -90.0 || latitude > 90.0
        || longitude < -180.0 || longitude > 180.0) {
        _setStatus(QStringLiteral("Fix Position requires a valid latitude and longitude."));
        return false;
    }
    if (_pending) {
        _setStatus(QStringLiteral("Fix Position is already waiting for an estimator response."));
        return false;
    }

    // ArduPilot's MAV_CMD_EXTERNAL_POSITION_ESTIMATE timestamp is a float in
    // seconds and should wrap frequently enough to preserve sub-millisecond
    // precision. The pinned ArduPilot revision performs the corresponding
    // offboard-time correction before passing it to EKF3::setLatLng().
    constexpr qint64 timestampWrapMilliseconds = 200000;
    const float timestampSeconds = static_cast<float>((QDateTime::currentMSecsSinceEpoch() % timestampWrapMilliseconds) / 1000.0);

    _pendingVehicle = vehicle;
    _setPending(true);
    const QString role = vehicle->id() == 1 ? QStringLiteral("UAV")
                                           : vehicle->id() == 2 ? QStringLiteral("UGV")
                                                                : QStringLiteral("SYSID %1").arg(vehicle->id());
    _setStatus(QStringLiteral("Fix Position sent to %1; waiting for ArduPilot EKF3.").arg(role));

    vehicle->sendMavCommandIntWithHandler(
        &_ackHandlerInfo,
        vehicle->defaultComponentId(),
        MAV_CMD_EXTERNAL_POSITION_ESTIMATE,
        MAV_FRAME_GLOBAL,
        timestampSeconds,
        0.0f,
        qQNaN(),
        0.0f,
        latitude,
        longitude,
        qQNaN());
    return true;
}

void PositionCorrectionController::_commandResult(void* resultHandlerData,
                                                   int compId,
                                                   const mavlink_command_ack_t& ack,
                                                   VehicleTypes::MavCmdResultFailureCode_t failureCode)
{
    Q_UNUSED(compId)
    auto* const controller = static_cast<PositionCorrectionController*>(resultHandlerData);
    if (!controller) {
        return;
    }

    controller->_setPending(false);
    controller->_pendingVehicle.clear();
    if (failureCode == VehicleTypes::MavCmdResultFailureNoResponseToCommand) {
        controller->_setStatus(QStringLiteral("ArduPilot did not acknowledge Fix Position."));
    } else if (ack.result == MAV_RESULT_ACCEPTED) {
        controller->_setStatus(QStringLiteral("ArduPilot accepted Fix Position."));
    } else {
        controller->_setStatus(QStringLiteral("ArduPilot rejected Fix Position (%1).").arg(QGCMAVLink::mavResultToString(static_cast<MAV_RESULT>(ack.result))));
    }
}

void PositionCorrectionController::_setStatus(const QString& status)
{
    if (_status == status) {
        return;
    }
    _status = status;
    emit statusChanged();
}

void PositionCorrectionController::_setPending(bool pending)
{
    if (_pending == pending) {
        return;
    }
    _pending = pending;
    emit pendingChanged();
}
