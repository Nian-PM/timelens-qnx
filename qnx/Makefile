# Run from qnx/. HOST_CC checks only portable protocol code.
# QCC must come from a licensed QNX SDP 8 development host environment.
QCC ?= qcc
QNX_VARIANT ?= gcc_ntox86_64
HOST_CC ?= cc
QNX_CFLAGS ?= -std=c11 -O2 -Wall -Wextra -D_QNX_SOURCE
HOST_CFLAGS ?= -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined
CORE = ../src/timelens.c

.PHONY: all host-check host-motion host-motion-check native qnx-motion qnx-system qnx-omega omega clean
all: host-check

host-check: native_protocol_test
	./native_protocol_test

native_protocol_test: test_native_protocol.c native_protocol.c native_protocol.h $(CORE) ../include/timelens.h
	$(HOST_CC) $(HOST_CFLAGS) -I../include test_native_protocol.c native_protocol.c $(CORE) -lm -o $@

native: timelens_native

timelens_native: native.c native_protocol.c native_protocol.h $(CORE) ../include/timelens.h
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include native.c native_protocol.c $(CORE) -lm -o $@

host-motion: motion_replay_host

host-motion-check: motion_replay_host
	python3 compare_motion.py

motion_replay_host: motion_replay.c $(CORE) ../include/timelens.h
	$(HOST_CC) $(HOST_CFLAGS) -ffp-contract=off -I../include motion_replay.c $(CORE) -lm -o $@

qnx-motion: motion_replay_qnx

motion_replay_qnx: motion_replay.c $(CORE) ../include/timelens.h
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -ffp-contract=off -I../include motion_replay.c $(CORE) -lm -o $@

qnx-system: tl_pose_rm tl_actuator_rm tl_interposer tl_legacy_ctrl tl_pipeline

tl_pose_rm: tl_pose_rm.c tl_qnx_system.h $(CORE) ../include/timelens.h
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_pose_rm.c $(CORE) -lm -o $@

tl_actuator_rm: tl_actuator_rm.c tl_qnx_system.h $(CORE) ../include/timelens.h
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_actuator_rm.c $(CORE) -lm -o $@

tl_interposer: tl_interposer.c tl_qnx_system.h $(CORE) ../include/timelens.h
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_interposer.c $(CORE) -lm -o $@

tl_legacy_ctrl: tl_legacy_ctrl.c
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) tl_legacy_ctrl.c -lm -o $@

tl_pipeline: tl_pipeline.c tl_qnx_system.h $(CORE) ../include/timelens.h
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_pipeline.c $(CORE) -lm -o $@

OMEGA_CORE = $(CORE) ../primitives/primitive_library.c ../src/tl_evidence.c ../src/tl_verify.c ../src/tl_execute.c ../src/tl_admission.c
OMEGA_HDRS = tl_omega_abi.h ../include/tl_continuation.h ../include/tl_certificate.h ../include/tl_obligation.h ../primitives/generated_contracts.h ../primitives/compatibility_table.h

omega: qnx-omega

qnx-omega: tl_omega_actuator_rm tl_omega_brain tl_omega_vision tl_omega_tactile tl_omega_director test_omega_core_qnx

test_omega_core_qnx: ../tests/test_omega_core.c $(OMEGA_CORE) $(OMEGA_HDRS)
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -Werror -I../include ../tests/test_omega_core.c $(OMEGA_CORE) -lm -o $@

tl_omega_actuator_rm: tl_omega_actuator_rm.c $(OMEGA_CORE) $(OMEGA_HDRS)
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_omega_actuator_rm.c $(OMEGA_CORE) -lm -o $@

tl_omega_brain: tl_omega_brain.c $(OMEGA_CORE) $(OMEGA_HDRS)
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_omega_brain.c $(OMEGA_CORE) -lm -o $@

tl_omega_vision: tl_omega_vision.c $(OMEGA_CORE) $(OMEGA_HDRS)
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_omega_vision.c $(OMEGA_CORE) -lm -o $@

tl_omega_tactile: tl_omega_tactile.c $(OMEGA_CORE) $(OMEGA_HDRS)
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_omega_tactile.c $(OMEGA_CORE) -lm -o $@

tl_omega_director: tl_omega_director.c $(OMEGA_CORE) $(OMEGA_HDRS)
	$(QCC) -V$(QNX_VARIANT) $(QNX_CFLAGS) -I../include tl_omega_director.c $(OMEGA_CORE) -lm -o $@

clean:
	rm -f native_protocol_test timelens_native motion_replay_host motion_replay_qnx tl_pose_rm tl_actuator_rm tl_interposer tl_legacy_ctrl tl_pipeline tl_omega_actuator_rm tl_omega_brain tl_omega_vision tl_omega_tactile tl_omega_director
