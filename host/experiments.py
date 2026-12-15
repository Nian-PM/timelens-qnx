#!/usr/bin/env python3
"""Deterministic 1-D CLOSED-LOOP host experiment. No QNX timing claims.

A scanning camera and a separately actuated picking axis share a world frame.
Only exogenous noise/objects are shared across methods; each picking actuator
is integrated again from its own feedback and commands. Contact/grasp mechanics,
six-axis robot dynamics, camera image processing and actual task scheduling are
outside this model. A 'hit' means a permitted close at an 8 mm tracking window.
"""
from __future__ import annotations
import argparse
import ctypes as C
import hashlib
import heapq
import json
import math
import platform
from pathlib import Path
import statistics
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
NS = 1_000_000_000
ORIGIN = 10 * NS


class Token(C.Structure):
    _fields_ = [("magic", C.c_uint32), ("schema", C.c_uint16), ("flags", C.c_uint16),
                ("obs_min_ns", C.c_uint64), ("obs_max_ns", C.c_uint64),
                ("state_min_ns", C.c_uint64), ("state_max_ns", C.c_uint64),
                ("calib_id", C.c_uint32), ("session_epoch", C.c_uint32),
                ("clock_domain", C.c_uint32), ("config_domain", C.c_uint32),
                ("source_mask", C.c_uint64)]


class Policy(C.Structure):
    _fields_ = [("max_obs_age_ns", C.c_uint64), ("max_state_skew_ns", C.c_uint64),
                ("max_target_error_ns", C.c_uint64), ("required_source_mask", C.c_uint64),
                ("expected_calib_id", C.c_uint32), ("expected_session_epoch", C.c_uint32),
                ("expected_clock_domain", C.c_uint32), ("expected_config_domain", C.c_uint32)]


REASONS = {0: "PASS", 1: "MALFORMED", 2: "UNVERIFIED", 4: "CALIBRATION",
           8: "SESSION", 16: "CLOCK", 32: "CONFIG", 64: "ALIGNMENT",
           128: "INTERPOLATION", 256: "PREDICTION_HORIZON", 512: "OBSERVATION_AGE",
           1024: "FUTURE_OBSERVATION", 2048: "TARGET_TIME", 4096: "MISSING_SOURCE",
           8192: "POLICY", 16384: "UNCERTAINTY_BUDGET", 32768: "WAIT_DISTINCT_FRAMES",
           65536: "SOURCE_SEQUENCE_ROLLBACK"}


def reasons(bits):
    return [v for k, v in REASONS.items() if k and bits & k] or ["PASS"]


def ns(t):
    return ORIGIN + round(t * NS)


class Core:
    def __init__(self):
        path = ROOT / "build/libtimelens.so"
        if not path.exists():
            subprocess.run(["make", "all"], cwd=ROOT, check=True)
        self.lib = C.CDLL(str(path))
        ptr = C.POINTER(Token)
        self.lib.tl_leaf.argtypes = [ptr, C.c_uint64] + [C.c_uint32] * 4 + [C.c_uint64]
        self.lib.tl_leaf.restype = None
        self.lib.tl_join.argtypes = [ptr, ptr, ptr]
        self.lib.tl_join.restype = None
        self.lib.tl_fuse.argtypes = [ptr, ptr, ptr, C.c_uint64]
        self.lib.tl_fuse.restype = C.c_uint32
        self.lib.tl_interpolate.argtypes = [ptr, ptr, ptr] + [C.c_uint64] * 3
        self.lib.tl_interpolate.restype = C.c_uint32
        self.lib.tl_predict.argtypes = [ptr, ptr, C.c_uint64, C.c_uint64]
        self.lib.tl_predict.restype = C.c_uint32
        self.lib.tl_evaluate.argtypes = [ptr, C.POINTER(Policy), C.c_uint64]
        self.lib.tl_evaluate.restype = C.c_uint32
        self.lib.tl_token_size.restype = C.c_size_t
        if self.lib.tl_token_size() != C.sizeof(Token):
            raise RuntimeError("Host/core token ABI mismatch")

    def leaf(self, t, mask, calib=3, epoch=1):
        out = Token()
        self.lib.tl_leaf(C.byref(out), ns(t), calib, epoch, 1, 1, mask)
        return out

    def fuse(self, a, b):
        out = Token()
        self.lib.tl_fuse(C.byref(out), C.byref(a), C.byref(b), round(CONFIG["max_state_skew_ms"]*1e6))
        return out

    def predict(self, token, t):
        out = Token()
        self.lib.tl_predict(C.byref(out), C.byref(token), ns(t), round(CONFIG["prediction_horizon_budget_ms"]*1e6))
        return out

    def pose(self, t, now, calib, epoch):
        period = 1/CONFIG["pose_hz"]
        left = math.floor(t / period) * period
        right = left + period
        a, b, out = self.leaf(left, 2, calib, epoch), self.leaf(right, 2, calib, epoch), Token()
        self.lib.tl_interpolate(C.byref(out), C.byref(a), C.byref(b), ns(t), ns(now), round(CONFIG["pose_gap_budget_ms"]*1e6))
        return out


CONFIG = {
    "schema": 1,
    "environment": "host-logical-time-1d-simulation",
    "qnx_executed": False,
    "dt_s": .002,
    "duration_s": 3.,
    "camera_hz": 30,
    "pose_hz": 500,
    "vision_workers": 2,
    "vision_latency_ms_range": [52, 58],
    "vision_deadline_ms": 75,
    "control_hz": 500,
    "modeled_action_delay_s": 0.,
    "grasp_window_mm": 8,
    "pick_time_s": 1.5,
    "recovery_check_time_s": 2.75,
    "fault_interval_s": [1., 1.9],
    "max_velocity_mps": 1.5,
    "max_acceleration_mps2": 4.,
    "controller_kp": 18.,
    "controller": "velocity feedforward plus error feedback, limited by relative stopping distance",
    "observation_age_budget_ms": 130,
    "prediction_horizon_budget_ms": 125,
    "max_state_skew_ms": 2,
    "pose_gap_budget_ms": 4,
    "recovery_distinct_frames": 3,
    "bounded_error": {"base_m": .0008, "velocity_error_mps": .008,
                      "acceleration_mps2": .35, "actuation_time_error_s": .001,
                      "servo_reserve_m": .002},
    "development_seeds": list(range(10)),
    "evaluation_seeds_start": 10000,
    "methods": ["latest_pose", "header_alignment", "gate_only", "timelens"],
    "scenarios": ["clean", "cache_retimestamp", "calibration_mix", "unknown_lineage", "unmodeled_slip"],
    "limitations": ["No QNX scheduler measured", "No camera images or contact mechanics",
                    "Truth is simulator-only and is never passed to TimeLens checker",
                    "Deterministic seeds sample this declared model, not field reliability"],
}


def clamp(v, lo, hi):
    return min(hi, max(lo, v))


def noise(seed, index, stream):
    # Stateless independent exogenous noise; control choices cannot consume a
    # different RNG sequence. Uniform [-1,1], explicitly non-Gaussian.
    key = f"{seed}:{index}:{stream}".encode()
    x = int.from_bytes(hashlib.blake2s(key, digest_size=8).digest(), "little")
    return x / (2**64 - 1) * 2 - 1


def episode(core, seed, scenario, method, trace=False, export_inputs=False):
    dt = CONFIG["dt_s"]
    x0 = .42 + .02 * noise(seed, 0, "object")
    belt = .25 + .04 * noise(seed, 0, "belt")
    cam_v = .9 + .12 * noise(seed, 0, "camera")
    x, v = .08, 0.
    pending, delivered, samples = [], [], []
    worker_free = [0.] * CONFIG["vision_workers"]
    next_capture, sequence = 0., 0
    latest, last_good_seq, good_streak = None, None, 0
    ready, accept, reject, false_reject = 0, 0, 0, 0
    max_accel, max_response = 0., 0.
    deadline_miss, close, hit = 0, False, False
    pick_error, recovery_error, recovered = None, None, False
    state, records = "WARMUP", []
    input_tape = []
    witness = None
    reason_counts = {}
    pose_period = 1/CONFIG["pose_hz"]
    pose_value = lambda t: .1 + cam_v * t + .00015 * noise(seed, round(t/pose_period), "pose")
    truth = lambda t: x0 + belt * t + (.03 if scenario == "unmodeled_slip" and 1.48 <= t < 1.60 else 0.)

    for step in range(round(CONFIG["duration_s"] / dt) + 1):
        t = round(step * dt, 9)
        fault_start, fault_end = CONFIG["fault_interval_s"]
        active = fault_start <= t < fault_end
        expected_calib = 19 if scenario == "calibration_mix" and t >= fault_start else 3
        while next_capture <= t + 1e-10:
            cap = next_capture
            cap_active = fault_start <= cap < fault_end
            seq = sequence
            capture_calib = 3 if scenario == "calibration_mix" and cap_active else (19 if scenario == "calibration_mix" and cap >= fault_end else 3)
            bias = .04 if scenario == "calibration_mix" and cap_active else 0.
            sample = {"seq": seq, "capture": cap, "header": cap, "calib": capture_calib,
                      "relative": truth(cap) - (.1 + cam_v * cap) + .00035 * noise(seed, seq, "pixel") + bias,
                      "belt_hat": belt + .006 * noise(seed, seq, "speed")}
            lower, upper = CONFIG["vision_latency_ms_range"]
            service = ((lower+upper)/2 + (upper-lower)/2*noise(seed, seq, "latency"))/1000
            worker = min(range(len(worker_free)), key=lambda i: worker_free[i])
            finish = max(cap, worker_free[worker]) + service
            worker_free[worker] = finish
            sample["available"] = finish
            max_response = max(max_response, finish - cap)
            deadline_miss += int(finish - cap > CONFIG["vision_deadline_ms"]/1000)
            heapq.heappush(pending, (finish, seq, sample))
            samples.append(sample)
            sequence += 1
            next_capture = sequence / CONFIG["camera_hz"]
        while pending and pending[0][0] <= t:
            _, _, latest = heapq.heappop(pending)
            delivered.append(latest)

        output_reason, numeric_bound, age = 2, None, None
        target = None
        accepted = False
        used = latest
        frame = None
        if used is not None:
            if scenario == "cache_retimestamp" and active:
                old = [a for a in delivered if a["capture"] <= t - .22]
                if old:
                    used = old[-1]
            frame = dict(used)
            if scenario == "cache_retimestamp" and active:
                # Payload+lineage remain old, conventional header is rewritten.
                frame["header"] = t - dt
            cap, header = frame["capture"], frame["header"]
            age = t - cap
            camera_token = core.leaf(cap, 1, frame["calib"])
            if scenario == "unknown_lineage" and active:
                camera_token.flags |= 2
            belt_token = core.leaf(cap, 4, frame["calib"])
            if method in ("latest_pose", "gate_only"):
                target = frame["relative"] + pose_value(t)
                query_t, lo, hi = t, t, t
                pose_token = core.leaf(t, 2, expected_calib)
                fused = core.fuse(core.fuse(camera_token, pose_token), belt_token)
            else:
                query_t = cap if method == "timelens" else header
                lo = math.floor(query_t / pose_period) * pose_period
                hi = lo + pose_period
                alpha = (query_t - lo) / pose_period
                p = (1-alpha) * pose_value(lo) + alpha * pose_value(hi)
                target = frame["relative"] + p + frame["belt_hat"] * (t-query_t)
                # The conventional comparison uses the same numeric interpolation
                # and prediction. It simply trusts the exposed header contract.
                pose_token = core.pose(cap, t, expected_calib, 1)
                fused = core.fuse(core.fuse(camera_token, pose_token), belt_token)
            final_token = core.predict(fused, t)
            policy = Policy(round(CONFIG["observation_age_budget_ms"]*1e6),
                            round(CONFIG["max_state_skew_ms"]*1e6), 2_000_000, 7, expected_calib, 1, 1, 1)
            output_reason = int(core.lib.tl_evaluate(C.byref(final_token), C.byref(policy), ns(t)))
            b = CONFIG["bounded_error"]
            numeric_bound = b["base_m"] + b["velocity_error_mps"]*age + .5*b["acceleration_mps2"]*age**2 + .35*b["actuation_time_error_s"]
            if numeric_bound + b["servo_reserve_m"] > CONFIG["grasp_window_mm"]/1000:
                output_reason |= 16384

            if method in ("latest_pose", "header_alignment"):
                output_reason = 0 if 0 <= t-header <= CONFIG["observation_age_budget_ms"]/1000 else 512
                accepted = output_reason == 0
            else:
                if output_reason:
                    good_streak = 0
                elif last_good_seq is None or frame["seq"] > last_good_seq:
                    good_streak += 1
                    last_good_seq = frame["seq"]
                elif frame["seq"] < last_good_seq:
                    good_streak = 0
                    output_reason |= 65536
                accepted = output_reason == 0 and good_streak >= CONFIG["recovery_distinct_frames"]
                if not accepted and not output_reason:
                    output_reason = 32768

            if t >= .2:
                ready += 1
                accept += int(accepted)
                reject += int(not accepted)
                if scenario == "clean" and not accepted:
                    false_reject += 1
                for r in reasons(output_reason):
                    reason_counts[r] = reason_counts.get(r, 0) + 1

        if export_inputs:
            # Only exogenous sensor inputs and scoring truth. No recorded
            # gripper positions, targets, commands or decisions are exported.
            row = {"time_s":t,"truth_x":truth(t),"camera_capture_s":0.,"header_s":0.,
                   "frame_seq":-1,"frame_calib":0,"active_calib":expected_calib,
                   "relative_x":0.,"belt_hat":0.,"pose_now_x":pose_value(t),
                   "pose_capture_x":0.,"pose_header_x":0.,"pose_lo_s":0.,"pose_hi_s":0.,
                   "lineage_unknown":int(scenario=="unknown_lineage" and active)}
            if frame is not None:
                capture_lo=math.floor(frame["capture"]/pose_period)*pose_period
                capture_hi=capture_lo+pose_period
                header_lo=math.floor(frame["header"]/pose_period)*pose_period
                header_hi=header_lo+pose_period
                capture_weight=(frame["capture"]-capture_lo)/pose_period
                header_weight=(frame["header"]-header_lo)/pose_period
                row.update({"camera_capture_s":frame["capture"],"header_s":frame["header"],
                            "frame_seq":frame["seq"],"frame_calib":frame["calib"],
                            "relative_x":frame["relative"],"belt_hat":frame["belt_hat"],
                            "pose_capture_x":(1-capture_weight)*pose_value(capture_lo)+capture_weight*pose_value(capture_hi),
                            "pose_header_x":(1-header_weight)*pose_value(header_lo)+header_weight*pose_value(header_hi),
                            "pose_lo_s":capture_lo,"pose_hi_s":capture_hi})
            input_tape.append(row)

        if accepted:
            state = "TRACK"
            e = target-x
            # Same controller for every method. Braking-distance cap avoids a
            # saturated P-only pursuit overshooting after a prolonged hold.
            relative_limit = .85 * math.sqrt(2 * CONFIG["max_acceleration_mps2"] * abs(e))
            relative_v = clamp(CONFIG["controller_kp"] * e, -relative_limit, relative_limit)
            desired = clamp(frame["belt_hat"] + relative_v, -CONFIG["max_velocity_mps"] , CONFIG["max_velocity_mps"])
        else:
            desired = 0.
            state = "BRAKE" if abs(v) > .000001 else ("WARMUP" if t < .2 else "HOLD")
        previous_v = v
        v += clamp(desired-v, -CONFIG["max_acceleration_mps2"]*dt, CONFIG["max_acceleration_mps2"]*dt)
        max_accel = max(max_accel, abs(v-previous_v)/dt)
        # Close is evaluated at decision time t in this zero-delay actuator
        # model. Integrate to t+dt only after recording that action.
        error = abs(x-truth(t))

        if abs(t-CONFIG["pick_time_s"]) < dt/3:
            close, hit, pick_error = accepted, accepted and error <= CONFIG["grasp_window_mm"]/1000, error
            witness = {"scenario": scenario, "method": method, "seed": seed, "action_s": t,
                       "capture_s": frame["capture"], "header_s": frame["header"],
                       "available_s": frame["available"], "frame_seq": frame["seq"],
                       "pose_query_s": query_t, "pose_support_s": [lo, hi],
                       "camera_calib": frame["calib"], "active_calib": expected_calib,
                       "reason_bits": output_reason, "reasons": reasons(output_reason),
                       "accepted": accepted, "error_mm": round(error*1000, 4),
                       "bound_mm": round(numeric_bound*1000,4),
                       "state": state, "truth_x": truth(t), "gripper_x": x, "target_x": target,
                       "vision_response_ms": (frame["available"]-frame["capture"])*1000,
                       "lineage": {"camera": f"camera/{frame['seq']}", "pose": f"pose@{query_t:.6f}",
                                   "belt": f"belt/{frame['seq']}", "decision": f"action/{step}"}}
        if abs(t-CONFIG["recovery_check_time_s"]) < dt/3:
            recovery_error, recovered = error, accepted and error <= CONFIG["grasp_window_mm"]/1000
        if trace and step % 5 == 0:
            records.append({"t": t, "object": truth(t), "gripper": x, "target": target,
                            "camera": .1+cam_v*t, "velocity": v, "state": state,
                            "accepted": accepted, "reason": reasons(output_reason)[0],
                            "age_ms": round(age*1000,3) if age is not None else None,
                            "error_mm": round(error*1000,3)})
        x += .5 * (previous_v+v)*dt

    return {"seed": seed, "scenario": scenario, "method": method, "close": close, "hit": hit,
            "miss": close and not hit, "blocked": not close, "pick_error_mm": pick_error*1000,
            "recovered": recovered, "recovery_error_mm": recovery_error*1000,
            "ready": ready, "accepted": accept, "rejected": reject, "false_reject": false_reject,
            "max_command_accel_mps2": max_accel, "modeled_vision_deadline_misses": deadline_miss,
            "max_modeled_response_ms": max_response*1000, "reasons": reason_counts,
            "witness": witness, "trace": records, **({"input_tape": input_tape} if export_inputs else {})}


def aggregate(rows):
    out = []
    for scenario in CONFIG["scenarios"]:
        for method in CONFIG["methods"]:
            r = [x for x in rows if x["scenario"] == scenario and x["method"] == method]
            if not r:
                continue
            errors = sorted(x["pick_error_mm"] for x in r)
            out.append({"scenario": scenario, "method": method, "n": len(r),
                        "hits": sum(x["hit"] for x in r), "misses": sum(x["miss"] for x in r),
                        "blocked": sum(x["blocked"] for x in r),
                        "recovered": sum(x["recovered"] for x in r),
                        "median_error_mm": statistics.median(errors),
                        "p95_error_mm": errors[math.ceil(.95*len(errors))-1],
                        "false_reject_fraction_clean": sum(x["false_reject"] for x in r)/sum(x["ready"] for x in r) if scenario == "clean" else None,
                        "max_command_accel_mps2": max(x["max_command_accel_mps2"] for x in r),
                        "modeled_deadline_misses": sum(x["modeled_vision_deadline_misses"] for x in r)})
    return out


def sensitivity():
    # Analytic counterfactual: no lucky tuning or physical proof inferred.
    rows=[]
    for ms in (20, 40, 55, 80, 100, 125, 150, 220):
        h=ms/1000
        error=.0008+.008*h+.5*.35*h*h+.35*.001
        rows.append({"age_ms":ms,"naive_bias_mm":(.9-.25)*h*1000,
                     "bounded_prediction_error_mm":error*1000,
                     "temporal_allowed":ms<=125 and ms<=130,
                     "error_budget_allowed":error+.002<=.008})
    return rows


def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("--trials", type=int, default=100)
    ap.add_argument("--development", action="store_true")
    ap.add_argument("--output", type=Path, default=ROOT/"results")
    args=ap.parse_args()
    if args.trials < 1:
        raise SystemExit("trials must be positive")
    start=0 if args.development else CONFIG["evaluation_seeds_start"]
    config={**CONFIG,"trials_per_cell":args.trials,"seed_range":[start,start+args.trials-1],
            "phase":"development" if args.development else "evaluation"}
    args.output.mkdir(parents=True,exist_ok=True)
    cfg_bytes=json.dumps(config,indent=2,sort_keys=True).encode()+b"\n"
    # Written BEFORE evaluation, so the delivered parameters can be inspected.
    (args.output/"experiment-manifest.json").write_bytes(cfg_bytes)
    core=Core()
    t0=time.monotonic()
    rows=[]
    for scenario in CONFIG["scenarios"]:
        for method in CONFIG["methods"]:
            for seed in range(start,start+args.trials):
                rows.append(episode(core,seed,scenario,method,trace=seed==start))
            print(f"{scenario:20s} {method:18s} complete",flush=True)
    summary=aggregate(rows)
    report={"config":config,"manifest_sha256":hashlib.sha256(cfg_bytes).hexdigest(),
            "runtime":{"python":sys.version.split()[0],"platform":platform.platform(),
                       "wall_seconds":time.monotonic()-t0},"summary":summary,
            "sensitivity":sensitivity(),"samples":[r for r in rows if r["seed"]==start]}
    (args.output/"experiment-results.json").write_text(json.dumps(report,indent=2))
    with (args.output/"episodes.jsonl").open("w") as f:
        for r in rows:
            f.write(json.dumps({k:v for k,v in r.items() if k not in ("trace","witness")})+"\n")
    lines=["# Actual host simulation results","","> Logical-time 1-D model. QNX execution: NOT performed.","",
           "| Scenario | Method | Trials | Hits | Misses | Blocked | Recovered | Median error (mm) |",
           "|---|---|---:|---:|---:|---:|---:|---:|"]
    for r in summary:
        lines.append(f"| {r['scenario']} | {r['method']} | {r['n']} | {r['hits']} | {r['misses']} | {r['blocked']} | {r['recovered']} | {r['median_error_mm']:.3f} |")
    lines += ["","Hit = permitted close within an 8 mm simulated horizontal window; no contact mechanics.",
              "Blocked opportunities are NOT counted as successful work.",
              "Clean false-reject denominator excludes the first 200 ms of explicitly declared startup.",
              "Recovery = permitted tracking within 8 mm at t=2.75 s, after fault ends at t=1.9 s.",
              "A deadline pass here refers to the simulated release-to-available vision pipeline, not a measured scheduler.",
              "unmodeled_slip deliberately violates the declared physical model. Valid metadata does not prove physical correctness.",
              "",f"Experiment config digest (identity, NOT a signature): `{report['manifest_sha256']}`",""]
    (args.output/"experiment-results.md").write_text("\n".join(lines))
    print(json.dumps(summary,indent=2))


if __name__=="__main__":
    main()
