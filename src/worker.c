/* worker.c - runs jobs for the server.  Owner: Worker and limits.
 *   ./worker <server-host> <server-port> [K]
 * Every job: one thread, one child. The child is the leader of its own
 * process group, so kill(-pid, SIGKILL) takes the shell AND what it started.
 */
#include "common.h"
#include <poll.h>
#include <sys/wait.h>

enum { WHY_NONE, WHY_TIMEOUT, WHY_CANCEL };
typedef struct { char id[32]; pid_t pid; int why, used; } Slot;
typedef struct { int slot, timeout; char *cmd; } Task;

static Slot *slots;
static int K = 1, sfd, running;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

/* the only place that forks */
static void *run_job(void *arg)
{
    Task *t = arg;
    Slot *s = &slots[t->slot];
    int p[2], status = 0, done = 0, open_ = 1;
    char *out = NULL, buf[4096];
    size_t len = 0;

    if (pipe2(p, O_CLOEXEC) < 0) p[0] = p[1] = -1;   /* CLOEXEC: other jobs' children don't keep it */
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        dup2(p[1], 1);                                /* stdout and stderr -> pipe */
        dup2(p[1], 2);
        execl("/bin/sh", "sh", "-c", t->cmd, (char *)NULL);
        _exit(127);
    }
    if (pid > 0) setpgid(pid, pid);
    close(p[1]);

    pthread_mutex_lock(&mu);
    s->pid = pid;
    if (s->why == WHY_CANCEL && pid > 0) kill(-pid, SIGKILL);  /* cancel came before the pid */
    pthread_mutex_unlock(&mu);

    long long end = now_ms() + t->timeout * 1000LL;
    while (pid > 0 && (open_ || !done)) {
        struct pollfd pf = { p[0], POLLIN, 0 };
        if (open_ && poll(&pf, 1, 100) > 0) {         /* collect output */
            ssize_t n = read(p[0], buf, sizeof buf);
            if (n <= 0) open_ = 0;
            else { out = realloc(out, len + n); memcpy(out + len, buf, n); len += n; }
        } else if (!open_)
            usleep(5000);                             /* output closed: wait for the exit */
        if (!done && waitpid(pid, &status, WNOHANG) == pid) {  /* reap: no zombie */
            done = 1;
            kill(-pid, SIGKILL);                      /* leftovers of the group */
        }
        if (!done && now_ms() >= end) {               /* the timer fired */
            pthread_mutex_lock(&mu);
            s->why = WHY_TIMEOUT;
            pthread_mutex_unlock(&mu);
            kill(-pid, SIGKILL);
        }
    }
    close(p[0]);

    /* honest state: we remember WHY we killed it, waitpid alone cannot tell */
    char st[32];
    pthread_mutex_lock(&mu);
    if (pid < 0)                    strcpy(st, "KILLED SIGNAL 0");
    else if (s->why == WHY_TIMEOUT) strcpy(st, "KILLED TIMEOUT");
    else if (s->why == WHY_CANCEL)  strcpy(st, "CANCELLED");
    else if (WIFEXITED(status))     snprintf(st, sizeof st, "DONE %d", WEXITSTATUS(status));
    else                            snprintf(st, sizeof st, "KILLED SIGNAL %d", WTERMSIG(status));
    printf("worker: job %s %s\n", s->id, st);
    sendf(sfd, "REPORT %s %zu %s\n", s->id, len, st);   /* best effort if the server is gone */
    writeall(sfd, out, len);
    *s = (Slot){ 0 };
    running--;
    pthread_mutex_unlock(&mu);

    free(out); free(t->cmd); free(t);
    return NULL;
}

/* kill every job, wait (at most ~1.5 s) until they are reaped and reported, exit */
static void shutdown_all(void)
{
    pthread_mutex_lock(&mu);
    for (int i = 0; i < K; i++)
        if (slots[i].used && slots[i].pid > 0) kill(-slots[i].pid, SIGKILL); /* -> KILLED SIGNAL 9 */
    pthread_mutex_unlock(&mu);
    for (int tries = 0; tries < 30; tries++) {
        pthread_mutex_lock(&mu);
        int r = running;
        pthread_mutex_unlock(&mu);
        if (r == 0) break;
        usleep(50000);
    }
    printf("worker: exiting\n");
    fflush(stdout);
    _exit(0);         /* not exit(): main may hold the socket FILE's lock in getline */
}

static void *sigterm_thread(void *arg)
{
    sigset_t *set = arg;
    int sig;
    sigwait(set, &sig);
    printf("worker: SIGTERM\n");
    shutdown_all();
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: %s host port [K]\n", argv[0]); return 2; }
    if (argc > 3) K = atoi(argv[3]);
    if (K < 1) K = 1;
    slots = calloc(K, sizeof *slots);
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);

    /* SIGTERM is handled by one thread with sigwait; every thread blocks it */
    static sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    pthread_t st;
    pthread_create(&st, NULL, sigterm_thread, &set);

    if ((sfd = tcp_connect(argv[1], argv[2])) < 0) {
        fprintf(stderr, "worker: cannot connect to %s:%s\n", argv[1], argv[2]);
        return 3;
    }
    sendf(sfd, "HELLO %d\n", K);
    printf("worker: connected to %s:%s, K=%d\n", argv[1], argv[2], K);

    FILE *in = fdopen(dup(sfd), "r");
    fcntl(fileno(in), F_SETFD, FD_CLOEXEC);
    char *line = NULL, id[32];
    size_t cap = 0;
    int timeout, n;
    while (getline(&line, &cap, in) > 0) {
        line[strcspn(line, "\n")] = 0;
        pthread_mutex_lock(&mu);
        if (sscanf(line, "RUN %31s %d %n", id, &timeout, &n) >= 2) {
            int i = 0;
            while (i < K && slots[i].used) i++;
            if (i < K) {
                slots[i] = (Slot){ .used = 1 };
                snprintf(slots[i].id, sizeof slots[i].id, "%s", id);
                Task *t = malloc(sizeof *t);
                *t = (Task){ i, timeout, strdup(line + n) };
                pthread_t th;
                running++;
                printf("worker: job %s started: %s\n", id, t->cmd);
                pthread_create(&th, NULL, run_job, t);
                pthread_detach(th);
            }
        } else if (sscanf(line, "CANCEL %31s", id) == 1) {
            for (int i = 0; i < K; i++)
                if (slots[i].used && strcmp(slots[i].id, id) == 0) {
                    slots[i].why = WHY_CANCEL;
                    if (slots[i].pid > 0) kill(-slots[i].pid, SIGKILL);
                }
        }
        pthread_mutex_unlock(&mu);
    }
    printf("worker: server closed the connection\n");
    shutdown_all();
}
