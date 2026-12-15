#!/bin/sh
# Run the complete TimeLens QNX 8.0 multi-process microkernel suite on target.
# Produces:
#   - qnx-live-summary.jsonl          : 12 live QNX 8.0 closed-loop episode receipts
#   - qnx-live-vision.jsonl           : real QNX measured vision deadline receipts
#   - qnx-live-traces/*.jsonl         : per-tick real QNX CLOCK_MONOTONIC traces
#   - qnx-shm-ring.jsonl              : wait-free SPSC SHM ring exported evidence
#   - timelens-pipeline-cache.kev     : 6-process kernel trace during cache_retimestamp
#   - tier0-interposer.jsonl          : _RESMGR_FLAG_BEFORE transparent guard receipt
#   - tier0-interposer.kev            : kernel trace of _RESMGR_FLAG_BEFORE interposition
#   - qnx-pidin-snapshot.txt          : live process & SCHED_FIFO priority snapshot
set -u

WORKDIR=${1:-/data/timelens}
cd "$WORKDIR" || exit 1
mkdir -p qnx-live-traces

rm -f qnx-live-summary.jsonl qnx-live-vision.jsonl qnx-shm-ring.jsonl \
      qnx-live-traces/*.jsonl timelens-pipeline-cache.kev \
      tier0-interposer.jsonl tier0-interposer.kev \
      pose-rm.log actuator-rm.log relay.log exporter.log interposer.log legacy-ctrl.log \
      qnx-pidin-snapshot.txt

# 1. Start core QNX 8.0 Resource Managers + Relay + SHM Exporter
on -p 60f ./tl_actuator_rm </dev/null >/dev/null 2> actuator-rm.log &
ACT_PID=$!
on -p 55f ./tl_pose_rm </dev/null >/dev/null 2> pose-rm.log &
POSE_PID=$!
sleep 1
waitfor /dev/timelens/actuator 5
waitfor /dev/timelens/pose 5

on -p 40f ./tl_pipeline --role relay --scenario clean </dev/null >/dev/null 2> relay.log &
RELAY_PID=$!
on -p 10r ./tl_pipeline --role exporter --out "$WORKDIR/qnx-shm-ring.jsonl" </dev/null >/dev/null 2> exporter.log &
EXP_PID=$!
sleep 1

run_episode() {
    SCEN=$1
    METH=$2
    CAPTURE_KEV=$3

    TLOG_PID=""
    if [ "$CAPTURE_KEV" = "1" ]; then
        # Capture entire 3.0s episode (all ~73 ticks including t=1.50s rejected close)
        # with 32 kernel buffers and clean SIGINT stop right after controller exits.
        on -p 10r tracelogger -k 32 -n 0 -s 10 -w -f "$WORKDIR/timelens-pipeline-cache.kev" \
            </dev/null >/dev/null 2>&1 &
        TLOG_PID=$!
    fi

    # Launch controller first so it atomically resets t0 in actuator_rm/pose_rm/relay
    on -p 50f ./tl_pipeline --role controller --scenario "$SCEN" --method "$METH" \
        --seed 10000 --duration 3.0 --out "$WORKDIR/qnx-live-traces/${SCEN}_${METH}.jsonl" \
        >> qnx-live-summary.jsonl &
    CTRL_PID=$!
    on -p 55f ./tl_pipeline --role posepub --duration 3.0 </dev/null >/dev/null 2>> posepub.log &
    PP_PID=$!
    on -p 45f ./tl_pipeline --role vision --scenario "$SCEN" --duration 3.0 \
        --out "$WORKDIR/vis_tmp.json" </dev/null >/dev/null 2>> vision.log &
    VIS_PID=$!

    if [ ! -s qnx-pidin-snapshot.txt ]; then
        sleep 1
        pidin -F '%a %b %p %J %N' | grep -E 'tl_|procnto' > qnx-pidin-snapshot.txt
    fi

    wait $CTRL_PID
    wait $PP_PID 2>/dev/null || true
    wait $VIS_PID 2>/dev/null || true
    if [ -n "$TLOG_PID" ]; then
        kill -INT $TLOG_PID 2>/dev/null || true
        wait $TLOG_PID 2>/dev/null || true
    fi
    if [ -f "$WORKDIR/vis_tmp.json" ]; then
        cat "$WORKDIR/vis_tmp.json" >> qnx-live-vision.jsonl
        rm -f "$WORKDIR/vis_tmp.json"
    fi
}

# Run all 12 live QNX 8.0 closed-loop scenarios/methods
run_episode clean latest_pose 0
run_episode clean header_alignment 0
run_episode clean gate_only 0
run_episode clean timelens 0

run_episode cache_retimestamp header_alignment 0
run_episode cache_retimestamp timelens 1

run_episode calibration_mix header_alignment 0
run_episode calibration_mix timelens 0

run_episode unknown_lineage header_alignment 0
run_episode unknown_lineage timelens 0

run_episode unmodeled_slip header_alignment 0
run_episode unmodeled_slip timelens 0

# Stop relay & exporter cleanly
kill -TERM $RELAY_PID $EXP_PID 2>/dev/null || true
wait $RELAY_PID $EXP_PID 2>/dev/null || true

# 2. Tier-0 _RESMGR_FLAG_BEFORE Transparent Pathspace Interposition Proof
#    Unmodified POSIX binary (tl_legacy_ctrl) with zero timelens.h includes!
on -p 58f ./tl_interposer </dev/null > tier0-interposer.jsonl 2> interposer.log &
INT_PID=$!
sleep 1
on -p 10r tracelogger -n 0 -s 2 -w -f "$WORKDIR/tier0-interposer.kev" \
    </dev/null >/dev/null 2>&1 &
T2_PID=$!
sleep 0.2 2>/dev/null || sleep 1
on -p 45f ./tl_legacy_ctrl 2> legacy-ctrl.log
wait $T2_PID 2>/dev/null || true

kill -TERM $INT_PID $POSE_PID $ACT_PID 2>/dev/null || true
wait $INT_PID $POSE_PID $ACT_PID 2>/dev/null || true

echo "=== QNX_SUITE_DONE ==="
wc -l qnx-live-summary.jsonl qnx-live-vision.jsonl qnx-shm-ring.jsonl tier0-interposer.jsonl
ls -lh timelens-pipeline-cache.kev tier0-interposer.kev
