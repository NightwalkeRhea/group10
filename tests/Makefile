CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
INCLUDES = -I./fake_freertos -I../time_triggered -I../scheduler-log -I.

BIN = tt_tests
OBJS = tt_tests.o \
       fake_freertos/freertos_stubs.o
SRC_LIB = ../time_triggered/tt_scheduler.c \
          ../time_triggered/tt_hooks.c \
          ../time_triggered/tt_error_handling.c \
          ../scheduler-log/tt_trace.c
LEGACY_CFLAGS = $(CFLAGS) -DFAKE_FREERTOS_TEST_BUILD=1

# Default test path is target-side QEMU integration tests.
all: qemu

qemu:
	$(MAKE) -C ../App test-qemu

legacy-host: guard-legacy $(BIN)

legacy-run: legacy-host
	./$(BIN)

guard-legacy:
	@if [ "$(ENABLE_LEGACY_FAKE)" != "1" ]; then \
		echo "Legacy fake-FreeRTOS host tests are disabled by default."; \
		echo "Run: make legacy-host ENABLE_LEGACY_FAKE=1"; \
		exit 2; \
	fi

$(BIN): $(OBJS)
	$(CC) $(LEGACY_CFLAGS) $(INCLUDES) -o $@ $^ $(SRC_LIB)

tt_tests.o: tt_tests.c
	$(CC) $(LEGACY_CFLAGS) $(INCLUDES) -c $< -o $@

fake_freertos/freertos_stubs.o: fake_freertos/freertos_stubs.c
	$(CC) $(LEGACY_CFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -f $(OBJS) $(BIN)

.PHONY: all qemu legacy-host legacy-run guard-legacy clean
