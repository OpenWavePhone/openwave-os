#pragma once

#include <QQuickItem>
#include <qqmlintegration.h>

// Stands in for the link to the text field, which needs a compositor
class InputListenerItem : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool shown MEMBER m_shown NOTIFY shownChanged)
    Q_PROPERTY(QObject *engine MEMBER m_engine NOTIFY engineChanged)

Q_SIGNALS:
    void shownChanged();
    void engineChanged();

private:
    bool m_shown = false;
    QObject *m_engine = nullptr;
};
