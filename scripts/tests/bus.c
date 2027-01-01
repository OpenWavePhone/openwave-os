/* bus.c: D-Bus for shell tests, see bus.sh. It keeps connections open, reads one command from every line and answers with one
   line, "ok ANSWER" or "error TEXT". The words of a command are separated by tabs, and values are written like GVariant's text.
     open NAME ADDRESS, close NAME
     call NAME SERVICE PATH INTERFACE METHOD [TYPE VALUES [FILE]]   the bytes of the file become one more value
     types on|off                      whether answers name their types
     read N COUNT, write N TEXT, kind N   use the file with number N of the last answer
     listen NAME SERVICE PATH INTERFACE SIGNAL, heard NAME   collects signals, and tells how many came and the last one */
#include <errno.h>
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <glib-unix.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { GDBusConnection *bus; guint count; char *last; } Client;
static GHashTable *clients;
static GUnixFDList *files;
static gboolean types;

static void forget(gpointer data)
{
    Client *client = data;
    g_dbus_connection_close_sync(client->bus, NULL, NULL);
    g_object_unref(client->bus);
    g_free(client->last);
    g_free(client);
}

static void answer(const char *kind, const char *text)
{
    char *line = g_strdup(text);
    g_strdelimit(line, "\r\n", ' ');
    printf("%s %s\n", kind, line);
    fflush(stdout);
    g_free(line);
}

static void fail(GError *error)
{
    char *name = g_dbus_error_get_remote_error(error);
    char *text = name ? g_strdup_printf("%s: %s", name, error->message) : g_strdup(error->message);
    answer("error", text);
    g_free(name);
    g_free(text);
    g_error_free(error);
}

static void heard(GDBusConnection *bus, const char *sender, const char *path, const char *interface, const char *name,
                  GVariant *values, gpointer data)
{
    Client *client = data;
    (void)bus; (void)sender; (void)path; (void)interface; (void)name;
    client->count++;
    g_free(client->last);
    client->last = g_variant_print(values, types);
}

static GVariant *with_file(GVariant *values, const char *path, GError **error)
{
    char *bytes;
    gsize length;
    if (!g_file_get_contents(path, &bytes, &length, error)) return NULL;
    GVariantBuilder all;
    g_variant_builder_init(&all, G_VARIANT_TYPE_TUPLE);
    for (gsize i = 0; i < g_variant_n_children(values); ++i) {
        GVariant *value = g_variant_get_child_value(values, i);
        g_variant_builder_add_value(&all, value);
        g_variant_unref(value);
    }
    g_variant_builder_add_value(&all, g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, bytes, length, 1));
    g_free(bytes);
    return g_variant_builder_end(&all);
}

static void call(Client *client, char **words, guint count)
{
    GError *error = NULL;
    GVariant *values = NULL;
    if (count >= 8 && !(values = g_variant_parse(G_VARIANT_TYPE(words[6]), words[7], NULL, NULL, &error))) { fail(error); return; }
    if (count == 9) {
        GVariant *before = values;
        values = with_file(before, words[8], &error);
        g_variant_unref(before);
        if (!values) { fail(error); return; }
    }
    g_clear_object(&files);
    GVariant *reply = g_dbus_connection_call_with_unix_fd_list_sync(client->bus, words[2], words[3], words[4], words[5], values,
        NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &files, NULL, &error);
    if (!reply) { fail(error); return; }
    char *text = g_variant_print(reply, types);
    answer("ok", text);
    g_free(text);
    g_variant_unref(reply);
}

static void use_file(char **words, guint count)
{
    GError *error = NULL;
    struct stat st;
    int fd = files ? g_unix_fd_list_get(files, (int)strtol(words[1], NULL, 10), &error) : -1;
    if (fd < 0) { answer("error", error ? error->message : "no file came with the last answer"); g_clear_error(&error); return; }
    if (!strcmp(words[0], "read") && count == 3) {
        char *data = g_malloc0(strtoul(words[2], NULL, 10) + 1);
        gssize length = read(fd, data, strtoul(words[2], NULL, 10));
        GString *hex = g_string_new(NULL);
        for (gssize i = 0; i < length; ++i) g_string_append_printf(hex, "%02x", (guchar)data[i]);
        answer(length < 0 ? "error" : "ok", hex->str);
        g_string_free(hex, TRUE);
        g_free(data);
    } else if (!strcmp(words[0], "write") && count == 3) {
        answer(write(fd, words[2], strlen(words[2])) < 0 ? "error" : "ok", g_strerror(errno));
    } else {
        answer(fstat(fd, &st) ? "error" : "ok", S_ISDIR(st.st_mode) ? "folder" : S_ISREG(st.st_mode) ? "file" : "other");
    }
    close(fd);
}

static void run(char **words, guint count)
{
    Client *client = count > 1 ? g_hash_table_lookup(clients, words[1]) : NULL;
    if (!g_strcmp0(words[0], "open") && count == 3) {
        GError *error = NULL;
        GDBusConnection *bus = g_dbus_connection_new_for_address_sync(words[2],
            G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, &error);
        if (!bus) { fail(error); return; }
        g_dbus_connection_set_exit_on_close(bus, FALSE);
        client = g_new0(Client, 1);
        client->bus = bus;
        g_hash_table_replace(clients, g_strdup(words[1]), client);
        answer("ok", g_dbus_connection_get_unique_name(bus));
    } else if (!g_strcmp0(words[0], "types") && count == 2) {
        types = !strcmp(words[1], "on");
        answer("ok", words[1]);
    } else if (!g_strcmp0(words[0], "read") || !g_strcmp0(words[0], "write") || !g_strcmp0(words[0], "kind")) {
        use_file(words, count);
    } else if (!client) {
        answer("error", "no such command or connection");
    } else if (!strcmp(words[0], "close")) {
        g_hash_table_remove(clients, words[1]);
        answer("ok", "");
    } else if (!strcmp(words[0], "call") && (count == 6 || count == 8 || count == 9)) {
        call(client, words, count);
    } else if (!strcmp(words[0], "listen") && count == 6) {
        g_dbus_connection_signal_subscribe(client->bus, *words[2] ? words[2] : NULL, words[4], words[5], *words[3] ? words[3] : NULL,
            NULL, G_DBUS_SIGNAL_FLAGS_NONE, heard, client, NULL);
        answer("ok", "");
    } else if (!strcmp(words[0], "heard")) {
        char *text = g_strdup_printf("%u %s", client->count, client->last ? client->last : "");
        answer("ok", text);
        g_free(text);
    } else {
        answer("error", "no such command");
    }
}

static gboolean next(GIOChannel *input, GIOCondition condition, gpointer loop)
{
    char *line = NULL;
    (void)condition;
    if (g_io_channel_read_line(input, &line, NULL, NULL, NULL) != G_IO_STATUS_NORMAL) {
        g_main_loop_quit(loop);
        return G_SOURCE_REMOVE;
    }
    char **words = g_strsplit(g_strchomp(line), "\t", -1);
    run(words, g_strv_length(words));
    g_strfreev(words);
    g_free(line);
    return G_SOURCE_CONTINUE;
}

int main(void)
{
    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    GIOChannel *input = g_io_channel_unix_new(STDIN_FILENO);
    clients = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, forget);
    g_io_channel_set_encoding(input, NULL, NULL);
    /* Signals that have already arrived come before the next command, and so does a line that is already read. */
    g_io_channel_set_buffered(input, TRUE);
    g_io_add_watch_full(input, G_PRIORITY_LOW, G_IO_IN | G_IO_HUP, next, loop, NULL);
    g_main_loop_run(loop);
    g_hash_table_destroy(clients);
    return 0;
}
