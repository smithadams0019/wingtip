# Building and running Wingtip

| | |
|---|---|
| QNX | QNX Software Development Platform 8.0 (kernel `QNX 8.0.0`), installed at `~/qnx800` |
| Target | x86_64, QEMU 10.2 with KVM: 2 vCPUs, 1 GB RAM, virtio GPU (Screen), user-mode network |
| Toolchain | `qcc -Vgcc_ntox86_64` (GCC 12.2.0), `mkqnximage`, `mkifs`, `secpolcompile` from the SDP |
| Host | Linux x86_64 with `/dev/kvm`, gcc or clang, CMake 3.16+, Python 3.9+, `curl`. No root needed |

Every command below runs from the repository root.

## 1. Host: core, tests, simulator

The decoder, tracker and alert logic are portable C11 in `src/core`. The host build runs them
under unit tests and as `wt_sim`, which plays a recording through the same code with 100 ms
ticks in recorded time.

```sh
cmake -S . -B build/host && cmake --build build/host     # -Wall -Wextra -Werror
ctest --test-dir build/host                              # 6 suites: modes, cpr, track, tcas, lowalt, pipeline
make -C src/panel test                                   # panel layout, stroke font, scene pixels: 179 checks
make -C eval/df17enc test                                # DF17 encoder against the book's frames: 84 checks
(cd eval && python3 -m unittest test_eval)               # scoring script: 10 tests
```

## 2. QNX binaries (qcc 12.2, x86_64)

```sh
source ~/qnx800/qnxsdp-env.sh
cmake -S . -B build/qnx -DCMAKE_TOOLCHAIN_FILE=src/cmake/qnx-x86_64.cmake
cmake --build build/qnx            # rf1090 decode track alert annunciator wt_play wt_stat wt_probe
make -C src/panel qnx              # panel (Screen client); copied to build/qnx/panel
```

Both builds use `-std=c11 -Wall -Wextra -Werror`. `libham.a` is linked statically, so the
binaries also run on an image without `libham.so.2`.

## 3. The guest image

`platform/wt` drives everything on the QNX side. Settings come from the environment:

| Variable | Default | Meaning |
|---|---|---|
| `WT_VM` | `~/wingtip-vm/vm` | where the image is built and the guest runs |
| `WT_CACHE` | `~/wingtip-vm/cache` | downloaded packages and the dump1090 build |
| `WT_KEY` | `~/wingtip-vm/guest_key` | ssh key put into the image (root and `qnxuser` log in only with it) |
| `WT_PORT` | `2282` | host port forwarded to the guest's ssh |
| `WT_CAP` | `17` | `procnto -P` priority cap |
| `WT_BUILD` | `build/qnx` | where the Wingtip binaries are taken from |
| `WT_AUDIO` | `none` | `pa` sends the guest's PC speaker to the host's PulseAudio |

```sh
source ~/qnx800/qnxsdp-env.sh
mkdir -p ~/wingtip-vm && ssh-keygen -t ed25519 -N '' -f ~/wingtip-vm/guest_key   # once
platform/wt fetch          # pinned packages + dump1090 (qnx-ports fork) built with qcc, once
platform/wt image          # secure image: policy pushed at boot and immutable, procnto -P 17
platform/wt boot           # headless; `platform/wt boot --window` shows the cockpit display
platform/wt deploy         # copy build/qnx/* to /data/wingtip/bin on the guest
```

`platform/wt image develop` builds the same layout with `secpolgenerate` recording instead of
enforcing; that is how `platform/secpol/system.pol` was made. `platform/README.md` explains
the image, the policy, the cap and the supervision in detail.

`platform/wt fetch` downloads only what `platform/ports/sources.lock` names and refuses a
package whose sha256 differs. Third-party licences are listed there and in `THIRD-PARTY.md`.

## 4. Run it

```sh
platform/wt run modes1        # dump1090 decodes its real IQ file modes1.bin on the guest
platform/wt run stack -o a53774 -e 15                  # start the stack: ownship ICAO, field elevation ft
platform/wt run modes1-live   # the same 194 frames written into /dev/rf1090
platform/wt run replay data/raw/replay/dca-190114-a53774-a46ef4.avr   # one encounter, alert log back
platform/wt run cap           # qnxuser (uid 1000) tries SCHED_FIFO 63, 18, 17 and 16
platform/wt run hang decode   # SIGSTOP the decoder: HAM kills it, SLM restarts it
platform/wt run cycle 3       # run -> stop -> run, three times
platform/wt stop              # stop the stack (in type wt_ctl_t)
platform/wt off               # power off the guest (by its own pidfile)
```

Each `run` writes a log with the command, the guest's `uname` and `secpol -Q` at the top
into `results/platform/` (or `$WT_RESULTS`).

## 5. Data: download scripts, not data

The encounters come from ADS-B Exchange's free sample day, 1 January 2025. ADS-B Exchange
offers it "for testing and evaluation" and states no open licence, so the repository ships
the scripts and never the data. `data/SOURCES.md` lists every source and its terms.

```sh
make -C eval/df17enc                        # build the DF17 encoder (build/eval/trace2avr)
python3 eval/ra_pairs.py --day 2025-01-01   # real TCAS RAs + both traces -> results/ra_pairs.json
python3 eval/dca_pairs.py --day 2025-01-01  # helicopter/airliner pairs near DCA -> results/dca_pairs.json
python3 eval/make_replays.py                # -> data/raw/replay/ra-*.avr  (not committed)
python3 eval/make_replays.py --pairs results/dca_pairs.json   # -> data/raw/replay/dca-*.avr
python3 -m venv .venv-check && .venv-check/bin/pip install pyModeS
.venv-check/bin/python eval/crosscheck_replay.py data/raw/replay/*.avr   # independent decode of every frame
```

The replays carry only positions each aircraft broadcast itself (`adsb_icao`), re-encoded
as standard DF17 frames at their recorded times; nothing is interpolated.

## 6. Score the runs

```sh
sh eval/run_host_sim.sh ra                     # host: every RA replay through wt_sim, scored
sh eval/run_host_sim.sh dca
WT_VM=... WT_PORT=... eval/wp5/run_all.sh results/wp5/replays   # guest: all 35 replays at 1x
python3 eval/score_ra.py --pairs results/ra_pairs.json --alerts results/wp5/replays \
    --label "QNX guest, secure image" --out results/ra_scores_qnx.json
```

`lead_s` is the real RA time (or the closest approach, for DCA) minus the start of the
Wingtip traffic advisory naming that intruder. Positive means Wingtip spoke first.

## 7. Submission assets

```sh
python3 brand/make_brand.py          # logo SVG + PNGs (Pillow for the PNGs)
```
