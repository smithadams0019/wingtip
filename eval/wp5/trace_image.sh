#!/usr/bin/env bash
# trace_image.sh: build the latency-measurement image = the shipped secure image plus
# eval/wp5/trace.pol (the `trace` ability for the frame-to-TA path and root's tracelogger).
# Works on a copy of platform/ so the shipped policy files are untouched:
#   WT_VM=~/wingtip-vm/vm-trace WT_BUILD=... eval/wp5/trace_image.sh [overlay.pol]
# The overlay defaults to eval/wp5/trace.pol; eval/wp5/feed17.pol is the radio-feeder priority test.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
stage=${WT_TRACE_STAGE:-$HOME/wingtip-vm/trace-platform}
rm -rf "$stage"; mkdir -p "$stage"
cp -a "$repo/platform" "$stage/platform"
overlay=${1:-$repo/eval/wp5/trace.pol}
cat "$overlay" >>"$stage/platform/secpol/wingtip.pol"
"$stage/platform/wt" image secure
echo "image: $WT_VM (policy = platform/secpol/{system,wingtip}.pol + $overlay)"
