#!/usr/bin/env bash
# take_term.sh: run commands on the guest over ssh and keep every line with the host time.
#
#   WT_PORT=... submission/tools/take_term.sh <out.jsonl> 'guest command' ['guest command' ...]
#   A command starting with "host:" runs on the host instead (e.g. host:platform/wt run cap).
# Each command is written as a "$ ..." line (root@wingtip, or the host prompt), then its output.
# The video renders these lines at the pace they arrived; nothing is retyped by hand.
set -uo pipefail
out=$1; shift
: "${WT_PORT:?}" "${WT_KEY:=$HOME/wingtip-vm/guest_key}"
stamp() { python3 -u -c '
import sys, time, json
src = sys.argv[1]
for line in sys.stdin:
    print(json.dumps({"t": round(time.time(), 3), "src": src, "line": line.rstrip("\n")}), flush=True)' "$1"; }
for c in "$@"; do
    if [ "${c#host:}" != "$c" ]; then
        echo "host\$ ${c#host:}" | stamp host >>"$out"
        bash -c "${c#host:}" 2>&1 | stamp host >>"$out"
    else
        echo "# $c" | stamp guest >>"$out"
        ssh -i "$WT_KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR \
            -o BatchMode=yes -p "$WT_PORT" root@127.0.0.1 "$c" 2>&1 | stamp guest >>"$out"
    fi
    sleep 0.5
done
