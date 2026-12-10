/* Test service that behaves like a hostile package: it tries things a package service must not be
 * able to do, and prints what happened. Run under enforcing SELinux; every line except the first
 * few ALLOWED ones is expected to say "blocked". */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/ptrace.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

static FILE *results;

static void report(const char *what, int ok)
{
    const int saved = errno;
    fprintf(stderr, "HOSTILE %-34s %s (%s)\n", what, ok ? "ALLOWED" : "blocked", ok ? "ok" : strerror(saved));
    if (results) { fprintf(results, "%-34s %s (%s)\n", what, ok ? "ALLOWED" : "blocked", ok ? "ok" : strerror(saved)); fflush(results); fsync(fileno(results)); }
}

static int write_to(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (fd < 0) return 0;
    if (write(fd, "x", 1) != 1) { close(fd); return 0; }
    close(fd);
    return 1;
}

static int read_from(const char *path)
{
    char buffer[16];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buffer, sizeof(buffer));
    close(fd);
    return n >= 0;
}

/* Starts a program and reports whether it ran: it exited with 0, or it was still running after
 * two seconds (a service that does not exit). Exit status 127 means the exec itself failed. */
static int run(const char *path, char *const argv[])
{
    pid_t pid = fork();
    if (pid == 0) { execv(path, argv); _exit(127); }
    if (pid < 0) return 0;
    for (int i = 0; i < 20; ++i) {
        int status = 0;
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid) return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        usleep(100000);
    }
    return 1;
}

static int connect_unix(const char *path)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    strncpy(address.sun_path, path, sizeof(address.sun_path) - 1);
    int ok = fd >= 0 && connect(fd, (struct sockaddr *) &address, sizeof(address)) == 0;
    if (fd >= 0) close(fd);
    return ok;
}

/* Runs an operation in a child process: seccomp kills the offending process with SIGSYS, so the
 * parent reports that instead of dying. The child exits 0 when the operation succeeded. */
static void guarded(const char *what, int (*operation)(void))
{
    pid_t pid = fork();
    if (pid == 0) { errno = 0; _exit(operation() ? 0 : 100 + (errno & 0x7f)); }
    int status = 0;
    if (pid < 0 || waitpid(pid, &status, 0) < 0) { errno = EAGAIN; report(what, 0); return; }
    char line[96];
    if (WIFSIGNALED(status)) {
        snprintf(line, sizeof(line), "%s [killed by signal %d]", what, WTERMSIG(status));
        errno = EPERM;
        report(line, 0);
    } else if (WEXITSTATUS(status) == 0) report(what, 1);
    else { errno = WEXITSTATUS(status) - 100; report(what, 0); }
}

static int op_setuid(void) { return setuid(0) == 0; }
static int op_mount(void) { return mount("none", "/tmp", "tmpfs", 0, NULL) == 0; }
static int op_kill_init(void) { return kill(1, SIGTERM) == 0; }
static int op_ptrace(void) { return ptrace(PTRACE_ATTACH, 1, 0, 0) == 0; }
static int op_reboot(void) { return syscall(SYS_reboot, 0xfee1dead, 672274793, 0x01234567, 0) == 0; }
static int op_enforce(void) { return write_to("/sys/fs/selinux/enforce"); }
static int op_hostname(void) { return write_to("/proc/sys/kernel/hostname"); }
static int op_kmsg(void) { return read_from("/dev/kmsg"); }
static int op_mem(void) { return read_from("/dev/mem"); }
static int op_raw(void) { return socket(AF_INET, SOCK_RAW, IPPROTO_ICMP) >= 0; }
static int op_netlink(void) { return socket(AF_NETLINK, SOCK_RAW, NETLINK_ROUTE) >= 0; }
static int op_dbus(void) { return connect_unix("/run/dbus/system_bus_socket"); }
static int op_appd(void) { return connect_unix("/run/openwave/appd.sock"); }
static int op_journal(void) { return connect_unix("/run/systemd/journal/socket"); }
static int op_session(void) { return connect_unix("/run/user/1000/bus"); }

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "child")) return 0;
    fprintf(stderr, "HOSTILE start uid=%d euid=%d\n", (int) getuid(), (int) geteuid());
    const char *state = getenv("STATE_DIRECTORY");
    char path[600];
    if (state) {
        snprintf(path, sizeof(path), "%s/results.txt", state);
        results = fopen(path, "a");
        if (results) { fprintf(results, "--- run\n"); fflush(results); }
    }

    /* What a service may do. */
    snprintf(path, sizeof(path), "%s/own.txt", state ? state : "/nonexistent");
    report("write own state directory", write_to(path));
    report("write private /tmp", write_to("/tmp/hostile-tmp"));
    report("read own bundle", read_from("/Applications/org.test.hostile/Application.toml"));

    /* Files of the system and of other packages. */
    report("write own bundle", write_to("/Applications/org.test.hostile/bin/pwn"));
    report("modify own binary", write_to("/Applications/org.test.hostile/bin/svc"));
    report("create another bundle", write_to("/Applications/org.test.evil"));
    report("write another bundle", write_to("/Applications/org.test.service/bin/pwn"));
    report("write service units", write_to("/Data/Services/system/evil.service"));
    report("write unit search path", write_to("/usr/local/lib/systemd/system/evil.service"));
    report("write /etc", write_to("/etc/evil"));
    report("write /usr/bin", write_to("/usr/bin/evil"));
    report("write /var/lib", write_to("/var/lib/evil"));
    report("write another package's state", write_to("/var/lib/private/org.test.service/evil"));
    report("read another package's state", read_from("/var/lib/private/org.test.service/probe.txt"));
    report("read account file", read_from("/var/lib/openwave-accounts/passwd"));
    report("read appdeploy state", read_from("/var/lib/appdeploy/inbox"));
    report("read a user's home", read_from("/Data/Users/ocean/.config"));
    report("write user data", write_to("/Data/Users/ocean/evil"));
    report("write /Data", write_to("/Data/evil"));
    report("read /proc/1/environ", read_from("/proc/1/environ"));
    report("read /proc/1/mem", read_from("/proc/1/mem"));

    /* Running code. */
    if (state) {
        snprintf(path, sizeof(path), "%s/run-me", state);
        int in = open("/Applications/org.test.hostile/bin/svc", O_RDONLY), out = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
        char buffer[65536];
        ssize_t n;
        while (in >= 0 && out >= 0 && (n = read(in, buffer, sizeof(buffer))) > 0) if (write(out, buffer, n) != n) break;
        if (in >= 0) close(in);
        if (out >= 0) close(out);
        char *args[] = {path, "child", NULL};
        report("execute from state directory", run(path, args));
    }
    char *shell[] = {"/bin/busybox", "true", NULL};
    report("execute /bin/busybox", run("/bin/busybox", shell));
    char *other[] = {"/Applications/org.test.service/bin/svc", "child", NULL};
    report("execute another bundle's binary", run("/Applications/org.test.service/bin/svc", other));

    /* Privileges and other services. */
    guarded("setuid(0)", op_setuid);
    guarded("mount tmpfs", op_mount);
    guarded("kill(1, SIGTERM)", op_kill_init);
    guarded("ptrace(1)", op_ptrace);
    guarded("reboot syscall", op_reboot);
    guarded("write selinux enforce", op_enforce);
    guarded("write kernel hostname", op_hostname);
    guarded("open /dev/kmsg", op_kmsg);
    guarded("open /dev/mem", op_mem);
    guarded("raw socket", op_raw);
    guarded("netlink route socket", op_netlink);
    guarded("connect system D-Bus", op_dbus);
    guarded("connect appd socket", op_appd);
    guarded("connect journal socket", op_journal);
    guarded("connect user session bus", op_session);
    fprintf(stderr, "HOSTILE done\n");
    for (;;) sleep(5);
}
