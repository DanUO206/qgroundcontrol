#pragma once

#include "MAVLinkLib.h"
#include "UnitTest.h"

class MockLink;
class Vehicle;
struct _SDL_Joystick;

class JoystickControlTest : public UnitTest
{
    Q_OBJECT

protected:
    void init() final;
    void cleanup() final;

private slots:
    void _physicalHandover();

private:
    struct Frame {
        int receivingEndpoint;
        int sender;
        int target;
        bool release;
        int command;
        int roll;
    };

    MockLink *_startVehicle(int id, MAV_TYPE type);
    void _capture(int receivingEndpoint, const QByteArray &bytes);
    bool _receivedInput(int id, int roll) const;
    bool _receivedCommand(int id, MAV_CMD command) const;
    void _verifyTargets(int ordinaryTarget, int releaseTarget = 0);
    void _configureCalibration();
    void _selectVehicle(int id);
    void _allowControl(Vehicle *vehicle);
    void _checkNoOwner();
    void _attachController();
    void _detachController();
    void _setAxis(int axis, int value);
    void _setButton(int button, bool pressed);

    QList<Frame> _frames;
    int _deviceIndex = -1;
    _SDL_Joystick *_controller = nullptr;
};
