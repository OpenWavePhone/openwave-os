#pragma once
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>
#include <QDir>
#include <cstdio>
#include <functional>
#include <memory>
#include "../../../OceanLauncher/OceanPhotos/GalleryLibrary.h"

inline void installGalleryHarness(QObject *owner, QQmlApplicationEngine *engine, GalleryLibrary *library)
{
    QFile cmdline(QStringLiteral("/proc/cmdline"));
    if (!cmdline.open(QIODevice::ReadOnly) || !cmdline.readAll().trimmed().split(' ').contains("openwave.qa=gallery")) return;
    const QString home = QStringLiteral("/Data/Users/") + qEnvironmentVariable("OPENWAVE_SESSION_USER");
    const QString first = home + "/Pictures/GalleryQA/qa-lake.jpg";
    const QString second = home + "/Pictures/GalleryQA/qa-meadow.jpg";
    const QString android = home + "/AndroidData/DCIM/Camera/qa-android.jpg";
    const QString shots = qEnvironmentVariable("XDG_DATA_HOME") + "/qa-shots";

    auto report = [](const QString &line) { std::fprintf(stderr, "GALLERY_QA %s\n", line.toUtf8().constData()); std::fflush(stderr); };
    auto check = [report](bool okay, const QString &what) { report((okay ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + what); };
    auto window = [engine]() { return engine->rootObjects().value(0); };
    auto set = [window](const char *name, const QVariant &value) { window()->setProperty(name, value); };
    auto call = [window](const char *function, const QVariant &argument = QVariant()) {
        if (argument.isValid()) QMetaObject::invokeMethod(window(), function, Q_ARG(QVariant, argument));
        else QMetaObject::invokeMethod(window(), function);
    };
    auto grab = [window, shots, report](const QString &name) {
        auto *quick = qobject_cast<QQuickWindow *>(window());
        report(QStringLiteral("shot %1 saved=%2").arg(name).arg(quick && quick->grabWindow().save(shots + '/' + name + ".png")));
    };
    auto index = [library](const QString &path) { return library->indexOfPath(path); };
    auto toast = [window]() { return window()->property("toastText").toString(); };
    auto undoToken = [window]() { return window()->property("undoToken").toString(); };

    auto steps = std::make_shared<QList<std::function<void()>>>();
    auto add = [steps](std::function<void()> step) { steps->append(std::move(step)); };
    auto pause = [add](int count) { for (int i = 0; i < count; ++i) add([] {}); };

    add([=] {
        QDir().mkpath(shots);
        check(library->libraryAvailable(), QStringLiteral("library granted, photos=%1").arg(library->photos().size()));
        check(index(first) >= 0 && index(second) >= 0, QStringLiteral("home photos listed"));
        check(index(android) >= 0, QStringLiteral("Android camera photo listed"));
        for (const QString &folder : {home + "/AndroidData", home + "/AndroidData/DCIM", home + "/AndroidData/DCIM/Camera"}) {
            const QFileInfo info(folder);
            report(QStringLiteral("dir %1 exists=%2 readable=%3 owner=%4 group=%5 entries=%6").arg(folder).arg(info.isDir()).arg(info.isReadable())
                .arg(info.ownerId()).arg(info.groupId()).arg(QDir(folder).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).join(',')));
        }
        const auto photo = library->photos().value(index(first)).toMap();
        check(photo.value("camera").toString() == "OpenWave QA" && photo.value("yearLabel").toString() == "2024",
              "capture date and camera come from the photo: " + photo.value("camera").toString() + " " + photo.value("yearLabel").toString());
    });
    pause(1);
    add([=] { grab("g1-days"); set("level", 1); });
    pause(1);
    add([=] { grab("g2-months"); set("level", 2); });
    pause(1);
    add([=] { grab("g3-years"); set("level", 0); set("currentPage", "albums"); });
    pause(1);
    add([=] { grab("g4-albums"); QMetaObject::invokeMethod(window(), "openAlbum", Q_ARG(QVariant, QVariant("folder:GalleryQA")), Q_ARG(QVariant, QVariant::fromValue(nullptr))); });
    pause(1);
    add([=] { grab("g5-album"); call("closeAlbum"); set("currentPage", "photos"); });
    add([=] { call("openPhoto", index(first)); });
    pause(1);
    add([=] {
        check(window()->property("viewerOpen").toBool(), QStringLiteral("viewer opened"));
        grab("g6-viewer");
        set("infoOpen", true);
    });
    pause(1);
    add([=] { grab("g7-details"); set("infoOpen", false); library->toggleFavorite(first); });
    add([=] {
        check(library->photos().value(index(first)).toMap().value("favorite").toBool(), QStringLiteral("favourite saved"));
        call("closeViewer");
    });
    pause(1);
    add([=] { call("tileHeld", first); call("tileHeld", second); });
    pause(1);
    add([=] {
        grab("g8-select");
        call("trashPaths", QStringList{first, second});
    });
    pause(4);
    add([=] {
        check(!QFileInfo::exists(first) && !QFileInfo::exists(second) && index(first) < 0 && index(second) < 0,
              "two photos moved to the Trash after confirming: " + toast());
        check(!undoToken().isEmpty(), QStringLiteral("Undo offered"));
        grab("g9-trashed");
        auto *client = window()->property("trashClient").value<QObject *>();
        QMetaObject::invokeMethod(client, "restore", Q_ARG(QString, undoToken()));
    });
    pause(3);
    add([=] { check(QFileInfo::exists(first) && QFileInfo::exists(second) && index(first) >= 0, "Undo restores them: " + toast()); });
    add([=] { call("trashPaths", QStringList{android}); });
    pause(4);
    add([=] {
        check(!QFileInfo::exists(android), "Android photo moved to the Trash: " + toast());
        auto *client = window()->property("trashClient").value<QObject *>();
        QMetaObject::invokeMethod(client, "restore", Q_ARG(QString, undoToken()));
    });
    pause(3);
    add([=] { check(QFileInfo::exists(android), "Android photo restored: " + toast()); call("startSlideshow"); });
    pause(2);
    add([=] { grab("g10-moments"); call("stopSlideshow"); });
    add([=] { report("DONE"); QTimer::singleShot(1500, qApp, &QCoreApplication::quit); });

    auto *timer = new QTimer(owner);
    auto position = std::make_shared<int>(0);
    auto waited = std::make_shared<int>(0);
    QObject::connect(timer, &QTimer::timeout, owner, [=] {
        if (!window() || *position >= steps->size()) return;
        if (*position == 0 && (library->scanning() || library->photos().isEmpty()) && ++*waited < 60) return;
        steps->at((*position)++)();
    });
    timer->start(1200);
}
