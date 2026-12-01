#pragma once
#include <glib.h>

G_BEGIN_DECLS

typedef struct {
    void (*progress)(void *data, guint64 done, guint64 total);
    char *(*password)(void *data, gboolean retry);
    void *data;
} UnarchiveCallbacks;

typedef struct {
    char *folder;
    guint files;
    guint folders;
    guint skipped;
} UnarchiveResult;

gboolean unarchive_fd(int archive, int parent, const char *archive_name, const UnarchiveCallbacks *callbacks,
                      UnarchiveResult *result, GError **error);
char *unarchive_folder_name(const char *archive_name);
char **unarchive_entry_parts(const char *name, gboolean *directory);
void unarchive_result_clear(UnarchiveResult *result);

G_END_DECLS
