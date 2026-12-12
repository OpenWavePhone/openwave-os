#pragma once

#include <QtWaylandClient/private/qwaylandshellintegration_p.h>
#include <QtWaylandClient/private/qwaylandshellsurface_p.h>

#include "qwayland-wlr-layer-shell-unstable-v1.h"

class LayerShellIntegration : public QtWaylandClient::QWaylandShellIntegrationTemplate<LayerShellIntegration>,
                              public QtWayland::zwlr_layer_shell_v1
{
public:
    LayerShellIntegration();
    ~LayerShellIntegration() override;
    QtWaylandClient::QWaylandShellSurface *createShellSurface(QtWaylandClient::QWaylandWindow *window) override;
};

class LayerSurface : public QtWaylandClient::QWaylandShellSurface, public QtWayland::zwlr_layer_surface_v1
{
    Q_OBJECT
public:
    LayerSurface(struct ::zwlr_layer_surface_v1 *object, QtWaylandClient::QWaylandWindow *window);
    ~LayerSurface() override;

    void applyConfigure() override;
    bool isExposed() const override;

private Q_SLOTS:
    void sendRequest();

protected:
    void zwlr_layer_surface_v1_configure(uint32_t serial, uint32_t width, uint32_t height) override;
    void zwlr_layer_surface_v1_closed() override;

private:
    QSize m_pendingSize;
    uint32_t m_pendingSerial = 0;
    uint32_t m_appliedSerial = UINT32_MAX;
    bool m_configured = false;
};
