#include "JoystickControlTest.h"

#include "Joystick.h"
#include "JoystickManager.h"
#include "LinkManager.h"
#include "MAVLinkProtocol.h"
#include "MockLink.h"
#include "MultiVehicleManager.h"
#include "ParameterManager.h"
#include "Vehicle.h"

#include <SDL.h>
#include <QtCore/QScopedValueRollback>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include <algorithm>
#include <limits>
#include <utility>

void JoystickControlTest::init()
{
    UnitTest::init();
    JoystickManager::instance()->init();
    QCOMPARE(MultiVehicleManager::instance()->vehicles()->count(), 0);
    QVERIFY2(!JoystickManager::instance()->activeJoystick(), "Run the automated test with physical joysticks disconnected");
}

void JoystickControlTest::cleanup()
{
    JoystickManager::instance()->requestControlVehicle(0);
    _detachController();
    LinkManager::instance()->disconnectAll();
    QTRY_COMPARE(MultiVehicleManager::instance()->vehicles()->count(), 0);
    QTRY_VERIFY(!MultiVehicleManager::instance()->activeVehicle());
    _frames.clear();
    UnitTest::cleanup();
}

MockLink *JoystickControlTest::_startVehicle(int id, MAV_TYPE type)
{
    QScopedValueRollback nextId(MockLink::_nextVehicleSystemId, id);
    MockLink *const link = type == MAV_TYPE_FIXED_WING ? MockLink::startAPMArduPlaneMockLink(false)
        : type == MAV_TYPE_GROUND_ROVER ? MockLink::startAPMArduRoverMockLink(false)
                                        : MockLink::startAPMArduCopterMockLink(false);
    if (link) {
        connect(link, &MockLink::writeBytesQueuedSignal, this, [this, id](const QByteArray &data) { _capture(id, data); });
    }
    return link;
}

void JoystickControlTest::_capture(int receivingEndpoint, const QByteArray &bytes)
{
    mavlink_status_t parser{};
    mavlink_status_t status{};
    mavlink_message_t working{};
    mavlink_message_t message{};
    for (const unsigned char byte : bytes) {
        if (mavlink_frame_char_buffer(&working, &parser, byte, &message, &status) != MAVLINK_FRAMING_OK) {
            continue;
        }
        if (message.msgid == MAVLINK_MSG_ID_MANUAL_CONTROL) {
            mavlink_manual_control_t packet{};
            mavlink_msg_manual_control_decode(&message, &packet);
            constexpr int invalid = std::numeric_limits<int16_t>::max();
            const bool release = packet.x == invalid && packet.y == invalid && packet.z == invalid && packet.r == invalid;
            _frames.append({receivingEndpoint, message.sysid, packet.target, release, -1, packet.y});
        } else if (message.msgid == MAVLINK_MSG_ID_COMMAND_LONG) {
            mavlink_command_long_t packet{};
            mavlink_msg_command_long_decode(&message, &packet);
            switch (packet.command) {
            case MAV_CMD_COMPONENT_ARM_DISARM:
            case MAV_CMD_DO_GRIPPER:
            case MAV_CMD_AIRFRAME_CONFIGURATION:
            case MAV_CMD_DO_VTOL_TRANSITION:
            case MAV_CMD_DO_AUX_FUNCTION:
                _frames.append({receivingEndpoint, message.sysid, packet.target_system, false, packet.command, 0});
                break;
            default:
                break;
            }
        }
    }
}

bool JoystickControlTest::_receivedInput(int id, int roll) const
{
    return std::any_of(_frames.cbegin(), _frames.cend(), [id, roll](const Frame &frame) {
        return frame.receivingEndpoint == id && frame.target == id && !frame.release && frame.command == -1 && frame.roll == roll;
    });
}

bool JoystickControlTest::_receivedCommand(int id, MAV_CMD command) const
{
    return std::any_of(_frames.cbegin(), _frames.cend(), [id, command](const Frame &frame) {
        return frame.receivingEndpoint == id && frame.target == id && frame.command == command;
    });
}

void JoystickControlTest::_verifyTargets(int ordinaryTarget, int releaseTarget)
{
    for (const Frame &frame : std::as_const(_frames)) {
        const int expected = frame.release ? releaseTarget : ordinaryTarget;
        QVERIFY2(expected, "Joystick packet was transmitted with no authorized owner or release");
        QCOMPARE(frame.sender, MAVLinkProtocol::instance()->getSystemId());
        QCOMPARE(frame.target, expected);
        QCOMPARE(frame.receivingEndpoint, expected);
    }
}

void JoystickControlTest::_attachController()
{
    _deviceIndex = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_UNKNOWN, 4, 8, 1);
    QVERIFY2(_deviceIndex >= 0, SDL_GetError());
    _controller = SDL_JoystickOpen(_deviceIndex);
    QVERIFY2(_controller, SDL_GetError());
    QTRY_VERIFY_WITH_TIMEOUT(JoystickManager::instance()->activeJoystick(), 3000);
}

void JoystickControlTest::_detachController()
{
    if (_controller) {
        SDL_JoystickClose(_controller);
        _controller = nullptr;
    }
    if (_deviceIndex >= 0) {
        QCOMPARE(SDL_JoystickDetachVirtual(_deviceIndex), 0);
        _deviceIndex = -1;
        QTRY_VERIFY_WITH_TIMEOUT(!JoystickManager::instance()->activeJoystick(), 3000);
    }
}

void JoystickControlTest::_setAxis(int axis, int value)
{
    QCOMPARE(SDL_JoystickSetVirtualAxis(_controller, axis, value), 0);
}

void JoystickControlTest::_setButton(int button, bool pressed)
{
    QCOMPARE(SDL_JoystickSetVirtualButton(_controller, button, pressed), 0);
}

void JoystickControlTest::_configureCalibration()
{
    Joystick *const joystick = JoystickManager::instance()->activeJoystick();
    QVERIFY(joystick);
    joystick->setTXMode(2);
    joystick->setThrottleMode(Joystick::ThrottleModeCenterZero);
    joystick->setAccumulator(false);
    joystick->setCircleCorrection(false);
    joystick->setExponential(0);
    joystick->setDeadband(false);
    joystick->setAxisFrequency(25);
    for (int axis = 0; axis < 4; ++axis) {
        Joystick::Calibration_t calibration;
        calibration.min = -32000;
        calibration.max = 32000;
        joystick->setCalibration(axis, calibration);
        joystick->setFunctionAxis(static_cast<Joystick::AxisFunction_t>(axis), axis);
    }
    joystick->setButtonAction(0, QStringLiteral("Gripper Close"));
    joystick->setButtonAction(1, QStringLiteral("Arm"));
    joystick->setButtonAction(2, QStringLiteral("Disarm"));
    joystick->setButtonAction(3, QStringLiteral("Continuous Zoom In"));
    joystick->setButtonAction(4, QStringLiteral("Landing gear deploy"));
    QVERIFY(joystick->hasValidCalibration());
}

void JoystickControlTest::_allowControl(Vehicle *vehicle)
{
    QVERIFY(vehicle);
    QTRY_VERIFY_WITH_TIMEOUT(vehicle->parameterManager()->parametersReady(), 20000);
    vehicle->setJoystickEnabled(true);
    vehicle->saveJoystickSettings();
}

void JoystickControlTest::_selectVehicle(int id)
{
    JoystickManager *const joysticks = JoystickManager::instance();
    joysticks->requestControlVehicle(id);
    QTRY_VERIFY2_WITH_TIMEOUT(joysticks->controlOwnerId() == id, qPrintable(joysticks->controlStatus()), 10000);
}

void JoystickControlTest::_checkNoOwner()
{
    QCOMPARE(JoystickManager::instance()->controlOwnerId(), 0);
    _verifyTargets(0);
}

void JoystickControlTest::_physicalHandover()
{
    JoystickManager *const joysticks = JoystickManager::instance();
    MultiVehicleManager *const vehicles = MultiVehicleManager::instance();
    _checkNoOwner();
    QVERIFY(_startVehicle(3, MAV_TYPE_GROUND_ROVER));
    QVERIFY(_startVehicle(2, MAV_TYPE_QUADROTOR));
    MockLink *const plane = _startVehicle(1, MAV_TYPE_FIXED_WING);
    QVERIFY(plane);
    QTRY_COMPARE(vehicles->vehicles()->count(), 3);
    _attachController();
    _configureCalibration();
    _allowControl(vehicles->getVehicleById(3));
    _allowControl(vehicles->getVehicleById(2));
    _allowControl(vehicles->getVehicleById(1));

    Joystick *const joystick = joysticks->activeJoystick();
    QSignalSpy zoomSpy(joystick, &Joystick::startContinuousZoom);
    QSignalSpy zoomStopSpy(joystick, &Joystick::stopContinuousZoom);
    _frames.clear();
    _setAxis(0, 16000);
    _setButton(0, true);
    _setButton(3, true);
    QTest::qWait(150);
    _checkNoOwner();
    QCOMPARE(zoomSpy.count(), 0);

    joysticks->requestControlVehicle(2);
    QTest::qWait(600);
    _checkNoOwner();
    _setAxis(0, 0);
    _setButton(0, false);
    _setButton(3, false);
    // A blocked GUI cannot count toward continuous safe input.
    QTest::qWait(150);
    QTest::qSleep(650);
    QTest::qWait(100);
    _checkNoOwner();
    QTRY_VERIFY2(joysticks->controlOwnerId() == 2, qPrintable(joysticks->controlStatus()));

    _frames.clear();
    _setAxis(0, 16000);
    _setButton(0, true);
    QTRY_VERIFY(_receivedInput(2, 500));
    QTRY_VERIFY(_receivedCommand(2, MAV_CMD_DO_GRIPPER));
    _setButton(0, false);
    _setButton(3, true);
    QTRY_COMPARE(zoomSpy.count(), 1);
    vehicles->setActiveVehicle(vehicles->getVehicleById(1));
    QTRY_COMPARE(vehicles->activeVehicle()->id(), 1);
    QCOMPARE(joysticks->controlOwnerId(), 2);
    _verifyTargets(2);

    // Let SDL enqueue a pressed Arm button and a deflected axis, then transfer before dispatch.
    _setButton(1, true);
    QTest::qSleep(40);
    _frames.clear();
    joysticks->requestControlVehicle(3);
    QCOMPARE(joysticks->controlOwnerId(), 0);
    QCOMPARE(zoomStopSpy.count(), 1);
    QCOMPARE(_frames.count(), 1);
    QVERIFY(_frames.constFirst().release);
    QTest::qWait(150);
    _verifyTargets(0, 2);
    _setAxis(0, 0);
    _setButton(1, false);
    _setButton(3, false);
    QTRY_VERIFY2_WITH_TIMEOUT(joysticks->controlOwnerId() == 3, qPrintable(joysticks->controlStatus()), 10000);
    QTRY_VERIFY(_receivedInput(3, 0));
    _setButton(4, true);
    QTRY_VERIFY(_receivedCommand(3, MAV_CMD_AIRFRAME_CONFIGURATION));
    _setButton(4, false);
    _verifyTargets(3, 2);

    _frames.clear();
    _selectVehicle(2);
    QTRY_VERIFY(_receivedInput(2, 0));
    _verifyTargets(2, 3);
    _frames.clear();
    _selectVehicle(1);
    QTRY_VERIFY(_receivedInput(1, 0));
    _verifyTargets(1, 2);

    _frames.clear();
    plane->disconnect();
    QTRY_COMPARE(joysticks->controlOwnerId(), 0);
    QTRY_VERIFY(!vehicles->getVehicleById(1));
    joysticks->requestControlVehicle(231);
    QCOMPARE(joysticks->requestedControlId(), 0);
    _checkNoOwner();
    // Reconnect SYSID 1 with a different simulated vehicle instance and do not reacquire.
    QVERIFY(_startVehicle(1, MAV_TYPE_QUADROTOR));
    QTRY_VERIFY(vehicles->getVehicleById(1));
    _allowControl(vehicles->getVehicleById(1));
    QTest::qWait(450);
    _checkNoOwner();

    // Nonconsecutive ID and swapped Copter/Rover assignment from the initial fixture.
    QVERIFY(_startVehicle(73, MAV_TYPE_GROUND_ROVER));
    QTRY_VERIFY(vehicles->getVehicleById(73));
    _allowControl(vehicles->getVehicleById(73));
    _selectVehicle(73);
    QTRY_VERIFY(_receivedInput(73, 0));
    _verifyTargets(73);
    _frames.clear();
    _detachController();
    QCOMPARE(joysticks->controlOwnerId(), 0);
    _verifyTargets(0, 73);
    _frames.clear();
    _attachController();
    QVERIFY(joysticks->activeJoystick()->hasValidCalibration());
    QTest::qWait(500);
    _checkNoOwner();
    qInfo() << "Decoded outgoing MANUAL_CONTROL and COMMAND_LONG for SYSIDs 2 -> 3 -> 2 -> 1 -> 73";
}
