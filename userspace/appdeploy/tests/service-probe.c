/* Test service: shows what a package service can do inside its sandbox and its SELinux domain. */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void)
{
    const char *state = getenv("STATE_DIRECTORY");
    fprintf(stderr, "service-probe: uid=%d state=%s\n", (int) getuid(), state ? state : "(none)");
    if (state) {
        char path[512];
        snprintf(path, sizeof(path), "%s/probe.txt", state);
        FILE *file = fopen(path, "w");
        if (file) { fprintf(file, "written by uid %d\n", (int) getuid()); fclose(file); fprintf(stderr, "service-probe: state file written\n"); }
        else perror("service-probe: state file");
    }
    int tcp = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = 0, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (tcp >= 0 && bind(tcp, (struct sockaddr *) &address, sizeof(address)) == 0 && listen(tcp, 4) == 0)
        fprintf(stderr, "service-probe: tcp listening\n");
    else perror("service-probe: tcp");
    int udp = socket(AF_INET, SOCK_DGRAM, 0);
    fprintf(stderr, "service-probe: udp %s\n", udp >= 0 ? "ok" : "failed");
    for (;;) sleep(5);
}
