# Wingtip platform: the QNX 8.0 guest

Everything needed to turn the Wingtip binaries into a running, supervised, locked-down QNX
system: the image, the security policy, the launch configuration, the priority cap, and the
radio input from dump1090. One script, `platform/wt`, drives all of it.

- **QNX**: SDP 8.0 (`~/qnx800`), kernel `QNX 8.0.0 2026/10/30` on the guest.
- **Target**: QEMU 10.2 x86_64 with KVM, 2 vCPUs, 1 GB, virtio GPU, user-mode networking.
- **Toolchain**: `qcc -Vgcc_ntox86_64` (GCC 12.2.0), `mkqnximage`, `mkifs`, `secpolcompile`.
- **Host**: Linux x86_64 with `/dev/kvm`; no root needed at any step.

## Quick start

```sh
source ~/qnx800/qnxsdp-env.sh
platform/wt fetch          # third-party inputs + dump1090 cross-build (once)
platform/wt image          # secure image: policy pushed at boot, procnto -P 17
platform/wt boot           # headless; --window shows the cockpit display
platform/wt deploy         # copy build/qnx/{rf1090,decode,track,alert,annunciator,...}
platform/wt run stack -o a1270b -e 0     # start the stack (ownship ICAO, field elevation ft)
platform/wt run modes1-live              # dump1090 decodes modes1.bin into /dev/rf1090
platform/wt run replay data/raw/replay/<id>.avr   # play an encounter, collect the alert log
platform/wt stop           # stop the stack
platform/wt off            # power the guest off (kills only the pid in its own pidfile)
```

`platform/wt` with no arguments prints every command. Settings come from the environment:
`WT_VM` (default `~/wingtip-vm/vm`), `WT_PORT` (2282), `WT_KEY` (`~/wingtip-vm/guest_key`, the
ssh key put in the image), `WT_CAP` (17), `WT_BUILD` (`build/qnx`), `WT_AUDIO` (`none`, or
`pa` to send the guest's PC speaker to the host's PulseAudio).

## What the image contains

`platform/wt image` runs `mkqnximage --type=qemu --arch=x86_64 --slm=yes --secpol=secure` with
snippets it writes into `$WT_VM/local/snippets`, then rebuilds the IFS with the cap:

| Piece | Where it comes from | Where it lands |
|---|---|---|
| Screen + virtio GPU driver | apk `qnx-screen`, `qnx-screen-virtio` 8.0.5 (and their EGL, GLES, Vulkan, libdrm) | `/system/bin`, `/system/lib` |
| Screen configuration | `platform/image/graphics.conf` | `/system/etc/wingtip/graphics.conf` |
| Screen start at boot | boot SLM component `wt-screen` (type `screen_t`), then `drop_privileges` | `/dev/screen` |
| HAM | SDP `usr/sbin/ham`, `hamctrl`, `libham.so.2` | `/system/bin`, `/system/lib` |
| dump1090 | qnx-ports fork, commit pinned in `ports/sources.lock`, cross-built by `wt fetch` | `/data/wingtip/bin/dump1090` |
| modes1.bin | `testfiles/modes1.bin` from the same dump1090 checkout (real 2 MS/s IQ) | `/data/wingtip/share/` |
| Wingtip binaries | `build/qnx/*` if present at image time; `wt deploy` refreshes them | `/data/wingtip/bin` |
| Security policy | `secpol/system.pol` + `secpol/wingtip.pol`, compiled into the IFS | `/proc/boot/secpol.bin`, pushed by `secpolpush` before anything else starts |
| Kernel cap | `procnto-smp-instr -P 17` in `output/build/ifs-wingtip.build` | `output/ifs-wingtip.bin` |

Root and `qnxuser` get random passwords at every image build; both log in only with the ssh
key. `qnxuser` (uid 1000) is the unprivileged login the cap test attacks from.

Nothing downloaded is committed. `ports/sources.lock` names every input with its sha256 (apks)
or commit (git), and its licence; `wt fetch` refuses a file whose checksum does not match.

## The priority cap

`procnto -P 17`: a thread whose type lacks the `priority` ability cannot be scheduled at 17 or
above. 17 sits below io-sock and the disk driver (both 21 on this image) and below every
Wingtip real-time thread (decode 18, rf1090 22, track 24, annunciator 29, alert 30). Wingtip uses 17 so a login's spinner tops out at 16, under the decoder's sporadic priority as
well. The radio feeders (`wt_feed_t`: dump1090, wt_play) are started with `on -p 17`, so a login
cannot starve the radio input either (results/wp5/attacks.txt, results/ablation/ABLATION.md).

The cap holds only because the policy is enforced. On a develop image (secpolgenerate running)
every ability is granted and logged, so the same login reaches 63; the test therefore runs on
the secure image: `platform/wt run cap` (log in `results/platform/cap-*.log`).

## The security policy

`secpol/system.pol` is what `secpolgenerate` recorded for the stock services on a develop boot
of this image (`platform/wt image develop`, `boot`, use the system, `platform/wt pull-policy`),
turned into the file by `secpol/trim-recorded.py`, which makes two edits: Screen keeps
`mem_phys` without the boot-specific address ranges, and `user_qnxuser_t` loses `priority`
and `xprocess_query`. `secpol/wingtip.pol` holds the Wingtip types, written by hand and checked
against a develop-boot recording of the running stack. See its header for the rules in plain
words; the short version is that the decoder, which parses bytes that came off the air, can
read `/dev/rf1090` and talk to the tracker and nothing else.

## Launch and supervision

`slm/wingtip.slm` is the stack's own SLM configuration, run by a second `slm` at
`/dev/wingtip/slm` in type `wt_slm_t`. Each component runs in its own uid (2301-2306) and type;
`repair restart` brings a dead one back. HAM (`wt_ham_t`) starts first and handles the case SLM
cannot see, a process that is alive but stuck: a process that attaches to HAM with a 1 s
heartbeat and misses three beats is killed by HAM, and SLM restarts it. `platform/wt run ham`
shows it on the secure image with `tools/wt_hambeat.c`, and `platform/wt run hang decode` with the
real decoder (SIGSTOP: HAM kills it, SLM restarts it). HAM runs with gid 2312 and umask 002, so
only processes given group 2312 by SLM (alert, decode, panel) can register and beat.
`platform/wt stop` works in its own type, `wt_ctl_t`, the only one allowed to control the
Wingtip slm and HAM; `platform/wt run cycle 3` checks run -> stop -> run three times. `@OWNSHIP@` and
`@ELEV_FT@` are filled in by `wt run`, which also leaves out components whose binary is not on
the guest. `docs/platform-notes.md` has the launch table.

## Files

| File | Purpose |
|---|---|
| `wt` | the build/boot/deploy/run/stop script |
| `image/graphics.conf` | Screen on the virtio GPU |
| `secpol/system.pol`, `secpol/wingtip.pol` | the two halves of the image policy |
| `secpol/recorded-develop.pol`, `secpol/trim-recorded.py` | the raw recording and the script that trims it |
| `slm/wingtip.slm` | the stack's SLM configuration (template) |
| `ports/sources.lock` | pinned third-party inputs with checksums and licences |
| `ports/rtlsdr_absent.c` | "no radio" stand-in for the host reference build of dump1090 |
| `tools/wt_spin.c` | the priority-cap attacker (bounded SCHED_FIFO spinner) |
| `tools/wt_hambeat.c` | HAM heartbeat test: beats, then hangs on purpose until HAM kills it |

## Checks that have run (results/platform/)

- `modes1-*.log`: dump1090 on the guest decodes 194 frames from `modes1.bin`, byte-identical
  to the host build of the same commit.
- `modes1-rf1090-*.log`: those 194 frames written into `/dev/rf1090` by dump1090 running as
  uid 2307 in `wt_feed_t`; `wt_stat` reports `frames_in=194 bad_lines=0`.
- `ham-*.log`: `wt_hambeat` beats three times, stops beating but keeps running, and HAM
  kills it (SIGKILL, exit status 137) about 3-4 s after the last beat.
- `cap-*.log`: as `qnxuser`, SCHED_FIFO 63, 18 and 17 are refused with EPERM; 16 is granted for
  one second and ends; ssh still answers.

All numbers come from a KVM guest on a shared desktop host, not from target hardware.
