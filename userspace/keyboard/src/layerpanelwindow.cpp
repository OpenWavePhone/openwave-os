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
    request();
}

void LayerPanelWindow::setExclusiveZone(int zone)
{
    zone = qMax(zone, 0);
    if (zone == m_exclusiveZone)
        return;
    m_exclusiveZone = zone;
    request();
}

void LayerPanelWindow::request()
{
    m_requestPending = m_resizing;
    if (!m_resizing)
        Q_EMIT requestChanged();
}

// The height and the reserved space follow the new width one after the other. Ask once, when both are right
void LayerPanelWindow::resizeEvent(QResizeEvent *event)
{
    m_resizing = true;
    Q_EMIT resizing();
    QQuickWindow::resizeEvent(event);
    m_resizing = false;
    if (m_requestPending)
        request();
}

void LayerPanelWindow::setInteractiveRegion(const QRect &region)
{
    if (region == m_interactiveRegion)
        return;
    m_interactiveRegion = region;
    Q_EMIT interactiveRegionChanged();
    setMask(QRegion(m_interactiveRegion));
}
