#include "PhoneKeys.h"

#include <QDir>
#include <QFile>
#include <QKeyEvent>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QWindow>
#include <QtTest>

class PhoneKeysTest : public QObject
{
    Q_OBJECT

private:
    static bool send(QWindow &window, int key, bool pressed, bool repeat = false)
    {
        QKeyEvent event(pressed ? QEvent::KeyPress : QEvent::KeyRelease, key, Qt::NoModifier, QString(), repeat);
        event.setAccepted(false);
        return QCoreApplication::sendEvent(&window, &event);
    }

private slots:
    void shortPowerPress()
    {
        PhoneKeys keys;
        QWindow window;
        window.installEventFilter(&keys);
        QSignalSpy shortSpy(&keys, &PhoneKeys::powerShortPressed);
        QSignalSpy longSpy(&keys, &PhoneKeys::powerLongPressed);
        send(window, Qt::Key_F8, true);
        QTest::qWait(100);
        send(window, Qt::Key_F8, false);
        QCOMPARE(shortSpy.count(), 1);
        QCOMPARE(longSpy.count(), 0);
    }

    void heldPowerIsNotAShortPress()
    {
        PhoneKeys keys;
        QWindow window;
        window.installEventFilter(&keys);
        QSignalSpy shortSpy(&keys, &PhoneKeys::powerShortPressed);
        QSignalSpy longSpy(&keys, &PhoneKeys::powerLongPressed);
        send(window, Qt::Key_F8, true);
        send(window, Qt::Key_F8, false, true);
        send(window, Qt::Key_F8, true, true);
        QTRY_COMPARE_WITH_TIMEOUT(longSpy.count(), 1, 2000);
        send(window, Qt::Key_F8, false);
        QCOMPARE(shortSpy.count(), 0);
    }

    void volumeUpActsAtOnceAndRepeatsUntilReleased()
    {
        PhoneKeys keys;
        QWindow window;
        window.installEventFilter(&keys);
        QSignalSpy volume(&keys, &PhoneKeys::volumePressed);
        send(window, Qt::Key_F7, true);
        QCOMPARE(volume.count(), 1);
        QCOMPARE(volume.at(0).at(0).toInt(), 1);
        QCOMPARE(volume.at(0).at(1).toBool(), false);
        QTRY_VERIFY_WITH_TIMEOUT(volume.count() >= 3, 2000);
        QCOMPARE(volume.at(2).at(1).toBool(), true);
        send(window, Qt::Key_F7, false);
        const int count = volume.count();
        QTest::qWait(400);
        QCOMPARE(volume.count(), count);
    }

    void quickVolumeDownCountsOnce()
    {
        PhoneKeys keys;
        QWindow window;
        window.installEventFilter(&keys);
        QSignalSpy volume(&keys, &PhoneKeys::volumePressed);
        send(window, Qt::Key_F6, true);
        send(window, Qt::Key_F6, false);
        QCOMPARE(volume.count(), 1);
        QCOMPARE(volume.at(0).at(0).toInt(), -1);
        QTest::qWait(300);
        QCOMPARE(volume.count(), 1);
    }

    void powerAndVolumeDownTakeAScreenshot_data()
    {
        QTest::addColumn<bool>("powerFirst");
        QTest::newRow("power first") << true;
        QTest::newRow("volume first") << false;
    }

    void powerAndVolumeDownTakeAScreenshot()
    {
        QFETCH(bool, powerFirst);
        PhoneKeys keys;
        QWindow window;
        window.installEventFilter(&keys);
        QSignalSpy shot(&keys, &PhoneKeys::screenshotRequested);
        QSignalSpy shortSpy(&keys, &PhoneKeys::powerShortPressed);
        QSignalSpy longSpy(&keys, &PhoneKeys::powerLongPressed);
        QSignalSpy volume(&keys, &PhoneKeys::volumePressed);
        send(window, powerFirst ? Qt::Key_F8 : Qt::Key_F6, true);
        QTest::qWait(40);
        send(window, powerFirst ? Qt::Key_F6 : Qt::Key_F8, true);
        QTest::qWait(1100);
        send(window, Qt::Key_F6, false);
        send(window, Qt::Key_F8, false);
        QCOMPARE(shot.count(), 1);
        QCOMPARE(volume.count(), 0);
        QCOMPARE(shortSpy.count(), 0);
        QCOMPARE(longSpy.count(), 0);
    }

    void hardwarePowerKeyCanBeLeftToTheSystem()
    {
        PhoneKeys keys;
        keys.setHardwarePowerKeyEnabled(false);
        QWindow window;
        window.installEventFilter(&keys);
        QSignalSpy shortSpy(&keys, &PhoneKeys::powerShortPressed);
        send(window, Qt::Key_PowerOff, true);
        send(window, Qt::Key_PowerOff, false);
        QCOMPARE(shortSpy.count(), 0);
        keys.setHardwarePowerKeyEnabled(true);
        send(window, Qt::Key_PowerOff, true);
        send(window, Qt::Key_PowerOff, false);
        QCOMPARE(shortSpy.count(), 1);
    }

    void acpiPowerButtonIsDetected()
    {
        QTemporaryDir root;
        QVERIFY(!PhoneKeys::hasAcpiPowerButton(root.path()));
        QVERIFY(QDir(root.path()).mkpath("input0"));
        QFile physical(root.filePath("input0/phys"));
        QVERIFY(physical.open(QIODevice::WriteOnly));
        physical.write("gpio-keys/input0\n");
        physical.close();
        QVERIFY(!PhoneKeys::hasAcpiPowerButton(root.path()));
        QVERIFY(physical.open(QIODevice::WriteOnly | QIODevice::Truncate));
        physical.write("LNXPWRBN/button/input0\n");
        physical.close();
        QVERIFY(PhoneKeys::hasAcpiPowerButton(root.path()));
    }
};

QTEST_MAIN(PhoneKeysTest)
#include "tst_phonekeys.moc"
