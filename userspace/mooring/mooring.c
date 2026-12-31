/*
 * Mooring ties the kernel's devices to /dev, for kernels without devtmpfs.
 *
 * Android's kernels are built without devtmpfs, so nothing fills /dev there. The kernel still lists every device
 * in /sys/dev/char and /sys/dev/block with its name and number, and it announces new ones over a netlink socket.
 * That is enough to make the device files ourselves.
 *
 *   as the first program (init=...)   fills /dev and becomes the real init, systemd
 *   mooring watch                     adds and removes devices for as long as the system runs
 *   mooring list                      shows what would be made, and changes nothing
 *
 * Where the kernel has devtmpfs, /dev is left alone.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/magic.h>
#include <linux/netlink.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/sysmacros.h>
#include <sys/un.h>
#include <unistd.h>
#ifdef MOORING_SELINUX
#include <selinux/label.h>
#include <selinux/selinux.h>
#endif

#define REAL_INIT "/usr/lib/systemd/systemd"

struct device {
    char name[PATH_MAX];
    unsigned major, minor;
    bool has_number, block;
    mode_t mode;
    uid_t uid;
    gid_t gid;
};

/* The tests use folders of their own. */
static const char *sys_folder = "/sys", *dev_folder = "/dev";
static bool to_kernel_log;

static void say(int level, const char *format, ...) {
    char text[1024];
    va_list values;

    va_start(values, format);
    vsnprintf(text, sizeof text, format, values);
    va_end(values);
    if (to_kernel_log) {
        int log = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
        if (log >= 0) {
            dprintf(log, "<%d>mooring: %s\n", level, text);
            close(log);
            return;
        }
    }
    fprintf(stderr, "<%d>%s\n", level, text);
}

/* A name comes from a driver. It has to stay inside /dev. */
static bool name_is_safe(const char *name) {
    if (!*name || *name == '/')
        return false;
    for (const char *part = name; part; part = strchr(part, '/') ? strchr(part, '/') + 1 : NULL) {
        size_t length = strcspn(part, "/");
        if (!length || (length == 1 && part[0] == '.') || (length == 2 && part[0] == '.' && part[1] == '.'))
            return false;
    }
    return true;
}

/* One line of a uevent file or message, such as DEVNAME=input/event0. */
static void take_line(struct device *device, const char *line) {
    if (!strncmp(line, "DEVNAME=", 8))
        snprintf(device->name, sizeof device->name, "%s", line + 8);
    else if (!strncmp(line, "MAJOR=", 6)) {
        device->major = strtoul(line + 6, NULL, 10);
        device->has_number = true;
    } else if (!strncmp(line, "MINOR=", 6))
        device->minor = strtoul(line + 6, NULL, 10);
    else if (!strncmp(line, "DEVMODE=", 8))
        device->mode = strtoul(line + 8, NULL, 8) & 07777;
    else if (!strncmp(line, "DEVUID=", 7))
        device->uid = strtoul(line + 7, NULL, 10);
    else if (!strncmp(line, "DEVGID=", 7))
        device->gid = strtoul(line + 7, NULL, 10);
}

static struct device new_device(bool block) {
    return (struct device) { .mode = 0600, .block = block }; /* what devtmpfs uses when the driver has no wish */
}

static int make_parents(const char *path) {
    char part[PATH_MAX];

    snprintf(part, sizeof part, "%s", path);
    for (char *slash = strchr(part + strlen(dev_folder) + 1, '/'); slash; slash = strchr(slash + 1, '/')) {
        *slash = 0;
        if (mkdir(part, 0755) < 0 && errno != EEXIST)
            return -1;
        *slash = '/';
    }
    return 0;
}

#ifdef MOORING_SELINUX
static struct selabel_handle *labels;

static void choose_label(const char *path, mode_t type) {
    char *context = NULL;

    if (labels && !selabel_lookup(labels, &context, path, type)) {
        if (setfscreatecon(context) < 0)
            say(4, "%s: cannot choose the label %s: %m", path, context);
        freecon(context);
    }
}

static void default_label(void) {
    if (labels)
        setfscreatecon(NULL);
}
#else
static void choose_label(const char *path, mode_t type) { (void) path, (void) type; }
static void default_label(void) { }
#endif

static bool path_of(const struct device *device, char path[PATH_MAX]) {
    return name_is_safe(device->name) && snprintf(path, PATH_MAX, "%s/%s", dev_folder, device->name) < PATH_MAX;
}

/* Returns 1 for a new device file, 0 if it was there already, and -1 if it could not be made. */
static int add(const struct device *device) {
    mode_t type = device->block ? S_IFBLK : S_IFCHR;
    dev_t number = makedev(device->major, device->minor);
    char path[PATH_MAX];
    struct stat now;

    if (!path_of(device, path)) {
        say(4, "refusing the name \"%s\"", device->name);
        return -1;
    }
    if (!lstat(path, &now)) {
        if ((now.st_mode & S_IFMT) == type && now.st_rdev == number)
            return 0; /* udev may have changed its owner and mode, and that stays */
        if (S_ISDIR(now.st_mode) || unlink(path) < 0) {
            say(3, "%s is in the way", path);
            return -1;
        }
    }
    if (make_parents(path) < 0) {
        say(3, "cannot make the folder of %s: %m", path);
        return -1;
    }
    choose_label(path, type);
    int made = mknod(path, type | 0600, number), why = errno;
    default_label();
    if (made < 0) {
        errno = why;
        say(3, "cannot make %s: %m", path);
        return -1;
    }
    /* The owner first, so that the file is never open to the wrong user. chmod also ignores the umask. */
    if (((device->uid || device->gid) && lchown(path, device->uid, device->gid) < 0) || chmod(path, device->mode) < 0)
        say(4, "cannot set the owner and mode of %s: %m", path);
    return 1;
}

static void drop(const struct device *device) {
    char path[PATH_MAX];
    struct stat now;

    /* The name may belong to another device by now. */
    if (!path_of(device, path) || lstat(path, &now) < 0 || now.st_rdev != makedev(device->major, device->minor) ||
        (now.st_mode & S_IFMT) != (device->block ? S_IFBLK : S_IFCHR))
        return;
    if (unlink(path) < 0)
        say(4, "cannot remove %s: %m", path);
    for (char *slash; (slash = strrchr(path, '/')) && slash > path + strlen(dev_folder);) {
        *slash = 0;
        if (rmdir(path) < 0)
            break;
    }
}

static bool read_device(const char *folder, const char *number, struct device *device) {
    char path[PATH_MAX], line[PATH_MAX + 32];

    snprintf(path, sizeof path, "%s/%s/uevent", folder, number);
    FILE *file = fopen(path, "re");
    if (!file)
        return false; /* the device has just gone */
    while (fgets(line, sizeof line, file)) {
        line[strcspn(line, "\n")] = 0;
        take_line(device, line);
    }
    fclose(file);
    return device->has_number && *device->name;
}

static void show(const struct device *device) {
    printf("%c %04o %u:%u %u:%u %s\n", device->block ? 'b' : 'c', (unsigned) device->mode, device->uid, device->gid,
           device->major, device->minor, device->name);
}

/* Goes through every device the kernel has now. Returns how many files are new, or -1 without /sys/dev. */
static int scan(bool only_show, int *failed) {
    static const char *const kinds[] = { "char", "block" };
    int made = 0;

    for (int kind = 0; kind < 2; kind++) {
        char folder[PATH_MAX];
        snprintf(folder, sizeof folder, "%s/dev/%s", sys_folder, kinds[kind]);
        DIR *numbers = opendir(folder);
        if (!numbers) {
            say(3, "cannot read %s: %m", folder);
            return -1;
        }
        for (struct dirent *entry; (entry = readdir(numbers));) {
            struct device device = new_device(kind == 1);
            if (entry->d_name[0] == '.' || !read_device(folder, entry->d_name, &device))
                continue;
            if (only_show) {
                show(&device);
                continue;
            }
            int result = add(&device);
            made += result > 0;
            if (failed)
                *failed += result < 0;
        }
        closedir(numbers);
    }
    return made;
}

static bool kernel_fills_dev(void) {
    /* devtmpfs says it is a tmpfs, so its name in the list of mounts decides. */
    char line[PATH_MAX * 2];
    bool found = false;
    FILE *mounts = fopen("/proc/self/mountinfo", "re");

    if (!mounts)
        return false;
    while (fgets(line, sizeof line, mounts)) {
        char where[PATH_MAX], type[64];
        const char *rest = strstr(line, " - ");
        if (rest && sscanf(line, "%*s %*s %*s %*s %4095s", where) == 1 && sscanf(rest, " - %63s", type) == 1 &&
            !strcmp(where, "/dev"))
            found = !strcmp(type, "devtmpfs"); /* the last one is on top */
    }
    fclose(mounts);
    return found;
}

static bool mount_if_missing(const char *what, const char *where, long magic, unsigned long flags, const char *options) {
    struct statfs now;

    if (!statfs(where, &now) && now.f_type == magic)
        return true;
    if (!mount(what, where, what, flags, options))
        return true;
    say(3, "cannot mount %s: %m", where);
    return false;
}

/*
 * systemd starts before udev, and listens to it only if /dev is a devtmpfs or udev's control socket is there. The
 * socket is a mark here and nobody answers on it: systemd puts udev's own in its place a moment later.
 */
static void leave_mark_for_udev(const char *run_folder) {
    char path[PATH_MAX];

    snprintf(path, sizeof path, "%s/udev", run_folder);
    if (mkdir(path, 0755) < 0 && errno != EEXIST) {
        say(3, "cannot make %s: %m", path);
        return;
    }
    snprintf(path, sizeof path, "%s/udev/control", run_folder);
    if (mknod(path, S_IFSOCK | 0600, 0) < 0 && errno != EEXIST)
        say(3, "cannot make %s: %m", path);
}

static int start_init(char **arguments) {
    to_kernel_log = true;
    umask(0022);
    bool ready = mount_if_missing("proc", "/proc", PROC_SUPER_MAGIC, MS_NOSUID | MS_NOEXEC | MS_NODEV, NULL) &&
                 mount_if_missing("sysfs", "/sys", SYSFS_MAGIC, MS_NOSUID | MS_NOEXEC | MS_NODEV, NULL);
    if (ready && !kernel_fills_dev()) {
        /*
         * A ramfs and not a tmpfs, because SELinux labels a file system by its kind: tmpfs is for /run and others,
         * and nothing else here uses ramfs. systemd leaves /dev as it is when something is mounted there.
         */
        if (mount("mooring", "/dev", "ramfs", MS_NOSUID | MS_STRICTATIME, "mode=0755") < 0)
            say(3, "cannot mount /dev: %m");
        else {
            int failed = 0, made = scan(false, &failed);
            say(failed || made < 0 ? 4 : 6, "/dev has %d devices, %d could not be added", made < 0 ? 0 : made, failed);
            /* The options are systemd's own for /run. It keeps what is mounted there. */
            if (mount_if_missing("tmpfs", "/run", TMPFS_MAGIC, MS_NOSUID | MS_NODEV | MS_STRICTATIME,
                                 "mode=0755,size=20%,nr_inodes=800k"))
                leave_mark_for_udev("/run");
            /* The kernel could not open the console for us, because there was none yet. */
            int console = open("/dev/console", O_RDWR | O_NOCTTY);
            if (console >= 0) {
                for (int handle = 0; handle < 3; handle++)
                    if (console != handle)
                        dup2(console, handle);
                if (console > 2)
                    close(console);
            }
        }
    }
    /* systemd is started in any case: it can say more about what is wrong than we can. */
    arguments[0] = (char *) REAL_INIT;
    execv(REAL_INIT, arguments);
    say(2, "cannot start " REAL_INIT ": %m");
    return 1;
}

static void tell_systemd(const char *message) {
    const char *path = getenv("NOTIFY_SOCKET");
    struct sockaddr_un address = { .sun_family = AF_UNIX };

    if (!path || strlen(path) >= sizeof address.sun_path)
        return;
    strcpy(address.sun_path, path);
    if (*path == '@')
        address.sun_path[0] = 0;
    int handle = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (handle < 0)
        return;
    if (sendto(handle, message, strlen(message), MSG_NOSIGNAL, (struct sockaddr *) &address,
               offsetof(struct sockaddr_un, sun_path) + strlen(path)) < 0)
        say(4, "cannot reach systemd: %m");
    close(handle);
}

/*
 * udev hears about a new device at the same time as we do, and may look for the file before it is there. So once
 * the file exists the device is announced again. We see that announcement too, and find nothing left to do.
 */
static void announce_again(const char *device_path) {
    char path[PATH_MAX];

    if (strstr(device_path, "..") || snprintf(path, sizeof path, "%s%s/uevent", sys_folder, device_path) >= PATH_MAX)
        return;
    int file = open(path, O_WRONLY | O_CLOEXEC | O_NOFOLLOW);
    if (file < 0)
        return;
    if (write(file, "add", 3) < 0 && errno != ENODEV)
        say(4, "cannot announce %s: %m", device_path);
    close(file);
}

static void take_message(char *message, size_t length) {
    const char *action = "", *device_path = "";
    struct device device = new_device(false);

    message[length] = 0;
    if (!strchr(message, '@')) /* the first line is ACTION@PATH; udev's own messages look different */
        return;
    for (char *line = message; line < message + length; line += strlen(line) + 1) {
        if (!strncmp(line, "ACTION=", 7))
            action = line + 7;
        else if (!strncmp(line, "DEVPATH=", 8))
            device_path = line + 8;
        else if (!strcmp(line, "SUBSYSTEM=block"))
            device.block = true;
        else
            take_line(&device, line);
    }
    if (!device.has_number || !*device.name)
        return;
    if (!strcmp(action, "remove"))
        drop(&device);
    else if (add(&device) > 0)
        announce_again(device_path);
}

static int watch(void) {
    if (kernel_fills_dev()) {
        say(6, "the kernel looks after /dev itself");
        tell_systemd("READY=1");
        return 0;
    }
#ifdef MOORING_SELINUX
    if (is_selinux_enabled() > 0 && !(labels = selabel_open(SELABEL_CTX_FILE, NULL, 0)))
        say(4, "cannot read the SELinux labels: %m");
#endif
    umask(0022);
    int handle = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT), size = 16 << 20, on = 1;
    struct sockaddr_nl address = { .nl_family = AF_NETLINK, .nl_groups = 1 }; /* group 1 is the kernel, 2 is udev */
    if (handle < 0 || bind(handle, (struct sockaddr *) &address, sizeof address) < 0 ||
        setsockopt(handle, SOL_SOCKET, SO_PASSCRED, &on, sizeof on) < 0) {
        say(3, "cannot listen for devices: %m");
        return 1;
    }
    if (setsockopt(handle, SOL_SOCKET, SO_RCVBUFFORCE, &size, sizeof size) < 0)
        setsockopt(handle, SOL_SOCKET, SO_RCVBUF, &size, sizeof size);

    /* Listening came first, so nothing that appears during this is missed. */
    int failed = 0, made = scan(false, &failed);
    if (made < 0)
        return 1;
    say(6, "%d devices added since the start", made);
    tell_systemd("READY=1");

    for (;;) {
        static char message[16384];
        char control[CMSG_SPACE(sizeof(struct ucred))];
        struct sockaddr_nl from;
        struct iovec place = { message, sizeof message - 1 };
        struct msghdr header = { &from, sizeof from, &place, 1, control, sizeof control, 0 };
        ssize_t length = recvmsg(handle, &header, 0);
        if (length < 0) {
            if (errno == ENOBUFS) { /* too many at once, and some are lost */
                say(4, "missed some devices, looking at all of them again");
                scan(false, NULL);
            } else if (errno != EINTR) {
                say(3, "cannot listen for devices any more: %m");
                return 1;
            }
            continue;
        }
        struct cmsghdr *extra = CMSG_FIRSTHDR(&header);
        if (from.nl_pid || (header.msg_flags & MSG_TRUNC) || !extra || extra->cmsg_type != SCM_CREDENTIALS)
            continue; /* only the kernel itself may name devices */
        struct ucred sender;
        memcpy(&sender, CMSG_DATA(extra), sizeof sender);
        if (!sender.uid && !sender.pid)
            take_message(message, length);
    }
}

int main(int count, char **arguments) {
    const char *order = count > 1 ? arguments[1] : "";

#ifdef MOORING_TEST
    if (getenv("MOORING_SYS"))
        sys_folder = getenv("MOORING_SYS");
    if (getenv("MOORING_DEV"))
        dev_folder = getenv("MOORING_DEV");
    if (!strcmp(order, "fill"))
        return scan(false, NULL) < 0;
    if (!strcmp(order, "mark") && count > 2) {
        leave_mark_for_udev(arguments[2]);
        return 0;
    }
    if (!strcmp(order, "message")) { /* reads one message from the standard input */
        char message[16384];
        size_t length = fread(message, 1, sizeof message - 1, stdin);
        take_message(message, length);
        return 0;
    }
#endif
    if (getpid() == 1) /* the kernel's words are for systemd */
        return start_init(arguments);
    if (!strcmp(order, "watch"))
        return watch();
    if (!strcmp(order, "list"))
        return scan(true, NULL) < 0;
    fprintf(stderr, "Usage: %s watch | list\nAs the first program (init=), it fills /dev and starts systemd.\n", arguments[0]);
    return 2;
}
