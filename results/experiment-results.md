# Actual host simulation results

> Logical-time 1-D model. QNX execution: NOT performed.

| Scenario | Method | Trials | Hits | Misses | Blocked | Recovered | Median error (mm) |
|---|---|---:|---:|---:|---:|---:|---:|
| clean | latest_pose | 200 | 0 | 200 | 0 | 0 | 47.170 |
| clean | header_alignment | 200 | 200 | 0 | 0 | 200 | 0.178 |
| clean | gate_only | 200 | 0 | 0 | 200 | 0 | 718.960 |
| clean | timelens | 200 | 200 | 0 | 0 | 200 | 0.178 |
| cache_retimestamp | latest_pose | 200 | 0 | 200 | 0 | 0 | 151.861 |
| cache_retimestamp | header_alignment | 200 | 0 | 200 | 0 | 200 | 152.179 |
| cache_retimestamp | gate_only | 200 | 0 | 0 | 200 | 0 | 718.960 |
| cache_retimestamp | timelens | 200 | 0 | 0 | 200 | 200 | 118.424 |
| calibration_mix | latest_pose | 200 | 0 | 200 | 0 | 0 | 86.708 |
| calibration_mix | header_alignment | 200 | 0 | 200 | 0 | 200 | 39.969 |
| calibration_mix | gate_only | 200 | 0 | 0 | 200 | 0 | 718.960 |
| calibration_mix | timelens | 200 | 0 | 0 | 200 | 200 | 118.424 |
| unknown_lineage | latest_pose | 200 | 0 | 200 | 0 | 0 | 47.170 |
| unknown_lineage | header_alignment | 200 | 200 | 0 | 0 | 200 | 0.178 |
| unknown_lineage | gate_only | 200 | 0 | 0 | 200 | 0 | 718.960 |
| unknown_lineage | timelens | 200 | 0 | 0 | 200 | 200 | 118.424 |
| unmodeled_slip | latest_pose | 200 | 1 | 199 | 0 | 0 | 17.170 |
| unmodeled_slip | header_alignment | 200 | 0 | 200 | 0 | 200 | 30.002 |
| unmodeled_slip | gate_only | 200 | 0 | 0 | 200 | 0 | 748.960 |
| unmodeled_slip | timelens | 200 | 0 | 200 | 0 | 200 | 30.002 |

Hit = permitted close within an 8 mm simulated horizontal window; no contact mechanics.
Blocked opportunities are NOT counted as successful work.
Clean false-reject denominator excludes the first 200 ms of explicitly declared startup.
Recovery = permitted tracking within 8 mm at t=2.75 s, after fault ends at t=1.9 s.
A deadline pass here refers to the simulated release-to-available vision pipeline, not a measured scheduler.
unmodeled_slip deliberately violates the declared physical model. Valid metadata does not prove physical correctness.

Experiment config digest (identity, NOT a signature): `a49cda367ea3148660fe08e54cb70022922348cf1a483138eefe9aded36ea099`
