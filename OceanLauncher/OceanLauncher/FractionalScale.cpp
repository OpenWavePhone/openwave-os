#include "FractionalScale.h"
#include <QtWaylandCompositor/QWaylandCompositor>
#include <cmath>

class FractionalScaleObject : public QtWaylandServer::wp_fractional_scale_v1
{
public:
    FractionalScaleObject(FractionalScaleManager *manager, wl_client *client, uint32_t id, uint32_t version)
        : wp_fractional_scale_v1(client, id, int(version)), m_manager(manager), m_client(client) {}
    wl_client *client() const { return m_client; }
    void send(qreal scale) { send_preferred_scale(uint32_t(std::lround(scale * 120.0))); }

protected:
    void wp_fractional_scale_v1_destroy(Resource *resource) override { wl_resource_destroy(resource->handle); }
    void wp_fractional_scale_v1_destroy_resource(Resource *) override
    {
        if (m_manager) m_manager->forget(this);
        delete this;
    }

private:
    QPointer<FractionalScaleManager> m_manager;
    wl_client *m_client;
};

FractionalScaleManager::FractionalScaleManager() = default;

void FractionalScaleManager::initialize()
{
    QWaylandCompositorExtensionTemplate::initialize();
    auto *compositor = static_cast<QWaylandCompositor *>(extensionContainer());
    if (compositor) init(compositor->display(), 1);
}

qreal FractionalScaleManager::scaleFor(wl_client *client) const { return m_scales.value(client, 1.0); }

void FractionalScaleManager::forget(FractionalScaleObject *object) { m_objects.removeAll(object); }

void FractionalScaleManager::setScale(QWaylandSurface *surface, qreal scale)
{
    if (!surface || !surface->client() || scale < 1.0 || scale > 4.0) return;
    wl_client *client = surface->client()->client();
    if (qFuzzyCompare(scaleFor(client), scale)) return;
    if (!m_scales.contains(client))
        connect(surface->client(), &QObject::destroyed, this, [this, client] { m_scales.remove(client); });
    m_scales.insert(client, scale);
    for (auto *object : std::as_const(m_objects))
        if (object->client() == client) object->send(scale);
}

void FractionalScaleManager::wp_fractional_scale_manager_v1_destroy(Resource *resource) { wl_resource_destroy(resource->handle); }

void FractionalScaleManager::wp_fractional_scale_manager_v1_get_fractional_scale(Resource *resource, uint32_t id, wl_resource *surface)
{
    Q_UNUSED(surface);
    auto *object = new FractionalScaleObject(this, resource->client(), id, uint32_t(wl_resource_get_version(resource->handle)));
    m_objects.append(object);
    object->send(scaleFor(resource->client()));
}
