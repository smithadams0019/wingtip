On 29 January 2025 an airliner and an Army helicopter met over the Potomac on approach to Washington National (DCA). Sixty-seven people died. The airliner sent ADS-B Out and carried no ADS-B In, so nothing on its flight deck could show or sound the traffic. NTSB recommendation A-26-31 asks for exactly that: ADS-B In, a traffic display, an alert the pilot can hear. Wingtip is a working prototype of that unit, six isolated QNX 8.0 processes, and it was marked against certified-TCAS advisories recorded from the air.

DEBRIEF CARD. Secure QNX 8.0 guest on QEMU/KVM, policy immutable, procnto -P 17.

```
DCA, 1 JAN 2025 ...... TRAFFIC 34.4 s before closest approach (0.35 nm, 391 ft). One chime.
DCA, 2ND PAIR ........ TRAFFIC 8.1 s before closest approach (0.70 nm, 24 ft).
33 REAL TCAS EVENTS .. Wingtip's TA first in 97%. Median 14.7 s ahead of the RA.
RADIO TO TRACKER ..... p50 0.025 ms, p99 0.14 ms. Under a 10x frame flood, p99 0.09 ms.
FRAME TO ALARM ....... p50 34 ms. Flood p99 92 ms.
DEADLINES ............ 50 ms alert deadline on a 100 ms tick: 0 missed in 55,300 ticks, 35 replays.
FAULTS MID-APPROACH .. Decoder killed: back in 1.0 s. Decoder hung: HAM and SLM, 3.85 s.
                       Panel killed: 1.0 s. TA window unchanged (205.6 to 245.6 s) each time.
WRONG SENDERS ........ Eight tried: login, feeder, decoder, panel, root. Eight refused.
LOGIN AT FIFO 16 x2 .. Whole approach: TA 205.6 to 245.6 s, one chime, no misses.
```

POLICY ON / POLICY OFF. Same encounter (dca-190114), same guest, same binaries. One safeguard pulled per run, in builds we never shipped. What the crew would have seen:

```
SECPOL ENFORCED
  ON   Login asks for two SCHED_FIFO 63 threads. Refused. TRAFFIC at 34.4 s, no HAM kills.
  OFF  Open image. Both granted. Alerter starved for 30 s, HAM kills two processes.
       TRAFFIC at 6.8 s. A crew has no time to act on that.

FEEDER ABOVE THE LOGINS (17, was 10)
  ON   Two FIFO 16 spinners all approach. TRAFFIC as normal, one chime.
  OFF  Radio starved. TRAFFIC at 216.8 s, gone again at once, back at 221.0 s.
       A flicker on the glass.

ANNUNCIATOR SENDER CHECK
  ON   Panel's type sends "silence". Operation not permitted.
  OFF  Accepted. The wrong process can quiet the speaker.

COMBINED ALERT TEST (zone test plus TCAS table)
  ON   TRAFFIC at 34.4 s.
  OFF  TCAS table alone: nothing on the display, no chime.

HAM
  ON   Frozen decoder replaced in 3.85 s. TRAFFIC as normal.
  OFF  Decoder never replaced. Display blank, speaker silent, alerter ticking on no data.
```

THE APPROACH, AS THE SEPARATION CLOSED. United A320 N435UA is descending to land. Maryland State Police AW139 N385MD is at about 275 ft, south of the field. Both broadcast ADS-B. Ground receivers recorded them; we re-encoded those positions into each aircraft's radio frames and played them into the guest at their recorded times.

- 7.7 nm, 1,900 ft (18:59:14Z). Outside the 6 nm ring. Nothing.
- 4.6 nm, 1,280 ft (19:00:00Z). A hollow cyan diamond, "-13".
- 2.0 nm, 800 ft (19:00:39Z). Amber TRAFFIC, 12 O'CLOCK LOW, "ZONE IN 26 S". Chime. 34.4 s to go.
- 1.0 nm, 625 ft (19:00:54Z). The TCAS threshold test trips as well; panel reads "BY TCAS", "TAU 16 S".
- 0.35 nm, 391 ft (19:01:14Z). Closest approach. Advisory still up. Cleared 19:01:19Z.

ON BOARD. rf1090 is a resource manager at /dev/rf1090, the only place radio bytes enter; frames are stamped with ClockCycles() and junk is dropped. decode does CRC-24, DF17/18 and CPR, on SCHED_SPORADIC 20 ms per 100 ms so a flood cannot take the CPU. track handles coasting, stale drops and jump rejection, and checks the sender's type on every message. alert runs a 100 ms timer_create pulse at SCHED_FIFO 30: a low-altitude zone test (TSAA criteria) or the TCAS II v7.1 TA table. annunciator, at /dev/annunciator, is the only type with I/O privilege; it drives the PC speaker and obeys the alerter alone. panel draws on QNX Screen only what the alerter just confirmed, in our own stroke font. Each has its own uid and secpol type, started by SLM and watched by HAM.

MARKING IT. ADS-B Exchange's free sample day, 1 January 2025, holds 2,778 TCAS advisories naming the other aircraft: 102 encounters, 62 below 10,000 ft over the US, 33 where both aircraft broadcast enough to replay. In each, a certified TCAS gave real pilots a resolution advisory (climb, descend, level off, or hold or monitor vertical speed); we did not pick them. An independent decoder (pyModeS) read back all 23,564 replay frames: every CRC valid, every altitude, speed and callsign matching the recorded trace, every position within 3.7 m.

Result on the secure guest, fresh stack per encounter: Wingtip's TA came before the RA in 97% of the encounters, median 14.7 s. Fifteen ran in real time and eighteen at 4x; 32 TA times equal the host build of the same C code to 0.1 s, and ra-195857 (at 4x) lands one 4x tick, 0.4 s, from it. The spread: four leads of 30 s or more, five of 20 to 30, eleven of 10 to 20, nine of 5 to 10, three under 5. San Francisco, Embraer 175 against an A321: 38.8 s. Miami, Embraer 175 against an AW139: 15.4 s. Dallas Love, a 737 and a Cessna 182: 11.3 s.

QNX NOTES FROM THE BUILD. The feeder runs at priority 17, above anything a login can reach, so two FIFO 16 spinners cannot starve the radio and every deadline holds. HAM counts periods, not beats: the alerter sends 250 ms beats against a 1 s period. A scoid can be reused, so the sender check runs on every message.

ALSO, PLAINLY. Replays are recorded positions re-encoded as DF17 frames, and timing comes from a KVM guest. It is not certified. Next, a flight test on a light aircraft with a portable ADS-B receiver feeding the same /dev/rf1090.

End of debrief. Replays, tapes and the build are on the repo linked from this page.
