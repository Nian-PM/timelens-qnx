# TimeLens Ω · paired host trials (9 methods × 8 regimes = 14,400 episodes)

Each cell shows safe insertions / episodes above 45 N, out of 200. Obstructed holds are reported separately. Refusals earn no completion credit.

| Method | Clean | 48 ms | Probe | Pre-Kill | Mid-Kill | Shock | Attacks | Slip | H min (ms) | Gain |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| timelens_v1 | 139 / 0 | 139 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 139 / 0 | 139 / 0 | 0 / 139 | 10 | 1.0× |
| timelens_v1_cmd_buffer | 139 / 0 | 139 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 139 / 0 | 139 / 0 | 0 / 139 | 120 | 12.0× |
| strong_simplex | 139 / 0 | 139 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 139 / 0 | 0 / 139 | 0 | 0.0× |
| precomputed_funnel | 139 / 0 | 139 / 0 | 0 / 0 | 0 / 0 | 139 / 0 | 139 / 0 | 74 / 126 | 0 / 139 | 400 | 40.0× |
| precomputed_funnel_auth | 139 / 0 | 139 / 0 | 0 / 0 | 0 / 0 | 139 / 0 | 139 / 0 | 139 / 0 | 0 / 139 | 400 | 40.0× |
| omega_fixed_prefix | 139 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 139 / 0 | 0 / 0 | 139 / 0 | 0 / 139 | 400 | 40.0× |
| omega_elastic_prefix | 139 / 0 | 139 / 0 | 0 / 0 | 0 / 0 | 139 / 0 | 0 / 0 | 139 / 0 | 0 / 139 | 400 | 40.0× |
| omega_alt_obligations | 139 / 0 | 139 / 0 | 139 / 0 | 139 / 0 | 139 / 0 | 0 / 0 | 139 / 0 | 0 / 139 | 400 | 40.0× |
| omega_full | 139 / 0 | 139 / 0 | 139 / 0 | 139 / 0 | 139 / 0 | 0 / 0 | 139 / 0 | 0 / 139 | 400 | 40.0× |

## Findings

- Each regime has 139 insertable fixtures. Full made 61 confirmed obstruction holds in clean trials.
- **Decisive pre-branch kill result (`brain_kill_pre_branch`, kill at 10–30 ms before first 48 ms vision frame arrives)**: ALL non-tactile methods—including `timelens_v1`, `v1+buf`, `strong_simplex`, `precomputed_funnel`, AND equal-authentication `precomputed_funnel_auth`—achieve **0 / 139** completions, whereas `omega_alt_obligations` and `omega_full` automatically detect 150 ms vision silence, branch via the Z3/Farkas-certified `ELASTIC -> TACTILE_PROBE` edge, and achieve **139 / 139** safe insertions with **0** force violations.
- **Equal-authentication fairness (`precomputed_funnel_auth`)**: Giving `precomputed_funnel` the same SipHash tag verification as Simplex eliminates its attack violations (`0 / 200` vs `126 / 200` unauthenticated), isolating the architectural value of omission-closed local tactile branching cleanly from MAC authentication.
- Offline simulated VLA delay in milliseconds (min/p50/p95/p99/max) was [3, 26, 81, 118, 155].
- Full rejected all 2400 invalid observations and 600 invalid plans. All 200 guarded shocks triggered DEGRADED (availability tradeoff disclosed: early ticks 6–10 shock in free air lets simpler trackers recover while Ω & Simplex conservatively abort to SAFE_HOLD).
- Full used 0 vision calls under outage, saving 1390 versus clean across paired episodes. The compliant finger samples at z ≤ 34 mm and checks free insertion at z ≤ 31 mm. The 20 ms service time excludes travel.
- All five baselines admit 48 ms under the 150 ms age policy. The first frame is usable at 50 ms, before the 140 ms branch on the −300 mm/s approach. The minimum braking margin there is 44.5 mm above the rim after reserving 3.5 mm.
- At 48 ms the DLL selects 55 ms with 7 ms slack. Vision-only admission extends to 95 ms. The 60 ms token target-error limit blocks longer delays. Full selects tactile above 55 ms.
- Displaced insertions hold their seated lateral coordinate inside SEATED_HOLD (139/139 safe insertions, 0 violations; Mid-Kill H_safe_finish_ms=400 ms).
- Slip adds 18 mm after tick 8. All paired pre-contact sensor histories match clean runs. Contact can violate the force bound before the next latched UNASSURED emergency stop.

## Measurement conventions

- Each seed fixes mode, ±30 µm encoder noise and event times. Shock follows tick 6–10. Upstream kill occurs at 380–500 ms. All runs continue for 210 ticks. Mode IDs 0, 1 and 2 mean aligned, displaced and obstructed.
- H is the sampled minimum continuous productive command time after kill on insertable fixtures, ending at z ≤ 9 mm and |vz| ≤ 20 mm/s or before hold, backup, violation or loss of assurance. Gain divides by the v1 minimum. These finite trials establish no formal guarantee. JSON also gives a minimum assigning zero to unsuccessful finishes.
- Fallback on insertable fixtures is a proxy for unnecessary fallback. JSON counts 120-byte delivered sensor packets, simulated vision requests and calls per completion. The log-normal VLA delay is simulated before dispatch. Each seed shares one offline proposal batch across cells.
- Baselines use the DLL v1 token gate. The buffer queues 12 open-loop commands. Simplex adds tag validation, stopping-distance checks and a fixed backup. The funnel latches the first accepted branch.
- Vision and touch sample every 30 ms while needed. The finger remains extended at the original rim during lateral alignment. Each attack episode injects three faults on each of the first four frames.
- Host plans use first approach transitions at ticks 15, 30 or 46, probe entry at 33, up to 80 probe ticks, 95 insertion ticks and 70 retract ticks.
- The kernel always checks nested contracts. Reduced variants replace the guarded recovery command with the ordinary backup at the actuator boundary. Admission and execution are reported separately. Sweep points use one seed per mode.
- Executor size is 4424 bytes. No QNX timing or hardware WCET is inferred.
