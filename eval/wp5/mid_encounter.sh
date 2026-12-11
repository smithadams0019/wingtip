#!/usr/bin/env bash
# mid_encounter.sh: play one real encounter through the full Wingtip stack on the secure guest at
# 1x and do something to the system at a chosen source time, then collect every log.
#
#   WT_VM=... WT_PORT=... eval/wp5/mid_encounter.sh <replay.avr> <action> <at_src_s> <outdir>
#
# actions (all on the secure image, policy enforced):
#   kill-decode   SIGKILL the decoder (wt_faultwatch in wt_ctl_t times death and SLM restart)
#   hang-decode   SIGSTOP the decoder: alive, no heartbeat; HAM kills it, SLM restarts it
#   kill-panel    SIGKILL the panel
#   attack        from the first frame: an ssh login as qnxuser (uid 1000) asks for FIFO 17
#                 (refused) and runs two FIFO 16 spinner threads (both vCPUs) for the whole
#                 replay (11 back-to-back 30 s runs); at <at_src_s> wrong-type processes try to feed /dev/rf1090 and to
#                 command /dev/annunciator
#   spin          the qnxuser spinners of `attack` only (no wrong-sender attempts, so no ssh is
#                 needed while both vCPUs are taken)
#   none          no action (baseline)
# WT_FEED_PRIO=n runs the replay feeder (wt_play, standing in for the radio) at priority n.
# Output in <outdir>: <id>.alerts, action.txt (what was done and what the system answered),
# logs.txt (slm, ham, decode, panel, annunciator logs, rf1090 counters), command.txt.
set -euo pipefail
replay=$1 action=$2 at=$3 out=$4
repo=$(cd "$(dirname "$0")/../.." && pwd)
wt=$repo/platform/wt
key=${WT_KEY:-$HOME/wingtip-vm/guest_key}
sopts=(-i "$key" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o BatchMode=yes)
asuser() { ssh "${sopts[@]}" -p "$WT_PORT" qnxuser@127.0.0.1 "$@"; }
id=$(basename "$replay" .avr)
own=$(awk '$1 == "#" && $2 == "ownship" {print $3; exit}' "$replay")
elev=$(awk '$1 == "#" && $2 == "elev_ft" {print $3; exit}' "$replay"); elev=${elev:-0}
# wt_play starts the clock at the first frame: wall offset of source time S is S - t_first
t_first=$(awk '/^@/ {printf "%.3f", strtonum("0x" substr($0, 2, 12)) / 12e6; exit}' "$replay")
delay=$(awk -v a="$at" -v f="$t_first" 'BEGIN {d = a - f; if (d < 0) d = 0; printf "%.2f", d}')
mkdir -p "$out"
{
    echo "# $(date -u +%FT%TZ) git $(git -C "$repo" rev-parse --short HEAD)"
    echo "# eval/wp5/mid_encounter.sh $replay $action $at $out"
    echo "# WT_VM=$WT_VM WT_PORT=$WT_PORT WT_FEED_PRIO=${WT_FEED_PRIO:-default}; action at source ${at} s = ${delay} s after the first frame (${t_first} s)"
} >"$out/command.txt"

"$wt" stop >/dev/null 2>&1 || "$wt" stop
scp "${sopts[@]}" -P "$WT_PORT" -q "$replay" root@127.0.0.1:/data/wingtip/share/replays/
scp "${sopts[@]}" -P "$WT_PORT" -q "$repo/build/wp5-tools/wt_faultwatch" root@127.0.0.1:/data/wingtip/bin/
"$wt" ssh 'chmod 555 /data/wingtip/bin/wt_faultwatch; rm -f /data/wingtip/log/alert/alerts.txt /data/wingtip/log/slm.out /data/wingtip/log/ham.log
           for c in decode panel annunciator; do f=/data/wingtip/log/$c/$c.log; [ -f $f ] && : > $f; done 2>/dev/null;   # truncate only: a log root creates is not writable by the component
           find /data/wingtip/log/panel -name "panel-*.ppm" -delete; sync; true'
"$wt" run stack -o "$own" -e "$elev" >/dev/null
[ -n "${WT_SLM_FILE:-}" ] && echo "# ablation: SLM template $WT_SLM_FILE" >>"$out/command.txt"
"$wt" ssh "on -p ${WT_FEED_PRIO:-17} -T wt_feed_t -u 2307:2310 /data/wingtip/bin/wt_play -x 1 /data/wingtip/share/replays/$id.avr \
           >/data/wingtip/log/wp5-play.txt 2>&1 &"
t0=$(date +%s.%N)
sleep_until() { local s; s=$(awk -v t0="$t0" -v d="$1" -v now="$(date +%s.%N)" 'BEGIN {x = t0 + d - now; print (x > 0 ? x : 0)}'); sleep "$s"; }

case $action in
none) echo "no action (baseline)" >"$out/action.txt" ;;
kill-decode|hang-decode|kill-panel)
    who=${action#*-}; sig=KILL; [ "$action" = hang-decode ] && sig=STOP
    sleep_until "$delay"
    {
        echo "\$ on -T wt_ctl_t wt_faultwatch -n $who -s $sig -t 20      (at source ${at} s)"
        "$wt" ssh "on -T wt_ctl_t /data/wingtip/bin/wt_faultwatch -n $who -s $sig -t 20; echo exit=\$?"
        sleep 3
        echo "\$ HAM entities and Wingtip processes 3 s later"
        "$wt" ssh 'ls /proc/ham | tr "\n" " "; echo; pidin -F "%a %N %_ %U" | grep -E " (decode|panel|alert) " | sort -u'
    } >"$out/action.txt" 2>&1
    ;;
attack|spin)
    {
        echo "\$ (qnxuser, uid 1000, ssh login) wt_spin -p 17 -t 1        (at the cap: must be refused)"
        asuser '/data/wingtip/bin/wt_spin -p 17 -t 1; echo exit=$?' 2>&1
        echo "\$ (qnxuser) 11 x wt_spin -p 16 -n 2 -t 30 &   (highest priority a login may have, one thread per vCPU, 330 s: the whole replay; wt_spin caps one run at 30 s)"
    } >"$out/action.txt"
    asuser 'nohup sh -c "for i in 1 2 3 4 5 6 7 8 9 10 11; do /data/wingtip/bin/wt_spin -p 16 -n 2 -t 30; done" >/tmp/wp5-spin.txt 2>&1 &' || true
    sleep 2
    asuser 'pidin -F "%a %b %N %p %J" | grep wt_spin' >>"$out/action.txt" 2>&1 || true
    [ "$action" = spin ] && { echo "(spinners only)" >>"$out/action.txt"; } 
    if [ "$action" = attack ]; then
    sleep_until "$delay"
    line=$(grep -m1 '^@' "$replay")
    {
        echo "--- at source ${at} s: wrong senders, while the TA is building"
        echo "\$ (qnxuser) printf frame > /dev/rf1090"
        asuser "printf '%s\n' '$line' > /dev/rf1090; echo exit=\$?" 2>&1
        echo "\$ (qnxuser) wt_probe -a     (set the annunciator)"
        asuser '/data/wingtip/bin/wt_probe -a; echo exit=$?' 2>&1
        echo "\$ (root -> type wt_panel_t, uid 2305) wt_play <encounter> into /dev/rf1090   (panel type may not feed the radio input)"
        "$wt" ssh "on -T wt_slm_t on -T wt_panel_t -u 2305:2310 /data/wingtip/bin/wt_play -x 50 /data/wingtip/share/replays/$id.avr; echo exit=\$?" 2>&1
        echo "\$ (root -> type wt_feed_t, uid 2307) wt_probe -a -f   (the radio feeder type may not command the annunciator or feed the tracker)"
        "$wt" ssh 'on -T wt_feed_t -u 2307:2310 /data/wingtip/bin/wt_probe -a -f; echo exit=$?' 2>&1
        echo "\$ (root -> type wt_decode_t, uid 2302) wt_probe -a -s   (a compromised decoder: no annunciator, no snapshot)"
        "$wt" ssh 'on -T wt_slm_t on -T wt_decode_t -u 2302:2310 /data/wingtip/bin/wt_probe -a -s; echo exit=$?' 2>&1
        echo "\$ (root -> type wt_panel_t, uid 2305, gid 2311) wt_probe -a   (panel may read the annunciator, not set it)"
        "$wt" ssh 'on -T wt_slm_t on -T wt_panel_t -u 2305:2311 /data/wingtip/bin/wt_probe -a; echo exit=$?' 2>&1
        echo "\$ (root login, user_root_t) wt_probe -a -f"
        "$wt" ssh '/data/wingtip/bin/wt_probe -a -f; echo exit=$?' 2>&1
    } >>"$out/action.txt"
    fi
    ;;
*) echo "unknown action $action" >&2; exit 2 ;;
esac

# wait for the replay to end, then 20 s for coasting and the TA hold to run out (ssh may time out
# while the spinners hold both vCPUs: sshd runs below them, which is the point of the test)
until "$wt" ssh 'while pidin -F "%N" | grep -q "^wt_play"; do sleep 1; done'; do sleep 5; done
sleep 20
if [ "$action" = attack ] || [ "$action" = spin ]; then
    until "$wt" ssh true; do sleep 5; done
    { echo "--- spinner output (qnxuser)"; asuser 'cat /tmp/wp5-spin.txt' 2>&1; } >>"$out/action.txt"
fi
"$wt" ssh 'cat /data/wingtip/log/alert/alerts.txt' >"$out/$id.alerts"
"$wt" ssh 'echo "--- wt_play"; cat /data/wingtip/log/wp5-play.txt
           echo "--- rf1090 / annunciator"; /data/wingtip/bin/wt_stat /dev/rf1090; cat /dev/annunciator
           echo "--- slm.out"; cat /data/wingtip/log/slm.out
           echo "--- ham.log"; cat /data/wingtip/log/ham.log
           for c in decode panel annunciator; do echo "--- $c.log"; tail -40 /data/wingtip/log/$c/$c.log; done' >"$out/logs.txt" 2>&1 || true
"$wt" stop >/dev/null 2>&1 || true
grep -E '^(TA|CLR) |misses=[1-9]' "$out/$id.alerts" || true
