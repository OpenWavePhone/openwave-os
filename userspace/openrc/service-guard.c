#define _GNU_SOURCE
#include "../daemons/logger/include/openwave/logger.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define RESTART_LIMIT 5
#define RESTART_WINDOW 300

static int valid_name(const char *name)
{
    if (!name || !*name || strlen(name) > 64) return 0;
    for (const char *c = name; *c; ++c)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-' || *c == '_')) return 0;
    return 1;
}

static pid_t read_pid(const char *pidfile)
{
    char text[32] = "";
    int fd = open(pidfile, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return -1;
    ssize_t count = read(fd, text, sizeof text - 1);
    close(fd);
    if (count <= 0) return -1;
    text[count] = 0;
    char *end = NULL;
    long value = strtol(text, &end, 10);
    if (end == text || value < 2 || value > INT_MAX) return -1;
    return (pid_t)value;
}

static int exists(const char *directory, const char *service)
{
    char path[PATH_MAX];
    struct stat st;
    snprintf(path, sizeof path, "/run/openrc/%s/%s", directory, service);
    return !lstat(path, &st);
}

static void tail_lines(const char *path, char *out, size_t size)
{
    out[0] = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return;
    char buffer[2048];
    off_t end = lseek(fd, 0, SEEK_END);
    off_t start = end > (off_t)sizeof buffer - 1 ? end - (off_t)sizeof buffer + 1 : 0;
    ssize_t count = pread(fd, buffer, sizeof buffer - 1, start);
    close(fd);
    if (count <= 0) return;
    buffer[count] = 0;
    const char *lines[3] = {NULL, NULL, NULL};
    for (char *line = strtok(buffer, "\n"); line; line = strtok(NULL, "\n")) {
        if (!*line) continue;
        lines[0] = lines[1];
        lines[1] = lines[2];
        lines[2] = line;
    }
    size_t used = 0;
    for (int i = 0; i < 3; ++i) {
        if (!lines[i]) continue;
        int written = snprintf(out + used, size - used, "%s%s", used ? " | " : "", lines[i]);
        if (written < 0 || (size_t)written >= size - used) break;
        used += (size_t)written;
    }
    for (char *c = out; *c; ++c)
        if ((unsigned char)*c < 0x20) *c = ' ';
}

static int within_budget(const char *service)
{
    char path[PATH_MAX];
    snprintf(path, sizeof path, "/run/openwave/%s.guard", service);
    long long first = 0;
    int count = 0;
    FILE *state = fopen(path, "re");
    if (state) {
        if (fscanf(state, "%lld %d", &first, &count) != 2) first = 0, count = 0;
        fclose(state);
    }
    long long now = (long long)time(NULL);
    if (!first || now - first > RESTART_WINDOW) first = now, count = 0;
    ++count;
    char temporary[PATH_MAX];
    snprintf(temporary, sizeof temporary, "%s.%ld", path, (long)getpid());
    int fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd >= 0) {
        dprintf(fd, "%lld %d\n", first, count);
        close(fd);
        if (rename(temporary, path)) unlink(temporary);
    }
    return count <= RESTART_LIMIT;
}

static int run(const char *service, const char *action)
{
    pid_t child = fork();
    if (child < 0) return -1;
    if (!child) {
        char *const argv[] = {"/sbin/rc-service", (char *)service, (char *)action, NULL};
        char *const envp[] = {"PATH=/usr/sbin:/usr/bin:/sbin:/bin", NULL};
        execve(argv[0], argv, envp);
        _exit(127);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}

int main(int argc, char **argv)
{
    if (argc != 4 || !valid_name(argv[1]) || argv[2][0] != '/' || argv[3][0] != '/') {
        fprintf(stderr, "usage: openwave-service-guard SERVICE PIDFILE ERROR_LOG\n");
        return 2;
    }
    const char *service = argv[1], *pidfile = argv[2], *errors = argv[3];
    pid_t pid = read_pid(pidfile);
    if (pid < 0) {
        fprintf(stderr, "openwave-service-guard: %s has no valid pidfile %s\n", service, pidfile);
        return 1;
    }
    int watch = (int)syscall(SYS_pidfd_open, pid, 0);
    if (watch < 0) {
        fprintf(stderr, "openwave-service-guard: cannot watch %s pid %ld: %s\n", service, (long)pid, strerror(errno));
        return 1;
    }
    pid_t guard = fork();
    if (guard < 0) return 1;
    if (guard) return 0;
    setsid();
    signal(SIGHUP, SIG_IGN);
    int null = open("/dev/null", O_RDWR | O_CLOEXEC);
    if (null >= 0) {
        dup2(null, STDIN_FILENO);
        dup2(null, STDOUT_FILENO);
        dup2(null, STDERR_FILENO);
        if (null > STDERR_FILENO) close(null);
    }
    struct pollfd wait_for = {.fd = watch, .events = POLLIN};
    while (poll(&wait_for, 1, -1) < 0 && errno == EINTR) {}
    close(watch);
    sleep(1);
    if (read_pid(pidfile) != pid || exists("stopping", service) || exists("starting", service) || !exists("started", service))
        return 0;
    char pid_text[16], last[700], message[900];
    snprintf(pid_text, sizeof pid_text, "%ld", (long)pid);
    tail_lines(errors, last, sizeof last);
    if (!within_budget(service)) {
        snprintf(message, sizeof message, "%s exited again; it failed %d times within %d s, so it is not restarted. Last error: %s",
                 service, RESTART_LIMIT, RESTART_WINDOW, *last ? last : "none");
        openwave_log(OPENWAVE_LOG_CRITICAL, "service.abandoned", message, "STAGE", service, "STATUS", "abandoned",
                     "PROCESS", pid_text, NULL);
        return 1;
    }
    snprintf(message, sizeof message, "%s exited unexpectedly and is being restarted. Last error: %s", service, *last ? last : "none");
    openwave_log(OPENWAVE_LOG_ERROR, "service.exited", message, "STAGE", service, "STATUS", "restarting", "PROCESS", pid_text, NULL);
    run(service, "zap");
    int status = run(service, "start");
    pid_t restarted = read_pid(pidfile);
    char restarted_text[16];
    snprintf(restarted_text, sizeof restarted_text, "%ld", (long)restarted);
    if (!status && restarted > 0)
        openwave_log(OPENWAVE_LOG_NOTICE, "service.restarted", "The service was restarted", "STAGE", service, "STATUS", "restarted",
                     "PROCESS", restarted_text, NULL);
    else
        openwave_log(OPENWAVE_LOG_ERROR, "service.restart.failed", "The service could not be restarted", "STAGE", service,
                     "STATUS", "failed", NULL);
    return status ? 1 : 0;
}
