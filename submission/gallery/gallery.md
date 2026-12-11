# Gallery (upload 1-7 in order, thumbnail.png as the project thumbnail)

All images are real: frames of the guest's QEMU window (Screen output) from the filmed take,
the panel's own `screen_read_window()` capture, or the recorded ssh lines as the video shows
them. Made by `submission/tools/gallery.py`.

1. **TRAFFIC, 34.4 s before closest approach.** The secure QNX guest during the DCA replay,
   1 Jan 2025: United A320 landing, Maryland State Police AW139 below and ahead.
2. **The guest's own screenshot.** `screen_read_window()` from inside the panel process
   (uid 2305, type `wt_panel_t`) on the secure image.
3. **Power on, policy first.** Policy immutable, `procnto -P 17`, six processes in six types.
4. **Break it mid-approach.** Decoder killed (1.0 s), frozen (HAM + SLM, 3.85 s), display killed
   (1.0 s): the TA stays 205.59-245.60 s in all three (`results/wp5/faults.txt`).
5. **Radio to alarm.** tracelogger: frame to tracker 0.025 ms p50, frame to chime 34 ms p50,
   10x flood p99 92 ms (`results/wp5/latency.txt`).
6. **Who may talk to whom.** Each type gets only its own path; with the annunciator's sender
   check removed, the panel's type can silence it (`results/ablation/sender-check/`).
7. **The same attack, policy on and off.** Refused and 34.4 s of warning, versus granted and
   6.8 s (`submission/footage/ATTACK.md`).
