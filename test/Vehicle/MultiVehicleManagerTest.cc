#include "MultiVehicleManagerTest.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QPointer>
#include <QtCore/QScopeGuard>
#include <QtTest/QSignalSpy>

#include "MockLink.h"
#include "MultiVehicleManager.h"
#include "JoystickManager.h"
#include "Vehicle.h"
#include "VehicleLinkManager.h"

void MultiVehicleManagerTest::init()
{
    // MultiVehicleManager role filtering is intentionally strict: the fixture
    // must use a role SYSID instead of MockLink's generic auto-allocation.
    UnitTest::init();
    MultiVehicleManager::instance()->init();

    QSignalSpy activeVehicleSpy(MultiVehicleManager::instance(), &MultiVehicleManager::activeVehicleChanged);
    QVERIFY(activeVehicleSpy.isValid());

    auto* mockConfig = new MockConfiguration(QStringLiteral("Role SYSID 1 MockLink"));
    mockConfig->setFirmwareType(MAV_AUTOPILOT_PX4);
    mockConfig->setVehicleType(MAV_TYPE_QUADROTOR);
    mockConfig->setSystemId(1);
    _mockLink = MockLink::startMockLink(mockConfig);
    QVERIFY(_mockLink);
    (void) connect(_mockLink, &QObject::destroyed, this, [this]() { _mockLink = nullptr; });

    QVERIFY2(UnitTest::waitForSignal(activeVehicleSpy, TestTimeout::longMs(), QStringLiteral("activeVehicleChanged")),
             "Timeout waiting for role vehicle connection");
    _vehicle = MultiVehicleManager::instance()->activeVehicle();
    QVERIFY(_vehicle);
    QVERIFY(waitForInitialConnect());
}

void MultiVehicleManagerTest::_testDuplicateAllLinksRemoved()
{
    // The duplicate delivery must hit the not-found guard and warn instead of
    // double-scheduling vehicle deletion.
    expectLogMessage("Vehicle.MultiVehicleManager", QtWarningMsg,
                     QRegularExpression("Vehicle not found in map!"));

    // The forced deletion below bypasses the normal closeVehicle link-release path, so
    // the MockLink teardown warns about a leftover vehicle reference.
    ignoreLogMessage("Comms.LinkInterface", QtWarningMsg,
                     QRegularExpression("still have vehicle references:"));

    Vehicle* vehicle = this->vehicle();
    QVERIFY(vehicle);

    // Stop heartbeats so a new vehicle isn't created after this one is removed
    simulateCommLoss(true);

    QSignalSpy destroyedSpy(vehicle, &QObject::destroyed);
    QVERIFY(destroyedSpy.isValid());

    // Simulate the race from issue #13251 crash 2: allLinksRemoved delivered twice for
    // the same vehicle.
    VehicleLinkManager* vehicleLinkManager = vehicle->vehicleLinkManager();
    QVERIFY(vehicleLinkManager);
    emit vehicleLinkManager->allLinksRemoved(vehicle);
    emit vehicleLinkManager->allLinksRemoved(vehicle);

    // The duplicate delivery must have hit the not-found guard
    verifyExpectedLogMessage();

    QTRY_COMPARE_WITH_TIMEOUT(destroyedSpy.count(), 1, TestTimeout::longMs());
    // Cleared before the checks below, so the base class never touches the deleted vehicle
    _vehicle = nullptr;
    QVERIFY(!MultiVehicleManager::instance()->activeVehicle());

    // The vehicle is already gone but the MockLink is still connected. Disconnect it
    // ourselves so the base class cleanup (which waits for a vehicle removal) doesn't
    // time out.
    if (_mockLink) {
        _mockLink->disconnect();
        _mockLink = nullptr;
    }
    settleEventLoopForCleanup();
}

void MultiVehicleManagerTest::_testRoleVehiclesUseExplicitSystemIds()
{
    auto* ugvConfig = new MockConfiguration(QStringLiteral("Role SYSID 2 MockLink"));
    ugvConfig->setFirmwareType(MAV_AUTOPILOT_PX4);
    ugvConfig->setVehicleType(MAV_TYPE_GROUND_ROVER);
    ugvConfig->setSystemId(2);
    QPointer<MockLink> ugvLink = MockLink::startMockLink(ugvConfig);
    QVERIFY(ugvLink);
    const auto disconnectUgv = qScopeGuard([&ugvLink]() {
        if (ugvLink) {
            ugvLink->disconnect();
        }
    });

    QTRY_VERIFY_WITH_TIMEOUT(MultiVehicleManager::instance()->getVehicleById(2), TestTimeout::longMs());
    QCOMPARE(MultiVehicleManager::instance()->uavVehicle(), vehicle());
    QCOMPARE(MultiVehicleManager::instance()->uavVehicle()->id(), quint32(1));
    QCOMPARE(MultiVehicleManager::instance()->ugvVehicle()->id(), quint32(2));

    MultiVehicleManager::instance()->selectTeamVehicle(2);
    QTRY_VERIFY_WITH_TIMEOUT(MultiVehicleManager::instance()->activeVehicle()
                                 && MultiVehicleManager::instance()->activeVehicle()->id() == quint32(2),
                             TestTimeout::longMs());
    MultiVehicleManager::instance()->selectTeamVehicle(1);
    QTRY_VERIFY_WITH_TIMEOUT(MultiVehicleManager::instance()->activeVehicle()
                                 && MultiVehicleManager::instance()->activeVehicle()->id() == quint32(1),
                             TestTimeout::longMs());

    // Native joystick enablement follows the assigned control target, not the
    // inspected active vehicle. This reproduces the physical TX15 log path:
    // inspect UAV (SYSID 1) while authority remains with UGV (SYSID 2).
    JoystickManager* const joystickManager = JoystickManager::instance();
    joystickManager->setAssignedVehicleId(2);
    joystickManager->setOutputEnabled(false);
    joystickManager->setActiveJoystickEnabledForActiveVehicle(true);
    QVERIFY(joystickManager->outputEnabled());
    joystickManager->setOutputEnabled(false);

    ugvLink->disconnect();
    QTRY_VERIFY_WITH_TIMEOUT(!MultiVehicleManager::instance()->getVehicleById(2), TestTimeout::longMs());
}

UT_REGISTER_TEST(MultiVehicleManagerTest, TestLabel::Integration, TestLabel::Vehicle)
