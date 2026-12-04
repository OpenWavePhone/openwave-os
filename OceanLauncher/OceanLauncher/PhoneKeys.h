#pragma once

#include <QObject>
#include <QTimer>

class QKeyEvent;

class PhoneKeys final : public QObject
{
    Q_OBJECT

public:
    explicit PhoneKeys(QObject *parent = nullptr);

    void setHardwarePowerKeyEnabled(bool enabled);
    static bool hasAcpiPowerButton(const QString &inputClassPath = QStringLiteral("/sys/class/input"));

signals:
    void powerShortPressed();
    void powerLongPressed();
    void volumePressed(int direction, bool repeated);
    void screenshotRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool isPowerKey(int key) const;
    void powerPressed();
    void powerReleased();
    void volumeKeyPressed(int direction);
    void volumeKeyReleased(int direction);
    void applyPendingVolume();
    void takeScreenshot();

    QTimer m_holdTimer;
    QTimer m_chordTimer;
    QTimer m_repeatTimer;
    bool m_hardwarePowerKey = true;
    bool m_powerDown = false;
    bool m_powerSpent = false;
    bool m_volumeUpDown = false;
    bool m_volumeDownDown = false;
    int m_pendingDirection = 0;
    int m_repeatDirection = 0;
};
