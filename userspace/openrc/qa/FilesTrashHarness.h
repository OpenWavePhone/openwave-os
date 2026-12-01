#pragma once
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QQmlApplicationEngine>
#include <QTimer>
#include <QDebug>
#include <cstdio>
#include <memory>
#include "../../../OceanLauncher/OceanFiles/FilesBackend.h"

class FilesQaInputTrace : public QObject
{
public:
    explicit FilesQaInputTrace(QElapsedTimer *clock, QObject *parent) : QObject(parent), m_clock(clock) {}
protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        const QEvent::Type type = event->type();
        if (type == QEvent::KeyPress || type == QEvent::KeyRelease || type == QEvent::ShortcutOverride) {
            const auto *key = static_cast<QKeyEvent *>(event);
            std::fprintf(stderr, "FILES_QA trace t=%lld event=%d key=0x%x target=%s\n", static_cast<long long>(m_clock->elapsed()),
                         int(type), key->key(), watched->metaObject()->className());
        } else if (type == QEvent::MouseButtonPress || type == QEvent::TouchBegin || type == QEvent::FocusIn
                   || type == QEvent::FocusOut || type == QEvent::WindowStateChange || type == QEvent::WindowActivate
                   || type == QEvent::WindowDeactivate || type == QEvent::Close || type == QEvent::Hide || type == QEvent::Show) {
            if (watched->isWindowType())
                std::fprintf(stderr, "FILES_QA trace t=%lld event=%d target=%s\n", static_cast<long long>(m_clock->elapsed()),
                             int(type), watched->metaObject()->className());
        }
        std::fflush(stderr);
        return false;
    }
private:
    QElapsedTimer *m_clock;
};

inline void installFilesTrashHarness(QObject *owner, QQmlApplicationEngine *engine, FilesBackend *files)
{
    QFile cmdline(QStringLiteral("/proc/cmdline"));
    if (!cmdline.open(QIODevice::ReadOnly)) return;
    if (!cmdline.readAll().trimmed().split(' ').contains("openwave.qa=files")) return;
    auto *clock = new QElapsedTimer;
    clock->start();
    qApp->installEventFilter(new FilesQaInputTrace(clock, owner));
    QObject::connect(files, &FilesBackend::viewChanged, owner, [=] {
        std::fprintf(stderr, "FILES_QA trace t=%lld view path=%s query=%s selecting=%d rows=%d\n", static_cast<long long>(clock->elapsed()),
                     files->currentPath().toUtf8().constData(), files->searchQuery().toUtf8().constData(),
                     int(files->selectionMode()), files->rowCount());
        std::fflush(stderr);
    });
    auto lastLocations = std::make_shared<int>(-1);
    auto *watch = new QTimer(owner);
    QObject::connect(watch, &QTimer::timeout, owner, [=] {
        if (engine->rootObjects().isEmpty()) return;
        const int shown = engine->rootObjects().first()->property("showingLocations").toBool();
        if (shown == *lastLocations) return;
        *lastLocations = shown;
        std::fprintf(stderr, "FILES_QA trace t=%lld showingLocations=%d\n", static_cast<long long>(clock->elapsed()), shown);
        std::fflush(stderr);
    });
    watch->start(50);
    auto *timer = new QTimer(owner);
    auto tick = std::make_shared<int>(0);
    QObject::connect(timer, &QTimer::timeout, owner, [=] {
        if (engine->rootObjects().isEmpty()) return;
        QObject *root = engine->rootObjects().first();
        const int now = ++*tick;
        const QString documents = files->rootPath() + QStringLiteral("/Documents");
        auto report = [&](const QString &line) {
            std::fprintf(stderr, "%s\n", line.toUtf8().constData());
            std::fflush(stderr);
        };
        auto select = [&](const QString &name) {
            for (int row = 0; row < files->rowCount(); ++row)
                if (files->data(files->index(row), FilesBackend::NameRole).toString() == name) { files->activate(row); return true; }
            return false;
        };
        if (now == 1) {
            report(QStringLiteral("FILES_QA locations shown=%1").arg(root->property("showingLocations").toBool()));
        } else if (now == 16) {
            QFile file(documents + QStringLiteral("/qa-trash.txt"));
            const bool created = file.open(QIODevice::WriteOnly) && file.write("trash me\n") > 0;
            file.close();
            const bool folder = QDir().mkpath(documents + QStringLiteral("/qa-folder"));
            QFile inner(documents + QStringLiteral("/qa-folder/inner.txt"));
            const bool innerOk = inner.open(QIODevice::WriteOnly) && inner.write("inner\n") > 0;
            inner.close();
            QVariantMap entry{{QStringLiteral("key"), QStringLiteral("documents")}, {QStringLiteral("title"), QStringLiteral("Documents")}, {QStringLiteral("path"), documents}};
            QMetaObject::invokeMethod(root, "openLocation", Q_ARG(QVariant, QVariant(entry)));
            report(QStringLiteral("FILES_QA documents created=%1 path=%2").arg(created && folder && innerOk).arg(files->currentPath()));
        } else if (now == 56) {
            files->setSelectionMode(true);
            const bool picked = select(QStringLiteral("qa-trash.txt")) && select(QStringLiteral("qa-folder"));
            const QString token = files->prepareDeletion();
            const bool moved = picked && !token.isEmpty() && files->trashSelection(token, files->currentPath());
            report(QStringLiteral("FILES_QA trash moved=%1 error=%2").arg(moved).arg(files->error()));
            QVariantMap entry{{QStringLiteral("key"), QStringLiteral("trash")}, {QStringLiteral("title"), QStringLiteral("Trash")}, {QStringLiteral("path"), QStringLiteral("trash://")}};
            QMetaObject::invokeMethod(root, "openLocation", Q_ARG(QVariant, QVariant(entry)));
            report(QStringLiteral("FILES_QA trash opened=%1 rows=%2").arg(files->inTrash()).arg(files->rowCount()));
            for (int row = 0; row < files->rowCount(); ++row)
                report(QStringLiteral("FILES_QA trash row %1 | %2").arg(files->data(files->index(row), FilesBackend::NameRole).toString(),
                                                                        files->data(files->index(row), FilesBackend::DetailRole).toString()));
        } else if (now == 96) {
            files->setSelectionMode(true);
            const bool picked = select(QStringLiteral("qa-trash.txt"));
            const bool restored = picked && files->restoreSelection();
            report(QStringLiteral("FILES_QA restore ok=%1 error=%2").arg(restored).arg(files->error()));
            const bool emptied = files->emptyTrash();
            report(QStringLiteral("FILES_QA empty ok=%1 rows=%2 error=%3").arg(emptied).arg(files->rowCount()).arg(files->error()));
            const QDir trashFiles(files->trashPath());
            const QDir trashInfo(files->rootPath() + QStringLiteral("/.local/share/Trash/info"));
            const auto filter = QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System;
            report(QStringLiteral("FILES_QA state restored=%1 folderGone=%2 trashFiles=%3 trashInfo=%4")
                   .arg(QFileInfo(documents + QStringLiteral("/qa-trash.txt")).isFile())
                   .arg(!QFileInfo::exists(documents + QStringLiteral("/qa-folder")))
                   .arg(trashFiles.entryList(filter).size()).arg(trashInfo.entryList(filter).size()));
        } else if (now == 120) {
            QMetaObject::invokeMethod(root, "showLocations");
            report(QStringLiteral("FILES_QA done"));
            timer->stop();
        }
    });
    timer->start(500);
}
