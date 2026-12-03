#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <linux/openat2.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define MAX_RECORDS 400
#define MAX_BYTES (1024 * 1024)

static const char *const media[] = {"jpg", "jpeg", "png", "webp", "gif", "bmp", "tif", "tiff", "heic", "avif", "svg",
                                    "mp4", "mov", "mkv", "webm", "3gp", NULL};

static gboolean media_name(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot || !dot[1]) return FALSE;
    for (guint i = 0; media[i]; ++i)
        if (!g_ascii_strcasecmp(dot + 1, media[i])) return TRUE;
    return FALSE;
}

static const char *relative_to(const char *home, const char *path)
{
    size_t length = strlen(home);
    if (strncmp(path, home, length) || path[length] != '/') return NULL;
    const char *relative = path + length + 1;
    if (!*relative || strlen(relative) > 4000) return NULL;
    const char *part = relative;
    for (;;) {
        const char *slash = strchr(part, '/');
        size_t size = slash ? (size_t)(slash - part) : strlen(part);
        if (!size || size > 255 || part[0] == '.') return NULL;
        if (!slash) return relative;
        part = slash + 1;
    }
}

static int open_beneath(int home, const char *relative)
{
    if (!*relative) return fcntl(home, F_DUPFD_CLOEXEC, 0);
    struct open_how how = {.flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC,
                           .resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS};
    return (int)syscall(SYS_openat2, home, relative, &how, sizeof(how));
}

static int open_parent(int home, const char *relative, const char **leaf)
{
    const char *slash = strrchr(relative, '/');
    *leaf = slash ? slash + 1 : relative;
    g_autofree char *directory = slash ? g_strndup(relative, (gsize)(slash - relative)) : g_strdup("");
    return open_beneath(home, directory);
}

static int trash_directory(int home, const char *kind)
{
    const char *parts[] = {".local", "share", "Trash", kind, NULL};
    int current = fcntl(home, F_DUPFD_CLOEXEC, 0);
    for (guint i = 0; current >= 0 && parts[i]; ++i) {
        if (mkdirat(current, parts[i], 0700) && errno != EEXIST) {
            close(current);
            return -1;
        }
        int next = openat(current, parts[i], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        close(current);
        current = next;
    }
    return current;
}

static gboolean copy_across(int source, const char *name, int destination, const char *target, mode_t mode,
                            const struct stat *expected)
{
    int input = openat(source, name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    struct stat opened;
    if (input < 0 || fstat(input, &opened) || opened.st_dev != expected->st_dev || opened.st_ino != expected->st_ino) {
        if (input >= 0) close(input);
        return FALSE;
    }
    int output = openat(destination, target, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (output < 0) {
        close(input);
        return FALSE;
    }
    static char buffer[262144];
    gboolean okay = TRUE;
    while (okay) {
        ssize_t count = read(input, buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) okay = FALSE;
        if (count <= 0) break;
        for (ssize_t offset = 0; okay && offset < count;) {
            ssize_t written = write(output, buffer + offset, (size_t)(count - offset));
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) okay = FALSE;
            else offset += written;
        }
    }
    const struct timespec times[2] = {expected->st_atim, expected->st_mtim};
    if (okay) okay = !fchmod(output, mode) && !futimens(output, times) && !fsync(output);
    close(input);
    if (close(output)) okay = FALSE;
    if (!okay) unlinkat(destination, target, 0);
    return okay;
}

static gboolean move_file(int source, const char *name, int destination, const char *target, mode_t mode,
                          const struct stat *expected)
{
    if (!syscall(SYS_renameat2, source, name, destination, target, RENAME_NOREPLACE)) return TRUE;
    if (errno != EXDEV || !copy_across(source, name, destination, target, mode, expected)) return FALSE;
    struct stat current;
    if (fstatat(source, name, &current, AT_SYMLINK_NOFOLLOW) || current.st_dev != expected->st_dev
        || current.st_ino != expected->st_ino || unlinkat(source, name, 0)) {
        unlinkat(destination, target, 0);
        return FALSE;
    }
    return TRUE;
}

static void report(const char *kind, const char *first, const char *second)
{
    g_autofree char *one = g_uri_escape_string(first, NULL, FALSE);
    g_autofree char *two = g_uri_escape_string(second, NULL, FALSE);
    printf("%s\t%s\t%s\n", kind, one, two);
}

static void trash_one(int home, int files, int info, const char *home_path, const char *path)
{
    const char *relative = relative_to(home_path, path), *leaf = NULL;
    if (!relative || !media_name(path)) {
        report("ERR", path, "not a photo or video in your folders");
        return;
    }
    int parent = open_parent(home, relative, &leaf);
    struct stat st;
    if (parent < 0 || fstatat(parent, leaf, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) {
        report("ERR", path, "the file is gone or is not a regular file");
        if (parent >= 0) close(parent);
        return;
    }
    const char *dot = strrchr(leaf, '.');
    g_autofree char *stem = g_strndup(leaf, (gsize)(dot - leaf));
    char stamp[32];
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S", &local);
    g_autofree char *escaped = g_uri_escape_string(path, "/", FALSE);
    g_autofree char *record = g_strdup_printf("[Trash Info]\nPath=%s\nDeletionDate=%s\n", escaped, stamp);
    g_autofree char *chosen = g_strdup(leaf);
    int descriptor = -1;
    for (int attempt = 2; attempt < 10000; ++attempt) {
        struct stat existing;
        g_autofree char *record_name = g_strconcat(chosen, ".trashinfo", NULL);
        if (fstatat(files, chosen, &existing, AT_SYMLINK_NOFOLLOW)) {
            descriptor = openat(info, record_name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
            if (descriptor >= 0 || errno != EEXIST) break;
        }
        g_free(chosen);
        chosen = g_strdup_printf("%s (%d)%s", stem, attempt, dot);
    }
    g_autofree char *record_name = g_strconcat(chosen, ".trashinfo", NULL);
    gboolean written = descriptor >= 0 && write(descriptor, record, strlen(record)) == (ssize_t)strlen(record) && !fsync(descriptor);
    if (descriptor >= 0) close(descriptor);
    if (written && move_file(parent, leaf, files, chosen, 0600, &st)) report("OK", chosen, path);
    else {
        report("ERR", path, g_strerror(errno));
        if (descriptor >= 0) unlinkat(info, record_name, 0);
    }
    close(parent);
}

static gboolean record_matches(int info, const char *name, const char *original)
{
    g_autofree char *record_name = g_strconcat(name, ".trashinfo", NULL);
    int fd = openat(info, record_name, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return FALSE;
    char buffer[16384];
    ssize_t count = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    if (count <= 0) return FALSE;
    buffer[count] = 0;
    g_autofree char *escaped = g_uri_escape_string(original, "/", FALSE);
    g_autofree char *line = g_strdup_printf("\nPath=%s\n", escaped);
    return strstr(buffer, line) != NULL;
}

static void restore_one(int home, int files, int info, const char *home_path, const char *name, const char *original)
{
    const char *relative = relative_to(home_path, original), *leaf = NULL;
    struct stat st;
    if (!relative || !media_name(original) || strchr(name, '/') || name[0] == '.' || !record_matches(info, name, original)
        || fstatat(files, name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) {
        report("ERR", original, "it is no longer in the Trash");
        return;
    }
    int parent = open_parent(home, relative, &leaf);
    struct stat directory;
    if (parent < 0 || fstat(parent, &directory)) {
        report("ERR", original, "its folder is gone");
        if (parent >= 0) close(parent);
        return;
    }
    mode_t mode = directory.st_mode & S_ISGID ? 0660 : 0644;
    if (move_file(files, name, parent, leaf, mode, &st)) {
        g_autofree char *record_name = g_strconcat(name, ".trashinfo", NULL);
        unlinkat(info, record_name, 0);
        report("OK", name, original);
    } else report("ERR", original, g_strerror(errno));
    close(parent);
}

int main(int argc, char **argv)
{
    gboolean restore = argc == 3 && !strcmp(argv[2], "restore");
    if (argc != 3 || (!restore && strcmp(argv[2], "trash")) || strncmp(argv[1], "/Data/Users/", 12)
        || !argv[1][12] || strchr(argv[1] + 12, '/') || argv[1][12] == '.') {
        fprintf(stderr, "usage: openwave-trash /Data/Users/NAME trash|restore\n");
        return 2;
    }
    umask(0077);
    static char input[MAX_BYTES + 1];
    size_t used = 0;
    for (;;) {
        ssize_t count = read(STDIN_FILENO, input + used, MAX_BYTES - used);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        used += (size_t)count;
        if (used == MAX_BYTES) return 2;
    }
    if (!used || input[used - 1]) return 2;
    GPtrArray *records = g_ptr_array_new();
    for (size_t offset = 0; offset < used; offset += strlen(input + offset) + 1) g_ptr_array_add(records, input + offset);
    if (records->len > MAX_RECORDS || (restore && records->len % 2)) return 2;
    int home = open(argv[1], O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    int files = home >= 0 ? trash_directory(home, "files") : -1;
    int info = home >= 0 ? trash_directory(home, "info") : -1;
    if (files < 0 || info < 0) {
        fprintf(stderr, "openwave-trash: cannot open the Trash: %s\n", g_strerror(errno));
        return 1;
    }
    for (guint i = 0; i < records->len; i += restore ? 2 : 1) {
        if (restore) restore_one(home, files, info, argv[1], records->pdata[i], records->pdata[i + 1]);
        else trash_one(home, files, info, argv[1], records->pdata[i]);
    }
    fflush(stdout);
    close(files);
    close(info);
    close(home);
    g_ptr_array_free(records, TRUE);
    return 0;
}
