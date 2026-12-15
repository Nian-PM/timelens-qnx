CC ?= cc
CFLAGS ?= -O2 -std=c11 -Wall -Wextra -Wpedantic -Werror
CPPFLAGS ?= -Iinclude
LDLIBS ?= -lm
BUILD := build

.PHONY: all test sanitize audit-proposal benchmark omega omega-test clean
all: $(BUILD)/libtimelens.so $(BUILD)/test_core

OMEGA_SRCS := src/timelens.c primitives/primitive_library.c src/tl_evidence.c src/tl_verify.c src/tl_execute.c src/tl_admission.c

omega: $(BUILD)/libtl_omega.so $(BUILD)/test_omega_core

$(BUILD)/libtl_omega.so: $(OMEGA_SRCS) include/tl_continuation.h include/tl_certificate.h include/tl_obligation.h primitives/generated_contracts.h primitives/compatibility_table.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared $(OMEGA_SRCS) -o $@ $(LDLIBS)

$(BUILD)/test_omega_core: $(OMEGA_SRCS) tests/test_omega_core.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(OMEGA_SRCS) tests/test_omega_core.c -o $@ $(LDLIBS)

omega-test: $(BUILD)/test_omega_core
	./$(BUILD)/test_omega_core

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/libtimelens.so: src/timelens.c include/timelens.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared src/timelens.c -o $@ $(LDLIBS)

$(BUILD)/test_core: src/timelens.c tests/test_core.c include/timelens.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) src/timelens.c tests/test_core.c -o $@ $(LDLIBS)

test: $(BUILD)/test_core
	./$(BUILD)/test_core

audit-proposal: | $(BUILD)
	$(CC) -std=c11 -O2 -Wall -Wextra tests/reproduce_proposal.c -o $(BUILD)/reproduce_proposal
	./$(BUILD)/reproduce_proposal

$(BUILD)/bench_core: src/timelens.c tests/bench_core.c include/timelens.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) src/timelens.c tests/bench_core.c -o $@ $(LDLIBS)

benchmark: $(BUILD)/bench_core
	./$(BUILD)/bench_core

sanitize: | $(BUILD)
	$(CC) $(CPPFLAGS) -std=c11 -O1 -g -Wall -Wextra -Wpedantic -Werror \
		-fno-omit-frame-pointer -fsanitize=address,undefined \
		src/timelens.c tests/test_core.c -o $(BUILD)/test_core_sanitize $(LDLIBS)
	ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 ./$(BUILD)/test_core_sanitize

clean:
	rm -rf $(BUILD)
