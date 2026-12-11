#!/bin/sh
# Run every replay through the Wingtip core on the host (WP3's wt_sim) and score it.
#   sh eval/run_host_sim.sh ra      -> results/ra_scores_host_sim.json
#   sh eval/run_host_sim.sh dca     -> results/dca_scores_host_sim.json
# This is the host build of the same core code the QNX processes use, stepped in source time.
# It is a check before the QNX run, not a substitute for it.
set -eu
cd "$(dirname "$0")/.."
kind=${1:-ra}
cmake -S . -B build/wp1-core -DWT_WERROR=OFF >/dev/null
cmake --build build/wp1-core --target wt_sim >/dev/null
out=data/raw/alerts-wtsim-$kind
mkdir -p "$out"
n=0
for f in data/raw/replay/"$kind"-*.avr; do
    [ -e "$f" ] || { echo "no replays: run python3 eval/make_replays.py first" >&2; exit 1; }
    b=$(basename "$f" .avr)
    build/wp1-core/wt_sim "$f" >"$out/$b.alerts"
    n=$((n + 1))
done
rev=$(git log -1 --format=%h -- src/core src/host)
echo "$n replays through wt_sim (src/core @ $rev)"
python3 eval/score_ra.py --pairs "results/${kind}_pairs.json" --alerts "$out" \
    --label "Wingtip core (src/core @ $rev) via host wt_sim, 100 ms source-time ticks; not the QNX run" \
    --out "results/${kind}_scores_host_sim.json"
