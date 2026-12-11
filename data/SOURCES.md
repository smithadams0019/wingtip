# Data sources and terms

Nothing under `data/raw/` is committed. Every file there is fetched by a script in this
repository, so anyone can rebuild it.

| Data | Where it comes from | Terms | Fetched by |
|---|---|---|---|
| TCAS/ACAS resolution advisories decoded from the air, 1 Jan 2025 (`acas.csv.gz`, 71 KB) | `https://samples.adsbexchange.com/acas/2025/01/01/acas.csv.gz` | ADS-B Exchange sample data: "Complete data from the 1st of each month are made available free of charge" "for testing and evaluation" ([sample-data page](https://www.adsbexchange.com/products/historical-data/sample-data/), read 2026-12-11). No open licence is stated, so we do not redistribute it. | `data/adsbx.py acas`, `eval/ra_pairs.py` |
| Full-day aircraft traces (`trace_full_<icao>.json`) | `https://samples.adsbexchange.com/traces/2025/01/01/<last two hex digits>/trace_full_<icao>.json` | as above | `data/adsbx.py trace`, `eval/ra_pairs.py`, `eval/dca_pairs.py` |
| 5-second snapshots of all aircraft (`readsb-hist`) | `https://samples.adsbexchange.com/readsb-hist/2025/01/01/<HHMMSS>Z.json.gz` | as above; only a filtered extract (aircraft near DCA) is cached | `eval/dca_pairs.py` |
| Takeoffs and landings by airport (`operations.csv.gz`) | `https://samples.adsbexchange.com/operations-ax-v2/2025/01/01/operations.csv.gz` | as above | `eval/dca_pairs.py` |
| DF17 reference frames for the encoder tests | Junzi Sun, *The 1090 MHz Riddle*, 2nd ed., https://mode-s.org/1090mhz/ (chapters 4-6) | frames quoted in `eval/df17enc/test_df17.c` as test vectors | n/a |
| Independent decoder used for the replay cross-check | pyModeS 3.7.0, https://github.com/junzis/pyModeS (GPL-3.0), installed in a throwaway venv, not vendored | GPL-3.0 | `eval/crosscheck_replay.py` |

What the trace files are: positions that ADS-B Exchange's receivers decoded and merged. Each
point names its source; `adsb_icao` means the aircraft broadcast it itself, `mlat` means
ground receivers located a transponder that did not broadcast a position. Replays use
`adsb_icao` points only, because those are the only ones an ADS-B In receiver in a cockpit
would hear. The replay files re-encode those points as DF17 frames (`eval/df17enc`); they are
not the original radio bits.

Rebuild everything:

```
make -C eval/df17enc test                  # encoder unit tests (book vectors)
python3 eval/ra_pairs.py --day 2025-01-01  # -> results/ra_pairs.json (+ downloads)
python3 eval/dca_pairs.py --day 2025-01-01 # -> results/dca_pairs.json (+ downloads)
python3 eval/make_replays.py               # -> data/raw/replay/*.avr
python3 eval/make_replays.py --pairs results/dca_pairs.json
```
