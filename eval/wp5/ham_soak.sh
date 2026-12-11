#!/usr/bin/env bash
# ham_soak.sh: a fresh Wingtip stack on the secure guest runs N seconds (default 120) while
# HAM watches alert, decode and panel; counts the SIGKILLs and restarts in that time.
#   WT_VM=... WT_PORT=... WT_BUILD=... eval/wp5/ham_soak.sh [seconds] > results/wp5/ham-soak-<stamp>.txt
set -euo pipefail
secs=${1:-120}
repo=$(cd "$(dirname "$0")/../.." && pwd)
wt=$repo/platform/wt
echo "# HAM soak: fresh stack, ${secs} s, count HAM kills of healthy processes"
echo "# date: $(date -u +%FT%TZ)  git: $(git -C "$repo" rev-parse --short HEAD)  cmd: eval/wp5/ham_soak.sh $secs"
echo "# guest: $("$wt" ssh 'uname -a; secpol -Q' | tr '\n' ' ')"
"$wt" stop >/dev/null 2>&1 || true
"$wt" ssh 'rm -f /data/wingtip/log/slm.out /data/wingtip/log/ham.log'
"$wt" run stack -o a1270b -e 0 >/dev/null
pids() { "$wt" ssh 'pidin -F "%a %N" | awk "\$2 ~ /^(alert|decode|panel|track|rf1090|annunciator)\$/ {print \$2\"=\"\$1}" | sort -u | tr "\n" " "'; }
before=$(pids)
echo "pids at start: $before"
echo "HAM entities: $("$wt" ssh 'ls /proc/ham' | tr '\n' ' ')"
sleep "$secs"
after=$(pids)
echo "pids after ${secs} s: $after"
kills=$("$wt" ssh 'grep -c "uncaught signal 9" /data/wingtip/log/slm.out || true')
echo "slm.out SIGKILL terminations: $kills"
"$wt" ssh 'grep -E "terminated|restart" /data/wingtip/log/slm.out || true; echo "--- ham.log"; cat /data/wingtip/log/ham.log 2>/dev/null | tail -5'
echo "alert deadline lines:"; "$wt" ssh 'grep "^# alert ticks" /data/wingtip/log/alert/alerts.txt | tail -2' || true
if [ "$before" = "$after" ] && [ "$kills" = 0 ]; then echo "RESULT: PASS (no kills, same pids)"; else echo "RESULT: FAIL"; fi
"$wt" stop
