/* file-labels.c: asks libselinux which label a file_contexts file gives to paths, and compares it with lists.
   A line of a list is "KIND TYPE PATH", and the kind is file, folder, link or device.
   The library is opened by hand, so this builds without the headers of libselinux. */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

struct option { int type; const char *value; };
enum { CONTEXTS_OF_FILES = 0, OPTION_PATH = 3 };

static void *(*label_open)(unsigned int, const struct option *, unsigned int);
static int (*label_lookup)(void *, char **, const char *, int);
static void (*label_close)(void *);
static void (*free_context)(char *);

static int load_library(void)
{
    void *library = dlopen("libselinux.so.1", RTLD_NOW);
    if (!library) { fprintf(stderr, "%s\n", dlerror()); return 0; }
    *(void **)&label_open = dlsym(library, "selabel_open");
    *(void **)&label_lookup = dlsym(library, "selabel_lookup_raw");
    *(void **)&label_close = dlsym(library, "selabel_close");
    *(void **)&free_context = dlsym(library, "freecon");
    return label_open && label_lookup && label_close && free_context;
}

static int mode_of(const char *kind)
{
    if (!strcmp(kind, "file")) return S_IFREG;
    if (!strcmp(kind, "folder")) return S_IFDIR;
    if (!strcmp(kind, "link")) return S_IFLNK;
    if (!strcmp(kind, "device")) return S_IFCHR;
    return 0;
}

/* Returns how many paths of the list have another label, or -1 if the list can't be used. */
static int compare(void *labels, const char *list, int *checked)
{
    char line[1024], kind[16], type[128], path[512], more[2], expected[192];
    int wrong = 0, number = 0;
    FILE *file = fopen(list, "r");
    if (!file) { perror(list); return -1; }
    while (fgets(line, sizeof(line), file)) {
        ++number;
        if (line[0] == '#' || line[0] == '\n') continue;
        if (sscanf(line, "%15s %127s %511s %1s", kind, type, path, more) != 3 || !mode_of(kind)) {
            fprintf(stderr, "%s:%d: expected KIND TYPE PATH\n", list, number);
            fclose(file);
            return -1;
        }
        char *context = NULL;
        snprintf(expected, sizeof(expected), "system_u:object_r:%s:s0", type);
        if (label_lookup(labels, &context, path, mode_of(kind)) || strcmp(context, expected)) {
            fprintf(stderr, "%s:%d: %s has the label %s instead of %s\n", list, number, path, context ? context : "(none)", expected);
            ++wrong;
        }
        free_context(context);
        ++*checked;
    }
    fclose(file);
    return wrong;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "Usage: file-labels FILE_CONTEXTS LIST...\n"); return 2; }
    if (!load_library()) return 1;
    const struct option path = {OPTION_PATH, argv[1]};
    void *labels = label_open(CONTEXTS_OF_FILES, &path, 1);
    if (!labels) { perror(argv[1]); return 1; }
    int failed = 0, checked = 0;
    for (int i = 2; i < argc; ++i)
        if (compare(labels, argv[i], &checked)) failed = 1;
    label_close(labels);
    if (!failed) printf("%d paths have the right label\n", checked);
    return failed || !checked;
}
