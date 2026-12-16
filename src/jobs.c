/* jobs.c - job table + journal (Part 2).  Owner: Durability and recovery.
 * Journal lines:  SUBMIT T11-7 <timeout> <prio> <command>
 *                 STATE  T11-7 <state>          e.g. STATE T11-7 DONE 0
 * Every change of a job goes through job_change(): the line is written
 * to jobs.log (and fsync'ed by journal_append) BEFORE the table changes
 * and before anybody gets an answer.
 */
#include "jobs.h"
#include "journal.h"

Job *jobs;
int njobs;
pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int jfd = -1;

int job_find(const char *id)
{
    int n = strlen(TEAM);
    if (strncmp(id, TEAM "-", n + 1) != 0) return -1;
    int num = atoi(id + n + 1);
    return (num >= 1 && num <= njobs) ? num - 1 : -1;
}

int job_final(int i)
{
    return strcmp(jobs[i].st, "QUEUED") != 0 && strcmp(jobs[i].st, "RUNNING") != 0;
}

/* apply one journal line to the table. Never writes the journal. */
static void apply(const char *line)
{
    char kind[16], id[32];
    int n = 0, t, p, m = 0;
    if (sscanf(line, "%15s %31s %n", kind, id, &n) < 2) return;
    int num = atoi(id + strlen(TEAM) + 1);
    const char *rest = line + n;

    if (strcmp(kind, "SUBMIT") == 0 && num == njobs + 1 &&
        sscanf(rest, "%d %d %n", &t, &p, &m) >= 2) {
        jobs = realloc(jobs, (njobs + 1) * sizeof *jobs);
        jobs[njobs] = (Job){ .timeout = t, .prio = p, .worker = -1, .since = time(NULL),
                             .st = "QUEUED", .cmd = strdup(rest + m) };
        njobs++;
    } else if (strcmp(kind, "STATE") == 0 && num >= 1 && num <= njobs) {
        snprintf(jobs[num - 1].st, sizeof jobs[0].st, "%s", rest);
        if (strcmp(rest, "QUEUED") == 0) jobs[num - 1].since = time(NULL);
    }                                     /* any other line is skipped */
}

int job_change(const char *fmt, ...)
{
    char line[JOURNAL_LINE];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (journal_append(jfd, line) < 0) return -1;  /* 1. on the disk   */
    apply(line);                                    /* 2. in the table  */
    return 0;                                       /* 3. caller answers */
}

void jobs_load(const char *path)
{
    char line[JOURNAL_LINE];
    int r = journal_read_open(path);              /* -1: first start, empty table */
    while (journal_next(r, line, sizeof line) == 1)
        apply(line);
    journal_read_close(r);

    jfd = journal_open(path);
    if (jfd < 0) { perror("jobs.log"); exit(1); }
    for (int i = 0; i < njobs; i++)               /* it was running when we died: */
        if (strcmp(jobs[i].st, "RUNNING") == 0)   /* run it again from the start  */
            job_change("STATE %s-%d QUEUED", TEAM, i + 1);
    printf("server: recovered %d jobs from %s\n", njobs, path);
}
