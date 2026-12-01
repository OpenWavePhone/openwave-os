#define _GNU_SOURCE
#include "unarchive.h"
#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <linux/openat2.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <zip.h>

typedef struct {
    zip_uint64_t index;
    char **parts;
    guint depth;
    gboolean directory;
    gboolean executable;
    zip_uint64_t size;
    gboolean has_mtime;
    time_t mtime;
} Entry;

static void entry_free(gpointer data)
{
    Entry *entry = data;
    g_strfreev(entry->parts);
    g_free(entry);
}

static gboolean plain(const char *text)
{
    for (const char *c = text; *c; ++c)
        if ((guchar)*c < 0x20 || *c == 0x7f) return FALSE;
    return TRUE;
}

char **unarchive_entry_parts(const char *name, gboolean *directory)
{
    if (!name || !*name || strlen(name) > 4096 || !g_utf8_validate(name, -1, NULL)) return NULL;
    g_autofree char *copy = g_strdup(name);
    g_strdelimit(copy, "\\", '/');
    if (copy[0] == '/') return NULL;
    *directory = copy[strlen(copy) - 1] == '/';
    g_auto(GStrv) split = g_strsplit(copy, "/", -1);
    GPtrArray *parts = g_ptr_array_new_with_free_func(g_free);
    for (char **part = split; *part; ++part) {
        if (!**part || !strcmp(*part, ".")) continue;
        if (!strcmp(*part, "..") || strlen(*part) > 255 || !plain(*part)) {
            g_ptr_array_free(parts, TRUE);
            return NULL;
        }
        g_ptr_array_add(parts, g_strdup(*part));
    }
    if (!parts->len) {
        g_ptr_array_free(parts, TRUE);
        return NULL;
    }
    g_ptr_array_add(parts, NULL);
    return (char **)g_ptr_array_free(parts, FALSE);
}

char *unarchive_folder_name(const char *archive_name)
{
    char *base = g_path_get_basename(archive_name && *archive_name ? archive_name : "Archive");
    size_t length = strlen(base);
    if (length > 4 && !g_ascii_strcasecmp(base + length - 4, ".zip")) base[length - 4] = 0;
    if (strlen(base) > 240) {
        char *cut = base + 240;
        while (cut > base && ((guchar)*cut & 0xc0) == 0x80) --cut;
        *cut = 0;
    }
    if (!*base || !strcmp(base, ".") || !strcmp(base, "..") || strchr(base, '/') || !plain(base)
        || !g_utf8_validate(base, -1, NULL)) {
        g_free(base);
        return g_strdup("Archive");
    }
    return base;
}

void unarchive_result_clear(UnarchiveResult *result)
{
    g_clear_pointer(&result->folder, g_free);
    result->files = result->folders = result->skipped = 0;
}

static void zip_message(GError **error, int code, const char *prefix)
{
    zip_error_t failure;
    zip_error_init_with_code(&failure, code);
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s: %s", prefix, zip_error_strerror(&failure));
    zip_error_fini(&failure);
}

static int open_directory(int parent, const char *name)
{
    struct open_how how = {.flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC,
                           .resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS};
    return (int)syscall(SYS_openat2, parent, name, &how, sizeof(how));
}

static int make_unique(int parent, const char *name, char **chosen, GError **error)
{
    for (guint number = 1; number < 1000; ++number) {
        g_autofree char *candidate = number == 1 ? g_strdup(name) : g_strdup_printf("%s (%u)", name, number);
        if (!mkdirat(parent, candidate, 0777)) {
            int fd = open_directory(parent, candidate);
            if (fd < 0) {
                g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "Could not open the new folder “%s”: %s",
                            candidate, g_strerror(errno));
                return -1;
            }
            *chosen = g_steal_pointer(&candidate);
            return fd;
        }
        if (errno != EEXIST) {
            g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "Could not create the folder “%s”: %s",
                        candidate, g_strerror(errno));
            return -1;
        }
    }
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS, "Too many folders are already named “%s”", name);
    return -1;
}

static int walk(int root, char **parts, guint depth, UnarchiveResult *result, gboolean *conflict, GError **error)
{
    int current = fcntl(root, F_DUPFD_CLOEXEC, 0);
    if (current < 0) {
        g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "Could not open the destination: %s", g_strerror(errno));
        return -1;
    }
    for (guint i = 0; i < depth; ++i) {
        if (!mkdirat(current, parts[i], 0777)) ++result->folders;
        else if (errno != EEXIST) {
            int code = errno;
            close(current);
            g_set_error(error, G_IO_ERROR, g_io_error_from_errno(code), "Could not create the folder “%s”: %s",
                        parts[i], g_strerror(code));
            return -1;
        }
        int next = open_directory(current, parts[i]);
        int code = errno;
        close(current);
        if (next < 0) {
            if (code == ENOTDIR || code == ELOOP || code == EXDEV) *conflict = TRUE;
            else g_set_error(error, G_IO_ERROR, g_io_error_from_errno(code), "Could not open the folder “%s”: %s",
                             parts[i], g_strerror(code));
            return -1;
        }
        current = next;
    }
    return current;
}

static gboolean readable(zip_t *archive, zip_uint64_t index, int *reason)
{
    zip_file_t *file = zip_fopen_index(archive, index, 0);
    if (!file) {
        *reason = zip_error_code_zip(zip_get_error(archive));
        zip_error_clear(archive);
        return FALSE;
    }
    char buffer[65536];
    zip_int64_t count;
    while ((count = zip_fread(file, buffer, sizeof(buffer))) > 0) {}
    if (count < 0) *reason = zip_error_code_zip(zip_file_get_error(file));
    zip_fclose(file);
    return count == 0;
}

static gboolean extract_file(zip_t *archive, const Entry *entry, int directory, const char *leaf, guint64 *done,
                             guint64 total, const UnarchiveCallbacks *callbacks, UnarchiveResult *result, GError **error)
{
    int output = openat(directory, leaf, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                        entry->executable ? 0777 : 0666);
    if (output < 0 && errno == EEXIST) {
        ++result->skipped;
        return TRUE;
    }
    if (output < 0) {
        g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "Could not create “%s”: %s", leaf, g_strerror(errno));
        return FALSE;
    }
    zip_file_t *file = zip_fopen_index(archive, entry->index, 0);
    if (!file) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Could not read “%s”: %s", leaf,
                    zip_error_strerror(zip_get_error(archive)));
        close(output);
        unlinkat(directory, leaf, 0);
        return FALSE;
    }
    gboolean okay = TRUE;
    static char buffer[262144];
    for (;;) {
        zip_int64_t count = zip_fread(file, buffer, sizeof(buffer));
        if (!count) break;
        if (count < 0) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "“%s” in the archive is damaged: %s", leaf,
                        zip_error_strerror(zip_file_get_error(file)));
            okay = FALSE;
            break;
        }
        for (zip_int64_t offset = 0; okay && offset < count;) {
            ssize_t written = write(output, buffer + offset, (size_t)(count - offset));
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) {
                int code = written < 0 ? errno : EIO;
                g_set_error(error, G_IO_ERROR, g_io_error_from_errno(code), "Could not write “%s”: %s", leaf, g_strerror(code));
                okay = FALSE;
                break;
            }
            offset += written;
        }
        if (!okay) break;
        *done += (guint64)count;
        if (callbacks && callbacks->progress) callbacks->progress(callbacks->data, *done, total);
    }
    zip_fclose(file);
    if (okay && entry->has_mtime) {
        struct timespec times[2] = {{.tv_nsec = UTIME_OMIT}, {.tv_sec = entry->mtime}};
        futimens(output, times);
    }
    if (close(output) && okay) {
        g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "Could not write “%s”: %s", leaf, g_strerror(errno));
        okay = FALSE;
    }
    if (!okay) unlinkat(directory, leaf, 0);
    else ++result->files;
    return okay;
}

static gboolean collect(zip_t *archive, GPtrArray *entries, guint64 *total, gboolean *encrypted, zip_uint64_t *probe,
                        UnarchiveResult *result)
{
    zip_int64_t count = zip_get_num_entries(archive, 0);
    zip_uint64_t smallest = G_MAXUINT64;
    for (zip_int64_t i = 0; i < count; ++i) {
        zip_stat_t st;
        zip_stat_init(&st);
        const char *name = zip_get_name(archive, (zip_uint64_t)i, ZIP_FL_ENC_GUESS);
        gboolean directory = FALSE;
        char **parts = name && !zip_stat_index(archive, (zip_uint64_t)i, 0, &st) ? unarchive_entry_parts(name, &directory) : NULL;
        if (!parts) {
            ++result->skipped;
            continue;
        }
        if (!strcmp(parts[0], "__MACOSX")) {
            g_strfreev(parts);
            continue;
        }
        zip_uint8_t system = 0;
        zip_uint32_t attributes = 0;
        mode_t mode = 0;
        if (!zip_file_get_external_attributes(archive, (zip_uint64_t)i, 0, &system, &attributes) && system == ZIP_OPSYS_UNIX)
            mode = attributes >> 16;
        if ((mode & S_IFMT) && !S_ISREG(mode) && !S_ISDIR(mode)) {
            g_strfreev(parts);
            ++result->skipped;
            continue;
        }
        Entry *entry = g_new0(Entry, 1);
        entry->index = (zip_uint64_t)i;
        entry->parts = parts;
        entry->depth = g_strv_length(parts);
        entry->directory = directory || S_ISDIR(mode);
        entry->executable = !entry->directory && (mode & 0111);
        entry->size = (st.valid & ZIP_STAT_SIZE) ? st.size : 0;
        entry->has_mtime = (st.valid & ZIP_STAT_MTIME) && st.mtime > 0;
        entry->mtime = st.mtime;
        if (!entry->directory) {
            *total += entry->size;
            if ((st.valid & ZIP_STAT_ENCRYPTION_METHOD) && st.encryption_method != ZIP_EM_NONE && entry->size < smallest) {
                *encrypted = TRUE;
                *probe = entry->index;
                smallest = entry->size;
            }
        }
        g_ptr_array_add(entries, entry);
    }
    return entries->len > 0;
}

static guint shared_root(GPtrArray *entries)
{
    const char *root = NULL;
    for (guint i = 0; i < entries->len; ++i) {
        const Entry *entry = entries->pdata[i];
        if (entry->depth == 1 && !entry->directory) return 0;
        if (!root) root = entry->parts[0];
        else if (strcmp(root, entry->parts[0])) return 0;
    }
    return root ? 1 : 0;
}

static gboolean unlock(zip_t *archive, zip_uint64_t probe, const UnarchiveCallbacks *callbacks, GError **error)
{
    for (gboolean retry = FALSE;; retry = TRUE) {
        char *password = callbacks && callbacks->password ? callbacks->password(callbacks->data, retry) : NULL;
        if (!password) {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_CANCELLED, "No password was entered");
            return FALSE;
        }
        int status = zip_set_default_password(archive, password);
        explicit_bzero(password, strlen(password));
        g_free(password);
        int reason = ZIP_ER_INTERNAL;
        if (!status && readable(archive, probe, &reason)) return TRUE;
        if (reason == ZIP_ER_WRONGPASSWD || reason == ZIP_ER_CRC || reason == ZIP_ER_NOPASSWD) continue;
        if (reason == ZIP_ER_ENCRNOTSUPP)
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "This archive uses an encryption method that is not supported");
        else zip_message(error, reason, "The archive could not be read");
        return FALSE;
    }
}

gboolean unarchive_fd(int archive_fd, int parent, const char *archive_name, const UnarchiveCallbacks *callbacks,
                      UnarchiveResult *result, GError **error)
{
    memset(result, 0, sizeof(*result));
    int duplicate = fcntl(archive_fd, F_DUPFD_CLOEXEC, 0);
    if (duplicate < 0) {
        g_set_error(error, G_IO_ERROR, g_io_error_from_errno(errno), "Could not read the archive: %s", g_strerror(errno));
        return FALSE;
    }
    int code = 0;
    zip_t *archive = zip_fdopen(duplicate, ZIP_RDONLY, &code);
    if (!archive) {
        close(duplicate);
        if (code == ZIP_ER_NOZIP) g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "This file is not a zip archive");
        else zip_message(error, code, "The archive could not be opened");
        return FALSE;
    }
    GPtrArray *entries = g_ptr_array_new_with_free_func(entry_free);
    guint64 total = 0, done = 0;
    gboolean encrypted = FALSE;
    zip_uint64_t probe = 0;
    gboolean okay = collect(archive, entries, &total, &encrypted, &probe, result);
    if (!okay) g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "The archive has nothing that can be extracted");
    if (okay && encrypted) okay = unlock(archive, probe, callbacks, error);
    struct statvfs space;
    if (okay && !fstatvfs(parent, &space) && total > (guint64)space.f_bavail * space.f_frsize) {
        g_autofree char *needed = g_format_size(total);
        g_autofree char *available = g_format_size((guint64)space.f_bavail * space.f_frsize);
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE, "Extracting needs %s, but only %s is free", needed, available);
        okay = FALSE;
    }
    guint skip = okay ? shared_root(entries) : 0;
    int destination = -1;
    if (okay) {
        g_autofree char *folder = skip ? g_strdup(((Entry *)entries->pdata[0])->parts[0]) : unarchive_folder_name(archive_name);
        destination = make_unique(parent, folder, &result->folder, error);
        okay = destination >= 0;
    }
    if (okay && callbacks && callbacks->progress) callbacks->progress(callbacks->data, 0, total);
    for (guint i = 0; okay && i < entries->len; ++i) {
        const Entry *entry = entries->pdata[i];
        char **parts = entry->parts + skip;
        guint depth = entry->depth - skip;
        if (!depth) continue;
        gboolean conflict = FALSE;
        int directory = walk(destination, parts, entry->directory ? depth : depth - 1, result, &conflict, error);
        if (directory < 0) {
            if (conflict) ++result->skipped;
            else okay = FALSE;
            continue;
        }
        if (!entry->directory)
            okay = extract_file(archive, entry, directory, parts[depth - 1], &done, total, callbacks, result, error);
        close(directory);
    }
    if (destination >= 0) close(destination);
    g_ptr_array_free(entries, TRUE);
    zip_discard(archive);
    return okay;
}
