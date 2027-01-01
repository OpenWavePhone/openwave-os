#pragma once

#include <QQuickWindow>
#include <QRect>
#include <qqmlintegration.h>

class LayerPanelWindow : public QQuickWindow
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int requestedHeight READ requestedHeight WRITE setRequestedHeight NOTIFY requestChanged)
    Q_PROPERTY(int exclusiveZone READ exclusiveZone WRITE setExclusiveZone NOTIFY requestChanged)
    Q_PROPERTY(QRect interactiveRegion READ interactiveRegion WRITE setInteractiveRegion NOTIFY interactiveRegionChanged)

public:
    explicit LayerPanelWindow(QWindow *parent = nullptr);

    int requestedHeight() const { return m_requestedHeight; }
    void setRequestedHeight(int height);
    int exclusiveZone() const { return m_exclusiveZone; }
    void setExclusiveZone(int zone);
    QRect interactiveRegion() const { return m_interactiveRegion; }
    void setInteractiveRegion(const QRect &region);

Q_SIGNALS:
    void requestChanged();
    void interactiveRegionChanged();
    // The window has a new size, its contents still have the old one
    void resizing();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void request();

    bool m_resizing = false;
    bool m_requestPending = false;
    int m_requestedHeight = 1;
    int m_exclusiveZone = 0;
    QRect m_interactiveRegion;
};
