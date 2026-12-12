<p align="center"><img src="brand/logo-wide.png" alt="Wingtip" width="600"></p>

# Wingtip

**An ADS-B In traffic alert on QNX 8.0.** Wingtip listens to the 1090 MHz broadcasts other
aircraft send, tracks them, and when one is closing on you it puts **TRAFFIC** on a cockpit
display and sounds a chime, inside a 100 ms decision cycle the kernel holds it to.

On the secure QNX guest, replaying real traffic from 1 January 2025:
- a helicopter passing 0.35 nm from an airliner landing at Washington National: **TRAFFIC
  34.4 s before closest approach**, 0 missed deadlines;
- 33 encounters in which a certified TCAS told real pilots to climb or descend: **Wingtip
  spoke first in 97% of them, median 14.7 s earlier**;
- frame to alarm in 34 ms (p50); 0 missed alert deadlines in all 35 runs, including a 10x
  frame flood; decoder or display killed mid-approach and back in 1.0 s with the TA unchanged;
- five paired runs, POLICY ON against POLICY OFF, one safeguard pulled each time (policy,
  feeder priority, sender check, combined alert test, HAM): with it gone the crew sees the
  warning late, never, or a wrong process can silence it.

Wingtip is a research build. It is not certified and makes no claim to be.

## Why it matters

On 29 January 2025 an American Eagle CRJ700 and an Army UH-60 collided near Washington
National. 67 people died. The airliner broadcast its position on ADS-B Out; it had no ADS-B In
receiver, so nothing on its flight deck could show or sound the helicopter (the helicopter
was not broadcasting either). The NTSB's final report (AIR-26-02, 27 January 2026) found that
a collision avoidance system using ADS-B In with directional traffic symbols "could have"
given the crew the chance to act earlier, and recommended (**A-26-31**) that the FAA require
every aircraft that must broadcast ADS-B Out to also carry ADS-B In with a traffic display
and an alert the pilot can hear. ADS-B Out has been mandatory in that airspace since 2020
(14 CFR 91.225); ADS-B In is not.

The risk was not one night. Between October 2021 and December 2024 the NTSB counted
**15,214** occasions at DCA when a commercial airplane and a helicopter were under 1 nm apart
and under 400 ft apart in height (AIR-25-01). In the UK the Airprox Board assessed **298**
airprox in 2024, 208 of them between aircraft (Blue Book 40).

Wingtip is that device class: ADS-B In, a traffic display, an audible alert. Its job is to
keep the alert on time when the processor is busy, the radio is noisy, or another program
misbehaves, and that is the job QNX is for. It hears aircraft that broadcast ADS-B; one that
does not broadcast is not on its display.

Sources, all fetched and read: NTSB DCA25MA108 and AIR-26-02
(ntsb.gov/investigations/AccidentReports/Reports/AIR2602.pdf), AIR-25-01
(ntsb.gov/investigations/AccidentReports/Reports/AIR2501.pdf), 14 CFR 91.225 (ecfr.gov),
UK Airprox Board annual summary (airproxboard.org.uk).

## How it works

```
   1090 MHz frames                                              cockpit
 (dump1090 IQ decode,         +-----------+  MsgSend   +-------+  snapshot  +-------+  MsgSend (reply only)  +-------+
  or a recorded replay)  ---> |  rf1090   | ---------> |decode | ---------> | track | <--------------------  | alert | <--- panel (Screen)
        write()               | /dev/rf1090| read()    +-------+   feed     +-------+                        +-------+
                              +-----------+   SCHED_SPORADIC                                     100 ms pulse  |  devctl
                                                                                                               v
                                                                                                        /dev/annunciator
                                                                                                         (PC speaker)
```

Six processes, each in its own uid and its own secpol type, started and restarted by SLM
(`platform/slm/wingtip.slm`), with HAM watching for one that hangs:

| Process | Type / uid | Does |
|---|---|---|
| `rf1090` | `wt_rf1090_t` / 2301 | The radio boundary. A resource manager at `/dev/rf1090`: feeders write frame lines, it size-checks and timestamps each one with `ClockCycles()`, the decoder reads binary records. |
| `decode` | `wt_decode_t` / 2302 | CRC-24, DF17/18 decoding, CPR position decoding (global and local). Runs SCHED_SPORADIC: 20 ms of budget every 100 ms at priority 18, then drops to 8, so a frame flood cannot take the CPU from the alerter. |
| `track` | `wt_track_t` / 2303 | Track table: coasting, stale-track drop, jump rejection, the ownship. Serves feeds from the decoder and snapshots to the alerter, and checks the sender's type on every message. |
| `alert` | `wt_alert_t` / 2304 | Wakes on a 100 ms kernel timer pulse (SCHED_FIFO 30), asks for a snapshot, decides. Two tests: a low-altitude protection zone (30 s look-ahead, TSAA criteria from MIT ICAT-2012-9) OR the TCAS II v7.1 traffic advisory thresholds (FAA Table 2). Counts every tick that runs late against a 50 ms deadline. |
| `annunciator` | `wt_annunc_t` / 2306 | `/dev/annunciator`. The only process allowed to touch I/O ports: it drives the PC speaker (PIT channel 2, port 0x61) for the two-tone chime, and accepts `DCMD_WT_ANN_SET` only from the alert type. |
| `panel` | `wt_panel_t` / 2305 | The cockpit display on QNX Screen: heading-up plot, TCAS-style symbols, TRAFFIC banner, clock-position callout, the reason, the alerter's own deadline record. Asks the alerter every 100 ms; draws nothing the alerter has not just confirmed. |

The kernel runs with `procnto -P 17`: a thread whose type lacks the `priority` ability cannot
be scheduled at 17 or above, and every Wingtip real-time thread sits at 17-30.

## QNX, item by item

Read it like a checklist: the item, then where it is, then what it buys.

```
RADIO BOUNDARY ............ resmgr_attach, iofunc_*, io_write/io_read/io_devctl, io_unblock
                            src/qnx/rf1090.c
                            One place where untrusted bytes from the air enter. Bad lines are
                            counted and dropped before any parser sees them; a blocked reader is
                            released with EINTR so the stack can always be stopped.

TYPED HAND-OFFS ........... name_attach, name_open, MsgSend/MsgReceive/MsgReply
                            src/qnx/track.c, src/qnx/alert.c, src/qnx/decode.c, src/panel/panel.c
                            Fixed-size messages, checked type and version. The alerter only ever
                            replies, so a stopped or slow panel cannot hold up an alert.

SENDER CHECK .............. _msg_info.type_id, secpol_get_type_id
                            src/qnx/wt_rt.c (wt_peer_ok), used by track and annunciator
                            Every message is checked against the type allowed to send it: only
                            the decoder may feed, only the alerter may snapshot or sound.

ALERT CLOCK ............... timer_create + SIGEV_PULSE (100 ms), SCHED_FIFO 30, mlockall
                            src/qnx/alert.c
                            The decision runs every 100 ms whether frames arrive or not; stale
                            tracks age out on the kernel's clock. Lateness is measured per tick.

FLOOD BUDGET .............. SCHED_SPORADIC (sched_ss_low_priority, replenish period)
                            src/qnx/decode.c, src/qnx/wt_rt.c (wt_sched_sporadic)
                            Dense airspace or a spoofer can only spend 20 ms of every 100 ms at
                            the decoder's real-time priority.

BOUNDED WAITS ............. TimerTimeout on MsgSend and read
                            src/qnx/decode.c, src/qnx/alert.c, src/panel/panel.c
                            No Wingtip process waits forever on another; the panel shows
                            TFC FAIL instead of an old picture.

LEAST PRIVILEGE ........... secpol types + platform/secpol/wingtip.pol, secpol_transition_type
                            platform/secpol/, src/qnx/wt_rt.c
                            The decoder, which parses radio input, can reach rf1090 and the
                            tracker and nothing else. Policy pushed at boot, immutable.

PRIORITY CAP .............. procnto -P 17, radio feeders started with on -p 17
                            platform/wt (image step), platform/secpol/wingtip.pol
                            A login cannot run at or above 17, so it can outrank neither the
                            alert path nor the radio feeder.

ONE HAND ON THE SPEAKER ... ThreadCtl(_NTO_TCTL_IO), in8/out8, secpol `io` for one type
                            src/qnx/annunciator.c
                            The chime has a path that does not depend on the display, and no
                            other process can drive or silence it.

COCKPIT DISPLAY ........... screen_create_context, screen_create_window, screen_post_window,
                            screen_read_window
                            src/panel/panel.c, src/panel/pn_qnx.c
                            The traffic picture on QNX Screen, drawn in software with Wingtip's
                            own stroke font; screen_read_window gives guest-side screenshots.

SUPERVISION ............... SLM (repair restart), HAM (ham_attach_self, ham_heartbeat)
                            platform/slm/wingtip.slm, src/qnx/wt_rt.c
                            A process that dies is restarted; one that hangs is killed by HAM
                            and then restarted.

TIMING EVIDENCE ........... TraceEvent user events 100-106, tracelogger
                            src/qnx/wt_rt.h (wt_trace), eval/wp5/latency.py
                            Radio-in to annunciator latency, frame by frame.

REAL RADIO SAMPLES ........ qnx-ports dump1090, built with qcc for x86_64
                            platform/wt fetch, platform/ports/sources.lock
                            dump1090's real IQ recording decoded on QNX and written into
                            /dev/rf1090.
```

## What we measured

Every number below comes from a file in `results/` (or `submission/footage/`) that records the
command that made it. QEMU 10.2 with KVM on a desktop host, QNX 8.0 x86_64, the secure image
(policy enforced and immutable, `procnto -P 17`) unless it says otherwise.

**Real encounters.** ADS-B Exchange's free sample day, 1 January 2025, holds 2,778 TCAS
resolution advisories that name their threat: 102 encounters, 62 below 10,000 ft over the US,
33 where both aircraft broadcast enough to replay (`results/ra_pairs.json`, every exclusion
counted by reason). Each replay is the two aircraft's own ADS-B positions re-encoded as DF17
frames at their recorded times; an independent decoder (pyModeS) agrees with all 23,564 frames
(`results/replay_crosscheck.txt`).

- All 33 through the full stack on the guest, a fresh stack each: **32 of 33** traffic
  advisories came before the real TCAS resolution advisory, **median 14.7 s** earlier (0.9 to
  38.8 s); one came 0.1 s after (`results/wp5/ra_scores_with_1x_check.json`). Every TA came at
  the same instant as the host build of the same core, to the 0.1 s the scorer keeps
  (`results/wp5/qnx_vs_host.txt`: 15 at 1x; 18 at 4x match, and the 6 that lagged at 4x, where
  the tracker projects by wall time, match when re-run at 1x).
- **The DCA pairs** (`results/dca_scores.json`): TRAFFIC 34.4 s and 8.1 s before closest
  approach. 0 missed alert deadlines in any of the 35 runs.
- In normal traffic the same day (711 pairs that came within 5 nm and 2,000 ft but never
  inside 1 nm and 1,000 ft), 6 drew a TA on the host replay (`results/wp3/normal_pairs.json`).

**Radio to alarm** (`results/wp5/latency.txt`; tracelogger user events 100-106 on a copy of the
secure image that adds only the `trace` ability):

| Leg | 1x p50 / p99 | 10x frame flood p50 / p99 |
|---|---|---|
| frame into `/dev/rf1090` -> in the tracker | 0.025 / 0.137 ms | 0.025 / 0.088 ms |
| frame -> alert decision (waits for the 100 ms tick) | 47 / 97 ms | 50 / 99.7 ms |
| TA: frame -> annunciator | 34 ms (n=3) | 33 / 92 ms (n=43) |

0 missed deadlines and 0 rf1090 overruns in all 35 flood runs.

**Faults mid-approach** (`results/wp5/faults.txt`, DCA replay at 1x): decoder killed 10.6 s
before the TA, back in 1.0 s; decoder frozen with SIGSTOP, killed by HAM at 2.85 s and back at
3.85 s; panel killed while TRAFFIC was showing, back in 1.0 s with the TA on glass. In all three
the TA ran 205.59-245.60 s as normal, with one chime and 0 missed deadlines.

**Attacks** (`results/wp5/attacks.txt`): 8 of 8 wrong senders refused (login, feeder, decoder,
panel and root types). Two FIFO 16 spinners from a login for the whole approach on the shipped
image (feeder at 17): TA 205.59-245.60, one chime, 0 missed deadlines
(`results/wp5/attack/dca-190114-spin-shipped-feed17/`; the panel was restarted once by HAM as
the spinners started, the alert path was untouched). HAM soak on that image: 120 s, 0 kills.

**Take one safeguard out.** Each row is a never-shipped build with one safeguard removed,
next to the shipped build, on the same encounter (`eval/ablate/`, `results/ablation/`,
`submission/footage/ATTACK.md`, `results/wp5/attack/`):

| Safeguard removed | Shipped build | Ablated build |
|---|---|---|
| Enforced secpol (open image) | login's 2 x FIFO 63 refused; TA 34.4 s before CPA | granted; alerter starved, HAM killed 2; TA 6.8 s before CPA |
| Feeder at 17 (was 10) | 2 x FIFO 16 login spinners: TA as normal, 1 chime | radio starved: TA at 216.8 s, cleared at once |
| Annunciator sender check | panel's type sends "silence": refused | accepted |
| Combined test (TCAS table only) | TA 34.4 s before CPA | no TA, no chime |
| HAM | frozen decoder replaced in 3.85 s; TA as normal | never replaced; no TA, no chime |

`dump1090` (qnx-ports, qcc) decodes `modes1.bin` on the guest: 194 frames, byte-identical to a
host build, all 194 through `/dev/rf1090` with `bad_lines=0` (`results/platform/modes1-*.log`).

## Try it

`BUILD.md` has everything: QNX SDP 8.0, the x86_64 QEMU target, qcc 12.2, the `platform/wt`
commands and the data scripts. The short version:

```sh
cmake -S . -B build/host && cmake --build build/host && ctest --test-dir build/host
source ~/qnx800/qnxsdp-env.sh
cmake -S . -B build/qnx -DCMAKE_TOOLCHAIN_FILE=src/cmake/qnx-x86_64.cmake && cmake --build build/qnx
make -C src/panel qnx
platform/wt fetch && platform/wt image && platform/wt boot --window && platform/wt deploy
platform/wt run replay data/raw/replay/dca-190114-a53774-a46ef4.avr
```

## Where things are

| Path | What |
|---|---|
| `src/core/` | portable C11: Mode S decoding, CPR, tracker, the two alert tests, alert log |
| `src/qnx/` | the QNX processes and their shared helpers (`wt_rt.c`, `wt_ipc.h`) |
| `src/panel/` | the Screen display, its stroke font and scene (host-tested) |
| `src/host/wt_sim.c` | the same core stepped through a replay on the host |
| `tests/` | unit tests: modes, CPR, track, TCAS thresholds, low-altitude zone, pipeline |
| `platform/` | image, policy, SLM, `wt` script; `platform/README.md` |
| `eval/` | data download, encounter finding, DF17 encoder, scoring, proof-run scripts |
| `results/` | every measured number, each with its command |
| `docs/` | interfaces, panel, platform notes, replay format |
| `submission/` | Devpost text, video tools and takes, gallery |
| `brand/` | logo (drawn from the panel's own font: `brand/make_brand.py`) |

## Licence

MIT for Wingtip's code (`LICENSE`). dump1090 (BSD-3-Clause), the QNX packages and the ADS-B
Exchange data are downloaded by scripts, never committed; `THIRD-PARTY.md` and `data/SOURCES.md`
list their terms.
