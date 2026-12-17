# Team 11: how to run, push and upload (deadline Fri 18 Dec, 23:59)

## 1. On Ubuntu (VM 1): build and self-check
```sh
sudo apt install -y build-essential git netcat-openbsd
cd team11
make
tests/check.sh          # must end with: passed 13, failed 0
make clean
```

## 2. Two machines (needed for the fair)
Use two VirtualBox VMs with **Bridged Adapter** networking (Settings → Network → Attached to: Bridged Adapter),
or two laptops on the same Wi-Fi.
```sh
# VM 1 (server):
ip a                     # e.g. inet 192.168.1.23/24  -> address of VM 1
./server 5000
# VM 2 (worker):
ip a
./worker 192.168.1.23 5000 1
# any machine (client):
./client 192.168.1.23 5000 submit "echo hello" 10
./client 192.168.1.23 5000 status T11-1
./client 192.168.1.23 5000 fetch T11-1
```
If they can't connect: `ping 192.168.1.23` from VM 2; on VM 1 run `sudo ufw allow 5000/tcp`.

## 3. The demo at the fair (1–2 minutes)
1. `ip a` on both VMs (share both screens).
2. Submit a job, show status and fetch across the two machines.
3. `./client ... submit "sleep 20" 30`, then on VM 1 `kill -9 $(pgrep -x server)`,
   on VM 2 `kill -TERM $(pgrep -x worker)`; restart `./server 5000`, then `./worker <ip> 5000 1`.
   `status` shows the job runs again and finishes; old jobs are still there; new ids continue.

## 4. Git
```sh
git config --global user.name  "Your Name"
git config --global user.email "you@example.com"
git clone https://github.com/<owner>/team11.git
# copy your part of the files into it, then:
git add -A
git commit -m "worker: fork/exec, timeout kill, honest exit status"
git push                 # GitHub asks for a username + Personal Access Token (not your password)
```
Token: GitHub → Settings → Developer settings → Personal access tokens → Generate (scope `repo`).
Each student pushes **their own** components from their own account.

## 5. Upload on eClass (one member, by Fri 18 Dec, 23:59)
1. The repository URL in the text area.
2. A ZIP of the same commit: on GitHub → Code → Download ZIP (after the last push).
3. `report.pdf` (it is also in the repository root).

Check before uploading: `make` works on a fresh clone; `src/journal.h` unchanged;
`jobs.log` and `out/` are NOT in the repo (.gitignore); README lists the team leader and owners.

## 6. Questions you will be asked (learn your own files!)
- **Maqsud (protocol, scheduler, operations):** how does `fetch`'s answer end? (length prefix in the header).
  A client dies mid-submit: `getline` returns -1 in its own thread → closes, nobody else blocks.
  Switch to priority: what starves? Low priority jobs; aging (+1 per 5 s waiting, `dispatch()` in server.c) stops it.
- **Nozim (worker, durability):** which line turns a timeout into KILLED TIMEOUT? `s->why = WHY_TIMEOUT` before
  `kill(-pid, SIGKILL)`; the report checks `why` before `WIFEXITED`. Why `kill(-pid)`? The child did `setpgid(0,0)`,
  so the whole group (sh + sleep) dies. No zombies: `waitpid(pid, …, WNOHANG)` in `run_job`.
  The line written before the answer: `job_change()` in jobs.c → `journal_append` (fsync) → `apply` → reply.
  Cancel of a running job: server sends `CANCEL id` → worker sets `WHY_CANCEL` and kills the group.
