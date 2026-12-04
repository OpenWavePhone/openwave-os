#include "Screenshots.h"

#include <QBuffer>
#include <QByteArray>
#include <QDebug>
#include <QImage>
#include <QQuickWindow>

#undef signals
#include <gio/gio.h>

namespace {
QString storeThroughPortal(const QByteArray &png)
{
    GError *error = nullptr;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
    GVariant *reply = nullptr;
    if (bus) {
        GVariant *bytes = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, png.constData(),
            static_cast<gsize>(png.size()), sizeof(guchar));
        reply = g_dbus_connection_call_sync(bus, "org.openwave.portal", "/org/openwave/portal/FileChooser",
            "org.openwave.portal.FileChooser", "SaveScreenshot", g_variant_new_tuple(&bytes, 1),
            G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, 10000, nullptr, &error);
    }
    QString path;
    if (reply) {
        const char *value = nullptr;
        g_variant_get(reply, "(&s)", &value);
        path = QString::fromUtf8(value);
        g_variant_unref(reply);
    } else {
        qWarning().noquote() << "Screenshot could not be saved:"
                             << (error ? error->message : "the system bus is unavailable");
    }
    g_clear_error(&error);
    if (bus)
        g_object_unref(bus);
    return path;
}
}

Screenshots::Screenshots(QObject *parent) : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
}

Screenshots::~Screenshots()
{
    m_pool.waitForDone();
}

void Screenshots::capture(QQuickWindow *window)
{
    save(window ? window->grabWindow() : QImage());
}

void Screenshots::save(const QImage &image)
{
    if (image.isNull()) {
        emit failed();
        return;
    }
    m_pool.start([this, image] {
        QByteArray png;
        QBuffer buffer(&png);
        const bool encoded = buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG");
        const QString written = encoded ? storeThroughPortal(png) : QString();
        QMetaObject::invokeMethod(this, [this, written] {
            if (written.isEmpty())
                emit failed();
            else
                emit saved(written);
        }, Qt::QueuedConnection);
    });
}
