/* client.c - one request, one answer, exit.  Owner: Protocol and client.
 *   ./client <host> <port> submit "<command>" <timeout> [priority]
 *   ./client <host> <port> status|cancel|fetch <id>
 */
#include "common.h"

int main(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr, "usage: %s host port submit \"cmd\" timeout [prio] | status|cancel|fetch id\n", argv[0]);
        return 2;
    }
    int fd = tcp_connect(argv[1], argv[2]);
    if (fd < 0) {
        fprintf(stderr, "client: cannot connect to %s:%s\n", argv[1], argv[2]);
        return 3;
    }
    const char *verb = argv[3];
    int ok;
    if (strcmp(verb, "submit") == 0) {
        int timeout = argc > 5 ? atoi(argv[5]) : 0, prio = argc > 6 ? atoi(argv[6]) : 0;
        if (timeout < 1 || prio < 0 || prio > 9 || strchr(argv[4], '\n')) {
            fprintf(stderr, "client: timeout must be >= 1, priority 0-9, command one line\n");
            return 2;
        }
        ok = sendf(fd, "submit %d %d %s\n", timeout, prio, argv[4]);
    } else if (!strcmp(verb, "status") || !strcmp(verb, "cancel") || !strcmp(verb, "fetch")) {
        ok = sendf(fd, "%s %s\n", verb, argv[4]);
    } else {
        fprintf(stderr, "client: unknown verb %s\n", verb);
        return 2;
    }

    /* answer: "<exit code> <stream> <length>\n" then exactly <length> bytes */
    FILE *in = fdopen(fd, "r");
    int code, stream;
    size_t len;
    if (ok < 0 || fscanf(in, "%d %d %zu", &code, &stream, &len) != 3 || fgetc(in) != '\n') {
        fprintf(stderr, "client: the server closed the connection\n");
        return 4;
    }
    char buf[4096];
    while (len > 0) {                              /* one read is not one write: loop */
        size_t n = fread(buf, 1, len < sizeof buf ? len : sizeof buf, in);
        if (n == 0) { fprintf(stderr, "client: answer cut short\n"); return 4; }
        fwrite(buf, 1, n, stream == 2 ? stderr : stdout);
        len -= n;
    }
    fclose(in);
    return code;
}
