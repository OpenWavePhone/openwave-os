#include <QDebug>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QTextStream>
#include <QWindow>
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#include <qpa/qwindowsysteminterface.h>

#include "layershell.h"

#ifndef OPENWAVE_KEYBOARD_PRIVATE_DIR
#define OPENWAVE_KEYBOARD_PRIVATE_DIR "/usr/lib64/openwave-keyboard"
#endif

static bool initPanelIntegration(QWindow *window)
{
    window->create();
    auto waylandWindow = dynamic_cast<QtWaylandClient::QWaylandWindow *>(window->handle());
    if (!waylandWindow) {
        qWarning() << window << "is not a wayland window";
        return false;
    }
    static LayerShellIntegration *shellIntegration = nullptr;
    if (!shellIntegration) {
        shellIntegration = new LayerShellIntegration();
        if (!shellIntegration->initialize(waylandWindow->display())) {
            delete shellIntegration;
            shellIntegration = nullptr;
            qWarning() << "The compositor does not offer zwlr_layer_shell_v1";
            return false;
        }
    }
    waylandWindow->setShellIntegration(shellIntegration);
    window->requestActivate();
    QWindowSystemInterface::handleFocusWindowChanged(window);
    return true;
}

static void loadFonts()
{
    const QDir sourceSans(QStringLiteral("/usr/share/fonts/openwave/SourceSansPro"));
    for (const QString &name : sourceSans.entryList({QStringLiteral("SourceSansPro-*.otf")}, QDir::Files))
        QFontDatabase::addApplicationFont(sourceSans.absoluteFilePath(name));
    const QDir fonts(QStringLiteral("/usr/share/fonts"));
    for (const QString &name : fonts.entryList({QStringLiteral("*.ttf")}, QDir::Files))
        QFontDatabase::addApplicationFont(fonts.absoluteFilePath(name));
}

int main(int argc, char **argv)
{
    qputenv("QT_IM_MODULE", QByteArray("qtvirtualkeyboard"));

    const QByteArray privateDir = QByteArray(OPENWAVE_KEYBOARD_PRIVATE_DIR);
    QByteArray pluginPath = privateDir + "/plugins";
    if (const QByteArray existing = qgetenv("QT_PLUGIN_PATH"); !existing.isEmpty())
        pluginPath += ':' + existing;
    qputenv("QT_PLUGIN_PATH", pluginPath);

    QGuiApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("openwave-keyboard"));
    loadFonts();

    QQmlApplicationEngine engine;
    engine.addImportPath(QString::fromUtf8(privateDir) + QStringLiteral("/qml"));
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &application, [](QObject *object) {
        auto window = qobject_cast<QWindow *>(object);
        if (!window || !initPanelIntegration(window)) {
            QTextStream(stderr) << "openwave-keyboard needs the OpenWave compositor\n";
            exit(1);
        }
    });
    engine.loadFromModule("org.openwave.keyboard", "Main");

    return application.exec();
}
