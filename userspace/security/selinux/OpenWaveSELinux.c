#define _GNU_SOURCE
#include "OpenWaveSELinux.h"
#include <selinux/selinux.h>
#include <selinux/restorecon.h>
#include <selinux/label.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <linux/magic.h>
#include <unistd.h>

int openwave_selinux_restore(const char *path)
{
    if (is_selinux_enabled() <= 0) return 0;
    return selinux_restorecon(path, SELINUX_RESTORECON_RECURSE | SELINUX_RESTORECON_XDEV
        | SELINUX_RESTORECON_SET_SPECFILE_CTX | SELINUX_RESTORECON_ABORT_ON_ERROR
        | SELINUX_RESTORECON_IGNORE_NOENTRY | SELINUX_RESTORECON_SKIP_DIGEST);
}

int openwave_selinux_app_exec(void)
{
    if (is_selinux_enabled() <= 0) return 0;
    const char context[] = "system_u:system_r:openwave_app_t:s0";
    int fd = open("/proc/self/attr/exec", O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int okay = write(fd, context, sizeof(context)) == sizeof(context);
    close(fd);
    return okay ? 0 : -1;
}
