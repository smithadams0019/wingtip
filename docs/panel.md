# Wingtip panel: the cockpit traffic display (WP4)

`panel` is a QNX Screen client. It draws what the alerter decided, and nothing the alerter did
not send.

## What it does each frame (100 ms)

1. `MsgSend` of a `wt_msg_hdr` (`WT_MSG_ALERT_PICTURE`) to `wingtip/alert`, bounded by
   `TimerTimeout` (80 ms, send and reply). The reply is a `wt_picture`
   (docs/core-interfaces.md); type, version and target count are checked before use.
2. `devctl(DCMD_WT_ANN_STATS)` on `/dev/annunciator`, opened read-only: whether the PC speaker
   is in use and how many chimes have started. This drives the aural icon.
3. Draws the display in software into a Screen window buffer (RGBX8888) and posts it with
   `screen_post_window(..., SCREEN_WAIT_IDLE)`.
4. One HAM heartbeat per second (`wt_ham_start`/`wt_ham_beat` from src/qnx/wt_rt.c).

If the alerter does not answer, the panel shows a red **TFC FAIL** box and draws no traffic:
it never shows a picture the alerter has not just confirmed. The alerter only replies, so a
stopped or slow panel cannot hold up an alert, and the annunciator sounds without the panel.

## What is on the glass

- Heading-up plot: own aircraft at the centre (wingtips marked in Wingtip's teal), compass ring
  with the track box at the top, half-range ring of twelve dots, range in nm at lower left.
  The range steps through 2 / 3 / 6 / 12 / 20 nm so every TA and proximate target fits; it widens
  at once and narrows one step at a time with margin, so it does not flicker.
- Traffic in the symbols crews know from TCAS displays: other traffic a hollow cyan diamond,
  proximate traffic a filled cyan diamond, a traffic advisory a filled amber circle with its
  callsign. Relative altitude in hundreds of feet (`+05`, `-08`) above the symbol when the
  target is above, below it when below; an arrow for 500 fpm or more of climb or descent.
  A TA beyond the ring is pinned to the edge with an open ring round it.
- Right column: the amber **TRAFFIC** banner on a TA; the callout ("12 O'CLOCK LOW 2.0 NM");
  the intruder and why (`ZONE IN 26 S`, `TAU 22 S`, `INSIDE ZONE`) and which test raised it
  (`BY ZONE`, `BY TCAS`, `BY ZONE+TCAS`); the aural state (speaker chiming, armed, tone events
  only, or annunciator not readable); the alert mode (COMBINED, LOW-ALT ZONE, TCAS TABLE, with
  the sensitivity level); own altitude, ground speed, vertical speed and track.
- Footer: alerter link age, and the alerter's own 100 ms deadline record (misses, worst
  decision time) from the picture.
- Type is Wingtip's own stroke font (src/panel/pn_font.c), drawn with the same anti-aliased
  line routine as the plot. No font files or third-party code.

## Build and test

```sh
make -C src/panel test     # host: layout maths, font table, scene pixels (gcc, -Werror)
source ~/qnx800/qnxsdp-env.sh
make -C src/panel qnx      # qcc x86_64, -std=c11 -Wall -Wextra -Werror; copies to build/qnx/panel
```

## Launch (platform/slm/wingtip.slm)

uid 2305, gid 2311 (so it may open `/dev/annunciator`, mode 0660 group 2311), type
`wt_panel_t`, `-S /data/wingtip/log/panel -n 4`, SCHED_FIFO 17 (the policy allows 0-20; 17 is
above anything a login can reach under `procnto -P 17` and below the decoder's 18).

Options: `-p prio`, `-r period_ms`, `-t timeout_ms`, `-S dir` (screenshots), `-n max`, `-T type`.

## Screenshots

`screen_read_window()` copies what Screen shows in the panel window into a pixmap, which is
written as a binary PPM plus a `.txt` line describing the picture. With `-S dir` this happens
when a TA appears and again 3 s later (at most `-n`); `slay -s SIGUSR1 panel` takes one on
demand. QEMU's monitor `screendump` has no surface on the headless (egl-headless) boot, so this
is the way to capture the guest display without a window.

## Policy added for the panel (platform/secpol/wingtip.pol)

- `wt_panel_t`: `channel_connect` gains `wt_annunc_t` (read the annunciator's state). The
  annunciator refuses `DCMD_WT_ANN_SET` from any type but `wt_alert_t`, so the panel can see the
  alarm but cannot raise or silence it.
- `screen_t__run` (Screen after it drops to uid 36): system.pol was recorded with no Screen
  client running, so on the secure image every `screen_create_context()` failed with EIO
  ("get application id failed" in slog2), and after that `screen_create_window_buffers()`
  failed with EBADF. Recorded on a develop boot with the panel drawing
  (results/panel/recorded-develop-panel.pol), the missing abilities are `xprocess_query:2305`,
  `xprocess_mem_read:36`, `mem_peer:36`, `public_channel`, `mem_phys`, `mem_special`,
  `mem_lock`, all with `nonroot` (Screen runs as uid 36; an ability listed without `nonroot` is
  granted to root only).

## Found, for WP2/WP3

- `ham_attach_self` returns EPERM for panel, alert and decode (uids 2304, 2302, 2305), on both
  the develop and the secure image, so none of them is watched by HAM yet. Since it also fails on
  develop (where secpol grants everything), the refusal looks like HAM's own permission check on
  non-root clients rather than the policy.
- `platform/wt stop` printed `slmctl: Operation not permitted` and left the Wingtip `slm` and
  `ham` running on my secure guest; `wt off` + `wt boot` is the reset.
