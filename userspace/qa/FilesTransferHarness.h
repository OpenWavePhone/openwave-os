#pragma once
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QTimer>
#include <cstdio>
#include <functional>
#include <memory>
#include <sys/stat.h>
#include <fcntl.h>
#include "../../../OceanLauncher/OceanFiles/FilesBackend.h"

inline void installFilesTransferHarness(QObject *owner, QQmlApplicationEngine *engine, FilesBackend *files)
{
    QFile cmdline(QStringLiteral("/proc/cmdline"));
    if (!cmdline.open(QIODevice::ReadOnly)) return;
    if (!cmdline.readAll().trimmed().split(' ').contains("openwave.qa=files-transfer")) return;

    const QString home = files->rootPath();
    const QString downloads = home + QStringLiteral("/Downloads");
    const QString android = home + QStringLiteral("/AndroidData");
    const QString shots = home + QStringLiteral("/Documents/tqa-shots");

    auto report = [](const QString &line) {
        std::fprintf(stderr, "TRANSFER_QA %s\n", line.toUtf8().constData());
        std::fflush(stderr);
    };
    auto check = [report](bool okay, const QString &what) { report((okay ? QStringLiteral("PASS ") : QStringLiteral("FAIL ")) + what); };
    auto window = [engine]() -> QObject * { return engine->rootObjects().value(0); };
    auto call = [window](const char *function, const QVariant &argument = QVariant()) {
        if (argument.isValid()) QMetaObject::invokeMethod(window(), function, Q_ARG(QVariant, argument));
        else QMetaObject::invokeMethod(window(), function);
    };
    auto location = [window](const QString &key) -> QVariant {
        QVariant value = window()->property("locations");
        if (value.userType() == qMetaTypeId<QJSValue>()) value = value.value<QJSValue>().toVariant();
        for (const QVariant &entry : value.toList())
            if (entry.toMap().value(QStringLiteral("key")).toString() == key) return entry;
        return {};
    };
    auto available = [window](const QString &action) {
        QVariant result;
        QMetaObject::invokeMethod(window(), "operationAvailable", Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, action));
        return result.toBool();
    };
    auto select = [files, report](const QStringList &names) {
        files->setSelectionMode(true);
        for (const QString &name : names) {
            bool found = false;
            for (int row = 0; !found && row < files->rowCount(); ++row)
                if (files->data(files->index(row), Qt::UserRole + 1).toString() == name
                    || QFileInfo(files->entryPath(row)).fileName() == name) {
                    files->activate(row);
                    found = true;
                }
            if (!found) report(QStringLiteral("FAIL no row named ") + name);
        }
    };
    auto write = [](const QString &path, const QByteArray &bytes) {
        QFile file(path);
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size();
    };
    auto read = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("<unreadable>");
    };
    auto grab = [window, shots, report](const QString &name) {
        auto *quick = qobject_cast<QQuickWindow *>(window());
        const bool saved = quick && quick->grabWindow().save(shots + '/' + name + QStringLiteral(".png"));
        report(QStringLiteral("shot %1 saved=%2").arg(name).arg(saved));
    };
    auto state = [window, files]() {
        return QStringLiteral("locations=%1 mode=%2 path=%3 error=%4").arg(window()->property("showingLocations").toBool())
            .arg(files->transferMode(), files->currentPath(), files->error());
    };

    auto steps = std::make_shared<QList<std::function<void()>>>();

    steps->append([=] {
        QDir().mkpath(shots);
        const bool made = write(downloads + "/tqa-copy.txt", "copy me") && write(downloads + "/tqa-move.txt", "move me")
            && QDir().mkpath(downloads + "/tqa-folder/inner") && write(downloads + "/tqa-folder/inner/deep.txt", "deep");
        const struct timespec times[2] = {{1000000000, 0}, {1000000000, 0}};
        ::utimensat(AT_FDCWD, QFile::encodeName(downloads + "/tqa-move.txt").constData(), times, 0);
        check(made, QStringLiteral("fixtures created in Downloads"));
        call("showLocations");
        call("openLocation", location(QStringLiteral("downloads")));
        files->refresh();
    });
    steps->append([=] { select({QStringLiteral("tqa-copy.txt")}); call("performOperation", QStringLiteral("copy")); });
    steps->append([=] { call("back"); });
    steps->append([=] {
        if (!window()->property("showingLocations").toBool()) call("back");
    });
    steps->append([=] {
        check(window()->property("showingLocations").toBool() && files->transferMode() == "copy",
              "Back from Downloads reaches Locations with the copy still pending: " + state());
        check(available("cancel") && !available("copy") && !available("move") && !available("delete"),
              QStringLiteral("Locations offers only Cancel"));
        grab(QStringLiteral("t1-locations-pending-copy"));
        call("openLocation", location(QStringLiteral("android")));
    });
    steps->append([=] {
        check(files->currentPath() == android && available("copy"), "Android User Data offers Copy here: " + state());
        grab(QStringLiteral("t2-android-copy-here"));
        call("performOperation", QStringLiteral("copy"));
    });
    steps->append([=] {
        check(read(android + "/tqa-copy.txt") == "copy me" && read(downloads + "/tqa-copy.txt") == "copy me",
              "copy from Downloads into AndroidData: " + state());
        call("showLocations");
        call("openLocation", location(QStringLiteral("downloads")));
    });
    steps->append([=] { select({QStringLiteral("tqa-move.txt"), QStringLiteral("tqa-folder")}); call("performOperation", QStringLiteral("move")); });
    steps->append([=] { call("showLocations"); });
    steps->append([=] { call("openLocation", location(QStringLiteral("android"))); });
    steps->append([=] { call("performOperation", QStringLiteral("move")); });
    steps->append([=] {
        check(read(android + "/tqa-move.txt") == "move me" && !QFileInfo::exists(downloads + "/tqa-move.txt"),
              "move a file from Downloads into AndroidData: " + state());
        check(read(android + "/tqa-folder/inner/deep.txt") == "deep" && !QFileInfo::exists(downloads + "/tqa-folder"),
              QStringLiteral("move a folder from Downloads into AndroidData"));
        check(QFileInfo(android + "/tqa-move.txt").lastModified().toSecsSinceEpoch() == 1000000000,
              QStringLiteral("the moved file keeps its modification time"));
        struct stat st{};
        if (!::stat(QFile::encodeName(android + "/tqa-move.txt").constData(), &st))
            report(QStringLiteral("moved file uid=%1 gid=%2 mode=%3").arg(st.st_uid).arg(st.st_gid).arg(st.st_mode & 07777, 0, 8));
        grab(QStringLiteral("t3-moved-into-android"));
    });
    steps->append([=] { select({QStringLiteral("tqa-move.txt"), QStringLiteral("tqa-folder")}); call("performOperation", QStringLiteral("move")); });
    steps->append([=] { call("showLocations"); });
    steps->append([=] { call("openLocation", location(QStringLiteral("downloads"))); });
    steps->append([=] { call("performOperation", QStringLiteral("move")); });
    steps->append([=] {
        check(read(downloads + "/tqa-move.txt") == "move me" && !QFileInfo::exists(android + "/tqa-move.txt")
                  && read(downloads + "/tqa-folder/inner/deep.txt") == "deep" && !QFileInfo::exists(android + "/tqa-folder"),
              "move back from AndroidData to Downloads: " + state());
        select({QStringLiteral("tqa-copy.txt")});
        call("performOperation", QStringLiteral("copy"));
    });
    steps->append([=] { call("showLocations"); });
    steps->append([=] { call("performOperation", QStringLiteral("cancel")); });
    steps->append([=] {
        check(files->transferMode().isEmpty(), "Cancel on Locations drops the pending copy: " + state());
        grab(QStringLiteral("t4-locations-after-cancel"));
        QFile::remove(android + "/tqa-copy.txt");
        report(QStringLiteral("DONE"));
        QTimer::singleShot(1500, qApp, &QCoreApplication::quit);
    });

    auto *timer = new QTimer(owner);
    auto index = std::make_shared<int>(0);
    auto waited = std::make_shared<int>(0);
    QObject::connect(timer, &QTimer::timeout, owner, [=] {
        if (!window() || *index >= steps->size()) return;
        if (*index == 0) {
            struct stat inside{}, outside{};
            const bool mounted = !::stat(QFile::encodeName(android).constData(), &inside)
                && !::stat(QFile::encodeName(home).constData(), &outside)
                && QDir(android).exists() && !QDir(android).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty();
            if (!mounted && ++*waited < 100) return;
            report(QStringLiteral("Android share ready=%1 after %2 polls").arg(mounted).arg(*waited));
            auto describe = [report](const QString &path) {
                struct statx info{};
                const bool okay = !::statx(AT_FDCWD, QFile::encodeName(path).constData(), AT_SYMLINK_NOFOLLOW,
                                           STATX_BASIC_STATS | STATX_MNT_ID, &info);
                report(QStringLiteral("dir %1 ok=%2 uid=%3 gid=%4 mode=%5 inode=%6 mount=%7").arg(path).arg(okay).arg(info.stx_uid)
                    .arg(info.stx_gid).arg(info.stx_mode & 07777, 0, 8).arg(info.stx_ino).arg(info.stx_mnt_id));
            };
            describe(home);
            describe(android);
            report(QStringLiteral("android entries: ")
                + QDir(android).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).join(','));
            QFile mounts(QStringLiteral("/proc/self/mountinfo"));
            if (mounts.open(QIODevice::ReadOnly))
                for (const QByteArray &line : mounts.readAll().split('\n'))
                    if (line.contains("AndroidData")) report(QStringLiteral("mountinfo ") + QString::fromUtf8(line));
        }
        steps->at((*index)++)();
    });
    timer->start(2500);
}
