# Take one safeguard out (QNX 8.0 guest, secure image, real DCA encounter dca-190114 at 1x)

Each row: the shipped build next to a never-shipped build with exactly one safeguard removed.
Same binaries, same encounter, same KVM guest (2 vCPU, 1 GB). Closest approach is src 240.0 s;
on an undisturbed run Wingtip raises TRAFFIC at src 205.59 s (34.4 s before) and clears it at
245.60 s, one chime.

| Safeguard removed | How it was removed | Shipped build | Ablated build | Files |
|---|---|---|---|---|
| Enforced security policy | develop image: same kernel and `-P 17`, policy recorded, not enforced | login's 2 x SCHED_FIFO 63 refused; TA at 205.59 (34.4 s), 0 misses, 0 HAM kills | both granted; alerter could not run for 30 s; HAM killed alert + decode; TA at 233.18 (6.8 s) | `submission/footage/ATTACK.md` |
| Radio feeder above a login | feeder at its old priority 10 (policy 0-15) instead of 17 | 2 x FIFO 16 login spinners all approach: TA 205.59-245.60, 1 chime, 0 misses | feeder starved: TA at 216.78, cleared at once, raised again at 220.98 | `results/wp5/attack/dca-190114-spin-shipped-feed17/`, `results/wp5/attack/dca-190114-spin-shipped/` |
| Annunciator sender check | annunciator started without `-A wt_alert_t` | panel's type sends DCMD_WT_ANN_SET (level NONE = silence): `Operation not permitted` | `accepted` | `results/ablation/sender-check/` |
| Combined alert test | alerter `-m tcas` (TCAS II v7.1 table alone) | TA at 205.59 (34.4 s), 1 chime | no TA, 0 chimes | `results/ablation/tcas-only/` |
| HAM | HAM's SLM component removed | decoder frozen at 195 s: HAM kill 2.85 s, SLM restart 3.85 s, TA as normal | frozen decoder never replaced (20 s watch); no TA, 0 chimes; alerter kept ticking with no data | `results/wp5/faults/hang-decode/`, `results/ablation/no-ham/` |

Commands: `eval/ablate/ablate.sh <sender-check|tcas-only|no-ham> <outdir>`,
`submission/tools/take_attack.sh` (policy row), `eval/wp5/mid_encounter.sh ... spin 0` (feeder row;
`WT_FEED_PRIO=10` reproduces the ablated side on the current image). Each run directory has its
command line, VM and git commit. The policy row predates the feeder fix (policy id badf6a08);
the attacker there asks for 63, which the cap refuses on either image version.
