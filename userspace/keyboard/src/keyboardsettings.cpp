#include "keyboardsettings.h"

#include <QByteArray>
#include <QFile>

static qreal environmentReal(const char *name, qreal fallback)
{
    bool ok = false;
    const qreal value = QString::fromUtf8(qgetenv(name)).toDouble(&ok);
    return ok ? value : fallback;
}

KeyboardSettings::KeyboardSettings(QObject *parent)
    : QObject(parent)
    , m_hue(environmentReal("OPENWAVE_KEYBOARD_HUE", 0.58))
    , m_saturation(environmentReal("OPENWAVE_KEYBOARD_SATURATION", 0.7))
{
    const QString runtime = QString::fromUtf8(qgetenv("XDG_RUNTIME_DIR"));
    if (runtime.isEmpty())
        return;
    m_accentPath = runtime + QStringLiteral("/openwave-keyboard-accent");
    m_poll.setInterval(1000);
    connect(&m_poll, &QTimer::timeout, this, [this] { loadAccent(); });
    m_poll.start();
    loadAccent();
}

void KeyboardSettings::loadAccent()
{
    QFile file(m_accentPath);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QList<QByteArray> parts = file.readAll().simplified().split(' ');
    if (parts.size() != 5)
        return;
    bool ok[4] = {false, false, false, false};
    const qreal hue = parts[0].toDouble(&ok[0]);
    const qreal saturation = parts[1].toDouble(&ok[1]);
    const qreal width = parts[2].toDouble(&ok[2]);
    const qreal height = parts[3].toDouble(&ok[3]);
    if (!ok[0] || !ok[1] || !ok[2] || !ok[3] || width < 100 || height < 100)
        return;
    const bool reduce = parts[4] == "1";
    if (reduce != m_reduceMotion) {
        m_reduceMotion = reduce;
        emit reduceMotionChanged();
    }
    const qreal clampedHue = hue < 0 ? 0 : (hue > 1 ? 1 : hue);
    const qreal clampedSaturation = saturation < 0 ? 0 : (saturation > 1 ? 1 : saturation);
    if (!qFuzzyCompare(1 + clampedHue, 1 + m_hue) || !qFuzzyCompare(1 + clampedSaturation, 1 + m_saturation)) {
        m_hue = clampedHue;
        m_saturation = clampedSaturation;
        emit accentChanged();
    }
    if (!qFuzzyCompare(1 + width, 1 + m_screenWidth) || !qFuzzyCompare(1 + height, 1 + m_screenHeight)) {
        m_screenWidth = width;
        m_screenHeight = height;
        emit screenChanged();
    }
}

QStringList KeyboardSettings::enabledLocales() const
{
    const QString configured = QString::fromUtf8(qgetenv("OPENWAVE_KEYBOARD_LOCALES"));
    return configured.split(QLatin1Char(','), Qt::SkipEmptyParts);
}

QString KeyboardSettings::styleName() const
{
    const QString configured = QString::fromUtf8(qgetenv("OPENWAVE_KEYBOARD_STYLE"));
    return configured.isEmpty() ? QStringLiteral("Droplet") : configured;
}

qreal KeyboardSettings::hue() const
{
    return m_hue;
}

qreal KeyboardSettings::screenWidth() const
{
    return m_screenWidth;
}

qreal KeyboardSettings::screenHeight() const
{
    return m_screenHeight;
}

qreal KeyboardSettings::saturation() const
{
    return m_saturation;
}

QString KeyboardSettings::fontFamily() const
{
    const QString configured = QString::fromUtf8(qgetenv("OPENWAVE_KEYBOARD_FONT"));
    return configured.isEmpty() ? QStringLiteral("Source Sans Pro") : configured;
}
