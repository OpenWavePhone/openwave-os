#pragma once
#include <QObject>
#include <QQmlApplicationEngine>
#include <QTimer>
#include <QVariant>

inline QString settingsLinkCategory(const QString &link)
{
    if (link == QLatin1String("openwave-settings:android")) return QStringLiteral("android");
    return {};
}

class SettingsLinkOpener : public QObject
{
public:
    explicit SettingsLinkOpener(QQmlApplicationEngine *engine, QObject *parent = nullptr)
        : QObject(parent), m_engine(engine)
    {
        m_timer.setInterval(150);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { attempt(); });
    }

    void open(const QString &category)
    {
        m_category = category;
        m_attempts = 0;
        m_timer.start();
        attempt();
    }

private:
    void attempt()
    {
        if (m_category.isEmpty() || ++m_attempts > 100) { m_timer.stop(); return; }
        if (m_engine->rootObjects().isEmpty()) return;
        QObject *root = m_engine->rootObjects().first();
        QObject *page = root->findChild<QObject *>(QStringLiteral("settingsPage"));
        if (!page) return;
        int generalTab = -1;
        const QVariantList entries = page->property("tabEntries").toList();
        for (int index = 0; index < entries.size(); ++index)
            if (entries.at(index).toMap().value(QStringLiteral("moduleId")).toString() == QLatin1String("com.openwave.settings.general"))
                generalTab = index;
        if (generalTab < 0) return;
        if (page->property("currentTab").toInt() != generalTab) {
            QMetaObject::invokeMethod(page, "selectTab", Q_ARG(QVariant, QVariant(generalTab)), Q_ARG(QVariant, QVariant(false)));
            return;
        }
        QObject *general = root->findChild<QObject *>(QStringLiteral("generalModule"));
        if (!general) return;
        if (general->property("category").toString() != m_category)
            QMetaObject::invokeMethod(general, "openCategory", Q_ARG(QVariant, QVariant(m_category)));
        if (general->property("category").toString() == m_category) { m_category.clear(); m_timer.stop(); }
    }

    QQmlApplicationEngine *m_engine;
    QTimer m_timer;
    QString m_category;
    int m_attempts = 0;
};
