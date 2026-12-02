/****************************************************************************
 *
 * QGroundControl is licensed according to the terms in the file
 * COPYING.md in the root of the source code directory.
 *
 ****************************************************************************/

#include "VehicleVideoSources.h"

#include <QtCore/QSettings>
#include <QtCore/QTemporaryDir>
#include <QtTest/QTest>

class VehicleVideoSourcesTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(_settingsDirectory.isValid());
        QCoreApplication::setOrganizationName("QGCVideoTest");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, _settingsDirectory.path());
    }

    void init()
    {
        QSettings().remove("VehicleVideoSources");
    }

    void validatesEndpoints_data()
    {
        QTest::addColumn<int>("sysid");
        QTest::addColumn<int>("transport");
        QTest::addColumn<QString>("endpoint");
        QTest::addColumn<bool>("valid");

        QTest::newRow("lower system ID") << 1 << 0 << QString("0.0.0.0:5600") << true;
        QTest::newRow("upper system ID") << 255 << 0 << QString("127.0.0.1:5601") << true;
        QTest::newRow("zero system ID") << 0 << 0 << QString("0.0.0.0:5600") << false;
        QTest::newRow("system ID over 255") << 256 << 0 << QString("0.0.0.0:5600") << false;
        QTest::newRow("unknown transport") << 7 << 2 << QString("0.0.0.0:5600") << false;
        QTest::newRow("missing endpoint") << 7 << 0 << QString() << false;
        QTest::newRow("missing port") << 7 << 0 << QString("0.0.0.0") << false;
        QTest::newRow("zero port") << 7 << 0 << QString("0.0.0.0:0") << false;
        QTest::newRow("port overflow") << 7 << 0 << QString("0.0.0.0:65536") << false;
        QTest::newRow("invalid IPv4") << 7 << 0 << QString("127.0.0.512:5600") << false;
        QTest::newRow("extra path") << 7 << 0 << QString("0.0.0.0:5600/path") << false;
        QTest::newRow("RTSP IPv6") << 7 << 1 << QString("rtsp://[::1]:8554/camera") << true;
        QTest::newRow("RTSP authentication") << 7 << 1 << QString("rtsp://user:example@localhost/camera") << true;
        QTest::newRow("RTSP missing host") << 7 << 1 << QString("rtsp:///camera") << false;
        QTest::newRow("RTSP port overflow") << 7 << 1 << QString("rtsp://localhost:65536/camera") << false;
        QTest::newRow("RTSP fragment") << 7 << 1 << QString("rtsp://localhost/camera#fragment") << false;
        QTest::newRow("wrong URL scheme") << 7 << 1 << QString("http://localhost/camera") << false;
    }

    void validatesEndpoints()
    {
        QFETCH(int, sysid);
        QFETCH(int, transport);
        QFETCH(QString, endpoint);
        QFETCH(bool, valid);

        VehicleVideoSources store;
        QCOMPARE(store.save(sysid, transport, endpoint, {}).isEmpty(), valid);
        QCOMPARE(store.contains(sysid), valid);
    }

    void validatesOverlappingUdpBinds()
    {
        VehicleVideoSources store;
        QVERIFY(store.save(27, 0, "0.0.0.0:5600", {}).isEmpty());
        QVERIFY(!store.save(91, 0, "0.0.0.0:5600", {}).isEmpty());
        QVERIFY(!store.save(91, 0, "127.0.0.1:5600", {}).isEmpty());
        // A failed update preserves the existing source.
        QVERIFY(store.save(91, 0, "127.0.0.1:5601", {}).isEmpty());
        QVERIFY(!store.save(91, 0, "127.0.0.1:5600", {}).isEmpty());
        QCOMPARE(store.source(91).endpoint, QString("127.0.0.1:5601"));

        QVERIFY(store.remove(27).isEmpty());
        QVERIFY(store.save(27, 0, "127.0.0.2:5601", {}).isEmpty());
        QVERIFY(!store.save(108, 0, "0.0.0.0:5601", {}).isEmpty());
        QVERIFY(!store.save(108, 0, "127.0.0.1:5601", {}).isEmpty());
        QVERIFY(store.save(108, 1, "rtsp://localhost:5601/stream", {}).isEmpty());
    }

    void persistsEntriesAndSelection()
    {
        VehicleVideoSources store;
        QVERIFY(store.save(137, 1, "rtsp://localhost:8554/camera", "Plane").isEmpty());
        QVERIFY(store.save(48, 0, " 127.0.0.1:5602 ", {}).isEmpty());
        VehicleVideoSources::saveSelection(137);

        VehicleVideoSources restored;
        restored.load();
        QCOMPARE(restored.source(137).name, QString("Plane"));
        QCOMPARE(restored.source(137).transport, VehicleVideoSources::RtspH264);
        QCOMPARE(restored.source(137).uri(), QString("rtsp://localhost:8554/camera"));
        QCOMPARE(restored.source(48).uri(), QString("udp://127.0.0.1:5602"));
        QCOMPARE(VehicleVideoSources::loadSelection(), 137);

        QVERIFY(restored.remove(137).isEmpty());
        store.load();
        QVERIFY(!store.contains(137));
        QCOMPARE(VehicleVideoSources::loadSelection(), 137);
    }

    void ignoresInvalidSavedRows()
    {
        QSettings settings;
        settings.setValue("VehicleVideoSources/19/transport", 0);
        settings.setValue("VehicleVideoSources/19/endpoint", "127.0.0.1:5600");
        settings.setValue("VehicleVideoSources/42/transport", 0);
        settings.setValue("VehicleVideoSources/42/endpoint", "0.0.0.0:5600");
        settings.setValue("VehicleVideoSources/71/transport", 1);
        settings.setValue("VehicleVideoSources/71/endpoint", "invalid");
        settings.setValue("VehicleVideoSources/selectedSysid", 999);
        settings.sync();

        VehicleVideoSources store;
        store.load();
        QVERIFY(store.contains(19));
        QVERIFY(!store.contains(42));
        QVERIFY(!store.contains(71));
        QCOMPARE(VehicleVideoSources::loadSelection(), 0);
    }

private:
    QTemporaryDir _settingsDirectory;
};

QTEST_GUILESS_MAIN(VehicleVideoSourcesTest)
#include "VehicleVideoSourcesTest.moc"
