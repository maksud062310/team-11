#!/bin/bash
# tests/check.sh - runs rows 1-13 of the spec on 127.0.0.1:5000.  Owner: Operations.
# Usage: from the repository root:  make && tests/check.sh
cd "$(dirname "$0")/.." || exit 1
C="./client 127.0.0.1 5000"
pass=0; fail=0
ok()  { echo "PASS row $1"; pass=$((pass+1)); }
bad() { echo "FAIL row $1: $2"; fail=$((fail+1)); }
first() { "$@" 2>/dev/null | head -n1; }

pkill -x server; pkill -x worker; sleep 0.5
rm -rf jobs.log out
./server 5000 > server.out 2>&1 & SP=$!
sleep 0.3
./worker 127.0.0.1 5000 1 > worker.out 2>&1 & WP=$!
sleep 0.5

# 1
[ -x server ] && [ -x worker ] && [ -x client ] && grep -q "listening on port 5000" server.out \
  && grep -q "connected to 127.0.0.1:5000, K=1" worker.out && ok 1 || bad 1 "start lines"

# 2
id=$(first $C submit "echo hello" 10); sleep 2
s=$(first $C status $id); f=$(first $C fetch $id)
[ "$s" = "$id DONE 0" ] && [ "$f" = "hello" ] && ok 2 || bad 2 "$s / $f"

# 3
a=$(first $C submit "exit 3" 10); b=$(first $C submit "ls /nonexistent" 10); sleep 2
[ "$(first $C status $a)" = "$a DONE 3" ] && [ "$(first $C status $b)" = "$b DONE 2" ] \
  && $C fetch $b | grep -q "No such file" && ok 3 || bad 3 "$(first $C status $a) $(first $C status $b)"

# 4
id=$(first $C submit "sleep 100" 2); sleep 4
s=$(first $C status $id)
[ "$s" = "$id KILLED TIMEOUT" ] && ! pgrep -xf "sleep 100" >/dev/null && ok 4 || bad 4 "$s"

# 5
id=$(first $C submit "sleep 30" 60); sleep 1
s1=$(first $C status $id); s2=$(first $C cancel $id); sleep 0.5; s3=$(first $C status $id)
[ "$s1" = "$id RUNNING" ] && [ "$s2" = "$id CANCELLED" ] && [ "$s3" = "$id CANCELLED" ] \
  && ! pgrep -xf "sleep 30" >/dev/null && ok 5 || bad 5 "$s1 / $s2 / $s3"

# 6
ids=""; for i in 1 2 3; do ids="$ids $(first $C submit "sleep 3" 10)"; done
max=0
for t in $(seq 1 24); do
  n=$(pgrep -xfc "sleep 3"); [ "$n" -gt "$max" ] && max=$n
  all=1; for i in $ids; do [ "$(first $C status $i)" = "$i DONE 0" ] || all=0; done
  [ $all = 1 ] && break; sleep 0.5
done
[ $max -le 1 ] && [ $all = 1 ] && ok 6 || bad 6 "max=$max all=$all"

# 7
rm -f /tmp/ids.$$; pids=""; for i in $(seq 8); do (first $C submit "sleep 2" 10 >> /tmp/ids.$$) & pids="$pids $!"; done; wait $pids
n=$(sort -u /tmp/ids.$$ | grep -c .)
for t in $(seq 25); do
  d=0; for i in $(cat /tmp/ids.$$); do [ "$(first $C status $i)" = "$i DONE 0" ] && d=$((d+1)); done
  [ $d = 8 ] && break; sleep 1
done
[ "$n" = 8 ] && [ $d = 8 ] && ok 7 || bad 7 "ids=$n done=$d"

# 8
(sleep 5 | nc 127.0.0.1 5000 >/dev/null) & NC=$!
sleep 0.3
id=$(timeout 2 ./client 127.0.0.1 5000 submit "echo x" 10 2>/dev/null | head -n1)
[ -n "$id" ] && ok 8 || bad 8 "no id within 2 s"
kill $NC 2>/dev/null

# 9
s=$(first $C status T11-99999); $C status T11-99999 >/dev/null 2>&1; e=$?
[ "$s" = "T11-99999 UNKNOWN" ] && [ $e = 2 ] && ok 9 || bad 9 "$s exit $e"

# 10
z=$(ps -o stat= --ppid $WP | grep -c Z)
[ "$z" = 0 ] && ok 10 || bad 10 "$z zombies"

# 11
fs=$(ls /proc/$SP/fd | wc -l); fw=$(ls /proc/$WP/fd | wc -l)
for i in $(seq 100); do last=$(first $C submit "echo hi" 10); done
for t in $(seq 40); do [ "$(first $C status $last)" = "$last DONE 0" ] && break; sleep 0.5; done; sleep 0.5
fs2=$(ls /proc/$SP/fd | wc -l); fw2=$(ls /proc/$WP/fd | wc -l)
[ $fs = $fs2 ] && [ $fw = $fw2 ] && ok 11 || bad 11 "server $fs->$fs2 worker $fw->$fw2"

# 12
id=$(first $C submit "sleep 30" 60); sleep 1
kill -TERM $WP; sleep 2
s=$(first $C status $id)
z=$(ps -o stat= --ppid $WP 2>/dev/null | grep -c Z)
gone=1; kill -0 $WP 2>/dev/null && gone=0
kill -TERM $SP; sleep 0.3
./server 5000 > server2.out 2>&1 & SP=$!; sleep 0.5
[ "$s" = "$id KILLED SIGNAL 9" ] && ! pgrep -xf "sleep 30" >/dev/null && [ $gone = 1 ] && [ "$z" = 0 ] \
  && ! grep -q "Address already in use" server2.out && kill -0 $SP && ok 12 || bad 12 "$s gone=$gone"
kill -TERM $SP; sleep 0.5

# 13
rm -rf jobs.log out
./server 5000 > server3.out 2>&1 & SP=$!; sleep 0.3
./worker 127.0.0.1 5000 1 > worker3.out 2>&1 & WP=$!; sleep 0.5
A=$(first $C submit "echo a" 10); sleep 2
B=$(first $C submit "sleep 4" 20); Cc=$(first $C submit "echo c" 10); sleep 1
kill -9 $SP; kill -TERM $WP; wait $SP $WP 2>/dev/null
./server 5000 >> server3.out 2>&1 & SP=$!; sleep 0.3
./worker 127.0.0.1 5000 1 >> worker3.out 2>&1 & WP=$!; sleep 12
sa=$(first $C status $A); sb=$(first $C status $B); sc=$(first $C status $Cc)
fa=$(first $C fetch $A); fc=$(first $C fetch $Cc); D=$(first $C submit "echo d" 10)
[ "$sa" = "$A DONE 0" ] && [ "$sb" = "$B DONE 0" ] && [ "$sc" = "$Cc DONE 0" ] && [ "$fa" = a ] \
  && [ "$fc" = c ] && [ -n "$D" ] && [ "$D" != "$A" ] && [ "$D" != "$B" ] && [ "$D" != "$Cc" ] \
  && ok 13 || bad 13 "$sa / $sb / $sc / $fa / $fc / $D"

kill -TERM $WP $SP 2>/dev/null; sleep 0.5
echo "passed $pass, failed $fail"
