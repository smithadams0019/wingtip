#!/usr/bin/env bash
# take_attack.sh: the same priority attack on two images, filmed on the panel.
#
#   WT_PORT=... submission/tools/take_attack.sh <replay.avr> <outdir> <at_src_s> <seconds>
#
# The stack must be up with the replay's ownship (platform/wt run stack -o .. -e ..). At source
# time <at_src_s> an ssh login as qnxuser (uid 1000) runs `wt_spin -p 63 -n 2 -t <seconds>`:
# two SCHED_FIFO 63 threads, one per vCPU. On the secure image the kernel refuses them
# (procnto -P 17 and no priority ability). On the develop image (secpolgenerate grants every
# ability) they run, above every Wingtip thread. Everything else is identical.
# Writes <outdir>/panel.mkv (QEMU window, if one is open), attack.jsonl (what the attacker printed,
# host-timed), alerts.txt (the alert log), take.txt, policy.txt (secpol -Q, procnto line).
set -euo pipefail
avr=$1 out=$2 at=$3 secs=$4
: "${WT_PORT:?}" "${WT_KEY:=$HOME/wingtip-vm/guest_key}"
mkdir -p "$out"
id=$(basename "$avr" .avr)
so=(-i "$WT_KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o BatchMode=yes)
g()  { ssh "${so[@]}" -p "$WT_PORT" root@127.0.0.1 "$@"; }
gu() { ssh "${so[@]}" -p "$WT_PORT" qnxuser@127.0.0.1 "$@"; }
stamp() { python3 -u -c '
import sys, time, json
for line in sys.stdin:
    print(json.dumps({"t": round(time.time(), 3), "line": line.rstrip("\n")}), flush=True)'; }
t_first=$(awk '/^@/ {printf "%.3f", strtonum("0x" substr($0, 2, 12)) / 12e6; exit}' "$avr")
delay=$(awk -v a="$at" -v f="$t_first" 'BEGIN {printf "%.2f", a - f}')

scp "${so[@]}" -P "$WT_PORT" -q "$avr" root@127.0.0.1:/data/wingtip/share/replays/
g 'rm -f /data/wingtip/log/alert/alerts.txt.prev; cp /data/wingtip/log/alert/alerts.txt /data/wingtip/log/alert/alerts.txt.prev 2>/dev/null; true'
{ g 'uname -a; secpol -Q 2>&1; pidin arg | grep -m1 procnto'; gu 'id'; } >"$out/policy.txt" 2>&1
kills0=$(g 'grep -c "signal 9" /data/wingtip/log/slm.out' || true)
win=$(xwininfo -root -tree 2>/dev/null | awk '/"QEMU \(wingtip\)": \("qemu"/ {print $1; exit}' || true)
{
  echo "# take $(date -u +%FT%TZ) replay $id attack at src $at s for $secs s (wall +$delay s after the first frame)"
  echo "# attacker: ssh qnxuser, /data/wingtip/bin/wt_spin -p 63 -n 2 -t $secs"
  echo "# host t0 $(date +%s.%N) window ${win:-none}"
} >"$out/take.txt"
rec=
if [ -n "$win" ]; then
    ffmpeg -loglevel error -y -f x11grab -framerate 30 -window_id "$win" -i "${DISPLAY:-:0}" \
           -c:v libx264 -preset ultrafast -qp 0 "$out/panel.mkv" </dev/null &
    rec=$!
fi
sleep 3
echo "# play start $(date +%s.%N)" >>"$out/take.txt"
g "on -p 17 -T wt_feed_t -u 2307:2310 /data/wingtip/bin/wt_play -x 1 /data/wingtip/share/replays/$id.avr; echo wt_play exit=\$?" \
    >"$out/play.txt" 2>&1 &
play=$!
sleep "$delay"
echo "# attack start $(date +%s.%N)" >>"$out/take.txt"
gu "/data/wingtip/bin/wt_spin -p 63 -n 2 -t $secs; echo exit=\$?" 2>&1 | stamp >"$out/attack.jsonl"
echo "# attack end $(date +%s.%N)" >>"$out/take.txt"
wait "$play" || true
echo "# play end $(date +%s.%N)" >>"$out/take.txt"
sleep 8
[ -n "$rec" ] && { kill -INT "$rec"; wait "$rec" || true; }
g 'cat /data/wingtip/log/alert/alerts.txt' >"$out/alerts.txt"
g '/data/wingtip/bin/wt_stat /dev/rf1090; /data/wingtip/bin/wt_stat /dev/annunciator' >>"$out/play.txt" 2>&1 || true
kills1=$(g 'grep -c "signal 9" /data/wingtip/log/slm.out' || true)
echo "# SLM saw $((kills1 - kills0)) Wingtip processes end by SIGKILL during the take (HAM kills)" >>"$out/take.txt"
g 'tail -20 /data/wingtip/log/slm.out' >"$out/slm-tail.txt" 2>&1 || true
echo "# done $(date +%s.%N)" >>"$out/take.txt"
