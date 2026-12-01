#define _GNU_SOURCE
#include "../unarchive.h"
#include <fcntl.h>
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zip.h>

static int failures;
static int checks;

#define CHECK(condition) do { ++checks; if (!(condition)) { ++failures; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); } } while (0)

typedef struct {
    const char *name;
    const char *content;
    gboolean directory;
    mode_t mode;
    const char *password;
    gboolean traditional;
} Item;

typedef struct {
    const char **answers;
    guint asked;
    gboolean retried;
    guint64 last;
    guint64 total;
    guint calls;
} Probe;

static char *root;

static char *make_zip(const char *name, const Item *items, guint count)
{
    char *path = g_build_filename(root, name, NULL);
    int code = 0;
    zip_t *archive = zip_open(path, ZIP_CREATE | ZIP_TRUNCATE, &code);
    g_assert(archive);
    for (guint i = 0; i < count; ++i) {
        zip_int64_t index;
        if (items[i].directory) index = zip_dir_add(archive, items[i].name, ZIP_FL_ENC_UTF_8);
        else {
            zip_source_t *source = zip_source_buffer(archive, items[i].content, strlen(items[i].content), 0);
            index = zip_file_add(archive, items[i].name, source, ZIP_FL_ENC_UTF_8 | ZIP_FL_OVERWRITE);
        }
        g_assert(index >= 0);
        if (items[i].mode)
            g_assert(!zip_file_set_external_attributes(archive, (zip_uint64_t)index, 0, ZIP_OPSYS_UNIX, (zip_uint32_t)items[i].mode << 16));
        if (items[i].password)
            g_assert(!zip_file_set_encryption(archive, (zip_uint64_t)index, items[i].traditional ? ZIP_EM_TRAD_PKWARE : ZIP_EM_AES_256, items[i].password));
    }
    g_assert(!zip_close(archive));
    return path;
}

static void progress(void *data, guint64 done, guint64 total)
{
    Probe *probe = data;
    probe->last = done;
    probe->total = total;
    ++probe->calls;
}

static char *password(void *data, gboolean retry)
{
    Probe *probe = data;
    if (retry) probe->retried = TRUE;
    const char *answer = probe->answers ? probe->answers[probe->asked] : NULL;
    if (answer) ++probe->asked;
    return answer ? g_strdup(answer) : NULL;
}

static gboolean run(const char *zip, const char *target, Probe *probe, UnarchiveResult *result, GError **error)
{
    g_autofree char *place = g_build_filename(root, target, NULL);
    g_mkdir_with_parents(place, 0700);
    int archive = open(zip, O_RDONLY | O_CLOEXEC);
    int parent = open(place, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    g_assert(archive >= 0 && parent >= 0);
    UnarchiveCallbacks callbacks = {.progress = progress, .password = password, .data = probe};
    g_autofree char *name = g_path_get_basename(zip);
    gboolean okay = unarchive_fd(archive, parent, name, &callbacks, result, error);
    close(archive);
    close(parent);
    return okay;
}

static gboolean has(const char *target, const char *relative, const char *content)
{
    g_autofree char *path = g_build_filename(root, target, relative, NULL);
    g_autofree char *text = NULL;
    if (!g_file_get_contents(path, &text, NULL, NULL)) return FALSE;
    return !content || !strcmp(text, content);
}

static gboolean exists(const char *target, const char *relative)
{
    g_autofree char *path = g_build_filename(root, target, relative, NULL);
    struct stat st;
    return !lstat(path, &st);
}

static void test_names(void)
{
    gboolean directory = FALSE;
    g_auto(GStrv) parts = unarchive_entry_parts("a/./b//c", &directory);
    CHECK(parts && g_strv_length(parts) == 3 && !strcmp(parts[2], "c") && !directory);
    g_auto(GStrv) slashes = unarchive_entry_parts("a\\b\\", &directory);
    CHECK(slashes && g_strv_length(slashes) == 2 && directory);
    CHECK(!unarchive_entry_parts("../x", &directory));
    CHECK(!unarchive_entry_parts("x/../../y", &directory));
    CHECK(!unarchive_entry_parts("/etc/passwd", &directory));
    CHECK(!unarchive_entry_parts("bad\001name", &directory));
    CHECK(!unarchive_entry_parts("", &directory));
    g_autofree char *photos = unarchive_folder_name("Photos.ZIP");
    CHECK(!strcmp(photos, "Photos"));
    g_autofree char *plain = unarchive_folder_name("notes");
    CHECK(!strcmp(plain, "notes"));
    g_autofree char *empty = unarchive_folder_name("");
    CHECK(!strcmp(empty, "Archive"));
    g_autofree char *dots = unarchive_folder_name("..");
    CHECK(!strcmp(dots, "Archive"));
}

static void test_plain(void)
{
    const Item items[] = {{"a.txt", "alpha"}, {"dir/b.txt", "beta"}, {"empty/", NULL, TRUE}, {"run.sh", "#!/bin/sh\n", FALSE, S_IFREG | 0755},
                          {"__MACOSX/._a.txt", "junk"}};
    g_autofree char *zip = make_zip("sample.zip", items, G_N_ELEMENTS(items));
    Probe probe = {0};
    UnarchiveResult result;
    GError *error = NULL;
    CHECK(run(zip, "plain", &probe, &result, &error));
    CHECK(!error);
    CHECK(!g_strcmp0(result.folder, "sample"));
    CHECK(result.files == 3 && result.skipped == 0);
    CHECK(has("plain", "sample/a.txt", "alpha"));
    CHECK(has("plain", "sample/dir/b.txt", "beta"));
    CHECK(exists("plain", "sample/empty"));
    CHECK(!exists("plain", "sample/__MACOSX"));
    g_autofree char *script = g_build_filename(root, "plain/sample/run.sh", NULL);
    struct stat st;
    CHECK(!stat(script, &st) && (st.st_mode & 0100));
    CHECK(probe.total == strlen("alpha") + strlen("beta") + strlen("#!/bin/sh\n") && probe.last == probe.total && probe.calls >= 2);
    unarchive_result_clear(&result);
    CHECK(run(zip, "plain", &probe, &result, &error));
    CHECK(!g_strcmp0(result.folder, "sample (2)") && has("plain", "sample (2)/a.txt", "alpha"));
    unarchive_result_clear(&result);
}

static void test_shared_root(void)
{
    const Item items[] = {{"project/", NULL, TRUE}, {"project/readme.txt", "hello"}, {"project/src/main.c", "int main;"}};
    g_autofree char *zip = make_zip("project-1.0.zip", items, G_N_ELEMENTS(items));
    Probe probe = {0};
    UnarchiveResult result;
    GError *error = NULL;
    CHECK(run(zip, "shared", &probe, &result, &error));
    CHECK(!g_strcmp0(result.folder, "project"));
    CHECK(has("shared", "project/readme.txt", "hello") && has("shared", "project/src/main.c", "int main;"));
    CHECK(!exists("shared", "project/project"));
    unarchive_result_clear(&result);
}

static void test_unsafe(void)
{
    const Item items[] = {{"../escape.txt", "bad"}, {"/absolute.txt", "bad"}, {"inner/../../up.txt", "bad"}, {"ok.txt", "good"},
                          {"link", "/etc/passwd", FALSE, S_IFLNK | 0777}, {"clash", "file"}, {"clash/inside.txt", "lost"}};
    g_autofree char *zip = make_zip("unsafe.zip", items, G_N_ELEMENTS(items));
    Probe probe = {0};
    UnarchiveResult result;
    GError *error = NULL;
    CHECK(run(zip, "unsafe/inner", &probe, &result, &error));
    CHECK(!error);
    CHECK(has("unsafe/inner", "unsafe/ok.txt", "good"));
    CHECK(has("unsafe/inner", "unsafe/clash", "file"));
    CHECK(!exists("unsafe/inner", "unsafe/link"));
    CHECK(!exists("unsafe", "escape.txt") && !exists("unsafe/inner", "escape.txt") && !exists("unsafe", "up.txt"));
    CHECK(result.files == 2 && result.skipped == 5);
    unarchive_result_clear(&result);
}

static void test_password(void)
{
    const Item items[] = {{"secret.txt", "classified", FALSE, 0, "opensesame"}, {"big.txt", "a larger secret body", FALSE, 0, "opensesame"}};
    g_autofree char *zip = make_zip("locked.zip", items, G_N_ELEMENTS(items));
    const char *answers[] = {"wrong", "opensesame", NULL};
    Probe probe = {.answers = answers};
    UnarchiveResult result;
    GError *error = NULL;
    CHECK(run(zip, "locked", &probe, &result, &error));
    CHECK(!error);
    CHECK(probe.retried && probe.asked == 2);
    CHECK(has("locked", "locked/secret.txt", "classified") && has("locked", "locked/big.txt", "a larger secret body"));
    unarchive_result_clear(&result);

    const char *none[] = {NULL};
    Probe cancel = {.answers = none};
    CHECK(!run(zip, "cancelled", &cancel, &result, &error));
    CHECK(g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED));
    CHECK(!result.folder && !exists("cancelled", "locked"));
    g_clear_error(&error);
    unarchive_result_clear(&result);

    const Item legacy[] = {{"old.txt", "zipcrypto body", FALSE, 0, "opensesame", TRUE}};
    g_autofree char *old = make_zip("legacy.zip", legacy, G_N_ELEMENTS(legacy));
    const char *again[] = {"nope", "opensesame", NULL};
    Probe retry = {.answers = again};
    CHECK(run(old, "legacy", &retry, &result, &error));
    CHECK(!error && retry.asked == 2 && has("legacy", "legacy/old.txt", "zipcrypto body"));
    g_clear_error(&error);
    unarchive_result_clear(&result);
}

static void test_not_zip(void)
{
    g_autofree char *path = g_build_filename(root, "fake.zip", NULL);
    g_assert(g_file_set_contents(path, "this is not an archive", -1, NULL));
    Probe probe = {0};
    UnarchiveResult result;
    GError *error = NULL;
    CHECK(!run(path, "fake", &probe, &result, &error));
    CHECK(g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA));
    CHECK(!result.folder);
    g_clear_error(&error);
    unarchive_result_clear(&result);
}

int main(void)
{
    char pattern[] = "/tmp/unarchive-test-XXXXXX";
    const char *base = g_getenv("UNARCHIVE_TEST_DIR");
    g_autofree char *template = base ? g_build_filename(base, "unarchive-test-XXXXXX", NULL) : g_strdup(pattern);
    root = g_mkdtemp(template);
    g_assert(root);
    test_names();
    test_plain();
    test_shared_root();
    test_unsafe();
    test_password();
    test_not_zip();
    printf("unarchive tests: %d checks, %d failures (%s)\n", checks, failures, root);
    return failures ? 1 : 0;
}
