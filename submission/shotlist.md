# Wingtip video: shot list (cut 2:57, silent; narration laid on later)

**Shape: a flight debrief.** The video is told the way a crew debriefs an event: the event
first, minute by minute, then the aircraft's systems one at a time, then the scorecard. No
question cards, no figure labels, no clock chapters, no hazard plates, no typed `# step`
comments.

**Visual grammar (Wingtip's own):**
- Night glass background (the panel's `#05090D`), all titles and captions in the panel's own
  stroke font (`src/panel/pn_font.c`), drawn by `submission/tools/render.py`.
- **Setup card = a flight strip.** Before each scene a long horizontal strip like an ATC flight
  progress strip slides in: a box with the leg number (`LEG 1` ... `LEG 6`), a box with what the
  scene is, a box with what we check, and a box with where the footage comes from.
- **"What it proves" = a debrief note.** Under the footage, one line in amber (the TA colour)
  after a short teal wingtip mark: the finding, with its number.
- **A UTC track bar** runs along the top of the DCA scene: 18:57Z to 19:02Z, with a marker
  moving at the recorded time and ticks for TA ON and the closest approach.
- Footage is never reframed or recoloured: the guest's QEMU window (Screen output) is cropped
  to the panel and scaled; terminal lines are the recorded ssh/serial lines at the pace they
  arrived (gaps over 1.2 s shortened, shown as such).

**Footage sources (all real, all from the secure image, policy immutable, `procnto -P 17`):**
- `~/…/raw/dca-take1/panel.mkv`: x11grab of the QEMU window only (`GDK_BACKEND=x11
  platform/wt boot --window`), 30 fps lossless, recorded by `submission/tools/take_panel.sh`.
  Logs: `submission/footage/dca-take1/`.
- `submission/footage/term/*.jsonl`: serial console of a fresh boot and ssh sessions, recorded by
  `submission/tools/take_term.sh`.

| # | Time | Scene | Setup strip / debrief notes |
|---|---|---|---|
| 0 | 0:00-0:06 | **Cold open**: the panel turns amber, TRAFFIC 12 O'CLOCK LOW (real take, src 205.6 s) | "19:00:39Z, 1 Jan 2025. 2 nm south of Washington National." |
| 1 | 0:06-0:17 | **The stakes**, three strips with sources: 67 killed (AIR-26-02); A-26-31; 15,214 close calls (AIR-25-01) | |
| 2 | 0:17-0:22 | **Title** | |
| 3 | 0:22-0:42 | **LEG 1 Power on, policy first** (serial boot, ssh) | policy loaded first; immutable, -P 17; six processes, six uids, six types |
| 4 | 0:42-1:43 | **LEG 2 The DCA minute** (panel take: x8 from src 134 s, then 1x from 201 s) | PROXIMATE, under 900 ft below; TRAFFIC 34.4 s before CPA; chime; callout tracks it; CPA 0.35 nm / 391 ft; clears, 0 misses of the 50 ms deadline |
| 5 | 1:43-2:00 | **LEG 3 Break it mid-approach** (`results/wp5/faults/*/action.txt` + alert logs, lines as logged) | decoder killed: 1.0 s; frozen: HAM 2.85 s, SLM 3.85 s; display killed: 1.0 s; all three the same TA, one chime, 0 misses |
| 6 | 2:00-2:14 | **LEG 4 Radio to alarm** (`results/wp5/latency.txt`) | in the tracker 0.025 ms p50; frame to chime 34 ms p50, 10x flood p99 92 ms |
| 7 | 2:14-2:30 | **LEG 5 Who may talk to whom** (ssh probes in three types, then `eval/ablate/ablate.sh sender-check`) | root, alert and decoder types each get only their own path; without the annunciator's sender check the panel's type can silence it |
| 8 | 2:30-2:50 | **LEG 6 The same attack, policy on and off** (`submission/footage/attack-*`) | on: FIFO 63 refused, 34.4 s; off: granted, 6.8 s, HAM killed 2 |
| 9 | 2:50-2:57 | **Scorecard** (`results/wp5/ra_scores_with_1x_check.json`, `results/dca_scores.json`): every encounter had a real resolution advisory; 32 of 33, median 14.7 s (15 replays at 1x, 18 at 4x), DCA 34.4 s, 0 misses in 55,300 ticks | |

The attack runs were headless: filmed through the QEMU GTK/GL window while the host was busy,
the guest stalled for seconds even with no attack, so those takes were discarded
(`submission/footage/ATTACK.md`). The DCA take used in LEG 2 had 0 missed deadlines.

The panel footer in the take reads "100 MS DEADLINE": that label was wrong (the alerter's deadline is
50 ms on a 100 ms tick, `deadline_ms=50` in every alert log) and is fixed in `src/panel/pn_scene.c`
since; the take is kept as recorded and the caption under it gives the 50 ms figure.
