#define _GNU_SOURCE
#include "unarchive.h"
#include <OpenWave/OpenWaveIdentity.h>
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PROMPT_PATH "/org/openwave/Prompt"
#define PROMPT_INTERFACE "org.openwave.Prompt1"
#define PORTAL_PATH "/org/openwave/portal/FileChooser"
#define PORTAL_INTERFACE "org.openwave.portal.FileChooser"

typedef struct {
    GDBusConnection *session;
    char *owner;
    char *archive;
    char *progress;
    gboolean hidden;
    gint64 updated;
} Unarchiver;

static char *display(const char *text, glong limit)
{
    g_autofree char *valid = g_utf8_make_valid(text ? text : "", -1);
    GString *out = g_string_new(NULL);
    glong count = 0;
    const char *c = valid;
    for (; *c && count < limit; c = g_utf8_next_char(c), ++count) {
        gunichar character = g_utf8_get_char(c);
        if (g_unichar_iscntrl(character)) g_string_append_c(out, ' ');
        else g_string_append_unichar(out, character);
    }
    if (*c) g_string_append(out, "…");
    return g_string_free(out, FALSE);
}

static GVariant *prompt_call(Unarchiver *app, const char *method, GVariant *parameters, const GVariantType *reply, GError **error)
{
    if (!app->owner) app->owner = openwave_service_owner(app->session, "org.openwave.Prompt", "/run/openwave/promptd.pid", error);
    if (!app->owner) {
        g_variant_unref(g_variant_ref_sink(parameters));
        return NULL;
    }
    return g_dbus_connection_call_sync(app->session, app->owner, PROMPT_PATH, PROMPT_INTERFACE, method, parameters, reply,
                                       G_DBUS_CALL_FLAGS_NONE, 5000, NULL, error);
}

static char *prompt_request(Unarchiver *app, const char *type, GVariantBuilder *options)
{
    GError *error = NULL;
    GVariant *reply = prompt_call(app, "Request", g_variant_new("(sa{sv})", type, options), G_VARIANT_TYPE("(s)"), &error);
    if (!reply) {
        g_printerr("unarchiver: the %s prompt failed: %s\n", type, error ? error->message : "no prompt service");
        g_clear_error(&error);
        return NULL;
    }
    char *id = NULL;
    g_variant_get(reply, "(s)", &id);
    g_variant_unref(reply);
    return id;
}

static void prompt_release(Unarchiver *app, const char *id)
{
    GVariant *reply = prompt_call(app, "Acknowledge", g_variant_new("(s)", id), NULL, NULL);
    if (reply) g_variant_unref(reply);
}

static char *prompt_wait(Unarchiver *app, const char *id, char **text)
{
    for (;;) {
        GError *error = NULL;
        GVariant *reply = prompt_call(app, "GetResult", g_variant_new("(s)", id), G_VARIANT_TYPE("(bss)"), &error);
        if (!reply) {
            g_printerr("unarchiver: lost the prompt: %s\n", error ? error->message : "no prompt service");
            g_clear_error(&error);
            return g_strdup("service_lost");
        }
        gboolean finished = FALSE;
        const char *result = NULL, *value = NULL;
        g_variant_get(reply, "(b&s&s)", &finished, &result, &value);
        if (finished) {
            char *answer = g_strdup(result);
            if (text) *text = g_strdup(value);
            g_variant_unref(reply);
            prompt_release(app, id);
            return answer;
        }
        g_variant_unref(reply);
        g_usleep(150000);
    }
}

static GVariantBuilder *prompt_options(const char *title, const char *message)
{
    GVariantBuilder *options = g_variant_builder_new(G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(options, "{sv}", "title", g_variant_new_string(title));
    if (message) g_variant_builder_add(options, "{sv}", "message", g_variant_new_string(message));
    return options;
}

static gboolean show_message(Unarchiver *app, const char *title, const char *message)
{
    GVariantBuilder *options = prompt_options(title, message);
    g_variant_builder_add(options, "{sv}", "acceptLabel", g_variant_new_string("OK"));
    g_autofree char *id = prompt_request(app, "message", options);
    g_variant_builder_unref(options);
    if (!id) return FALSE;
    g_free(prompt_wait(app, id, NULL));
    return TRUE;
}

static char *ask_password(void *data, gboolean retry)
{
    Unarchiver *app = data;
    g_autofree char *message = retry
        ? g_strdup_printf("That password does not open “%s”. Try again.", app->archive)
        : g_strdup_printf("“%s” is protected. Enter its password to extract it.", app->archive);
    GVariantBuilder *options = prompt_options(retry ? "Wrong password" : "Password required", message);
    g_variant_builder_add(options, "{sv}", "acceptLabel", g_variant_new_string("Extract"));
    g_variant_builder_add(options, "{sv}", "cancelLabel", g_variant_new_string("Cancel"));
    g_variant_builder_add(options, "{sv}", "placeholder", g_variant_new_string("Password"));
    g_variant_builder_add(options, "{sv}", "secret", g_variant_new_boolean(TRUE));
    g_variant_builder_add(options, "{sv}", "allowPasswordReveal", g_variant_new_boolean(TRUE));
    g_variant_builder_add(options, "{sv}", "minLength", g_variant_new_uint32(1));
    g_variant_builder_add(options, "{sv}", "maxLength", g_variant_new_uint32(512));
    g_variant_builder_add(options, "{sv}", "timeoutMs", g_variant_new_uint32(300000));
    g_autofree char *id = prompt_request(app, "text_input", options);
    g_variant_builder_unref(options);
    if (!id) return NULL;
    char *text = NULL;
    g_autofree char *result = prompt_wait(app, id, &text);
    if (!g_strcmp0(result, "accepted") && text && *text) return text;
    if (text) explicit_bzero(text, strlen(text));
    g_free(text);
    return NULL;
}

static void send_progress(Unarchiver *app, double fraction, const char *status)
{
    if (!app->progress || app->hidden) return;
    GError *error = NULL;
    GVariant *reply = prompt_call(app, "Update", g_variant_new("(sds)", app->progress, fraction, status), NULL, &error);
    if (reply) g_variant_unref(reply);
    else app->hidden = TRUE;
    g_clear_error(&error);
}

static void update_progress(void *data, guint64 done, guint64 total)
{
    Unarchiver *app = data;
    if (!app->progress && !app->hidden) {
        GVariantBuilder *options = prompt_options("Extracting", app->archive);
        g_variant_builder_add(options, "{sv}", "acceptLabel", g_variant_new_string("Hide"));
        g_variant_builder_add(options, "{sv}", "timeoutMs", g_variant_new_uint32(1800000));
        app->progress = prompt_request(app, "progress", options);
        g_variant_builder_unref(options);
        if (!app->progress) app->hidden = TRUE;
        app->updated = 0;
    }
    gint64 now = g_get_monotonic_time();
    if (done < total && now - app->updated < 100000) return;
    app->updated = now;
    g_autofree char *have = g_format_size(MIN(done, total));
    g_autofree char *all = g_format_size(total);
    g_autofree char *status = g_strdup_printf("%s of %s", have, all);
    send_progress(app, total ? MIN(1.0, (double)done / (double)total) : -1.0, status);
}

static void close_progress(Unarchiver *app, gboolean okay)
{
    if (!app->progress) return;
    send_progress(app, okay ? 1.0 : -1.0, okay ? "Done" : "Stopped");
    if (!app->hidden) g_usleep(500000);
    GVariant *reply = prompt_call(app, "Cancel", g_variant_new("(s)", app->progress), NULL, NULL);
    if (reply) g_variant_unref(reply);
    prompt_release(app, app->progress);
    g_clear_pointer(&app->progress, g_free);
}

static GVariant *portal_call(GDBusConnection *system, const char *method, GVariant *parameters, const GVariantType *reply,
                             GUnixFDList **fds, GError **error)
{
    g_autofree char *owner = openwave_service_owner(system, "org.openwave.portal", "/run/openwave/portal.pid", error);
    if (!owner) {
        g_variant_unref(g_variant_ref_sink(parameters));
        return NULL;
    }
    return g_dbus_connection_call_with_unix_fd_list_sync(system, owner, PORTAL_PATH, PORTAL_INTERFACE, method, parameters, reply,
                                                         G_DBUS_CALL_FLAGS_NONE, 5000, NULL, fds, NULL, error);
}

static int choose_archive(char **name, GError **error)
{
    g_autoptr(GDBusConnection) system = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, error);
    if (!system) return -1;
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&options, "{sv}", "title", g_variant_new_string("Choose an archive"));
    g_variant_builder_add(&options, "{sv}", "muted_title", g_variant_new_string("Choose an"));
    g_variant_builder_add(&options, "{sv}", "primary_title", g_variant_new_string("archive"));
    GVariant *reply = portal_call(system, "OpenFile", g_variant_new("(a{sv})", &options), G_VARIANT_TYPE("(o)"), NULL, error);
    if (!reply) return -1;
    g_autofree char *request = NULL;
    g_variant_get(reply, "(o)", &request);
    g_variant_unref(reply);
    guint32 status = 0;
    while (!status) {
        g_usleep(200000);
        reply = portal_call(system, "GetStatus", g_variant_new("(o)", request), G_VARIANT_TYPE("(us)"), NULL, error);
        if (!reply) return -1;
        const char *message = NULL;
        g_variant_get(reply, "(u&s)", &status, &message);
        if (status == 3) g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, *message ? message : "The file chooser failed");
        g_variant_unref(reply);
    }
    GUnixFDList *fds = NULL;
    reply = portal_call(system, "TakeResult", g_variant_new("(o)", request), G_VARIANT_TYPE("(uasah)"), &fds, status == 1 ? error : NULL);
    int fd = -1;
    if (reply && status == 1) {
        g_autoptr(GVariant) names = NULL, handles = NULL;
        guint32 taken = 0;
        g_variant_get(reply, "(u@as@ah)", &taken, &names, &handles);
        if (taken == 1 && g_variant_n_children(names) == 1 && g_variant_n_children(handles) == 1 && fds) {
            gint32 handle = -1;
            g_variant_get_child(handles, 0, "h", &handle);
            fd = g_unix_fd_list_get(fds, handle, error);
            g_variant_get_child(names, 0, "s", name);
        } else if (error && !*error) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "The file chooser returned an invalid result");
        }
    }
    if (reply) g_variant_unref(reply);
    if (fds) g_object_unref(fds);
    return fd;
}

static int open_parent(int fd, char **location, GError **error)
{
    g_autofree char *link = g_strdup_printf("/proc/self/fd/%d", fd);
    g_autofree char *path = g_file_read_link(link, error);
    if (!path) return -1;
    g_autofree char *directory = g_path_get_dirname(path);
    g_autofree char *base = g_path_get_basename(path);
    int parent = g_path_is_absolute(path) ? open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;
    struct stat archive, entry;
    if (parent < 0 || fstat(fd, &archive) || fstatat(parent, base, &entry, AT_SYMLINK_NOFOLLOW)
        || archive.st_dev != entry.st_dev || archive.st_ino != entry.st_ino) {
        if (parent >= 0) close(parent);
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "The folder that holds the archive could not be found");
        return -1;
    }
    *location = g_steal_pointer(&directory);
    return parent;
}

static char *plural(guint count, const char *one, const char *many)
{
    return g_strdup_printf("%u %s", count, count == 1 ? one : many);
}

int main(int argc, char **argv)
{
    Unarchiver app = {0};
    GError *error = NULL;
    app.session = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    if (!app.session) {
        g_printerr("unarchiver: no session bus: %s\n", error->message);
        return 1;
    }
    g_autofree char *name = NULL;
    int fd = -1;
    if (argc > 1) {
        fd = open(argv[1], O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) g_set_error(&error, G_IO_ERROR, g_io_error_from_errno(errno), "%s", g_strerror(errno));
        name = g_path_get_basename(argv[1]);
    } else {
        fd = choose_archive(&name, &error);
        if (fd < 0 && !error) return 0;
    }
    struct stat st;
    if (fd >= 0 && (fstat(fd, &st) || !S_ISREG(st.st_mode))) {
        g_set_error_literal(&error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Only files can be extracted");
        close(fd);
        fd = -1;
    }
    app.archive = display(name ? name : "the archive", 80);
    g_autofree char *location = NULL;
    int parent = fd >= 0 ? open_parent(fd, &location, &error) : -1;
    if (parent < 0) {
        g_printerr("unarchiver: cannot open %s: %s\n", app.archive, error ? error->message : "unknown error");
        return show_message(&app, "Couldn’t open the archive", error ? error->message : NULL) ? 0 : 1;
    }
    UnarchiveCallbacks callbacks = {.progress = update_progress, .password = ask_password, .data = &app};
    UnarchiveResult result;
    g_clear_error(&error);
    gboolean okay = unarchive_fd(fd, parent, name, &callbacks, &result, &error);
    close(fd);
    close(parent);
    close_progress(&app, okay);
    g_autofree char *folder = display(result.folder, 80);
    if (okay) {
        g_printerr("unarchiver: extracted %u files and %u folders from %s into %s/%s, skipped %u\n",
                   result.files, result.folders, app.archive, location, result.folder, result.skipped);
        g_autofree char *count = plural(result.files, "file", "files");
        g_autofree char *title = result.files ? g_strdup_printf("Extracted %s", count) : g_strdup("Extracted the archive");
        g_autofree char *skipped = plural(result.skipped, "item was", "items were");
        g_autofree char *message = g_strdup_printf("Saved in the folder “%s” next to “%s”.%s%s%s", folder, app.archive,
            result.skipped ? "\n" : "", result.skipped ? skipped : "",
            result.skipped ? " skipped because they are links, special files or have unsafe names." : "");
        show_message(&app, title, message);
    }
    gboolean reported = okay || g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    if (!reported) {
        g_printerr("unarchiver: %s: %s\n", app.archive, error->message);
        g_autofree char *partial = result.folder ? g_strdup_printf("\nWhat was extracted before the problem is in “%s”.", folder) : g_strdup("");
        g_autofree char *message = g_strdup_printf("%s%s", error->message, partial);
        g_autofree char *title = g_strdup_printf("Couldn’t extract “%s”", app.archive);
        reported = show_message(&app, title, message);
    }
    g_clear_error(&error);
    unarchive_result_clear(&result);
    g_free(app.archive);
    g_free(app.owner);
    g_object_unref(app.session);
    return reported ? 0 : 1;
}
