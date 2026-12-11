#!/usr/bin/env bash
# ablate.sh: take one safeguard out of a never-shipped build and show the claim it backs fails,
# next to the shipped build holding. All on the secure QNX image, policy enforced.
#
#   WT_VM=... WT_PORT=... eval/ablate/ablate.sh <case> <outdir>
#
# cases
#   sender-check   the annunciator started WITHOUT its sender check (-A wt_alert_t dropped), then
#                  the panel's type (which the policy lets connect to the annunciator, for its
#                  stats) sends DCMD_WT_ANN_SET. Shipped: refused. Ablated: accepted, alarm raised.
#                  Run for both builds, back to back, no replay needed.
#   tcas-only      the alerter runs the TCAS II table alone (-m tcas) instead of combined, on the
#                  real DCA encounter dca-190114 at 1x (eval/wp5/mid_encounter.sh ... none).
#   no-ham         the stack without HAM (its SLM component removed), then the decoder is SIGSTOPped
#                  at source 195 s (eval/wp5/mid_encounter.sh ... hang-decode). Shipped: results/wp5/faults.
# The ablated SLM templates are written into <outdir> from platform/slm/wingtip.slm with one
# sed each, so the diff from the shipped file is exactly one argument.
set -euo pipefail
case_=$1 out=$2
repo=$(cd "$(dirname "$0")/../.." && pwd)
wt=$repo/platform/wt
dca=$repo/data/raw/replay/dca-190114-a53774-a46ef4.avr
mkdir -p "$out"
stamp() { echo "# $(date -u +%FT%TZ) git $(git -C "$repo" rev-parse --short HEAD) eval/ablate/ablate.sh $case_ $out (WT_VM=$WT_VM WT_PORT=$WT_PORT)"; }

probe_panel_set() {   # the panel's type tries to raise the alarm; then read the annunciator
    "$wt" ssh 'echo "\$ (root -> type wt_panel_t, uid 2305, gid 2311) wt_probe -a"
               on -T wt_slm_t on -T wt_panel_t -u 2305:2311 /data/wingtip/bin/wt_probe -a; echo exit=$?
               echo "\$ cat /dev/annunciator; wt_stat /dev/annunciator"
               cat /dev/annunciator; /data/wingtip/bin/wt_stat /dev/annunciator
               echo "\$ pidin: annunciator arguments"; pidin -p annunciator arg | tail -n +2 | head -1' 2>&1
}

case $case_ in
sender-check)
    sed 's# -A wt_alert_t -o 2306# -o 2306#' "$repo/platform/slm/wingtip.slm" >"$out/wingtip-nocheck.slm"
    { stamp; echo "# diff shipped -> ablated:"; diff "$repo/platform/slm/wingtip.slm" "$out/wingtip-nocheck.slm" | sed 's/^/#   /' || true; } >"$out/command.txt"
    for build in shipped ablated; do
        "$wt" stop >/dev/null 2>&1 || true
        if [ $build = ablated ]; then export WT_SLM_FILE=$out/wingtip-nocheck.slm; else unset WT_SLM_FILE; fi
        "$wt" run stack -o a53774 -e 15 >/dev/null
        sleep 2
        { echo "=== $build build"; probe_panel_set; } >"$out/$build.txt"
        "$wt" stop >/dev/null 2>&1 || true
    done
    unset WT_SLM_FILE
    ;;
tcas-only)
    sed 's#-o @OWNSHIP@ -e @ELEV_FT@ -P wt_panel_t#-m tcas -o @OWNSHIP@ -e @ELEV_FT@ -P wt_panel_t#' \
        "$repo/platform/slm/wingtip.slm" >"$out/wingtip-tcas.slm"
    { stamp; echo "# diff shipped -> ablated:"; diff "$repo/platform/slm/wingtip.slm" "$out/wingtip-tcas.slm" | sed 's/^/#   /' || true; } >"$out/command.txt"
    WT_SLM_FILE=$out/wingtip-tcas.slm "$repo/eval/wp5/mid_encounter.sh" "$dca" none 0 "$out/run"
    ;;
no-ham)
    # HAM's component and every <SLM:depend>ham</SLM:depend> removed: stopping HAM at run time is no
    # ablation, because SLM restarts it (repair restart) and takes its dependants down with it.
    awk '/<SLM:component name="ham">/ {skip = 1} !skip && !/<SLM:depend>ham<\/SLM:depend>/ {print}
         skip && /<\/SLM:component>/ {skip = 0}' "$repo/platform/slm/wingtip.slm" >"$out/wingtip-noham.slm"
    { stamp; echo "# diff shipped -> ablated:"; diff "$repo/platform/slm/wingtip.slm" "$out/wingtip-noham.slm" | sed 's/^/#   /' || true; } >"$out/command.txt"
    WT_SLM_FILE=$out/wingtip-noham.slm "$repo/eval/wp5/mid_encounter.sh" "$dca" hang-decode 195 "$out/run"
    ;;
*) echo "case: sender-check, tcas-only or no-ham" >&2; exit 2 ;;
esac
echo "ablate: $case_ -> $out"
