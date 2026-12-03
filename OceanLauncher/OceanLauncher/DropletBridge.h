#pragma once

#include <QObject>

class QWaylandSurface;

class DropletBridge final : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;
    Q_INVOKABLE bool watch(QObject *surface);

private slots:
    void enableSurface(QWaylandSurface *surface);
    void disableSurface(QWaylandSurface *surface);
};
