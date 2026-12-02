/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#include "JoystickManager.h"
#include "Joystick.h"
#include "AppSettings.h"
#include "Fact.h"
#include "MAVLinkProtocol.h"
#include "MultiVehicleManager.h"
#include "ParameterManager.h"
#include "SettingsManager.h"
#include "Vehicle.h"
#include "VehicleLinkManager.h"
#if defined(QGC_SDL_JOYSTICK)
    #include "JoystickSDL.h"
    #include <SDL.h>
#elif defined(Q_OS_ANDROID)
    #include "JoystickAndroid.h"
#endif
#include "QGCLoggingCategory.h"

#include <QtCore/qapplicationstatic.h>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtQml/QQmlEngine>
#include <QtQml/qqml.h>

#include <cmath>

QGC_LOGGING_CATEGORY(JoystickManagerLog, "qgc.joystick.joystickmanager")

Q_APPLICATION_STATIC(JoystickManager, _joystickManager);

JoystickManager::JoystickManager(QObject *parent)
    : QObject(parent)
    , _controlStatus(tr("Select a vehicle to request joystick control"))
    , _controlCheckTimer(new QTimer(this))
    , _joystickCheckTimer(new QTimer(this))
{
    _joystickCheckTimer->setInterval(kTimerInterval);
    _joystickCheckTimer->setSingleShot(false);
}

JoystickManager::~JoystickManager()
{
    if (_activeJoystick) {
        _activeJoystick->setControlledVehicle(nullptr);
    }
    for (QMap<QString, Joystick*>::key_value_iterator it = _name2JoystickMap.keyValueBegin(); it != _name2JoystickMap.keyValueEnd(); ++it) {
        qCDebug(JoystickManagerLog) << "Releasing joystick:" << it->first;
        it->second->stop();
        delete it->second;
    }

    // qCDebug(JoystickManagerLog) << Q_FUNC_INFO << this;
}

JoystickManager *JoystickManager::instance()
{
    return _joystickManager();
}

void JoystickManager::registerQmlTypes()
{
    (void) qmlRegisterUncreatableType<JoystickManager>("QGroundControl.JoystickManager", 1, 0, "JoystickManager", "Reference only");
    (void) qmlRegisterUncreatableType<Joystick>("QGroundControl.JoystickManager", 1, 0, "Joystick", "Reference only");
}

void JoystickManager::init()
{
    if (_initialized) {
        return;
    }
    _initialized = true;
    MultiVehicleManager *const vehicles = MultiVehicleManager::instance();
    connect(vehicles, &MultiVehicleManager::vehicleAdded, this, &JoystickManager::_watchVehicle);
    connect(vehicles, &MultiVehicleManager::vehicleRemoved, this, &JoystickManager::_unwatchVehicle);
    connect(vehicles, &MultiVehicleManager::activeVehicleChanged, this, &JoystickManager::_refreshInputVehicle);
    connect(SettingsManager::instance()->appSettings()->virtualJoystick(), &Fact::rawValueChanged, this, [this]() {
        if (_virtualSource) {
            _clearControl(tr("Virtual joystick setting changed. Select a vehicle again."));
        }
    });
    connect(_controlCheckTimer, &QTimer::timeout, this, &JoystickManager::_updateControlState);
    _controlCheckTimer->start(100);

#ifdef QGC_SDL_JOYSTICK
    if (!JoystickSDL::init()) {
        return;
    }
    _setActiveJoystickFromSettings();
#elif defined(Q_OS_ANDROID)
    if (!JoystickAndroid::init()) {
        return;
    }
    (void) connect(this, &JoystickManager::updateAvailableJoysticksSignal, this, [this]() {
        _joystickCheckTimerCounter = 5;
        _joystickCheckTimer->start();
    });
#endif

    (void) connect(_joystickCheckTimer, &QTimer::timeout, this, &JoystickManager::_updateAvailableJoysticks);
    _joystickCheckTimerCounter = 5;
    _joystickCheckTimer->start();
}

void JoystickManager::_setActiveJoystickFromSettings()
{
    QMap<QString, Joystick*> newMap;

#ifdef QGC_SDL_JOYSTICK
    newMap = JoystickSDL::discover();
#elif defined(Q_OS_ANDROID)
    newMap = JoystickAndroid::discover();
#endif

    if (_activeJoystick && newMap.value(_activeJoystick->name()) != _activeJoystick) {
        qCDebug(JoystickManagerLog) << "Active joystick removed";
        setActiveJoystick(nullptr);
    }

    // Check to see if our current mapping contains any joysticks that are not in the new mapping
    // If so, those joysticks have been unplugged, and need to be cleaned up
    for (QMap<QString, Joystick*>::key_value_iterator it = _name2JoystickMap.keyValueBegin(); it != _name2JoystickMap.keyValueEnd(); ++it) {
        if (newMap.value(it->first) != it->second) {
            qCDebug(JoystickManagerLog) << "Releasing joystick:" << it->first;
            it->second->stop();
            it->second->deleteLater();
        }
    }

    _name2JoystickMap = newMap;
    emit availableJoysticksChanged();

    if (_name2JoystickMap.isEmpty()) {
        setActiveJoystick(nullptr);
        return;
    }

    QSettings settings;
    settings.beginGroup(_settingsGroup);

    QString name = settings.value(_settingsKeyActiveJoystick).toString();
    if (name.isEmpty()) {
        name = _name2JoystickMap.first()->name();
    }

    setActiveJoystick(_name2JoystickMap.value(name, _name2JoystickMap.first()));
    settings.setValue(_settingsKeyActiveJoystick, _activeJoystick->name());

    settings.endGroup();
}

Joystick *JoystickManager::activeJoystick()
{
    return _activeJoystick;
}

void JoystickManager::setActiveJoystick(Joystick *joystick)
{
    if (joystick && !_name2JoystickMap.contains(joystick->name())) {
        qCWarning(JoystickManagerLog) << "Set active not in map" << joystick->name();
        return;
    }

    if (_activeJoystick == joystick) {
        return;
    }

    if (_activeJoystick || _virtualSource) {
        _clearControl(tr("Joystick changed or disconnected. Select a vehicle again."));
    }
    if (_activeJoystick) {
        disconnect(_activeJoystick, nullptr, this, nullptr);
        _activeJoystick->stop();
    }

    _activeJoystick = joystick;

    if (_activeJoystick) {
        qCDebug(JoystickManagerLog) << "Set active:" << _activeJoystick->name();
        _refreshInputVehicle();
        connect(_activeJoystick, &Joystick::pollingFailed, this, [this, joystick]() {
            if (_activeJoystick == joystick) {
                _clearControl(tr("Joystick input disconnected. Select a vehicle again after reconnecting."));
            }
        });
        const auto calibrationChanged = [this, joystick]() {
            if (_activeJoystick == joystick && (_controlVehicle || _requestedVehicle)
                && (!joystick->hasValidCalibration() || joystick->calibrating())) {
                _clearControl(tr("Joystick calibration changed. Calibrate and select a vehicle again."));
            }
        };
        connect(_activeJoystick, &Joystick::calibrationModeChanged, this, calibrationChanged);
        connect(_activeJoystick, &Joystick::calibratedChanged, this, calibrationChanged);
        _activeJoystick->startPolling();

        QSettings settings;
        settings.beginGroup(_settingsGroup);
        settings.setValue(_settingsKeyActiveJoystick, _activeJoystick->name());
        settings.endGroup();
    }

    emit activeJoystickChanged(_activeJoystick);
    emit activeJoystickNameChanged(_activeJoystick ? _activeJoystick->name() : "");
}

QVariantList JoystickManager::joysticks()
{
    QVariantList list;
    for (auto it = _name2JoystickMap.constBegin(); it != _name2JoystickMap.constEnd(); ++it) {
        list += QVariant::fromValue(it.value());
    }

    return list;
}

QString JoystickManager::activeJoystickName() const
{
    return (_activeJoystick ? _activeJoystick->name() : QString());
}

bool JoystickManager::setActiveJoystickName(const QString &name)
{
    if (_name2JoystickMap.contains(name)) {
        setActiveJoystick(_name2JoystickMap[name]);
        return true;
    }

    qCWarning(JoystickManagerLog) << "Set active not in map" << name;
    return false;
}

void JoystickManager::_updateAvailableJoysticks()
{
#ifdef QGC_SDL_JOYSTICK
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch(event.type) {
        case SDL_QUIT:
            qCDebug(JoystickManagerLog) << "SDL ERROR:" << SDL_GetError();
            break;
        case SDL_CONTROLLERDEVICEADDED:
        case SDL_JOYDEVICEADDED:
            qCDebug(JoystickManagerLog) << "Joystick added:" << event.jdevice.which;
            _setActiveJoystickFromSettings();
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
        case SDL_JOYDEVICEREMOVED:
            qCDebug(JoystickManagerLog) << "Joystick removed:" << event.jdevice.which;
            _setActiveJoystickFromSettings();
            break;
        default:
            break;
        }
    }
#elif defined(Q_OS_ANDROID)
    _joystickCheckTimerCounter--;
    _setActiveJoystickFromSettings();
    if (_joystickCheckTimerCounter <= 0) {
        _joystickCheckTimer->stop();
    }
#endif
}

QVariantList JoystickManager::controlTargets() const
{
    QVariantList targets{QVariantMap{{QStringLiteral("id"), 0}, {QStringLiteral("label"), tr("No vehicle")}}};
    QmlObjectListModel *const vehicles = MultiVehicleManager::instance()->vehicles();
    for (int i = 0; i < vehicles->count(); ++i) {
        Vehicle *const vehicle = qobject_cast<Vehicle *>(vehicles->get(i));
        if (!vehicle) {
            continue;
        }
        const QString label = _linkReady(vehicle) && _heartbeatFresh(vehicle) ? tr("SYSID %1").arg(vehicle->id()) : tr("SYSID %1 (unavailable)").arg(vehicle->id());
        targets.append(QVariantMap{{QStringLiteral("id"), vehicle->id()}, {QStringLiteral("label"), label}});
    }
    return targets;
}

int JoystickManager::requestedControlId() const
{
    Vehicle *const vehicle = inputVehicle();
    return vehicle ? vehicle->id() : 0;
}

int JoystickManager::controlOwnerId() const
{
    return _controlVehicle ? _controlVehicle->id() : 0;
}

Vehicle *JoystickManager::inputVehicle() const
{
    return _controlVehicle ? _controlVehicle.data() : _requestedVehicle.data();
}

bool JoystickManager::_linkReady(Vehicle *vehicle) const
{
    const VehicleLinkManager *const manager = vehicle->vehicleLinkManager();
    const SharedLinkInterfacePtr link = manager->primaryLink().lock();
    return !manager->communicationLost() && link && !link->linkConfiguration()->isHighLatency()
        && link->canRouteJoystickToVehicle(vehicle->id());
}

bool JoystickManager::_heartbeatFresh(Vehicle *vehicle) const
{
    const auto heartbeat = _vehicleHeartbeats.constFind(vehicle);
    return heartbeat != _vehicleHeartbeats.cend() && heartbeat->isValid() && heartbeat->elapsed() <= 3500;
}

bool JoystickManager::_virtualEnabled() const
{
    return SettingsManager::instance()->appSettings()->virtualJoystick()->rawValue().toBool();
}

int JoystickManager::_overrideTimeoutMs(Vehicle *vehicle)
{
    constexpr int autopilot = MAV_COMP_ID_AUTOPILOT1;
    ParameterManager *const params = vehicle->parameterManager();
    const QString key = QStringLiteral("RC_OVERRIDE_TIME");
    if (!params->parametersReady() || !params->parameterExists(autopilot, key)) {
        return 0;
    }
    bool valid = false;
    const double seconds = params->getParameter(autopilot, key)->rawValue().toDouble(&valid);
    return valid && std::isfinite(seconds) && seconds >= 0.001 && seconds <= 120.0
        ? static_cast<int>(std::ceil(1000.0 * seconds)) : 0;
}

bool JoystickManager::_acceptsGcsSystemId(Vehicle *vehicle)
{
    constexpr int autopilot = MAV_COMP_ID_AUTOPILOT1;
    ParameterManager *const params = vehicle->parameterManager();
    const QString modernKey = QStringLiteral("MAV_GCS_SYSID");
    const QString legacyKey = QStringLiteral("SYSID_MYGCS");
    const QString highKey = QStringLiteral("MAV_GCS_SYSID_HI");
    const QString optionsKey = QStringLiteral("RC_OPTIONS");
    const bool modern = params->parameterExists(autopilot, modernKey);
    const QString idKey = modern ? modernKey : legacyKey;
    if (!params->parameterExists(autopilot, idKey)) {
        return false;
    }
    const int low = params->getParameter(autopilot, idKey)->rawValue().toInt();
    const int high = modern && params->parameterExists(autopilot, highKey)
        ? params->getParameter(autopilot, highKey)->rawValue().toInt() : low;
    if (params->parameterExists(autopilot, optionsKey)
        && (params->getParameter(autopilot, optionsKey)->rawValue().toUInt() & (1U << 1U))) {
        return false;
    }
    const int senderId = MAVLinkProtocol::instance()->getSystemId();
    return senderId >= low && senderId <= qMax(low, high);
}

QString JoystickManager::_targetInhibitionReason(Vehicle *vehicle) const
{
    if (!vehicle->apmFirmware() || !(vehicle->multiRotor() || vehicle->fixedWing() || vehicle->vtol() || vehicle->rover())) {
        return tr("Joystick handover policy is unavailable for this firmware or vehicle type");
    }
    if (!_linkReady(vehicle) || !_heartbeatFresh(vehicle)) {
        return tr("Waiting for a fresh autopilot heartbeat and a usable link");
    }
    if (vehicle->armed()) {
        return tr("Disarm the requested vehicle before acquiring joystick control");
    }
    if (!vehicle->parameterManager()->parametersReady()) {
        return tr("Waiting for vehicle parameters");
    }
    if (!_overrideTimeoutMs(vehicle)) {
        return tr("A verified finite RC_OVERRIDE_TIME is required");
    }
    if (!_acceptsGcsSystemId(vehicle)) {
        return tr("Vehicle settings do not confirm acceptance of this QGC SYSID for RC input");
    }
    if (!_virtualSource && !vehicle->joystickEnabled()) {
        return tr("Allow physical joystick input for this vehicle in its Joystick Setup");
    }
    return {};
}

QString JoystickManager::_controllerInhibitionReason() const
{
    if (_virtualSource) {
        return _virtualEnabled() && !_activeJoystick ? QString() : tr("Virtual joystick is unavailable");
    }
    if (!_activeJoystick || !_activeJoystick->isRunning()) {
        return tr("Connect a joystick and select the vehicle again");
    }
    if (_activeJoystick->calibrating() || !_activeJoystick->hasValidCalibration()) {
        return tr("Complete joystick calibration and select the vehicle again");
    }
    return {};
}

void JoystickManager::_watchVehicle(Vehicle *vehicle)
{
    connect(vehicle, &Vehicle::mavlinkMessageReceived, this, [this, vehicle](const mavlink_message_t &message) {
        if (message.msgid == MAVLINK_MSG_ID_HEARTBEAT && message.compid == MAV_COMP_ID_AUTOPILOT1 && message.sysid == vehicle->id()) {
            _observeHeartbeat(vehicle);
        }
    });
    connect(vehicle, &Vehicle::joystickEnabledChanged, this, &JoystickManager::_updateControlState);
    VehicleLinkManager *const links = vehicle->vehicleLinkManager();
    connect(links, &VehicleLinkManager::communicationLostChanged, this, [this, vehicle]() { _vehicleLinkChanged(vehicle); });
    connect(links, &VehicleLinkManager::primaryLinkChanged, this, [this, vehicle]() {
        _watchJoystickRoute(vehicle);
        if (vehicle == _controlVehicle || vehicle == _requestedVehicle) {
            _clearControl(tr("The vehicle link changed. Select a vehicle again."), false);
        }
        _vehicleLinkChanged(vehicle);
    });
    _watchJoystickRoute(vehicle);
    emit controlTargetsChanged();
}

void JoystickManager::_unwatchVehicle(Vehicle *vehicle)
{
    if (vehicle == _controlVehicle || vehicle == _requestedVehicle || (_requestedVehicle && vehicle->id() == _releaseVehicleId)) {
        _clearControl(tr("Vehicle disconnected. Select a vehicle again."));
    }
    if (vehicle->id() == _releaseVehicleId) {
        _releaseWait.invalidate();
    }
    disconnect(vehicle, nullptr, this, nullptr);
    disconnect(vehicle->vehicleLinkManager(), nullptr, this, nullptr);
    _vehicleHeartbeats.remove(vehicle);
    disconnect(_routeConnections.take(vehicle));
    emit controlTargetsChanged();
}

void JoystickManager::_watchJoystickRoute(Vehicle *vehicle)
{
    disconnect(_routeConnections.take(vehicle));
    const SharedLinkInterfacePtr link = vehicle->vehicleLinkManager()->primaryLink().lock();
    if (!link) {
        return;
    }
    _routeConnections[vehicle] = connect(link.get(), &LinkInterface::joystickRouteChanged, this, [this, vehicle](int id) {
        if (id != vehicle->id()) {
            return;
        }
        if (vehicle == _controlVehicle || vehicle == _requestedVehicle || (_requestedVehicle && id == _releaseVehicleId)) {
            _clearControl(tr("The vehicle endpoint changed. Verify the link and select a vehicle again."), false);
        }
        if (id == _releaseVehicleId) {
            _releaseWait.invalidate();
        }
        emit controlTargetsChanged();
    });
}

void JoystickManager::_vehicleLinkChanged(Vehicle *vehicle)
{
    if (!_linkReady(vehicle)) {
        _vehicleHeartbeats.remove(vehicle);
        if (vehicle == _controlVehicle || vehicle == _requestedVehicle || (_requestedVehicle && vehicle->id() == _releaseVehicleId)) {
            _clearControl(tr("Vehicle communication lost. Select a vehicle again after reconnection."));
        }
        if (vehicle->id() == _releaseVehicleId) {
            _releaseWait.invalidate();
        }
    }
    emit controlTargetsChanged();
}

void JoystickManager::_observeHeartbeat(Vehicle *vehicle)
{
    const bool wasFresh = _heartbeatFresh(vehicle);
    _vehicleHeartbeats[vehicle].start();
    if (!wasFresh) {
        emit controlTargetsChanged();
    }
    if (vehicle->id() != _releaseVehicleId) {
        return;
    }

    const int timeout = _overrideTimeoutMs(vehicle);
    if (!_linkReady(vehicle) || timeout == 0) {
        _releaseWait.invalidate();
        return;
    }
    if (!_releaseWait.isValid() || timeout > _releaseTimeoutMs) {
        _releaseTimeoutMs = qMax(_releaseTimeoutMs, timeout);
        _releaseWait.start();
    }
    if (!vehicle->armed() && _releaseWait.elapsed() >= _releaseTimeoutMs) {
        qCInfo(JoystickManagerLog) << "Release gate cleared after override timeout and disarmed heartbeat for SYSID" << _releaseVehicleId;
        _releaseVehicleId = 0;
        _releaseWait.invalidate();
        if (!_requestedVehicle && !_controlVehicle) {
            _setControlStatus(tr("Select a vehicle to request joystick control"));
        }
    }
}

void JoystickManager::_refreshInputVehicle()
{
    if (_activeJoystick) {
        Vehicle *const controlTarget = inputVehicle();
        _activeJoystick->setInputVehicle(controlTarget ? controlTarget : MultiVehicleManager::instance()->activeVehicle());
    }
}

void JoystickManager::_setControlStatus(const QString &status)
{
    if (_controlStatus != status) {
        _controlStatus = status;
        emit controlChanged();
    }
}

void JoystickManager::_clearControl(const QString &status, bool sendRelease)
{
    Vehicle *const previous = _controlVehicle;
    _controlVehicle.clear();
    _requestedVehicle.clear();
    _safeInput.invalidate();
    _lastSafeInput.invalidate();
    _virtualInput.invalidate();
    _virtualSource = false;
    const bool canRelease = previous && sendRelease && _linkReady(previous);
    if (_activeJoystick) {
        _activeJoystick->invalidateInput();
        _activeJoystick->releaseContinuousActions(canRelease);
        _activeJoystick->setControlledVehicle(nullptr);
    }
    if (previous) {
        _releaseVehicleId = previous->id();
        const int timeout = _overrideTimeoutMs(previous);
        _releaseTimeoutMs = qMax(_ownerOverrideTimeoutMs, timeout);
        _releaseWait.invalidate();
        bool sent = false;
        if (canRelease) {
            sent = previous->releaseJoystickOverride();
            if (timeout) {
                _releaseWait.start();
            }
        }
        qCInfo(JoystickManagerLog) << "Joystick control revoked for SYSID" << previous->id() << "release packet sent:" << sent;
    }
    _refreshInputVehicle();
    _controlStatus = _releaseVehicleId && status.isEmpty()
        ? tr("Waiting for override expiry and a disarmed heartbeat from SYSID %1").arg(_releaseVehicleId) : status;
    emit controlChanged();
}

void JoystickManager::requestControlVehicle(int vehicleId)
{
    if (vehicleId && vehicleId == controlOwnerId()) {
        return;
    }
    _clearControl({});
    if (vehicleId == 0) {
        if (!_releaseVehicleId) {
            _setControlStatus(tr("Select a vehicle to request joystick control"));
        }
        return;
    }

    Vehicle *const vehicle = MultiVehicleManager::instance()->getVehicleById(vehicleId);
    if (!vehicle || !_linkReady(vehicle) || !_heartbeatFresh(vehicle)) {
        _setControlStatus(tr("SYSID %1 is unavailable. Select it again once connected.").arg(vehicleId));
        return;
    }
    _virtualSource = !_activeJoystick && _virtualEnabled();
    const QString controllerReason = _controllerInhibitionReason();
    if (!controllerReason.isEmpty()) {
        _virtualSource = false;
        _setControlStatus(controllerReason);
        return;
    }
    _requestedVehicle = vehicle;
    _refreshInputVehicle();
    _updateControlState();
    emit controlChanged();
}

void JoystickManager::_updateControlState()
{
    for (auto it = _vehicleHeartbeats.begin(); it != _vehicleHeartbeats.end();) {
        if (it->elapsed() > 3500) {
            it = _vehicleHeartbeats.erase(it);
            emit controlTargetsChanged();
        } else {
            ++it;
        }
    }
    if (_controlVehicle) {
        const int timeout = _overrideTimeoutMs(_controlVehicle);
        if (!_linkReady(_controlVehicle) || !_heartbeatFresh(_controlVehicle)) {
            _clearControl(tr("Control link or autopilot heartbeat lost. Select a vehicle again."));
        } else if (!timeout || !_acceptsGcsSystemId(_controlVehicle) || (!_virtualSource && !_controlVehicle->joystickEnabled())) {
            _clearControl(tr("Vehicle no longer allows joystick input. Select a vehicle again."));
        } else if (!_controllerInhibitionReason().isEmpty() || (_virtualSource && _virtualInput.elapsed() > 500)) {
            _clearControl(tr("Joystick input stopped. Select a vehicle again."));
        } else {
            _ownerOverrideTimeoutMs = qMax(_ownerOverrideTimeoutMs, timeout);
        }
        return;
    }
    if (!_requestedVehicle) {
        return;
    }
    if (!_linkReady(_requestedVehicle) || !_heartbeatFresh(_requestedVehicle)) {
        _clearControl(tr("The requested vehicle lost communication. Select it again after reconnecting."), false);
        return;
    }

    const QString reason = _releaseVehicleId
        ? tr("Waiting for override expiry and a disarmed heartbeat from SYSID %1").arg(_releaseVehicleId)
        : _targetInhibitionReason(_requestedVehicle);
    _setControlStatus(reason.isEmpty() ? tr("Center direction sticks, set throttle to its safe position and release all buttons") : reason);
    if (!reason.isEmpty()) {
        _safeInput.invalidate();
    }
}

bool JoystickManager::canDispatchPhysicalInput(const Joystick *source, Vehicle *vehicle) const
{
    return _controlVehicle == vehicle && vehicle && !_virtualSource && _activeJoystick == source
        && vehicle->joystickEnabled() && _linkReady(vehicle) && _heartbeatFresh(vehicle);
}

void JoystickManager::_considerInput(Vehicle *candidate, bool safe)
{
    if (_releaseVehicleId || !_targetInhibitionReason(candidate).isEmpty() || !safe) {
        _safeInput.invalidate();
        return;
    }
    if (!_safeInput.isValid() || !_lastSafeInput.isValid() || _lastSafeInput.elapsed() > 125) {
        _safeInput.start();
    }
    _lastSafeInput.start();
    if (_safeInput.elapsed() < 500) {
        return;
    }

    _controlVehicle = candidate;
    _requestedVehicle.clear();
    _safeInput.invalidate();
    _ownerOverrideTimeoutMs = _overrideTimeoutMs(candidate);
    if (_activeJoystick) {
        // Input queued before the grant is unusable, even if it is from the same device.
        _activeJoystick->invalidateInput();
        _activeJoystick->setControlledVehicle(candidate);
    }
    qCInfo(JoystickManagerLog) << "Joystick control granted to SYSID" << candidate->id();
    _controlStatus = _virtualSource ? tr("Virtual joystick active") : tr("Physical joystick active");
    emit controlChanged();
}

void JoystickManager::_sendInput(float roll, float pitch, float yaw, float thrust, quint16 buttons)
{
    if (!_controlVehicle->sendJoystickData(roll, pitch, yaw, thrust, buttons)) {
        _clearControl(tr("Joystick transmission failed. Select a vehicle again."));
    }
}

void JoystickManager::notePhysicalButtons(Joystick *source, bool buttonsReleased)
{
    if (_requestedVehicle && !_virtualSource && _activeJoystick == source && !buttonsReleased) {
        _safeInput.invalidate();
    }
}

void JoystickManager::handlePhysicalInput(Joystick *source, float roll, float pitch, float yaw, float thrust, quint16 buttons, bool safe)
{
    if (_virtualSource || source != _activeJoystick) {
        return;
    }
    if (canDispatchPhysicalInput(source, _controlVehicle)) {
        _sendInput(roll, pitch, yaw, thrust, buttons);
    } else if (_requestedVehicle) {
        _considerInput(_requestedVehicle, safe);
    }
}

void JoystickManager::handleVirtualInput(float roll, float pitch, float yaw, float thrust)
{
    if (!_virtualSource || !_virtualEnabled() || _activeJoystick) {
        return;
    }
    if (!std::isfinite(roll) || !std::isfinite(pitch) || !std::isfinite(yaw) || !std::isfinite(thrust)
        || qMax(qMax(std::abs(roll), std::abs(pitch)), qMax(std::abs(yaw), std::abs(thrust))) > 1.0f) {
        return;
    }
    if (_controlVehicle && _virtualInput.isValid() && _virtualInput.elapsed() > 500) {
        _clearControl(tr("Virtual joystick input stopped. Select a vehicle again."));
        return;
    }
    _virtualInput.start();
    if (_controlVehicle && _linkReady(_controlVehicle) && _heartbeatFresh(_controlVehicle)) {
        _sendInput(roll, pitch, yaw, thrust, 0);
    } else if (_requestedVehicle) {
        const bool safe = qMax(qMax(std::abs(roll), std::abs(pitch)), qMax(std::abs(yaw), std::abs(thrust))) <= 0.08f;
        _considerInput(_requestedVehicle, safe);
    }
}
