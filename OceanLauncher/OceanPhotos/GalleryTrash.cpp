#include "GalleryTrash.h"
#include <QMetaObject>
#undef signals
#include <gio/gio.h>
#include <OpenWave/OpenWaveIdentity.h>

namespace {
GVariant *appdCall(const char *method, GVariant *parameters, const GVariantType *reply, QString *error)
{
    g_autoptr(GVariant) arguments = g_variant_ref_sink(parameters);
    GError *failure = nullptr;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &failure);
    g_autofree char *owner = bus ? openwave_service_owner(bus, "org.openwave.Applications", "/run/openwave/appd.pid", &failure) : nullptr;
    GVariant *result = owner ? g_dbus_connection_call_sync(bus, owner, "/org/openwave/Applications", "org.openwave.Applications1",
        method, arguments, reply, G_DBUS_CALL_FLAGS_NONE, 135000, nullptr, &failure) : nullptr;
    if (!result) {
        if (failure) g_dbus_error_strip_remote_error(failure);
        *error = failure ? QString::fromUtf8(failure->message) : QStringLiteral("The application service is unavailable.");
        g_clear_error(&failure);
    }
    return result;
}
}

GalleryTrash::GalleryTrash(QObject *parent) : QObject(parent) { m_pool.setMaxThreadCount(1); }

GalleryTrash::~GalleryTrash() { m_pool.waitForDone(); }

void GalleryTrash::trash(const QStringList &paths)
{
    if (m_busy || paths.isEmpty()) return;
    m_busy = true;
    m_pool.start([this, paths] {
        GVariantBuilder list;
        g_variant_builder_init(&list, G_VARIANT_TYPE("as"));
        for (const QString &path : paths) g_variant_builder_add(&list, "s", path.toUtf8().constData());
        QString error, token;
        QStringList moved;
        g_autoptr(GVariant) result = appdCall("TrashFiles", g_variant_new("(as)", &list), G_VARIANT_TYPE("(sas)"), &error);
        if (result) {
            const char *text = nullptr;
            g_autofree const char **names = nullptr;
            g_variant_get(result, "(&s^a&s)", &text, &names);
            token = QString::fromUtf8(text);
            for (const char **name = names; name && *name; ++name) moved << QString::fromUtf8(*name);
        }
        QMetaObject::invokeMethod(this, [this, token, moved, error] {
            m_busy = false;
            if (!error.isEmpty()) emit failed(error);
            else emit trashed(token, moved);
        }, Qt::QueuedConnection);
    });
}

void GalleryTrash::restore(const QString &token)
{
    m_pool.start([this, token] {
        QString error;
        guint32 count = 0;
        g_autoptr(GVariant) result = appdCall("RestoreTrashed", g_variant_new("(s)", token.toUtf8().constData()), G_VARIANT_TYPE("(u)"), &error);
        if (result) g_variant_get(result, "(u)", &count);
        QMetaObject::invokeMethod(this, [this, count, error] {
            if (!error.isEmpty()) emit failed(error);
            else emit restored(int(count));
        }, Qt::QueuedConnection);
    });
}
