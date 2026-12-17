/* server.c - accepts clients and workers on one port, one thread each.
 * Owner: Scheduler and policy (dispatch, policy) + Protocol (the answers).
 * Policy: priority with aging. A QUEUED job's effective priority is
 *   prio + seconds_waited / AGING
 * The highest one runs next; on a tie the oldest (smallest id) wins.
 * So a priority-0 job that waited 45 s counts as priority 9: no starvation.
 */
#include "jobs.h"
#include <sys/stat.h>

#define AGING 5          /* every 5 s of waiting adds +1 priority */
#define MAXW  64

typedef struct { int fd, free, alive; } Worker;
static Worker workers[MAXW];
static int nworkers, lfd;

/* answer a client: header, then the text */
static void reply(int fd, int code, int stream, const char *fmt, ...)
{
    char text[8192];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    sendf(fd, "%d %d %d\n", code, stream, n);
    writeall(fd, text, n);
}

/* the policy: fill every free slot with the best QUEUED job. Caller holds mu. */
static void dispatch(void)
{
    for (int w = 0; w < nworkers; w++)
        while (workers[w].alive && workers[w].free > 0) {
            int best = -1;
            double bv = -1, now = time(NULL);
            for (int i = 0; i < njobs; i++)
                if (strcmp(jobs[i].st, "QUEUED") == 0) {
                    double v = jobs[i].prio + (now - jobs[i].since) / AGING;
                    if (v > bv) { bv = v; best = i; }   /* '>' keeps the oldest on ties */
                }
            if (best < 0) return;
            if (job_change("STATE %s-%d RUNNING", TEAM, best + 1) < 0) return;
            jobs[best].worker = w;
            workers[w].free--;
            sendf(workers[w].fd, "RUN %s-%d %d %s\n", TEAM, best + 1, jobs[best].timeout, jobs[best].cmd);
            printf("server: job %s-%d sent to worker %d (prio %d, effective %.1f)\n",
                   TEAM, best + 1, w, jobs[best].prio, bv);
        }
}

static void client_request(int fd, char *line)
{
    char verb[16] = "", id[64] = "";
    int t, p, m = 0;
    sscanf(line, "%15s %63s", verb, id);
    pthread_mutex_lock(&mu);
    int i = job_find(id);

    if (strcmp(verb, "submit") == 0) {
        if (sscanf(line + 7, "%d %d %n", &t, &p, &m) < 2 || t < 1 || p < 0 || p > 9)
            reply(fd, 2, 2, "bad submit\n");
        else if (job_change("SUBMIT %s-%d %d %d %s", TEAM, njobs + 1, t, p, line + 7 + m) < 0)
            reply(fd, 1, 2, "journal error\n");
        else {                                     /* journalled: now answer */
            printf("server: job %s-%d accepted: %s\n", TEAM, njobs, jobs[njobs - 1].cmd);
            reply(fd, 0, 1, "%s-%d\n", TEAM, njobs);
            dispatch();
        }
    } else if (i < 0) {
        reply(fd, 2, 1, "%s UNKNOWN\n", id);
    } else if (strcmp(verb, "status") == 0) {
        reply(fd, 0, 1, "%s %s\n", id, jobs[i].st);
    } else if (strcmp(verb, "cancel") == 0) {
        if (job_final(i))
            reply(fd, 1, 1, "%s ALREADY FINISHED\n", id);
        else {
            if (strcmp(jobs[i].st, "RUNNING") == 0)        /* only the worker can kill it */
                sendf(workers[jobs[i].worker].fd, "CANCEL %s\n", id);
            job_change("STATE %s CANCELLED", id);
            printf("server: job %s cancelled\n", id);
            reply(fd, 0, 1, "%s CANCELLED\n", id);
        }
    } else if (strcmp(verb, "fetch") == 0) {
        if (!job_final(i))
            reply(fd, 1, 2, "%s NOT FINISHED\n", id);
        else {                                     /* output lives in out/<id> */
            char path[96], *buf = NULL;
            snprintf(path, sizeof path, "out/%s", id);
            FILE *f = fopen(path, "r");
            size_t n = 0, cap = 0, r;
            if (f) {
                do { buf = realloc(buf, cap += 65536); r = fread(buf + n, 1, cap - n, f); n += r; } while (r > 0);
                fclose(f);
            }
            sendf(fd, "0 1 %zu\n", n);
            writeall(fd, buf, n);
            free(buf);
        }
    } else
        reply(fd, 2, 2, "unknown verb\n");
    pthread_mutex_unlock(&mu);
}

static void worker_session(int fd, FILE *in, int k)
{
    char *line = NULL, id[64];
    size_t cap = 0, len;
    int n;

    pthread_mutex_lock(&mu);
    int w = nworkers < MAXW ? nworkers++ : -1;
    if (w >= 0) {
        workers[w] = (Worker){ fd, k > 0 ? k : 1, 1 };
        printf("server: worker %d connected, K=%d\n", w, workers[w].free);
        dispatch();
    }
    pthread_mutex_unlock(&mu);
    if (w < 0) return;

    /* REPORT <id> <len> <state>\n + <len> bytes of output */
    while (getline(&line, &cap, in) > 0) {
        if (sscanf(line, "REPORT %63s %zu %n", id, &len, &n) < 2) continue;
        line[strcspn(line, "\n")] = 0;
        char *out = malloc(len + 1);
        if (fread(out, 1, len, in) != len) { free(out); break; }

        pthread_mutex_lock(&mu);
        int i = job_find(id);
        if (i >= 0 && jobs[i].worker == w) {
            jobs[i].worker = -1;
            workers[w].free++;
            if (strcmp(jobs[i].st, "RUNNING") == 0) {  /* a cancelled job keeps CANCELLED */
                char path[96];
                snprintf(path, sizeof path, "out/%s", id);
                int ofd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
                if (ofd >= 0) { writeall(ofd, out, len); fsync(ofd); close(ofd); } /* output first */
                job_change("STATE %s %s", id, line + n);                          /* then journal */
                printf("server: job %s finished: %s\n", id, line + n);
            }
            dispatch();
        }
        pthread_mutex_unlock(&mu);
        free(out);
    }

    pthread_mutex_lock(&mu);                       /* the worker said goodbye */
    workers[w].alive = 0;
    printf("server: worker %d disconnected\n", w);
    for (int i = 0; i < njobs; i++)
        if (jobs[i].worker == w) {
            jobs[i].worker = -1;
            if (strcmp(jobs[i].st, "RUNNING") == 0)
                job_change("STATE %s-%d QUEUED", TEAM, i + 1);
        }
    dispatch();
    pthread_mutex_unlock(&mu);
    free(line);
}

static void *connection(void *arg)
{
    int fd = (int)(long)arg;
    FILE *in = fdopen(fd, "r");
    char *line = NULL;
    size_t cap = 0;
    if (getline(&line, &cap, in) > 0) {            /* a silent client blocks only this thread */
        line[strcspn(line, "\n")] = 0;
        if (strncmp(line, "HELLO ", 6) == 0)
            worker_session(fd, in, atoi(line + 6));
        else {
            printf("server: client connected: %s\n", line);
            client_request(fd, line);
        }
    }
    free(line);
    fclose(in);                                    /* closes fd: no leaks */
    return NULL;
}

static void on_term(int sig)
{
    (void)sig;
    static const char msg[] = "server: SIGTERM, shutting down\n";
    if (write(1, msg, sizeof msg - 1) < 0) { }
    close(lfd);
    _exit(0);                                      /* the journal is already on the disk */
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s port\n", argv[0]); return 2; }
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);                      /* a dead peer is an error, not a death */
    mkdir("out", 0755);
    jobs_load("jobs.log");

    if ((lfd = tcp_listen(argv[1])) < 0) { perror("listen"); return 1; }
    struct sigaction sa = { .sa_handler = on_term };
    sigaction(SIGTERM, &sa, NULL);
    printf("server: listening on port %s\n", argv[1]);

    for (;;) {
        int c = accept4(lfd, NULL, NULL, SOCK_CLOEXEC);
        if (c < 0) continue;
        pthread_t t;
        if (pthread_create(&t, NULL, connection, (void *)(long)c) != 0) { close(c); continue; }
        pthread_detach(t);
    }
}
