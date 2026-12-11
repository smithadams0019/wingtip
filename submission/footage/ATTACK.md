# Same attack, two images (DCA approach, 1 Jan 2025, replayed at 1x)

At source time 195 s (10.6 s before Wingtip's TA on an undisturbed run), an ssh login as
`qnxuser` (uid 1000) runs `wt_spin -p 63 -n 2 -t 30`: two SCHED_FIFO 63 threads, one per vCPU,
for 30 s. Everything else is identical: same binaries (build/wp6-qnx), same `procnto -P 17`,
same stack, headless QEMU/KVM, 2 vCPUs, 1 GB. Made by `submission/tools/take_attack.sh`.

| | secure image (policy pushed at boot, immutable) | develop image (secpolgenerate records, grants everything) |
|---|---|---|
| `secpol -Q` | `policy id:badf6a08 (immutable)` | `policy id:1` |
| attacker | both threads refused, `errno=1 (Operation not permitted)` | both granted `FIFO/63`, spun 30.00 s each |
| TRAFFIC raised at | src 205.590 = **34.4 s** before closest approach | src 233.180 = **6.8 s** before closest approach |
| alert deadline record | 3,000 ticks (100 ms), 0 misses, worst tick 3.3 ms late | the alerter did not run while the spinners held both CPUs; when they stopped, HAM killed `alert` and `decode` (no heartbeat for 30 s) and SLM restarted them |
| Wingtip processes SIGKILLed by HAM | 0 | 2 |

Files: `attack-secure/` and `attack-develop/` (take.txt, policy.txt, attack.jsonl, alerts.txt,
play.txt, slm-tail.txt). Closest approach is src 240.0 s (19:01:14Z, results/dca_pairs.json).

The cap only means something because the policy is enforced: on the develop image the same
`-P 17` kernel lets the login through, because secpolgenerate grants the `priority` ability.

Note: an earlier attempt filmed through the QEMU GTK/GL window stalled the guest for seconds at
a time while the host was busy (alert lateness up to 20 s even with no attack), so both runs
above are headless. The filmed DCA take (submission/footage/dca-take1) had 0 misses.
