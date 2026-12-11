# Platform notes (WP2 -> WP3, WP4, WP5)

How the Wingtip processes are launched on the guest, what the policy lets each of them do, and
what the platform found while running WP3's binaries on the secure image. The build and boot
steps are in `platform/README.md`.

## How a process is started

`platform/wt run stack -o <ownship> -e <ft>` starts a second `slm` (type `wt_slm_t`, interface
`/dev/wingtip/slm`) with `platform/slm/wingtip.slm`. SLM launches every component **already in
its own uid and secpol type** (`<SLM:user>`, `<SLM:type>`), so the processes are started
without `-T` and never call `secpol_transition_type()`; the `-T` path stays for hand runs.

| Component | uid:gid | Type | Args the platform passes |
|---|---|---|---|
| ham | 0:0 | `wt_ham_t` | `-f /data/wingtip/log/ham.log` |
| track | 2303:2303 | `wt_track_t` | `-D wt_decode_t -A wt_alert_t` |
| annunciator | 2306:2306 | `wt_annunc_t` | `-s -A wt_alert_t -o 2306 -g 2311 -m 0660` |
| alert | 2304:2311 | `wt_alert_t` | `-o <icao> -e <ft> -P wt_panel_t -l /data/wingtip/log/alert/alerts.txt` |
| rf1090 | 2301:2310 | `wt_rf1090_t` | `-u 2301 -g 2310 -m 0660` |
| decode | 2302:2310 | `wt_decode_t` | none |
| panel | 2305:2305 | `wt_panel_t` | none yet (WP4: tell me what it needs) |
| feeders (`dump1090`, `wt_play`) | 2307:2310 | `wt_feed_t` | started by `wt run` with `on -p 17 -T wt_feed_t -u 2307:2310` (priority 17: above a login's 16) |

Group 2310 may open `/dev/rf1090`; group 2311 may open `/dev/annunciator`. Logs: each
component has its own directory `/data/wingtip/log/<name>/` owned by its uid (SLM opens the
log after switching uid).

Priorities are WP3's defaults. The kernel cap is `procnto -P 17`: a thread without the
`priority` ability cannot go to 17 or above. Every Wingtip type is granted exactly the range it
uses (`rf1090 0-22`, `decode 0-18`, `track 0-24`, `alert 0-30`, `annunciator 0-29`,
`panel 0-20`). If a default changes, `platform/secpol/wingtip.pol` has to change with it.

## What the policy allows (enforced, `secpol -Q` reports it immutable)

- `wt_decode_t`: connect to `wt_rf1090_t`, `wt_track_t` (and `wt_ham_t` for a heartbeat). No
  `public_channel`, no spawn, no I/O. It cannot reach the alerter, panel or annunciator.
- `wt_alert_t`: connect to `wt_track_t`, `wt_annunc_t`, `wt_ham_t`; owns `wingtip/alert`.
- `wt_annunc_t`: the only Wingtip type with `io` (PC speaker ports).
- `wt_feed_t`: connect to `wt_rf1090_t` only. Checked: from this type
  `wt_stat` reads `/dev/rf1090` but gets `Operation not permitted` on `/dev/annunciator`.
- `wt_panel_t`: connect to `screen_t`, `wt_alert_t`, `wt_ham_t`. Untested until the panel
  exists; WP4, run it once on `platform/wt image develop` and send me what secpolgenerate
  records (`platform/wt pull-policy`), or tell me what fails.
- Every Wingtip type has `mem_lock` (they `mlockall`).
- Not granted to anyone in the stack: `trace`. If `TraceEvent()` inserts fail under
  tracelogger on the secure image, WP5 tells me and I add it per type.

## Found on the secure image (2026-12-11) - for WP3

1. (fixed by WP3) **Peer type checks refuse the right peer.** With `track -D wt_decode_t -A wt_alert_t` and
   `annunciator -A wt_alert_t`, every message is refused: `decode: send to wingtip/track:
   Operation not permitted`, alert `snap_fail` grows every tick, annunciator `refused` grows.
   The same binaries with the `-D/-A` flags removed (same policy, same uids) pass frames:
   annunciator `commands=1 refused=0`, no decode errors. So the secpol channel rules allow the
   connections and the refusal comes from `wt_peer_ok()`. Likely `ConnectClientInfoExtraArgs()`
   is not returning the client's type the way `peer_check()` expects (flags 0 / ngroups 0), or
   the ids differ. Worth printing `type_id`, `ci.flags` and `r->type_id` once.
2. (fixed by WP3) **`rf1090` does not release a reader on unblock.** `decode` sits REPLY-blocked on rf1090
   (`pidin`: decode REPLY 876574 = rf1090, which is in RECEIVE). When SLM stops the stack it
   signals `decode` first; decode never leaves REPLY, so the stop hangs and track/rf1090/
   decode survive. The `io_unblock` handler has to reply `EINTR` to the blocked read (or the
   channel must not set `_NTO_CHF_UNBLOCK` for that path). Until then `platform/wt stop` reports
   the survivors and `platform/wt off` + `boot` is the reset.

## HAM: what a process adds to be watched (WP3, alert and decode)

HAM runs in the stack (component `ham`, type `wt_ham_t`, `/proc/ham`). SLM already restarts a
process that dies; HAM is for one that is alive but stuck. A process opts in with four calls,
exactly as `platform/tools/wt_hambeat.c` does (link `-lham`):

```c
#include <ha/ham.h>
#include <sys/netmgr.h>
ham_entity_t *e = ham_attach_self("alert", HAMHBEATMIN /* 1 s */, 2, 3, 0);
ham_condition_t *c = ham_condition(e, CONDHBEATMISSEDHIGH, "stuck", HREARMAFTERRESTART);
ham_action_notify_signal(c, "kill", ND_LOCAL_NODE, getpid(), SIGKILL, 0, 0, 0);
/* then, once per second from the loop that must keep running (e.g. every 10th alert tick): */
ham_heartbeat();
```

Three missed 1 s beats -> HAM sends SIGKILL -> SLM's `repair restart` starts the process again.
`platform/wt run ham` proves the HAM half on the secure image: `wt_hambeat` beats three times,
stops beating while staying alive, and HAM kills it (`results/platform/ham-*.log`). The policy
already lets `wt_alert_t`, `wt_decode_t` and `wt_panel_t` connect to HAM. HAM's minimum
period is 1 s, so this catches a hang in about 3-4 s; the 100 ms deadline accounting stays
inside the alerter.

## Evidence so far (results/platform/)

- `modes1-*.log`: dump1090 (qnx-ports fork, qcc x86_64) decodes `modes1.bin` on the secure
  guest: 194 frames, byte-identical to the same source built on the host.
- `modes1-rf1090-*.log`: the same 194 frames written by dump1090 (type `wt_feed_t`, uid 2307)
  into `/dev/rf1090`; `wt_stat` shows `frames_in=194 bad_lines=0`.
- `ham-*.log`: an entity that stops its 1 s heartbeat is killed by HAM about 3-4 s after its
  last beat (exit status 137 = SIGKILL).
- `cap-*.log`: ssh login `qnxuser` (uid 1000, `user_qnxuser_t`, no PRIORITY in its policy)
  asks for SCHED_FIFO 63, 18 and 17: refused (EPERM); 16 is granted, spins 1 s and ends; ssh
  answers afterwards.

## For WP4 (Screen)

Screen runs at boot on the QEMU virtio GPU (`/system/etc/wingtip/graphics.conf`, 1280 x 720,
`rgbx8888`, gles2 blitter), started by the boot SLM, then drops to uid 36. Client libraries
on the guest are the apk 8.0.5 ones (`libscreen.so.1`, `libEGL.so.1`, `libGLESv2.so.1` in
`/system/lib`). Build the panel against the SDP headers as usual. `platform/wt boot --window`
opens a QEMU window showing the guest display (for recording); headless boots use
`-display egl-headless`, where the QEMU monitor `screendump` reports "no surface", so take
screenshots from inside the panel (`screen_read_window()`/`screen_read_display()`) or from
the window.

## Update 2026-12-11 10:40 (WP2): HAM registration and stop, on the secure image

- **HAM now accepts alert, decode and panel.** HAM runs as uid 0, gid 2312, umask 002, with
  `-G 2312`. Its control file is `root:2312 --w--w----` and the per-entity heartbeat object in
  `/dev/shmem/HAMHBeat/` is `root:2312 rw-rw-r--`; root-only before, which is why
  `ham_attach_self` failed (the library opens that object read-write). alert, decode and
  panel get 2312 as a supplementary group (`<SLM:groups>2312</SLM:groups>`). A login has
  neither: `wt_hambeat` as qnxuser gets `Operation not permitted`.
  Evidence: `results/platform/hang-decode-*.log` - decode registered, stopped with SIGSTOP
  (alive, not beating), killed by HAM and restarted by SLM 4 s later, the new decode
  registered again.
- **Stop works under the policy.** `platform/wt stop` runs `slmctl`, `hamctrl -stop` and `slay`
  in a new type `wt_ctl_t` (root enters it with `on -T wt_ctl_t`), which may control the Wingtip
  slm, reach HAM and signal; nothing else. `platform/wt run cycle 3`: run -> stop -> run three
  times, no reboot, nothing left after each stop (`results/platform/stop-cycle-*.log`).
- **For WP3 and WP4: beat more often than once a second.** `wt_ham_beat()` beats only when 1 s
  has passed since the last beat, and HAM's period is also 1 s, so some HAM periods see no
  beat. HAM counts those, and alert and panel are killed and restarted while healthy: four
  SIGKILLs in the first 40 s of a fresh stack (`results/platform/ham-login-and-cadence-*.log`).
  decode, which beats from its 500 ms read, is never killed. Beating every 500 ms (or every
  tick; `ham_heartbeat()` is cheap) should stop it.
