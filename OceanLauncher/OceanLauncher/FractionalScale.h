#pragma once
#include <QHash>
#include <QList>
#include <QPointer>
#include <QtWaylandCompositor/QWaylandCompositorExtensionTemplate>
#include <QtWaylandCompositor/QWaylandQuickExtension>
#include <QtWaylandCompositor/QWaylandSurface>
#include <QtWaylandCompositor/QWaylandViewporter>
#include "qwayland-server-fractional-scale-v1.h"

class FractionalScaleObject;

class FractionalScaleManager : public QWaylandCompositorExtensionTemplate<FractionalScaleManager>,
                               public QtWaylandServer::wp_fractional_scale_manager_v1
{
    Q_OBJECT
public:
    FractionalScaleManager();
    void initialize() override;
    Q_INVOKABLE void setScale(QWaylandSurface *surface, qreal scale);
    qreal scaleFor(wl_client *client) const;
    void forget(FractionalScaleObject *object);

protected:
    void wp_fractional_scale_manager_v1_destroy(Resource *resource) override;
    void wp_fractional_scale_manager_v1_get_fractional_scale(Resource *resource, uint32_t id, wl_resource *surface) override;

private:
    QHash<wl_client *, qreal> m_scales;
    QList<FractionalScaleObject *> m_objects;
};

Q_COMPOSITOR_DECLARE_QUICK_EXTENSION_CLASS(FractionalScaleManager)
Q_COMPOSITOR_DECLARE_QUICK_EXTENSION_CLASS(QWaylandViewporter)
