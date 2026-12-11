# Wingtip core: processes, devices and messages (WP3 -> WP1, WP2, WP4, WP5)

Status: draft written at the start of WP3 so the other packages can plan against it. Names
below are what the code uses; if one changes, this file changes in the same commit.

## Processes and what each one owns

| Process | Binary | Registers | Talks to | Scheduling (default) | secpol type (WP2 policy) |
|---|---|---|---|---|---|
| radio input | `rf1090` | resmgr `/dev/rf1090` | writers: `wt_play`, `dump1090 --raw` via a pipe; reader: `decode` | SCHED_FIFO 22 | `wt_rf1090_t` |
| decoder | `decode` | nothing | reads `/dev/rf1090`, `MsgSend` to `wingtip/track` | SCHED_SPORADIC 18, low 8, budget 20 ms / 100 ms | `wt_decode_t` |
| tracker | `track` | `name_attach("wingtip/track")` | serves `decode` (feed) and `alert` (snapshot) | SCHED_FIFO 24 | `wt_track_t` |
| alerter | `alert` | `name_attach("wingtip/alert")` | 100 ms kernel timer pulse; asks `track`; `devctl` to `/dev/annunciator`; serves the panel | SCHED_FIFO 30 | `wt_alert_t` |
| annunciator | `annunciator` | resmgr `/dev/annunciator` | written only by `alert`; drives the PC speaker | SCHED_FIFO 29 | `wt_annunc_t` (the only type with the `io` ability) |
| replay player | `wt_play` | nothing | writes a replay file into `/dev/rf1090` at its recorded pace | normal | `wt_play_t` |

Every priority, the sporadic budget and the expected peer types are command-line options
(`-h` on each binary lists them), so WP2 can fit them under the `procnto -P` cap.

Each process calls `secpol_transition_type()` to its own type at start when it is given
`-T <type>`; on an image without the Wingtip policy the flag is omitted and the processes run in
whatever type they were launched in.

## `/dev/rf1090`

- **write**: ASCII frame lines exactly as in `docs/replay-format.md` (`@TS12HEX;` or `*HEX;`),
  one or many per `write()`, newline optional. A line that is not a frame is counted in
  `bad_lines` and dropped; it never reaches the decoder. Each accepted frame gets
  `rx_cycles = ClockCycles()` and a sequence number.
- **read** (binary, for `decode`): returns whole `struct wt_rf_frame` records (see
  `src/qnx/wt_ipc.h`), blocking until at least one is queued. Each open has its own cursor into a
  4096-frame ring; a reader that falls behind loses the oldest frames and the loss is counted.
- **close**: when an open that wrote frames is closed (the replay player finishes, a
  `dump1090 --raw` pipe ends), rf1090 queues an end-of-stream record (`WT_RF_FLAG_EOS`).
  decode forwards it, track stops projecting past the newest frame and reports
  `data_ended` in the snapshot, and alert stops testing: advisories already up run out their
  hold and clear, nothing new is raised from extrapolated tracks. The next frame resumes it.
- **devctl** `DCMD_WT_RF_STATS`: counters (`frames_in`, `bad_lines`, `overruns`, `readers`).
  `wt_stat /dev/rf1090` prints them.

## `/dev/annunciator`

- **devctl** `DCMD_WT_ANN_SET` with `struct wt_ann_cmd` (level NONE / PROXIMATE / TA, intruder
  ICAO, source time, rx_cycles of the frame that caused it). Only the `alert` type may send it.
  The call returns at once; the tone runs on the annunciator's own thread.
- **read**: one text line with the current state, e.g. `TA a19b18 src=56.300 tones=3`.
- Sound: on a change to TA it plays the two-tone "traffic" chime on the PC speaker (PIT channel 2,
  port 0x61) if it was started with `-s` and `ThreadCtl(_NTO_TCTL_IO)` succeeded; otherwise it
  logs a tone event to slog2 and stdout and counts it. QEMU plays the speaker with
  `-audiodev pa,id=a0 -machine pcspk-audiodev=a0` (WP2's boot line).

## Alert modes (`alert -m`, `wt_sim -m`)

| Mode | Default | Logic | Use |
|---|---|---|---|
| `combined` | yes | alert when EITHER the `lowalt` zone test OR the `tcas` threshold test trips; the TCAS side runs without its ground declaration (only targets reporting surface position are skipped). The TA log line says which tripped: `by=zone`, `by=tcas` or `by=both`. | the product |
| `lowalt` | no | ownship and target projected 30 s ahead; alert if the target is predicted inside a protection cylinder around ownship: radius max(750 ft, 5 s x closure speed), half height max(300 ft, 5 s x vertical closure). A predicted entry into the 500 ft / +/-200 ft collision zone is flagged `caz` in the log. No alert is inhibited because ownship is low; a target that itself reports surface position is skipped. | comparison |
| `tcas` | no | TCAS II v7.1 TA thresholds by sensitivity level (FAA Table 2), with TCAS's ground declaration below 1,750 ft AGL | reference for the comparison against real TCAS RAs |

The 30 s look-ahead, the 750 ft / 300 ft minimum zone and the 500 ft / 200 ft collision zone
are the TSAA (now ATAS) alerting criteria described in MIT ICAT-2012-9 (Silva et al., 2012,
"Human Factors Studies of an ADS-B Based Traffic Alerting System for General Aviation",
section 2.2.1; filed by the NTSB as exhibit 2-AIR-R in docket DCA25MA108). The 5 s closure
scaling is Wingtip's own value: the report says the zone scales with closure rate but gives no
factor. Wingtip is not DO-317B or TSO-C195 compliant and is not certified.

The mode is printed in the first line of every alert log (`# alert mode lowalt ...`) and sent
to the panel in `wt_picture.mode` (0 lowalt, 1 tcas, 2 combined).

## `wingtip/alert` (for the panel, WP4)

`name_open("wingtip/alert", 0)`, then `MsgSend` a `struct wt_msg_hdr` with type
`WT_MSG_ALERT_PICTURE`. The reply is a `struct wt_picture`: ownship state, sensitivity level,
the alert mode (`mode`: 0 lowalt, 1 tcas, 2 combined), and up to 64 targets with relative bearing/range, relative altitude, vertical trend, TA flag,
tau and callsign. The alerter only replies; it never sends to the panel, so a stopped or slow
panel cannot hold up the alert loop.

## Alert log

`alert` writes the WP1 alert log (`TA ...` / `CLR ...` lines, `docs/replay-format.md`) to
stdout or to `-l <file>`, plus `#`-prefixed lines with deadline statistics every 10 s.
`wt_sim` (host build) writes the same log from a replay file without QNX, using the same core
code, so the scoring script can run on the host and on the guest and the two can be compared.

## Ground elevation

TCAS picks SL2/SL3 from the radar altimeter. Wingtip has no radio altimeter, so it estimates
height above ground as pressure altitude minus a field elevation given with `-e <ft>` (default
0). WP1: please add `# elev_ft <n>` to each replay (elevation of the nearest airport); the
host simulator reads it, and the QNX run script passes it as `-e`.

## TraceEvent markers (WP5)

User events written with `TraceEvent(_NTO_TRACE_INSERTSUSEREVENT, code, seq, aux)`:

| Code | Where | seq | aux |
|---|---|---|---|
| 100 `WT_EV_RF_IN` | `rf1090` frame accepted | frame sequence | low 32 bits of rx_cycles |
| 101 `WT_EV_DECODED` | `decode` frame decoded and sent | frame sequence | ICAO |
| 102 `WT_EV_TRACKED` | `track` applied a batch | last frame sequence in batch | number of frames |
| 103 `WT_EV_TICK` | `alert` timer pulse received | tick number | lateness in us |
| 104 `WT_EV_DECIDED` | `alert` decision done | tick number | number of TAs |
| 105 `WT_EV_TA_ON` | `alert` new TA | frame sequence that caused it | intruder ICAO |
| 106 `WT_EV_ANNUNCIATED` | `annunciator` accepted a TA | frame sequence | intruder ICAO |

Message-in to alert latency = time(106) - time(100) for the same frame sequence.
