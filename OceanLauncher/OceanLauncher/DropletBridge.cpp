#include "DropletBridge.h"

#include <QWaylandClient>
#include <QWaylandCompositor>
#include <QWaylandSeat>
#include <QWaylandSurface>
#include <QtWaylandCompositor/qwaylandcompositorextension.h>
#include <QtWaylandCompositor/qwaylandinputmethodcontrol.h>

bool DropletBridge::watch(QObject *object)
{
    auto *surface = qobject_cast<QWaylandSurface *>(object);
    if (!surface || !surface->client() || !surface->compositor() || !surface->compositor()->defaultSeat())
        return false;
    QObject *control = surface->inputMethodControl();
    const auto extensions = surface->compositor()->defaultSeat()->extensions();
    for (QWaylandCompositorExtension *extension : extensions) {
        if (qstrcmp(extension->metaObject()->className(), "QWaylandTextInputV3") != 0)
            continue;
        connect(extension, SIGNAL(surfaceEnabled(QWaylandSurface*)),
                this, SLOT(enableSurface(QWaylandSurface*)), Qt::UniqueConnection);
        connect(extension, SIGNAL(surfaceDisabled(QWaylandSurface*)),
                this, SLOT(disableSurface(QWaylandSurface*)), Qt::UniqueConnection);
        connect(extension, SIGNAL(updateInputMethod(Qt::InputMethodQueries)),
                control, SIGNAL(updateInputMethod(Qt::InputMethodQueries)), Qt::UniqueConnection);
    }
    if (!surface->client()->textInputProtocols().testFlag(QWaylandClient::TextInputV3)
        || control->property("dropletBound").toBool())
        return false;
    control->setProperty("dropletBound", true);
    return true;
}

void DropletBridge::enableSurface(QWaylandSurface *surface)
{
    if (surface)
        surface->inputMethodControl()->setProperty("enabled", true);
}

void DropletBridge::disableSurface(QWaylandSurface *surface)
{
    if (surface)
        surface->inputMethodControl()->setProperty("enabled", false);
}
