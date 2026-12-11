#!/usr/bin/env bash
# take_panel.sh: film one encounter on the guest's own display.
#
#   WT_VM=... WT_PORT=... submission/tools/take_panel.sh <replay.avr> <outdir>
#
# The guest must be booted with `GDK_BACKEND=x11 platform/wt boot --window` (an X11 window,
# so ffmpeg can grab that one window and nothing else) and the stack must be up with the
# replay's ownship and field elevation (`platform/wt run stack -o <icao> -e <ft>`).
# Writes: <outdir>/panel.mkv  the QEMU window, 30 fps, lossless
#         <outdir>/alerts.jsonl  every line the guest's alert log gained, with host time
#         <outdir>/play.jsonl    what wt_play printed on the guest, with host time
#         <outdir>/take.txt      start time, window id, commands
set -euo pipefail
avr=$1 out=$2
: "${WT_PORT:?}" "${WT_KEY:=$HOME/wingtip-vm/guest_key}"
mkdir -p "$out"
id=$(basename "$avr" .avr)
ssh_g() { ssh -i "$WT_KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null \
              -o LogLevel=ERROR -o BatchMode=yes -p "$WT_PORT" root@127.0.0.1 "$@"; }
win=$(xwininfo -root -tree | awk '/"QEMU \(wingtip\)": \("qemu"/ {print $1; exit}')
[ -n "$win" ] || { echo "no QEMU (wingtip) X11 window" >&2; exit 1; }
stamp() { python3 -u -c '
import sys, time, json
for line in sys.stdin:
    print(json.dumps({"t": round(time.time(), 3), "line": line.rstrip("\n")}), flush=True)'; }

scp -i "$WT_KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR \
    -P "$WT_PORT" -q "$avr" root@127.0.0.1:/data/wingtip/share/replays/
{
  echo "# take $(date -u +%FT%TZ) window $win replay $id"
  echo "# guest: $(ssh_g 'uname -a'); $(ssh_g 'secpol -Q' 2>&1)"
  echo "# host t0 $(date +%s.%N)"
} >"$out/take.txt"

ffmpeg -loglevel error -y -f x11grab -framerate 30 -window_id "$win" -i "${DISPLAY:-:0}" \
       -c:v libx264 -preset ultrafast -qp 0 "$out/panel.mkv" </dev/null &
rec=$!
ssh_g 'tail -n 0 -f /data/wingtip/log/alert/alerts.txt' | stamp >"$out/alerts.jsonl" &
tl=$!
sleep 3
echo "# play start $(date +%s.%N)" >>"$out/take.txt"
ssh_g "on -p 17 -T wt_feed_t -u 2307:2310 /data/wingtip/bin/wt_play -x 1 /data/wingtip/share/replays/$id.avr; \
       echo wt_play exit=\$?; /data/wingtip/bin/wt_stat /dev/rf1090" 2>&1 | stamp >"$out/play.jsonl"
echo "# play end $(date +%s.%N)" >>"$out/take.txt"
sleep 12
kill -INT "$rec"; wait "$rec" || true
kill "$tl" 2>/dev/null || true
echo "# done $(date +%s.%N)" >>"$out/take.txt"
