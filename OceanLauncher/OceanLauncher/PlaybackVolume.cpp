#include "PlaybackVolume.h"

#include <QDebug>

#undef signals
#include <gio/gio.h>

namespace {
GVariant *audioCall(GDBusConnection *bus, const char *method, GVariant *parameters)
{
    GError *error = nullptr;
    GVariant *reply = g_dbus_connection_call_sync(bus, "org.openwave.Audio", "/org/openwave/Audio",
        "org.openwave.Audio1", method, parameters, nullptr, G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, &error);
    if (error) {
        qWarning().noquote() << "Volume key could not reach the audio service:" << error->message;
        g_error_free(error);
    }
    return reply;
}
}

PlaybackVolume::PlaybackVolume(QObject *parent) : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
}

PlaybackVolume::~PlaybackVolume()
{
    m_pool.waitForDone();
}

void PlaybackVolume::adjust(int delta)
{
    m_pool.start([this, delta] {
        GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
        if (!bus)
            return;
        GVariant *reply = audioCall(bus, "GetState", nullptr);
        guint32 volume = 0;
        gboolean playing = FALSE;
        bool known = false;
        if (reply) {
            GVariant *state = g_variant_get_child_value(reply, 0);
            known = g_variant_lookup(state, "Volume", "u", &volume)
                && g_variant_lookup(state, "Playing", "b", &playing);
            g_variant_unref(state);
            g_variant_unref(reply);
        }
        if (known && playing) {
            const guint32 target = guint32(qBound(0, int(volume) + delta, 100));
            GVariant *done = audioCall(bus, "SetVolume", g_variant_new("(u)", target));
            if (done) {
                g_variant_unref(done);
                QMetaObject::invokeMethod(this, [this] { emit adjusted(); }, Qt::QueuedConnection);
            }
        }
        g_object_unref(bus);
    });
}
