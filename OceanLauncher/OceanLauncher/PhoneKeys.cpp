#include "PhoneKeys.h"

#include <QDir>
#include <QFile>
#include <QKeyEvent>

namespace {
constexpr int HoldMilliseconds = 800;
constexpr int ChordMilliseconds = 150;
constexpr int RepeatDelayMilliseconds = 450;
constexpr int RepeatMilliseconds = 120;
}

PhoneKeys::PhoneKeys(QObject *parent) : QObject(parent)
{
    m_holdTimer.setSingleShot(true);
    m_holdTimer.setInterval(HoldMilliseconds);
    connect(&m_holdTimer, &QTimer::timeout, this, [this] {
        if (!m_powerDown || m_powerSpent)
            return;
        m_powerSpent = true;
        emit powerLongPressed();
    });
    m_chordTimer.setSingleShot(true);
    m_chordTimer.setInterval(ChordMilliseconds);
    connect(&m_chordTimer, &QTimer::timeout, this, &PhoneKeys::applyPendingVolume);
    connect(&m_repeatTimer, &QTimer::timeout, this, [this] {
        m_repeatTimer.setInterval(RepeatMilliseconds);
        if (m_repeatDirection != 0)
            emit volumePressed(m_repeatDirection, true);
    });
}

void PhoneKeys::setHardwarePowerKeyEnabled(bool enabled)
{
    m_hardwarePowerKey = enabled;
}

bool PhoneKeys::hasAcpiPowerButton(const QString &inputClassPath)
{
    const QDir inputs(inputClassPath);
    const QStringList names = inputs.entryList({QStringLiteral("input*")}, QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : names) {
        QFile physical(inputs.filePath(name) + QStringLiteral("/phys"));
        if (!physical.open(QIODevice::ReadOnly))
            continue;
        const QByteArray path = physical.read(128).trimmed();
        if (path.startsWith("LNXPWRBN/") || path.startsWith("PNP0C0C/"))
            return true;
    }
    return false;
}

bool PhoneKeys::isPowerKey(int key) const
{
    return key == Qt::Key_F8 || (m_hardwarePowerKey && key == Qt::Key_PowerOff);
}

bool PhoneKeys::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::FocusOut && watched->isWindowType()) {
        m_holdTimer.stop();
        m_chordTimer.stop();
        m_repeatTimer.stop();
        m_powerDown = m_volumeUpDown = m_volumeDownDown = false;
        m_pendingDirection = m_repeatDirection = 0;
        return false;
    }
    if (!watched->isWindowType()
        || (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease))
        return false;

    const auto *keyEvent = static_cast<QKeyEvent *>(event);
    const int key = keyEvent->key();
    const bool power = isPowerKey(key);
    const int direction = key == Qt::Key_F7 || key == Qt::Key_VolumeUp ? 1
        : key == Qt::Key_F6 || key == Qt::Key_VolumeDown ? -1 : 0;
    if (!power && direction == 0)
        return false;
    if (keyEvent->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::ShiftModifier))
        return false;
    if (keyEvent->isAutoRepeat())
        return true;

    const bool pressed = event->type() == QEvent::KeyPress;
    if (power) {
        if (pressed)
            powerPressed();
        else
            powerReleased();
    } else if (pressed) {
        volumeKeyPressed(direction);
    } else {
        volumeKeyReleased(direction);
    }
    return true;
}

void PhoneKeys::powerPressed()
{
    if (m_powerDown)
        return;
    m_powerDown = true;
    m_powerSpent = false;
    if (m_volumeDownDown)
        takeScreenshot();
    else
        m_holdTimer.start();
}

void PhoneKeys::powerReleased()
{
    if (!m_powerDown)
        return;
    m_powerDown = false;
    m_holdTimer.stop();
    if (!m_powerSpent)
        emit powerShortPressed();
}

void PhoneKeys::volumeKeyPressed(int direction)
{
    bool &down = direction > 0 ? m_volumeUpDown : m_volumeDownDown;
    if (down)
        return;
    down = true;
    m_repeatTimer.stop();
    m_repeatDirection = 0;
    if (direction < 0 && m_powerDown && !m_powerSpent) {
        takeScreenshot();
        return;
    }
    if (m_pendingDirection != 0)
        applyPendingVolume();
    if (direction < 0) {
        m_pendingDirection = direction;
        m_chordTimer.start();
        return;
    }
    emit volumePressed(direction, false);
    m_repeatDirection = direction;
    m_repeatTimer.start(RepeatDelayMilliseconds);
}

void PhoneKeys::volumeKeyReleased(int direction)
{
    bool &down = direction > 0 ? m_volumeUpDown : m_volumeDownDown;
    if (!down)
        return;
    down = false;
    if (m_pendingDirection == direction)
        applyPendingVolume();
    if (m_repeatDirection == direction) {
        m_repeatTimer.stop();
        m_repeatDirection = 0;
    }
}

void PhoneKeys::applyPendingVolume()
{
    m_chordTimer.stop();
    const int direction = m_pendingDirection;
    if (direction == 0)
        return;
    m_pendingDirection = 0;
    emit volumePressed(direction, false);
    if (m_volumeDownDown) {
        m_repeatDirection = direction;
        m_repeatTimer.start(RepeatDelayMilliseconds - ChordMilliseconds);
    }
}

void PhoneKeys::takeScreenshot()
{
    m_chordTimer.stop();
    m_repeatTimer.stop();
    m_holdTimer.stop();
    m_pendingDirection = m_repeatDirection = 0;
    m_powerSpent = true;
    emit screenshotRequested();
}
