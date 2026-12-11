#!/bin/sh
# score_modes.sh - run every replay through wt_sim in both alert modes and score them
# with WP1's scorer.
#   sh src/tools/score_modes.sh            -> results/wp3/{ra,dca}_scores_{combined,lowalt,tcas}.json
# Host build of the same core the QNX processes use, stepped in source time.
set -eu
cd "$(dirname "$0")/../.."
cmake -S . -B build/host >/dev/null
cmake --build build/host --target wt_sim >/dev/null
rev=$(git log -1 --format=%h -- src/core src/host)
mkdir -p results/wp3
for kind in ra dca; do
    for mode in combined lowalt tcas; do
        out=data/raw/alerts-wp3-$kind-$mode
        mkdir -p "$out"
        n=0
        for f in data/raw/replay/"$kind"-*.avr; do
            [ -e "$f" ] || continue
            build/host/wt_sim -m "$mode" "$f" >"$out/$(basename "$f" .avr).alerts"
            n=$((n + 1))
        done
        echo "$kind/$mode: $n replays"
        python3 eval/score_ra.py --pairs "results/${kind}_pairs.json" --alerts "$out" \
            --label "Wingtip core (src/core @ $rev), mode $mode, host wt_sim 100 ms source-time ticks" \
            --out "results/wp3/${kind}_scores_${mode}.json"
    done
done
