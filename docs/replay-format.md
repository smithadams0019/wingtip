# Replay stream format (WP1 -> WP3 interface)

A replay file is a recorded or re-encoded stream of 1090 MHz Mode S frames that a player
writes into `/dev/rf1090` at the original pace. It is plain ASCII, one frame per line, using
the same "AVR" text convention that dump1090 prints with `--raw` and accepts on its raw port,
so a file from either source goes through the same path.

## Lines

| Line starts with | Meaning | Example |
|---|---|---|
| `#` | comment / metadata, ignored by `rf1090` | `# ownship a1270b` |
| `@` | timestamped frame: 12 hex digits of time, then the frame in hex, then `;` | `@0000000F4240 8D4840D6202CC371C32CE0576098;` (no space in a real file) |
| `*` | untimed frame (what `dump1090 --raw` prints): frame hex then `;` | `*8D4840D6202CC371C32CE0576098;` |

Exact grammar (no spaces inside a frame line):

```
frame_line := ( "@" TS12 | "*" ) HEX ";" "\n"
TS12       := 12 upper-case hex digits (48-bit counter)
HEX        := 14 hex digits (56-bit short frame) or 28 hex digits (112-bit long frame)
```

- `TS12` is a 12 MHz tick counter (the Beast/dump1090 MLAT clock rate) counted from the start of
  the replay window, so `@000000B71B00` is exactly 1.000 s after the start. 48 bits at 12 MHz
  wrap after about 270 days, so a replay never wraps.
- Lines are in non-decreasing time order. Several frames may share a timestamp.
- Frames carry a correct Mode S CRC-24 (parity field = 0 remainder over all 112 bits for DF17).
  Frames with a bad CRC are dropped by the decoder; the re-encoder never writes one.

## Metadata comments written by the WP1 re-encoder

```
# wingtip-replay 1
# source adsbexchange-sample trace_full 2025-01-01
# t0_unix 1735691879.300          UTC epoch seconds of tick 0
# ownship a1270b                  ICAO of the aircraft whose crew the alert is for
# intruder a19b18                 ICAO of the other aircraft (may repeat)
# ra_unix 1735691935.600          time of the first real TCAS RA (RA encounters only)
# elev_ft 13                      field elevation of the nearest takeoff/landing (for SL choice)
# elev_from KSFO landing 1735699294   where elev_ft came from (airport, operation, unix time)
# cpa_unix 1735691950.000         time of closest approach in the recorded traces
# encounter ra-023855-a1270b-a19b18
```

`elev_ft` is missing when no takeoff or landing of either aircraft lies within 30 minutes of
the event; readers then use their default (0 ft). DCA pairs (`dca-...`) have no `ra_unix`;
their event to beat is `cpa_unix`.

`rf1090` ignores every `#` line. The player passes `ownship` to the tracker (command-line
argument or devctl), because a real unit knows its own ICAO address from its own transponder.

## How the player feeds `/dev/rf1090`

- One `write()` per frame line, the line written as-is including the `@`/`*` prefix and `;`
  (trailing newline optional). `rf1090` timestamps the write with `ClockCycles()` on arrival; the
  `@` time is kept as the "source time" so the alert log can be lined up with the recording.
- The player sleeps until `t_start + TS12/12e6` before each write. A `--speed N` option divides
  the waits by N (the 10x flood test).

## Alert log (WP3 -> WP1 scoring)

`eval/score_ra.py` reads one alert log per encounter. One line per change of advisory state:

```
TA <src_s> <ownship> <intruder> <range_nm> <rel_alt_ft> <tau_s>
CLR <src_s> <ownship> <intruder>
```

`src_s` is the source time of the newest frame the alerter had used, in seconds since tick 0
(`TS12 / 12e6`), printed with at least 0.1 s resolution. Extra trailing fields are ignored, and
lines starting with anything else are ignored, so the alerter can log more.

## What the re-encoder does and does not do

The recorded traces (ADS-B Exchange `trace_full_<icao>.json`) hold decoded positions, not raw
bits. `eval/df17enc` turns each recorded trace point back into standard DF17 extended squitter
frames: an even and an odd airborne-position frame (type code 11, barometric altitude, CPR
encoded), an airborne-velocity frame (type code 19, subtype 1) and, every 5 s, an
identification frame (type code 4). Positions are not interpolated: each frame carries a
recorded point at its recorded time. Ground points (`"ground"` altitude) produce no airborne
position frame.
