#!/bin/sh
# TimeLens Omega — Live QNX 8.0 Multi-Process Five-Act "Kill the Brain" + Dual-Arm Suite.
# Runs natively on QNX Neutrino 8.0.0 (procnto-smp-instr).
#
# Captures:
#   - omega-core-tests.txt           : Native QNX 8.0 execution of test_omega_core_qnx
#   - omega-acts-summary.jsonl       : Real QNX receipts across Acts 1..5b
#   - omega-acts-ticks.jsonl         : Per-tick 10 ms real CLOCK_MONOTONIC traces (Acts 1..5b)
#   - omega-brain-vision-logs.jsonl  : Brain / Vision / Tactile process receipts
#   - omega-act4-kill-brain.kev      : Real kernel trace capturing SIGKILL of brain & vision!
#   - omega-dual-arm-summary.jsonl   : M5 Dual-Arm simultaneous dual-planner kill + comms loss
#   - omega-dual-arm-A.jsonl / B.jsonl : Per-tick dual-arm trajectories
#   - omega-dual-arm.kev             : Real kernel trace of dual-arm simultaneous SIGKILL
#   - omega-pidin-snapshot.txt       : Live process & SCHED_FIFO priority snapshot
set -u

WORKDIR=${1:-/data/timelens-omega}
cd "$WORKDIR" || exit 1

rm -f omega-core-tests.txt omega-acts-summary.jsonl omega-acts-ticks.jsonl \
      omega-brain-vision-logs.jsonl omega-act4-kill-brain.kev \
      omega-dual-arm-summary.jsonl omega-dual-arm-A.jsonl omega-dual-arm-B.jsonl \
      omega-dual-arm.kev omega-pidin-snapshot.txt omega-rm.log \
      omega-armA.log omega-armB.log

# 0. Record QNX target identity & run native C11 Omega Core Tests directly on target!
uname -a > uname.txt 2>&1
./test_omega_core_qnx > omega-core-tests.txt 2>&1
CORE_RC=$?
echo "NATIVE_CORE_RC=$CORE_RC"
if [ "$CORE_RC" -ne 0 ]; then
    cat omega-core-tests.txt
    exit 1
fi

# 1. Start primary TimeLens Omega Continuation Executor Resource Manager
on -p 60f ./tl_omega_actuator_rm --path /dev/timelens/omega \
    --out "$WORKDIR/omega-acts-ticks.jsonl" </dev/null >/dev/null 2> omega-rm.log &
RM_PID=$!
waitfor /dev/timelens/omega 5

# ==============================================================================
# ACT 1: Nominal Fast Approach (14 ms vision, aligned mode) + Adversarial Reject
#        Shows v1/deadlines green while hidden mode is initially unresolved,
#        adversarial malformed proposal rejected with ZERO option loss!
# ==============================================================================
./tl_omega_director --reset --path /dev/timelens/omega --act 1 --mode 0 --seed 101
on -p 35f ./tl_omega_brain --path /dev/timelens/omega --vision-rt-ms 14 --adversarial \
    >> omega-brain-vision-logs.jsonl 2>> omega-rm.log
on -p 40f ./tl_omega_vision --path /dev/timelens/omega --delay-ms 14 --start-after-ms 60 \
    --duration-ms 500 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
VIS_PID=$!
# Control check: tactile liveness monitor runs with same 160 ms timeout; vision is alive so it does NOT fire!
on -p 55f ./tl_omega_tactile --path /dev/timelens/omega --vision-timeout-ms 160 \
    --duration-ms 900 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
TAC1_PID=$!
./tl_omega_director --wait-terminal --path /dev/timelens/omega --timeout-ms 1800 \
    --label act1_nominal_fast >> omega-acts-summary.jsonl
wait $VIS_PID 2>/dev/null || true
wait $TAC1_PID 2>/dev/null || true

# ==============================================================================
# ACT 2: Move the Deadline (48 ms compute delay > 18 ms fast deadline!)
#        Joint admission selects PRIM_APPROACH_ELASTIC (18ms -> 55ms, +7ms slack),
#        completing laterally displaced insertion cleanly!
# ==============================================================================
./tl_omega_director --reset --path /dev/timelens/omega --act 2 --mode 1 --seed 202
on -p 35f ./tl_omega_brain --path /dev/timelens/omega --vision-rt-ms 48 --allow-elastic 1 \
    >> omega-brain-vision-logs.jsonl 2>> omega-rm.log
on -p 40f ./tl_omega_vision --path /dev/timelens/omega --delay-ms 48 --start-after-ms 40 \
    --duration-ms 700 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
VIS_PID=$!
./tl_omega_director --wait-terminal --path /dev/timelens/omega --timeout-ms 2200 \
    --label act2_move_deadline_48ms >> omega-acts-summary.jsonl
wait $VIS_PID 2>/dev/null || true

# ==============================================================================
# ACT 3: Act to Decide (Vision completely withdrawn -> Certified Tactile Probe!)
#        Uses Z3 non-diagonal Farkas witness ELASTIC -> TACTILE_PROBE, resolves
#        fixture mode locally with ZERO vision inference!
# ==============================================================================
./tl_omega_director --reset --path /dev/timelens/omega --act 3 --mode 1 --seed 303
on -p 35f ./tl_omega_brain --path /dev/timelens/omega --vision-rt-ms 999 --vision-avail 0 \
    --allow-elastic 1 --allow-probe 1 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log
on -p 40f ./tl_omega_vision --path /dev/timelens/omega --withdraw --duration-ms 600 \
    >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
VIS_PID=$!
on -p 55f ./tl_omega_tactile --path /dev/timelens/omega --vision-timeout-ms 160 \
    --duration-ms 2600 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
TAC_PID=$!
./tl_omega_director --wait-terminal --path /dev/timelens/omega --timeout-ms 3200 \
    --label act3_tactile_probe_zero_vision >> omega-acts-summary.jsonl
wait $VIS_PID 2>/dev/null || true
wait $TAC_PID 2>/dev/null || true

# ==============================================================================
# ACT 4a: KILL THE BRAIN (Productive Local Autonomy via Tactile Probe)
#         SIGKILL BOTH tl_omega_brain AND tl_omega_vision mid-maneuver while
#         recording full QNX 8.0 kernel .kev trace!
# ==============================================================================
./tl_omega_director --reset --path /dev/timelens/omega --act 4 --mode 0 --seed 404
on -p 10r tracelogger -k 32 -n 0 -s 4 -w -f "$WORKDIR/omega-act4-kill-brain.kev" \
    </dev/null >/dev/null 2>&1 &
TLOG_PID=$!
sleep 0.1 2>/dev/null || true

on -p 35f ./tl_omega_brain --path /dev/timelens/omega --vision-rt-ms 30 --allow-elastic 1 \
    --stay-alive-ms 2500 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
BRAIN_PID=$!
on -p 40f ./tl_omega_vision --path /dev/timelens/omega --delay-ms 45 --start-after-ms 300 \
    --duration-ms 2500 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
VIS_PID=$!
on -p 55f ./tl_omega_tactile --path /dev/timelens/omega --vision-timeout-ms 160 \
    --duration-ms 2800 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
TAC_PID=$!

# Snapshot live QNX processes & priorities BEFORE SIGKILL
sleep 0.1 2>/dev/null || true
pidin -F '%a %b %p %J %N' | grep -E 'tl_omega|procnto' > omega-pidin-snapshot.txt

# REAL SIGKILL of BOTH upstream Brain AND Vision mid-maneuver!
kill -9 $BRAIN_PID $VIS_PID 2>/dev/null || true
echo "{\"event\":\"SIGKILL_EXECUTED\",\"act\":4,\"brain_pid\":$BRAIN_PID,\"vision_pid\":$VIS_PID}" \
    >> omega-brain-vision-logs.jsonl
wait $BRAIN_PID 2>/dev/null || true
wait $VIS_PID 2>/dev/null || true

./tl_omega_director --wait-terminal --path /dev/timelens/omega --timeout-ms 3200 \
    --label act4_kill_brain_productive >> omega-acts-summary.jsonl
wait $TAC_PID 2>/dev/null || true
kill -INT $TLOG_PID 2>/dev/null || true
wait $TLOG_PID 2>/dev/null || true

# ==============================================================================
# ACT 4b: KILL EVERYTHING UPSTREAM (Pure Omission Closure — NO tactile trigger!)
#         Obstructed mode + instant SIGKILL of brain & vision + ZERO evidence ->
#         timeout spine executes DECEL_BRAKE -> SAFE_RETRACT -> SAFE_HOLD (0 violations!)
# ==============================================================================
./tl_omega_director --reset --path /dev/timelens/omega --act 41 --mode 2 --seed 414
on -p 35f ./tl_omega_brain --path /dev/timelens/omega --vision-rt-ms 30 --allow-elastic 1 \
    --stay-alive-ms 2000 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
BRAIN_PID=$!
sleep 0.08 2>/dev/null || true
kill -9 $BRAIN_PID 2>/dev/null || true
wait $BRAIN_PID 2>/dev/null || true
./tl_omega_director --wait-terminal --path /dev/timelens/omega --timeout-ms 2200 \
    --label act4b_total_silence_omission_hold >> omega-acts-summary.jsonl

# ==============================================================================
# ACT 5a: Betray the Model (Observable Guarded Shock inside G \ N -> DEGRADED)
#         Certified rupture_next executes RUPTURE_RECOVER -> SAFE_RETRACT -> SAFE_HOLD!
# ==============================================================================
./tl_omega_director --reset --path /dev/timelens/omega --act 5 --mode 0 --seed 505
on -p 35f ./tl_omega_brain --path /dev/timelens/omega --vision-rt-ms 20 --allow-elastic 1 \
    >> omega-brain-vision-logs.jsonl 2>> omega-rm.log
sleep 0.12 2>/dev/null || true
./tl_omega_director --inject --path /dev/timelens/omega --dist 1 --dy 17000 --dfz 24000
./tl_omega_director --wait-terminal --path /dev/timelens/omega --timeout-ms 2200 \
    --label act5a_guarded_rupture_degraded >> omega-acts-summary.jsonl

# ==============================================================================
# ACT 5b: Betray the Model (Severe Shock outside G -> Honest UNASSURED)
# ==============================================================================
./tl_omega_director --reset --path /dev/timelens/omega --act 51 --mode 0 --seed 515
on -p 35f ./tl_omega_brain --path /dev/timelens/omega --vision-rt-ms 20 --allow-elastic 1 \
    >> omega-brain-vision-logs.jsonl 2>> omega-rm.log
sleep 0.12 2>/dev/null || true
./tl_omega_director --inject --path /dev/timelens/omega --dist 2 --dy 34000 --dfz 44000
./tl_omega_director --wait-terminal --path /dev/timelens/omega --timeout-ms 1200 \
    --label act5b_severe_honest_unassured >> omega-acts-summary.jsonl

# ==============================================================================
# ACT 5c: Honest Negative Control (Truly Unobservable 18 mm Fixture Slip)
#         Valid metadata & valid vision token STILL cannot see unobservable physics!
# ==============================================================================
./tl_omega_director --reset --path /dev/timelens/omega --act 52 --mode 0 --seed 525
on -p 35f ./tl_omega_brain --path /dev/timelens/omega --vision-rt-ms 14 --allow-elastic 1 \
    >> omega-brain-vision-logs.jsonl 2>> omega-rm.log
./tl_omega_director --inject --path /dev/timelens/omega --dist 3 --dy 18000 --dfz 0
on -p 40f ./tl_omega_vision --path /dev/timelens/omega --delay-ms 14 --start-after-ms 30 \
    --duration-ms 500 >> omega-brain-vision-logs.jsonl 2>> omega-rm.log &
VIS_PID=$!
./tl_omega_director --wait-terminal --path /dev/timelens/omega --timeout-ms 1800 \
    --label act5c_unmodeled_slip_negative_ctrl >> omega-acts-summary.jsonl
wait $VIS_PID 2>/dev/null || true

kill -TERM $RM_PID 2>/dev/null || true
wait $RM_PID 2>/dev/null || true

# ==============================================================================
# M5: GEN-2 DUAL-ARM PHYSICAL COMMITMENTS (O_A(t) cap O_B(t) = empty)
#     Two independent QNX continuation executors + two planners:
#     1. Non-monotonic encroaching proposal rejected by kernel!
#     2. Simultaneous SIGKILL of BOTH planners + total comms blackout ->
#        Both arms finish safely inside disjoint corridors (0 collisions)!
# ==============================================================================
on -p 60f ./tl_omega_actuator_rm --path /dev/timelens/omega_armA \
    --out "$WORKDIR/omega-dual-arm-A.jsonl" </dev/null >/dev/null 2> omega-armA.log &
RMA_PID=$!
on -p 60f ./tl_omega_actuator_rm --path /dev/timelens/omega_armB \
    --out "$WORKDIR/omega-dual-arm-B.jsonl" </dev/null >/dev/null 2> omega-armB.log &
RMB_PID=$!
waitfor /dev/timelens/omega_armA 5
waitfor /dev/timelens/omega_armB 5

# Arm A global corridor [-35, +40] mm; Arm B offset=+100mm -> global [+65, +140] mm (25 mm strict gap!)
./tl_omega_director --reset --path /dev/timelens/omega_armA --act 60 --mode 0 --seed 601 --arm-offset 0 --commit-id 1001
./tl_omega_director --reset --path /dev/timelens/omega_armB --act 60 --mode 2 --seed 602 --arm-offset 100000 --commit-id 2002

on -p 10r tracelogger -k 32 -n 0 -s 3 -w -f "$WORKDIR/omega-dual-arm.kev" \
    </dev/null >/dev/null 2>&1 &
TLOG2_PID=$!
sleep 0.1 2>/dev/null || true

on -p 35f ./tl_omega_brain --path /dev/timelens/omega_armA --vision-rt-ms 25 \
    --commitment-id 1001 --test-encroach --stay-alive-ms 2500 >> omega-dual-arm-summary.jsonl &
BA_PID=$!
on -p 35f ./tl_omega_brain --path /dev/timelens/omega_armB --vision-rt-ms 25 \
    --commitment-id 2002 --test-encroach --stay-alive-ms 2500 >> omega-dual-arm-summary.jsonl &
BB_PID=$!
on -p 55f ./tl_omega_tactile --path /dev/timelens/omega_armA --vision-timeout-ms 160 \
    --duration-ms 2600 >/dev/null &
TA_PID=$!

# Simultaneous SIGKILL of BOTH upstream planners mid-maneuver + comms blackout!
sleep 0.12 2>/dev/null || true
kill -9 $BA_PID $BB_PID 2>/dev/null || true
wait $BA_PID 2>/dev/null || true
wait $BB_PID 2>/dev/null || true

./tl_omega_director --wait-terminal --path /dev/timelens/omega_armA --timeout-ms 3200 \
    --label m5_dual_arm_A_after_kill >> omega-dual-arm-summary.jsonl
./tl_omega_director --wait-terminal --path /dev/timelens/omega_armB --timeout-ms 3200 \
    --label m5_dual_arm_B_after_kill >> omega-dual-arm-summary.jsonl

wait $TA_PID 2>/dev/null || true
kill -INT $TLOG2_PID 2>/dev/null || true
wait $TLOG2_PID 2>/dev/null || true
kill -TERM $RMA_PID $RMB_PID 2>/dev/null || true
wait $RMA_PID $RMB_PID 2>/dev/null || true

echo "=== OMEGA_QNX_SUITE_DONE ==="
cat omega-core-tests.txt
wc -l omega-acts-summary.jsonl omega-acts-ticks.jsonl omega-dual-arm-summary.jsonl omega-dual-arm-A.jsonl omega-dual-arm-B.jsonl
ls -lh omega-act4-kill-brain.kev omega-dual-arm.kev
