#!/usr/bin/env bash
# latency_run.sh: trace the Wingtip stack while replays play, one fresh stack per replay.
# Needs the trace image (eval/wp5/trace_image.sh) booted: the shipped policy refuses tracing.
#
#   WT_VM=... WT_PORT=... eval/wp5/latency_run.sh <speed> <outdir> replay.avr [...]
#
# For each replay: start the stack, start tracelogger (user events only: kernel-call,
# interrupt, process, thread, communication and system classes filtered out), play the replay
# at <speed> (1 = recorded pace, 10 = ten times the frame rate), stop tracelogger, fetch
# <id>.kev and the alert log. Then: python3 eval/wp5/latency.py ... <outdir>/*.kev
set -euo pipefail
speed=$1 out=$2; shift 2
repo=$(cd "$(dirname "$0")/../.." && pwd)
wt=$repo/platform/wt
key=${WT_KEY:-$HOME/wingtip-vm/guest_key}
sopts=(-i "$key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o BatchMode=yes)
mkdir -p "$out"
echo "# $(date -u +%FT%TZ) git $(git -C "$repo" rev-parse --short HEAD) eval/wp5/latency_run.sh $speed $out $* (WT_VM=$WT_VM)" >>"$out/command.txt"
for f in "$@"; do
    id=$(basename "$f" .avr)
    own=$(awk '$1 == "#" && $2 == "ownship" {print $3; exit}' "$f")
    elev=$(awk '$1 == "#" && $2 == "elev_ft" {print $3; exit}' "$f"); elev=${elev:-0}
    "$wt" stop >/dev/null 2>&1 || "$wt" stop
    scp "${sopts[@]}" -P "$WT_PORT" -q "$f" root@127.0.0.1:/data/wingtip/share/replays/
    "$wt" ssh 'rm -f /data/wingtip/log/alert/alerts.txt /data/wingtip/log/wp5.kev; find /data/wingtip/log/panel -name "panel-*.ppm" -delete; sync; true'
    "$wt" run stack -o "$own" -e "$elev" >/dev/null
    "$wt" ssh 'nohup tracelogger -n 0 -F 1 -F 2 -F 3 -F 4 -F 6 -F 7 -F 8 -f /data/wingtip/log/wp5.kev \
               >/data/wingtip/log/wp5-tracelogger.txt 2>&1 & sleep 1'
    "$wt" ssh "on -p 17 -T wt_feed_t -u 2307:2310 /data/wingtip/bin/wt_play -x $speed /data/wingtip/share/replays/$id.avr" \
        >"$out/$id.play.txt" 2>&1 || true
    sleep 3
    "$wt" ssh 'slay -s INT tracelogger >/dev/null; sleep 2; cat /data/wingtip/log/wp5-tracelogger.txt; /data/wingtip/bin/wt_stat /dev/rf1090' >>"$out/$id.play.txt" 2>&1 || true
    scp "${sopts[@]}" -P "$WT_PORT" -q root@127.0.0.1:/data/wingtip/log/wp5.kev "$out/$id.kev"
    "$wt" ssh 'cat /data/wingtip/log/alert/alerts.txt' >"$out/$id.alerts"
    echo "$id $(grep -c '^TA ' "$out/$id.alerts" || true) TA, kev $(stat -c %s "$out/$id.kev") bytes"
done
"$wt" stop >/dev/null 2>&1 || true
