#include "layershell.h"
#include "layerpanelwindow.h"

#include <QtWaylandClient/private/qwaylandwindow_p.h>

LayerShellIntegration::LayerShellIntegration()
    : QtWaylandClient::QWaylandShellIntegrationTemplate<LayerShellIntegration>(4)
{
}

LayerShellIntegration::~LayerShellIntegration() = default;

QtWaylandClient::QWaylandShellSurface *LayerShellIntegration::createShellSurface(QtWaylandClient::QWaylandWindow *window)
{
    if (!isActive())
        return nullptr;
    struct ::zwlr_layer_surface_v1 *object = get_layer_surface(window->wlSurface(), nullptr, layer_top, QStringLiteral("openwave-keyboard"));
    return new LayerSurface(object, window);
}

LayerSurface::LayerSurface(struct ::zwlr_layer_surface_v1 *object, QtWaylandClient::QWaylandWindow *window)
    : QtWaylandClient::QWaylandShellSurface(window)
    , QtWayland::zwlr_layer_surface_v1(object)
{
    set_anchor(anchor_bottom | anchor_left | anchor_right);
    set_keyboard_interactivity(keyboard_interactivity_none);
    if (auto *panel = qobject_cast<LayerPanelWindow *>(window->window()))
        connect(panel, &LayerPanelWindow::requestChanged, this, &LayerSurface::sendRequest);
    sendRequest();
}

LayerSurface::~LayerSurface()
{
    destroy();
}

void LayerSurface::sendRequest()
{
    int height = 1;
    int zone = 0;
    if (auto *panel = qobject_cast<LayerPanelWindow *>(window()->window())) {
        height = panel->requestedHeight();
        zone = panel->exclusiveZone();
    }
    set_size(0, uint32_t(height));
    set_exclusive_zone(zone);
    window()->commit();
}

void LayerSurface::zwlr_layer_surface_v1_configure(uint32_t serial, uint32_t width, uint32_t height)
{
    m_pendingSerial = serial;
    m_pendingSize = QSize(int(width), int(height));
    if (!m_configured)
        applyConfigure();
    else
        window()->applyConfigureWhenPossible();
}

void LayerSurface::applyConfigure()
{
    if (m_pendingSerial == m_appliedSerial)
        return;
    m_appliedSerial = m_pendingSerial;
    m_configured = true;
    ack_configure(m_appliedSerial);
    if (!m_pendingSize.isEmpty())
        resizeFromApplyConfigure(m_pendingSize);
    window()->updateExposure();
}

bool LayerSurface::isExposed() const
{
    return m_configured;
}

void LayerSurface::zwlr_layer_surface_v1_closed()
{
    window()->window()->setVisible(false);
}
