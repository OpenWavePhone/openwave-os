#include "CalculatorEngine.h"

#include <OpenWave/Application.h>
#include <OpenWave/ApplicationChannel.h>
#include <OpenWave/WallpaperClient.h>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QTimer>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Calculator"));
    app.setApplicationVersion(QStringLiteral("0.1.0"));
    app.setOrganizationName(QStringLiteral("OpenWave"));
    app.setOrganizationDomain(QStringLiteral("openwave.org"));
    app.setDesktopFileName(QStringLiteral("com.openwave.calculator"));
    app.setWindowIcon(QIcon(QStringLiteral(":/qt/qml/OceanCalculator/assets/icon.svg")));

    CalculatorEngine calculator;
    WallpaperClient wallpaper;
    QQmlApplicationEngine engine;
    OpenWave::Application::initialize(&engine);
    engine.setInitialProperties({{QStringLiteral("calculator"), QVariant::fromValue(&calculator)},
                                 {QStringLiteral("wallpaperClient"), QVariant::fromValue(&wallpaper)}});
    ApplicationChannel lifecycle(OpenWaveApplications::instanceAddress(QCoreApplication::applicationPid()),
        [&app](const QJsonObject &message) {
            const QString command = message.value(QStringLiteral("command")).toString();
            if (command == QStringLiteral("activate"))
                return QString();
            if (command != QStringLiteral("quit"))
                return QStringLiteral("Unsupported Calculator request.");
            QTimer::singleShot(50, &app, &QCoreApplication::quit);
            return QString();
        });
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("OceanCalculator", "Main");
    return app.exec();
}
