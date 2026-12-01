#pragma once
#include <QJsonObject>

class QGuiApplication;

namespace OceanWebApp {
QJsonObject installedManifest();
int run(QGuiApplication &app, const QJsonObject &manifest);
}
