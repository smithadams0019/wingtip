#!/bin/bash
# wp3_e2e.sh - run one replay end to end on a QNX 8.0 guest with the five Wingtip
# processes started by hand (no SLM, no policy), and bring the logs back.
#
#   [WT_MODE=combined|lowalt|tcas] src/tools/wp3_e2e.sh <ssh_port> <replay.avr> <outdir> [wt_play options...]
#
# Needs: binaries in build/qnx (cmake QNX build), a guest reachable as root on
# 127.0.0.1:<ssh_port> with ~/wingtip-vm/guest_key. The SLM/secpol launch for the shipped
# image is platform/wt (WP2); this script is the WP3 bring-up path.
set -euo pipefail
port=$1; replay=$2; out=$3; shift 3
here=$(cd "$(dirname "$0")/../.." && pwd)
key=$HOME/wingtip-vm/guest_key
opts=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR)
ssh_q() { ssh -i "$key" -p "$port" "${opts[@]}" root@127.0.0.1 "$@"; }

own=$(awk '$1=="#" && $2=="ownship" {print $3; exit}' "$replay")
elev=$(awk '$1=="#" && $2=="elev_ft" {print $3; exit}' "$replay")
elev=${elev:-0}
[ -n "$own" ] || { echo "no '# ownship' in $replay" >&2; exit 2; }
id=$(basename "$replay" .avr)
dir=/data/wingtip/e2e

ssh_q "slay -f rf1090 decode track alert annunciator 2>/dev/null; rm -rf $dir; mkdir -p $dir; true"
scp -q -i "$key" -P "$port" "${opts[@]}" "$here"/build/qnx/{rf1090,decode,track,alert,annunciator,wt_play,wt_stat} \
    "$replay" root@127.0.0.1:$dir/

# Start order follows the data path backwards: nothing sends to a server that is not there.
ssh_q "cd $dir && (./track > track.out 2>&1 &) && (./annunciator > annunciator.out 2>&1 &) &&
       sleep 0.3 && (./alert -m ${WT_MODE:-combined} -o $own -e $elev -l $id.alerts > alert.out 2>&1 &) &&
       (./rf1090 > rf1090.out 2>&1 &) && sleep 0.3 && (./decode > decode.out 2>&1 &) && sleep 0.5 &&
       pidin -F '%a %b %N %p %J' | grep -E 'rf1090|decode|track|alert|annunc' > pidin.txt"
ssh_q "cd $dir && ./wt_play $* $id.avr > wt_play.out 2>&1"
# Let coasting (8 s) and the TA hold (8 s) run out so every TA has its CLR.
sleep 20
ssh_q "cd $dir && ./wt_stat > wt_stat.out; cat /dev/annunciator > annunciator.state;
       uname -a > uname.txt; slay -f rf1090 decode track alert annunciator; true"

mkdir -p "$out"
ssh_q "cd $dir && tar cf - $id.alerts *.out pidin.txt annunciator.state uname.txt" | tar xf - -C "$out"
{
    echo "# $(date -u +%FT%TZ) WT_MODE=${WT_MODE:-combined} src/tools/wp3_e2e.sh $port $replay $out $*"
    echo "# git $(git -C "$here" rev-parse --short HEAD)"
} > "$out/command.txt"
grep -E '^(TA|CLR) ' "$out/$id.alerts" || echo "(no TA)"
