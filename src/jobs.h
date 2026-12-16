/* jobs.h - the one job table of the server.  Owner: Durability and recovery. */
#ifndef JOBS_H
#define JOBS_H
#include "common.h"

#define TEAM "T11"

typedef struct {
    int  timeout, prio;
    int  worker;          /* index of the worker running it, or -1      */
    time_t since;         /* when it became QUEUED (for aging)          */
    char st[32];          /* QUEUED, RUNNING, DONE 0, KILLED TIMEOUT ... */
    char *cmd;
} Job;

extern Job *jobs;                 /* job T11-n is jobs[n-1]           */
extern int njobs;
extern pthread_mutex_t mu;        /* guards the job and worker tables */

void jobs_load(const char *path); /* replay the journal, then open it  */
int  job_change(const char *fmt, ...); /* journal first, then apply   */
int  job_find(const char *id);    /* "T11-7" -> 6, or -1 if unknown    */
int  job_final(int i);            /* finished, killed or cancelled?    */

#endif
