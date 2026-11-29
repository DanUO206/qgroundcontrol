#include "DuoOperationalActionsTest.h"

#include <QtTest/QSignalSpy>

#include "DuoOperationalActions.h"

void DuoOperationalActionsTest::_followAndLocateRequestsAreDistinct()
{
    DuoOperationalActions actions;
    QSignalSpy followSpy(&actions, &DuoOperationalActions::followUgvRequested);
    QSignalSpy locateSpy(&actions, &DuoOperationalActions::locateUgvRequested);
    QVERIFY(followSpy.isValid());
    QVERIFY(locateSpy.isValid());

    actions.requestFollowUgv();
    QCOMPARE(followSpy.count(), 1);
    QCOMPARE(locateSpy.count(), 0);
    QCOMPARE(actions.status(), QStringLiteral("Not connected — ROS2 integration pending"));

    actions.requestLocateUgv();
    QCOMPARE(followSpy.count(), 1);
    QCOMPARE(locateSpy.count(), 1);
}

UT_REGISTER_TEST(DuoOperationalActionsTest, TestLabel::Unit, TestLabel::Vehicle)
