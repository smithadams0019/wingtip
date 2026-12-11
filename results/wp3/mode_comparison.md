# Alert modes compared (host wt_sim, src/core @ c1ca238)

Commands: `sh src/tools/score_modes.sh` (RA and DCA, WP1's eval/score_ra.py) and `python3 src/tools/normal_pairs.py` (normal traffic). Same core code as the QNX processes, stepped in replay source time with 100 ms ticks. Lead = RA time (or closest-approach time for DCA) minus the start of the last TA that began at or before it; first-TA lead in brackets where it differs.

| Mode | RA encounters (33): TA before RA | median lead | TA after RA | no TA | DCA N385MD vs Delta A320 (0.70 nm / 24 ft) | DCA N385MD vs United A320 (0.35 nm / 391 ft) | normal-traffic pairs with a TA (of 711) |
|---|---|---|---|---|---|---|---|
| combined (default) | 32 | 11.9 s | 1 | 0 | 8.1 s before CPA | 14.5 s before CPA (first TA 34.4 s) | 6 |
| lowalt | 9 | 14.0 s | 1 | 23 | no TA | 34.4 s before CPA | 0 |
| tcas | 30 | 10.1 s | 1 | 2 | no TA | no TA | 6 |

Normal traffic: same-day pairs within 5 nm / 2,000 ft at some moment but never inside 1 nm and 1,000 ft at once; each run with both aircraft as ownship; a pair counts once if either run raised a TA. Since the end-of-stream fix nothing is projected after the last frame of a replay, so the earlier end-of-window lowalt alert is gone.
