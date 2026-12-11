# Wingtip: recording script

**Voice.** An older male airline captain giving a calm debrief, American. Clipped aviation
phrasing. Present-tense callouts, the way they come off the glass ("Traffic, twelve o'clock,
low"). Short sentences, a full stop between them. No hype, no lift at the end of lines.

**Pace.** About 140 to 150 words a minute. The script is 310 words against 177 seconds of
picture, so there is air on purpose: let the amber box and the terminal lines sit.

**Target length.** Narration runs from 0:00 to about 2:56. The cut is 2:57.2 and the final
video stays under 2:58.

**Recording.** MP3, 44.1 kHz, mono or stereo, 192 kbps or better. Either one take
(`narration.mp3`, first word at 0:00) or one file per scene (`s00.mp3` ... `s09.mp3`), each
starting on its first word. Quiet room, mic a hand's width away, no music.

**Say it like this.** ADS-B: "A-D-S-B". QNX: "Q-N-X". TCAS: "tee-cas". HAM: "ham", like the
word. SLM: "S-L-M". A320: "A-three-twenty". Numbers as a pilot reads them: "three ninety-one
feet", "point three five miles", "thirty-four point four seconds".

Each scene lists its cues. A cue is the moment that line may start; never start it earlier,
because the picture it describes is not up yet. Word counts and seconds are per scene; the
budget is 90% of the scene at 145 words a minute.

---

### [00:00–00:06] S00 COLD OPEN (the panel, amber TRAFFIC box, 12 o'clock low, 2 nm)

- 0:00 — Traffic. Twelve o'clock, low. Two miles south of Washington National.

*10 words · 6.0 s available (budget 13 words)*

### [00:06–00:17] S01 THE STAKES (three cards: 67 killed at DCA; NTSB A-26-31; the close-call count)

- 0:06 (card "67 killed") — Twenty-ninth of January. Same airport. Sixty-seven dead.
- 0:09.5 (card "NTSB A-26-31") — The NTSB's ask: ADS-B In, a traffic display, and an alert the pilot can hear. *(runs about two seconds onto the next card; that is fine)*
- 0:13.3 (card "close calls") — *(silence; let the number read itself)*

*22 words · 11.1 s available (budget 24 words)*

### [00:17–00:21] S02 TITLE (WINGTIP, "a traffic alert for aircraft that broadcast but cannot listen")

- 0:17.1 — Wingtip. For aircraft that broadcast but can't listen.

*8 words · 4.5 s available (budget 9 words)*

### [00:21–00:42] S03 LEG 1, POWER ON, POLICY FIRST (flight strip, then serial boot and ssh)

- 0:21.6 (strip) — Leg one. Power on. Policy in first?
- 0:24.7 (caption "policy loaded before any service starts") — Policy loads first. Then the services, on QNX eight.
- 0:30.7 (caption "policy immutable") — Can't be changed. Priority cap, seventeen.
- 0:33.8 (caption "six processes") — Six processes, each its own user and type. Launched by SLM. Watched by HAM, the health monitor.

*39 words · 20.6 s available (budget 44 words)*

### [00:42–01:42] S04 LEG 2, THE DCA MINUTE (strip, then the panel: x8 fast-forward, real time from the cyan diamond on)

- 0:42.2 (strip) — Leg two. Real traffic, replayed as radio.
- 0:45.5 (x8 panel) — Eight times speed. United A-three-twenty on approach. Police helicopter low, south of the field.
- 0:53.4 (cyan diamond, "PROXIMATE TRAFFIC") — Real time now. Cyan diamond. Proximate. No alert.
- 0:58.3 (amber TRAFFIC box) — Traffic. Twelve o'clock, low, two miles. Zone in twenty-six. Thirty-four point four seconds to closest approach.
- 1:08.7 (caption "the chime starts") — One chime. Only the annunciator drives that speaker, and it takes orders from the alerter alone.
- 1:18.7 (caption "the callout tracks it") — Callout tracks it. Twelve o'clock. One o'clock. TCAS test trips as well. Now passing behind.
- 1:30.7 (caption "closest approach") — Closest approach. Point three five miles, three ninety-one feet. Advisory still up.
- 1:36.7 (caption "it clears") — Helicopter's behind. Advisory clears. Zero deadlines missed.

*95 words · 60.3 s available (budget 131 words)*

### [01:42–02:00] S05 LEG 3, BREAK IT MID-APPROACH (strip, then the fault lines as logged)

- 1:42.5 (strip) — Leg three. Break it mid-approach.
- 1:45.5 (caption "decoder killed") — Decoder killed. New one in a second.
- 1:49.1 (caption "decoder frozen") — Decoder hung. Replaced, under four seconds.
- 1:52.3 (caption "display killed") — Display killed. Back in a second.
- 1:55.0 (caption "all three", up since 1:53.9) — Same alert window, all three times.

*30 words · 17.4 s available (budget 37 words)*

### [02:00–02:13] S06 LEG 4, RADIO TO ALARM (strip, then the latency table)

- 1:59.9 (strip) — Leg four. Radio frame to chime. How long?
- 2:04.8 (caption "a frame is in the tracker") — Into the tracker, twenty-five microseconds.
- 2:07.0 (caption "frame to chime", up since 2:06.2) — Frame to chime, thirty-four milliseconds. Ten-times flood, ninety-ninth percentile, ninety-two.

*23 words · 13.7 s available (budget 29 words)*

### [02:13–02:30] S07 LEG 5, WHO MAY TALK TO WHOM (strip, then probes in three types, then the sender-check ablation)

- 2:13.6 (strip) — Leg five. Who talks to whom.
- 2:16.4 (caption "the decoder's type may feed frames") — Decoder's type may feed the tracker. Open the alarm? Not permitted.
- 2:23.6 (caption "take the sender check out") — Shipped build: refused. Pull the sender check, and the panel's type can silence it.

*31 words · 16.6 s available (budget 36 words)*

### [02:30–02:50] S08 LEG 6, THE SAME ATTACK, POLICY ON AND OFF (strip, then two runs of the same attack)

- 2:30.2 (strip) — Leg six. Same attack, policy on and off.
- 2:34.0 (the wt_spin line is typed) — Login asks for two threads at sixty-three.
- 2:37.3 (caption "policy on") — Policy on. Refused. Thirty-four point four seconds of warning.
- 2:42.4 (caption "policy off") — Policy off. Granted. Alerter starved. Traffic at six point eight seconds. HAM kills two processes.

*39 words · 20.0 s available (budget 43 words)*

### [02:50–02:57] S09 SCORECARD (33 real encounters: 32 of 33, 14.7 s, 34.4 s, 0 missed)

- 2:50.2 — Thirty-two real encounters, Wingtip called traffic first. Median fourteen point seven seconds. End of debrief.

*13 words · 7.0 s available (budget 15 words)*

---

**Total: 310 words (count excludes cue times and stage notes). At 145 words a minute that is
about 2:08 of speech inside 2:57 of picture; the last word lands near 2:55.6.**
