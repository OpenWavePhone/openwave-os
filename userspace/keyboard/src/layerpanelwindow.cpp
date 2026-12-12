#include "layerpanelwindow.h"

LayerPanelWindow::LayerPanelWindow(QWindow *parent)
    : QQuickWindow(parent)
{
    setFlag(Qt::FramelessWindowHint);
}

void LayerPanelWindow::setRequestedHeight(int height)
{
    height = qMax(height, 1);
    if (height == m_requestedHeight)
        return;
    m_requestedHeight = height;
    Q_EMIT requestChanged();
}

void LayerPanelWindow::setExclusiveZone(int zone)
{
    zone = qMax(zone, 0);
    if (zone == m_exclusiveZone)
        return;
    m_exclusiveZone = zone;
    Q_EMIT requestChanged();
}

void LayerPanelWindow::setInteractiveRegion(const QRect &region)
{
    if (region == m_interactiveRegion)
        return;
    m_interactiveRegion = region;
    Q_EMIT interactiveRegionChanged();
    setMask(QRegion(m_interactiveRegion));
}
