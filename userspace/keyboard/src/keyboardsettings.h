#pragma once

#include <QObject>
#include <QTimer>
#include <QString>
#include <QStringList>
#include <qqmlintegration.h>

class KeyboardSettings : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QStringList enabledLocales READ enabledLocales CONSTANT)
    Q_PROPERTY(QString styleName READ styleName CONSTANT)
    Q_PROPERTY(qreal hue READ hue NOTIFY accentChanged)
    Q_PROPERTY(qreal saturation READ saturation NOTIFY accentChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily CONSTANT)
    Q_PROPERTY(qreal screenWidth READ screenWidth NOTIFY screenChanged)
    Q_PROPERTY(qreal screenHeight READ screenHeight NOTIFY screenChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion NOTIFY reduceMotionChanged)

public:
    explicit KeyboardSettings(QObject *parent = nullptr);

    QStringList enabledLocales() const;
    QString styleName() const;
    qreal hue() const;
    qreal saturation() const;
    QString fontFamily() const;
    qreal screenWidth() const;
    qreal screenHeight() const;
    bool reduceMotion() const { return m_reduceMotion; }

    // Reads the colour and the screen's size now instead of at the next second
    Q_INVOKABLE void refresh();

signals:
    void accentChanged();
    void screenChanged();
    void reduceMotionChanged();

private:
    QTimer m_poll;
    QString m_accentPath;
    qreal m_hue = 0.58;
    qreal m_saturation = 0.7;
    qreal m_screenWidth = 768;
    qreal m_screenHeight = 1366;
    bool m_reduceMotion = false;
};
