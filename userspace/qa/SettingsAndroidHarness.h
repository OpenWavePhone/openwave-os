#pragma once
#include <QCoreApplication>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QTimer>
#include <QDebug>

inline void installSettingsAndroidHarness(QObject *owner, QQmlApplicationEngine *engine)
{
    QFile cmdline(QStringLiteral("/proc/cmdline"));
    if (!cmdline.open(QIODevice::ReadOnly)) return;
    if (!cmdline.readAll().trimmed().split(' ').contains("openwave.qa=android-package")) return;
    if (QCoreApplication::arguments().contains(QStringLiteral("openwave-settings:android"))) {
        qInfo() << "ANDROID_PKG_QA Settings started from the Android Support link";
        return;
    }
    auto *timer = new QTimer(owner);
    QObject::connect(timer, &QTimer::timeout, owner, [=] {
        if (engine->rootObjects().isEmpty()) return;
        auto *root = engine->rootObjects().first();
        auto *page = root->findChild<QObject *>(QStringLiteral("settingsPage"));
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
        auto *general = root->findChild<QObject *>(QStringLiteral("generalModule"));
        if (general && general->property("category").toString() != QLatin1String("android")) {
            QMetaObject::invokeMethod(general, "openCategory", Q_ARG(QVariant, QVariant(QStringLiteral("android"))));
            qInfo() << "ANDROID_PKG_QA Settings opened Android Support";
        }
    });
    timer->start(500);
}
