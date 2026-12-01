#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include "AndroidSupport.h"

#include <OpenWave/OpenWaveIdentity.h>
#include <OpenWave/OpenWavePortals.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <cstring>
#include <fcntl.h>
#include <thread>
#include <unistd.h>

namespace {
constexpr const char *AgentName = "org.openwave.Android";
constexpr const char *AgentPath = "/org/openwave/Android";
constexpr const char *AgentInterface = "org.openwave.Android1";
constexpr const char *AgentLabel = "system_u:system_r:openwave_system_t:s0";
constexpr const char *LicenseDirectory = "/Applications/org.openwave.androidsupport/share/openwave-android/licenses";

QVariantMap stateFrom(GVariant *dictionary)
{
    QVariantMap state;
    GVariantIter iterator;
    const char *key = nullptr;
    GVariant *value = nullptr;
    g_variant_iter_init(&iterator, dictionary);
    while (g_variant_iter_next(&iterator, "{&sv}", &key, &value)) {
        if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
            state.insert(QString::fromUtf8(key), bool(g_variant_get_boolean(value)));
        else if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
            state.insert(QString::fromUtf8(key), QString::fromUtf8(g_variant_get_string(value, nullptr)));
        g_variant_unref(value);
    }
    return state;
}

void stateChanged(GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *parameters, gpointer data)
{
    auto *support = static_cast<AndroidSupport *>(data);
    GVariant *dictionary = g_variant_get_child_value(parameters, 0);
    const QVariantMap state = stateFrom(dictionary);
    g_variant_unref(dictionary);
    QMetaObject::invokeMethod(support, [support, state] { support->applyState(state); }, Qt::QueuedConnection);
}

char *agentOwner(GDBusConnection *bus, GError **error)
{
    GVariant *reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                                  "GetNameOwner", g_variant_new("(s)", AgentName), G_VARIANT_TYPE("(s)"),
                                                  G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, error);
    if (!reply) return nullptr;
    char *owner = nullptr;
    g_variant_get(reply, "(s)", &owner);
    g_variant_unref(reply);
    reply = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                        "GetConnectionCredentials", g_variant_new("(s)", owner), G_VARIANT_TYPE("(a{sv})"),
                                        G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, error);
    bool trusted = false;
    if (reply) {
        GVariant *fields = g_variant_get_child_value(reply, 0);
        guint uid = 1;
        const char *label = nullptr;
        trusted = g_variant_lookup(fields, "UnixUserID", "u", &uid) && uid == 0
            && g_variant_lookup(fields, "LinuxSecurityLabel", "^&ay", &label)
            && !strcmp(label, AgentLabel);
        g_variant_unref(fields);
        g_variant_unref(reply);
    }
    if (!trusted) {
        if (error && !*error)
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED, "The Android support agent could not be authenticated");
        g_free(owner);
        return nullptr;
    }
    return owner;
}

QString remoteMessage(GError *error)
{
    if (!error) return QObject::tr("Android support did not answer.");
    if (g_dbus_error_is_remote_error(error)) g_dbus_error_strip_remote_error(error);
    return QString::fromUtf8(error->message);
}
}

AndroidSupport::AndroidSupport(OpenWavePortals *portals, QObject *parent)
    : QObject(parent), m_portals(portals)
{
    GError *error = nullptr;
    m_bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
    g_clear_error(&error);
    if (m_bus)
        m_subscription = g_dbus_connection_signal_subscribe(m_bus, nullptr, AgentInterface, "StateChanged", AgentPath,
                                                            nullptr, G_DBUS_SIGNAL_FLAGS_NONE, stateChanged, this, nullptr);
    m_poll.setInterval(2000);
    connect(&m_poll, &QTimer::timeout, this, &AndroidSupport::refresh);
    if (m_portals) {
        connect(m_portals, &OpenWavePortals::completed, this, [this](const QVariantList &grants) {
            if (!m_awaitingFile) return;
            m_awaitingFile = false;
            auto *grant = grants.size() == 1 ? qobject_cast<PortalGrant *>(grants.first().value<QObject *>()) : nullptr;
            if (!grant || grant->directory() || grant->descriptor() < 0) {
                setError(tr("Choose the org.openwave.androidsupport package file."));
                return;
            }
            const int descriptor = fcntl(grant->descriptor(), F_DUPFD_CLOEXEC, 3);
            if (descriptor < 0) {
                setError(tr("The package could not be read."));
                return;
            }
            install(descriptor, grant->name());
        });
        connect(m_portals, &OpenWavePortals::cancelled, this, [this] { m_awaitingFile = false; });
        connect(m_portals, &OpenWavePortals::errorOccurred, this, [this](const QString &message) {
            if (!m_awaitingFile) return;
            m_awaitingFile = false;
            setError(message);
        });
    }
    refresh();
}

AndroidSupport::~AndroidSupport()
{
    if (m_bus && m_subscription) g_dbus_connection_signal_unsubscribe(m_bus, m_subscription);
    if (m_bus) g_object_unref(m_bus);
}

void AndroidSupport::setError(const QString &message)
{
    m_error = message;
    emit changed();
}

void AndroidSupport::applyState(const QVariantMap &state)
{
    m_available = true;
    m_installed = state.value(QStringLiteral("installed")).toBool();
    m_state = state.value(QStringLiteral("state")).toString();
    m_startOnBoot = state.value(QStringLiteral("startOnBoot"), true).toBool();
    m_agentBusy = state.value(QStringLiteral("busy")).toBool();
    const QString agentError = state.value(QStringLiteral("error")).toString();
    if (!agentError.isEmpty()) m_error = agentError;
    m_info = QJsonDocument::fromJson(state.value(QStringLiteral("info")).toString().toUtf8()).object().toVariantMap();
    if (m_agentBusy || m_state == QLatin1String("starting") || m_state == QLatin1String("stopping")) {
        if (!m_poll.isActive()) m_poll.start();
    } else {
        m_poll.stop();
    }
    emit changed();
}

void AndroidSupport::refresh()
{
    if (!m_bus) {
        m_available = false;
        emit changed();
        return;
    }
    GError *error = nullptr;
    char *owner = agentOwner(m_bus, &error);
    if (!owner) {
        g_clear_error(&error);
        m_available = false;
        m_state = QStringLiteral("unavailable");
        emit changed();
        return;
    }
    GVariant *reply = g_dbus_connection_call_sync(m_bus, owner, AgentPath, AgentInterface, "GetState", nullptr,
                                                  G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error);
    g_free(owner);
    if (!reply) {
        g_clear_error(&error);
        m_available = false;
        emit changed();
        return;
    }
    GVariant *dictionary = g_variant_get_child_value(reply, 0);
    applyState(stateFrom(dictionary));
    g_variant_unref(dictionary);
    g_variant_unref(reply);
}

bool AndroidSupport::call(const char *method, const char *parameterType, bool value, QString *failure)
{
    if (!m_bus) {
        *failure = tr("The system bus is unavailable.");
        return false;
    }
    GError *error = nullptr;
    char *owner = agentOwner(m_bus, &error);
    if (!owner) {
        *failure = tr("Android support service is not running.");
        g_clear_error(&error);
        return false;
    }
    GVariant *parameters = parameterType ? g_variant_new(parameterType, gboolean(value)) : nullptr;
    GVariant *reply = g_dbus_connection_call_sync(m_bus, owner, AgentPath, AgentInterface, method, parameters,
                                                  nullptr, G_DBUS_CALL_FLAGS_NONE, 30000, nullptr, &error);
    g_free(owner);
    if (!reply) {
        *failure = remoteMessage(error);
        g_clear_error(&error);
        return false;
    }
    g_variant_unref(reply);
    return true;
}

void AndroidSupport::start()
{
    QString failure;
    m_error.clear();
    if (!call("Start", nullptr, false, &failure)) setError(failure);
    refresh();
}

void AndroidSupport::stop()
{
    QString failure;
    m_error.clear();
    if (!call("Stop", nullptr, false, &failure)) setError(failure);
    refresh();
}

void AndroidSupport::restart()
{
    QString failure;
    m_error.clear();
    if (!call("Restart", nullptr, false, &failure)) setError(failure);
    refresh();
}

void AndroidSupport::setStartOnBoot(bool enabled)
{
    QString failure;
    if (!call("SetStartOnBoot", "(b)", enabled, &failure)) setError(failure);
    refresh();
}

void AndroidSupport::chooseAndInstall()
{
    if (!m_portals || busy() || m_installed) return;
    m_error.clear();
    m_awaitingFile = true;
    m_portals->openFile({{QStringLiteral("title"), tr("Choose the Android support package")},
                         {QStringLiteral("mimeTypes"), QVariantList{QStringLiteral("application/x-rpm")}}});
}

void AndroidSupport::install(int descriptor, const QString &name)
{
    runPackage(QStringLiteral("install-system"), descriptor, name, false);
}

void AndroidSupport::uninstall(bool deleteData)
{
    if (!m_installed || busy()) return;
    m_error.clear();
    runPackage(QStringLiteral("remove-system"), -1, QStringLiteral("org.openwave.androidsupport"), deleteData);
}

void AndroidSupport::runPackage(const QString &operation, int descriptor, const QString &name, bool deleteData)
{
    m_operation = operation == QLatin1String("install-system") ? QStringLiteral("installing") : QStringLiteral("removing");
    emit changed();
    QPointer<AndroidSupport> guard(this);
    std::thread([guard, operation, descriptor, name, deleteData] {
        QString failure;
        bool success = false;
        GError *error = nullptr;
        GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
        char *owner = bus ? openwave_service_owner(bus, "org.openwave.Applications", "/run/openwave/appd.pid", &error) : nullptr;
        if (bus && owner && operation == QLatin1String("remove-system")) {
            char *agent = agentOwner(bus, nullptr);
            if (agent) {
                GVariant *stopped = g_dbus_connection_call_sync(bus, agent, AgentPath, AgentInterface, "Stop", nullptr,
                                                                nullptr, G_DBUS_CALL_FLAGS_NONE, 30000, nullptr, nullptr);
                if (stopped) g_variant_unref(stopped);
                for (int attempt = 0; attempt < 120; ++attempt) {
                    GVariant *reply = g_dbus_connection_call_sync(bus, agent, AgentPath, AgentInterface, "GetState", nullptr,
                                                                  G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, nullptr);
                    if (!reply) break;
                    GVariant *dictionary = g_variant_get_child_value(reply, 0);
                    const QVariantMap state = stateFrom(dictionary);
                    g_variant_unref(dictionary);
                    g_variant_unref(reply);
                    if (!state.value(QStringLiteral("busy")).toBool()) break;
                    g_usleep(G_USEC_PER_SEC / 2);
                }
                g_free(agent);
            }
        }
        if (!owner) {
            failure = remoteMessage(error);
        } else {
            GVariantBuilder strings, options, indexes;
            g_variant_builder_init(&strings, G_VARIANT_TYPE("as"));
            g_variant_builder_add(&strings, "s", name.toUtf8().constData());
            g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&options, "{sv}", "client", g_variant_new_string("settings"));
            g_variant_builder_init(&indexes, G_VARIANT_TYPE("ah"));
            GUnixFDList *list = g_unix_fd_list_new();
            if (descriptor >= 0) {
                const gint index = g_unix_fd_list_append(list, descriptor, nullptr);
                g_variant_builder_add(&indexes, "h", index);
            }
            GVariant *reply = g_dbus_connection_call_with_unix_fd_list_sync(bus, owner, "/org/openwave/Applications",
                "org.openwave.AppDeploy1", "Run",
                g_variant_new("(s@as@a{sv}@ah)", operation.toUtf8().constData(), g_variant_builder_end(&strings),
                              g_variant_builder_end(&options), g_variant_builder_end(&indexes)),
                G_VARIANT_TYPE("(ias)"), G_DBUS_CALL_FLAGS_NONE, 3600 * 1000, list, nullptr, nullptr, &error);
            g_object_unref(list);
            if (!reply) {
                failure = remoteMessage(error);
            } else {
                gint32 status = 1;
                GVariant *lines = nullptr;
                g_variant_get(reply, "(i@as)", &status, &lines);
                success = status == 0;
                if (!success) {
                    GVariantIter iterator;
                    const char *line = nullptr;
                    g_variant_iter_init(&iterator, lines);
                    while (g_variant_iter_next(&iterator, "&s", &line)) {
                        const QString text = QString::fromUtf8(line);
                        if (text.startsWith(QLatin1String("error\t")) || text.startsWith(QLatin1String("violation\t")))
                            failure = text.section(QLatin1Char('\t'), -1);
                    }
                    if (failure.isEmpty()) failure = status == 3 ? QObject::tr("Cancelled.") : QObject::tr("The package was not changed.");
                }
                g_variant_unref(lines);
                g_variant_unref(reply);
            }
        }
        g_clear_error(&error);
        if (success && deleteData && bus) {
            char *agent = agentOwner(bus, nullptr);
            GVariant *purged = agent ? g_dbus_connection_call_sync(bus, agent, AgentPath, AgentInterface, "PurgeData", nullptr,
                                                                   nullptr, G_DBUS_CALL_FLAGS_NONE, 120000, nullptr, &error) : nullptr;
            if (purged) g_variant_unref(purged);
            else failure = QObject::tr("Android support was removed, but its data could not be deleted.");
            g_clear_error(&error);
            g_free(agent);
        }
        if (descriptor >= 0) close(descriptor);
        g_free(owner);
        if (bus) g_object_unref(bus);
        if (!guard) return;
        QMetaObject::invokeMethod(guard.data(), [guard, operation, success, failure] {
            if (!guard) return;
            guard->m_operation.clear();
            if (!failure.isEmpty()) guard->m_error = failure;
            guard->refresh();
            emit guard->finished(operation, success, failure);
        }, Qt::QueuedConnection);
    }).detach();
}

QVariantList AndroidSupport::licenses() const
{
    QFile file(QString::fromLatin1(LicenseDirectory) + QStringLiteral("/index.json"));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 65536) return {};
    return QJsonDocument::fromJson(file.readAll()).array().toVariantList();
}

QVariantList AndroidSupport::androidLicenses() const
{
    QFile file(QString::fromLatin1(LicenseDirectory) + QStringLiteral("/android.json"));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 32 * 1024 * 1024) return {};
    QVariantList entries;
    for (const auto &value : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject entry = value.toObject();
        entries.append(QVariantMap{{QStringLiteral("title"), entry.value(QStringLiteral("title")).toString()},
                                   {QStringLiteral("files"), entry.value(QStringLiteral("files")).toInt()},
                                   {QStringLiteral("text"), entry.value(QStringLiteral("text")).toString()}});
    }
    return entries;
}

QString AndroidSupport::licenseText(const QString &file) const
{
    if (file.isEmpty() || file.contains(QLatin1Char('/')) || file.startsWith(QLatin1Char('.')) || !file.endsWith(QLatin1String(".txt")))
        return {};
    QFile text(QString::fromLatin1(LicenseDirectory) + QLatin1Char('/') + file);
    if (!text.open(QIODevice::ReadOnly) || text.size() > 1024 * 1024) return {};
    return QString::fromUtf8(text.readAll());
}
