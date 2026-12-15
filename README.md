# Team 11 — Job Runner (SOC 3010 Operating Systems, Term Project)

A small job runner: a **client** submits shell commands, the **server** keeps the queue and
picks the next job (priority with aging), and a **worker** on another machine runs it with
`fork` + `exec /bin/sh -c`, captures its output, enforces the timeout and reports honestly.
The server keeps a journal (`jobs.log`), so no accepted job is lost after `kill -9`.

## Team

| Student ID | Name | Role |
|---|---|---|
| U2410126 | Maksudov Maqsud | **Team leader** |
| U2410220 | Sayfilloyev Nozim | Member |

## Owners of the components

Our team has two members, so (as Details 1 asks) we still declare all five components and divide them.

| Component | Owner | Files |
|---|---|---|
| Protocol and client | Maksudov Maqsud | `src/common.h`, `src/client.c` |
| Scheduler and policy | Maksudov Maqsud | `src/server.c` (`dispatch`, `client_request`, `worker_session`) |
| Operations and report (incl. testing) | Maksudov Maqsud | `Makefile`, `tests/check.sh`, `README.md`, `report.pdf` |
| Worker and limits | Sayfilloyev Nozim | `src/worker.c` |
| Durability and recovery | Sayfilloyev Nozim | `src/jobs.h`, `src/jobs.c` (job table, cancel states, journal, restart) |

`src/journal.h` is the given file, unchanged.

## Build and run

```sh
make                                   # builds ./server ./worker ./client
./server 5000                          # machine A
./worker <address of A> 5000 1         # machine B  (K = 1 job at a time)
./client <address of A> 5000 submit "echo hello" 10      # -> T11-1
./client <address of A> 5000 status T11-1                # -> T11-1 DONE 0
./client <address of A> 5000 fetch  T11-1                # -> hello
./client <address of A> 5000 cancel T11-1
./client <address of A> 5000 submit "sleep 5" 20 9       # priority 9 (0..9, default 0)
make clean
```

Self-check of rows 1–13 on one machine: `make && tests/check.sh`
