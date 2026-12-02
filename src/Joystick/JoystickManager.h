/****************************************************************************
 *
 * (c) 2009-2024 QGROUNDCONTROL PROJECT <http://www.qgroundcontrol.org>
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QVariantList>
#include <QtCore/QLoggingCategory>
#include <QtQmlIntegration/QtQmlIntegration>

Q_DECLARE_LOGGING_CATEGORY(JoystickManagerLog)

class Joystick;
class QTimer;
class Vehicle;

class JoystickManager : public QObject
{
    Q_OBJECT
    // QML_ELEMENT
    // QML_UNCREATABLE("")
    Q_MOC_INCLUDE("Joystick.h")
    Q_PROPERTY(QVariantList joysticks READ joysticks NOTIFY availableJoysticksChanged)
    Q_PROPERTY(QStringList joystickNames READ joystickNames NOTIFY availableJoysticksChanged)
    Q_PROPERTY(Joystick *activeJoystick READ activeJoystick WRITE setActiveJoystick NOTIFY activeJoystickChanged)
    Q_PROPERTY(QString activeJoystickName READ activeJoystickName WRITE setActiveJoystickName NOTIFY activeJoystickNameChanged)
    Q_MOC_INCLUDE("Vehicle.h")
    Q_PROPERTY(QVariantList controlTargets READ controlTargets NOTIFY controlTargetsChanged)
    Q_PROPERTY(int requestedControlId READ requestedControlId NOTIFY controlChanged)
    Q_PROPERTY(int controlOwnerId READ controlOwnerId NOTIFY controlChanged)
    Q_PROPERTY(QString controlStatus READ controlStatus NOTIFY controlChanged)
    Q_PROPERTY(Vehicle *inputVehicle READ inputVehicle NOTIFY controlChanged)

public:
    explicit JoystickManager(QObject *parent = nullptr);
    ~JoystickManager();

    static JoystickManager *instance();
    static void registerQmlTypes();

    QVariantList joysticks();
    QStringList joystickNames() const { return _name2JoystickMap.keys(); }

    Joystick *activeJoystick();
    void setActiveJoystick(Joystick *joystick);

    QString activeJoystickName() const;
    bool setActiveJoystickName(const QString &name);

    QVariantList controlTargets() const;
    int requestedControlId() const;
    int controlOwnerId() const;
    QString controlStatus() const { return _controlStatus; }
    Vehicle *inputVehicle() const;
    Q_INVOKABLE void requestControlVehicle(int vehicleId);
    Q_INVOKABLE void handleVirtualInput(float roll, float pitch, float yaw, float thrust);

    bool canDispatchPhysicalInput(const Joystick *source, Vehicle *vehicle) const;
    void notePhysicalButtons(Joystick *source, bool buttonsReleased);
    void handlePhysicalInput(Joystick *source, float roll, float pitch, float yaw, float thrust, quint16 buttons, bool safe);

signals:
    void activeJoystickChanged(Joystick *joystick);
    void activeJoystickNameChanged(const QString &name);
    void availableJoysticksChanged();
    void updateAvailableJoysticksSignal();
    void controlTargetsChanged();
    void controlChanged();

public slots:
    void init();

private slots:
    // TODO: move this to the right place: JoystickSDL.cc and JoystickAndroid.cc respectively and call through Joystick.cc
    void _updateAvailableJoysticks();

private:
    void _setActiveJoystickFromSettings();
    void _watchVehicle(Vehicle *vehicle);
    void _unwatchVehicle(Vehicle *vehicle);
    void _vehicleLinkChanged(Vehicle *vehicle);
    void _watchJoystickRoute(Vehicle *vehicle);
    void _observeHeartbeat(Vehicle *vehicle);
    void _refreshInputVehicle();
    void _updateControlState();
    void _setControlStatus(const QString &status);
    void _clearControl(const QString &status, bool sendRelease = true);
    void _considerInput(Vehicle *candidate, bool safe);
    void _sendInput(float roll, float pitch, float yaw, float thrust, quint16 buttons);
    QString _targetInhibitionReason(Vehicle *vehicle) const;
    QString _controllerInhibitionReason() const;
    bool _linkReady(Vehicle *vehicle) const;
    bool _heartbeatFresh(Vehicle *vehicle) const;
    bool _virtualEnabled() const;
    static int _overrideTimeoutMs(Vehicle *vehicle);
    static bool _acceptsGcsSystemId(Vehicle *vehicle);

    QPointer<Vehicle> _controlVehicle;
    QPointer<Vehicle> _requestedVehicle;
    QHash<const Vehicle *, QElapsedTimer> _vehicleHeartbeats;
    QHash<Vehicle *, QMetaObject::Connection> _routeConnections;
    QElapsedTimer _safeInput;
    QElapsedTimer _lastSafeInput;
    QElapsedTimer _virtualInput;
    QElapsedTimer _releaseWait;
    int _releaseVehicleId = 0;
    int _releaseTimeoutMs = 0;
    int _ownerOverrideTimeoutMs = 0;
    bool _virtualSource = false;
    bool _initialized = false;
    QString _controlStatus;
    QTimer *_controlCheckTimer = nullptr;

    Joystick *_activeJoystick = nullptr;
    QMap<QString, Joystick*> _name2JoystickMap;

    int _joystickCheckTimerCounter = 0;
    QTimer *_joystickCheckTimer = nullptr;

    static constexpr int kTimerInterval = 1000;
    static constexpr const char *_settingsGroup = "JoystickManager";
    static constexpr const char *_settingsKeyActiveJoystick = "ActiveJoystick";
};
