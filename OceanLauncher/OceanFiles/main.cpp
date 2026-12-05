#include <QGuiApplication>
#include <OpenWave/Application.h>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QIcon>
#include <QFileInfo>
#include <QTimer>
#include "FilesBackend.h"
#include "MediaPlayerBackend.h"
#include "FileOpener.h"
#include "../OceanSettings/ApplicationsBackend.h"
#include "../../userspace/openrc/qa/AssociationHarness.h"
#include "../../userspace/openrc/qa/FilesTrashHarness.h"
#include "../../userspace/openrc/qa/FilesTransferHarness.h"
#include <OpenWave/WallpaperClient.h>
#include <OpenWave/ApplicationChannel.h>
#include <OpenWave/OpenWavePromptClient.h>
#include <OpenWave/preferences.h>
#include <QSettings>
#include <QJsonArray>
#include <QWindow>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("Ocean Files"));
    QCoreApplication::setOrganizationName(QStringLiteral("OpenWave"));
    QGuiApplication::setDesktopFileName(QStringLiteral("ocean-files"));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/qt/qml/OceanFiles/assets/icon.svg")));

    FilesBackend files;
    OpenWavePromptClient prompts;
    MediaPlayerBackend media(files.rootPath());
    FileOpener opener;
    ApplicationsBackend defaults(nullptr, false);
    defaults.refresh(); defaults.refreshFileTypes();
    WallpaperClient wallpaper;
    QQmlApplicationEngine engine;
    OpenWave::Application::initialize(&engine);
    engine.rootContext()->setContextProperty(QStringLiteral("Wallpaper"), &wallpaper);
    const auto reducedMotion = [] {
        return QSettings(openwavePreferencesPath(), QSettings::IniFormat)
            .value(QStringLiteral("accessibility/reduceMotion"), false).toBool();
    };
    engine.setInitialProperties({
        {QStringLiteral("filesBackend"), QVariant::fromValue(&files)},
        {QStringLiteral("mediaBackend"), QVariant::fromValue(&media)},
        {QStringLiteral("fileOpener"), QVariant::fromValue(&opener)},
        {QStringLiteral("promptClient"), QVariant::fromValue(&prompts)},
        {QStringLiteral("reduceMotion"), reducedMotion()}
    });
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.loadFromModule("OceanFiles", "Main");
    if (auto *window = qobject_cast<QWindow *>(engine.rootObjects().value(0)))
        QObject::connect(window, &QWindow::activeChanged, window, [window, reducedMotion] {
            if (window->isActive()) window->setProperty("reduceMotion", reducedMotion());
        });
    installFilesAssociationHarness(&app, &defaults, &opener, files.rootPath());
    installFilesTrashHarness(&app, &engine, &files);
    installFilesTransferHarness(&app, &engine, &files);
    const auto openPath = [&files, &engine](const QString &path) {
        const QFileInfo info(path);
        if (info.isSymbolicLink() || !info.exists()) return QStringLiteral("The file is unavailable.");
        if (QObject *window = engine.rootObjects().value(0))
            QMetaObject::invokeMethod(window, "resetNavigation");
        if (!files.goToDirectory(info.isDir() ? info.absoluteFilePath() : info.absolutePath()))
            return QStringLiteral("The path is outside this user's Files directory.");
        if (QObject *window = engine.rootObjects().value(0)) {
            window->setProperty("locationRoot", files.rootPath());
            window->setProperty("showingLocations", false);
        }
        files.closePreview();
        files.setSelectionMode(false);
        if (info.isFile()) for (int i = 0; i < files.rowCount(); ++i)
            if (files.entryPath(i) == info.canonicalFilePath()) { files.activate(i); break; }
        return QString();
    };
    ApplicationChannel lifecycle(OpenWaveApplications::instanceAddress(QCoreApplication::applicationPid()),
        [&app, openPath](const QJsonObject &message) {
            if (message.value("command") == QStringLiteral("quit")) {
                QTimer::singleShot(50, &app, &QCoreApplication::quit);
                return QString();
            }
            const QJsonArray arguments = message.value("arguments").toArray();
            if (message.value("command") != QStringLiteral("activate") || arguments.size() != 1
                || !arguments.first().isString()) return QStringLiteral("Invalid Files request.");
            return openPath(arguments.first().toString());
        });
    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.size() > 1) QTimer::singleShot(0, &files,
        [openPath, path = arguments.at(1)] { openPath(path); });

    return app.exec();
}
