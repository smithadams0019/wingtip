#!/usr/bin/env bash
# run_all.sh: every replay (33 RA encounters + 2 DCA pairs) through the full Wingtip stack on the
# secure guest at 1x, one fresh stack per replay (SLM: ham, track, annunciator, alert, rf1090,
# decode, panel; each in its own uid and secpol type; feeder wt_play in wt_feed_t).
#   [WT_SPEED=n] WT_VM=... WT_PORT=... eval/wp5/run_all.sh <outdir> [replay.avr ...]
# WT_SPEED (default 1) is wt_play's rate. The alerter still ticks every 100 ms of wall time,
# so at n x each tick covers n x 0.1 s of source time: alert times are quantised to n x 0.1 s.
# The rate of every run is in its .alerts trailer and in <outdir>/rates.txt.
# Writes <outdir>/<id>.alerts (the alerter's log), <id>.play.txt (wt_play + rf1090 counters).
# Resumable: a replay whose .alerts already ends with the drain marker is skipped.
set -euo pipefail
out=$1; shift
speed=${WT_SPEED:-1}
repo=$(cd "$(dirname "$0")/../.." && pwd)
wt=$repo/platform/wt
[ $# -gt 0 ] || set -- "$repo"/data/raw/replay/ra-*.avr "$repo"/data/raw/replay/dca-*.avr
mkdir -p "$out"
echo "# $(date -u +%FT%TZ) git $(git -C "$repo" rev-parse --short HEAD) eval/wp5/run_all.sh $out ($# replays, WT_SPEED=$speed)" >>"$out/command.txt"
for f in "$@"; do
    id=$(basename "$f" .avr)
    if grep -q '^# wp5 drained' "$out/$id.alerts" 2>/dev/null; then continue; fi
    own=$(awk '$1 == "#" && $2 == "ownship" {print $3; exit}' "$f")
    elev=$(awk '$1 == "#" && $2 == "elev_ft" {print $3; exit}' "$f"); elev=${elev:-0}
    "$wt" stop >/dev/null 2>&1 || "$wt" stop
    # /data is 64 MB: the panel's TA screenshots (3 MB each) and old replays would fill it
    "$wt" ssh 'rm -f /data/wingtip/log/alert/alerts.txt
               find /data/wingtip/share/replays -name "*.avr" -delete
               find /data/wingtip/log/panel -name "panel-*.ppm" -delete; sync; true'
    scp -i "${WT_KEY:-$HOME/wingtip-vm/guest_key}" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
        -o LogLevel=ERROR -P "$WT_PORT" -q "$f" root@127.0.0.1:/data/wingtip/share/replays/
    "$wt" run stack -o "$own" -e "$elev" >/dev/null
    t0=$(date +%s)
    "$wt" ssh "on -p 17 -T wt_feed_t -u 2307:2310 /data/wingtip/bin/wt_play -x $speed /data/wingtip/share/replays/$id.avr" \
        >"$out/$id.play.txt" 2>&1 || echo "wt_play exit $?" >>"$out/$id.play.txt"
    # coasting (8 s) and the TA hold (8 s, alerter's own clock after the end) run out
    sleep 20
    "$wt" ssh '/data/wingtip/bin/wt_stat /dev/rf1090; cat /dev/annunciator' >>"$out/$id.play.txt" 2>&1 || true
    "$wt" ssh 'grep -c "uncaught signal" /data/wingtip/log/slm.out 2>/dev/null || true' | sed 's/^/slm_kills_total_so_far=/' >>"$out/$id.play.txt"
    { "$wt" ssh 'cat /data/wingtip/log/alert/alerts.txt'; echo "# wp5 drained wall_s=$(( $(date +%s) - t0 )) own=$own elev=$elev speed=$speed"; } >"$out/$id.alerts.part"
    mv "$out/$id.alerts.part" "$out/$id.alerts"
    echo "$id ${speed}x" >>"$out/rates.txt"
    printf '%s %s\n' "$id" "$(grep -E '^(TA|CLR) ' "$out/$id.alerts" | head -2 | tr '\n' ' ')"
done
"$wt" stop >/dev/null 2>&1 || true
