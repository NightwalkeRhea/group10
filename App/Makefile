OUTPUT_DIR := ./output
IMAGE := $(OUTPUT_DIR)/RTOSDemo.out
SHELL := /bin/bash

# Paths relative to App/
APP_DIR := .
PROJECT_ROOT := ..
FREERTOS_ROOT := $(PROJECT_ROOT)/FreeRTOS/FreeRTOS
DEMO_PROJECT := $(FREERTOS_ROOT)/Demo/CORTEX_MPS2_QEMU_IAR_GCC
DEMO_BUILD_DIR := $(DEMO_PROJECT)/build/gcc
KERNEL_DIR := $(FREERTOS_ROOT)/Source
KERNEL_PORT_DIR := $(KERNEL_DIR)/portable/GCC/ARM_CM3
TT_DIR := $(PROJECT_ROOT)/time_triggered
TRACE_DIR := $(PROJECT_ROOT)/scheduler-log
TRACERECORDER_DIR := $(FREERTOS_ROOT)/../FreeRTOS-Plus/Source/FreeRTOS-Plus-Trace
TRACERECORDER_CFG_DIR := $(DEMO_PROJECT)/TraceRecorderConfig

CC := arm-none-eabi-gcc
LD := arm-none-eabi-gcc
SIZE := arm-none-eabi-size
GDB ?= arm-none-eabi-gdb
QEMU ?= qemu-system-arm
TRACE_MODE ?= 1
GDB_PORT ?= 1234
TT_RUN_STARTUP_TESTS ?= 1
TT_TASK_MAILBOX_LOG ?= 0

LINKER_SCRIPT := $(DEMO_BUILD_DIR)/mps2_m3.ld
QEMU_ARGS := -machine mps2-an385 -cpu cortex-m3 -kernel $(IMAGE) -monitor none -nographic -serial stdio
QEMU_GDB_ARGS := $(QEMU_ARGS) -gdb tcp::$(GDB_PORT) -S
QEMU_GDB_LOG := $(OUTPUT_DIR)/qemu_gdb.log
QEMU_GDB_PID := $(OUTPUT_DIR)/qemu_gdb.pid
TEST_TIMEOUT ?= 20
TEST_LOG := $(OUTPUT_DIR)/qemu_test.log
TEST_ERR := $(OUTPUT_DIR)/qemu_test.err
QEMU_TEST_ARGS := -machine mps2-an385 -cpu cortex-m3 -kernel $(IMAGE) -monitor none -nographic -serial file:$(abspath $(TEST_LOG))
SCHEDULE_JSON ?= $(APP_DIR)/config_framework/schedule_example.json
TIMELINE_GENERATOR := $(APP_DIR)/config_framework/generate_timeline.py
GENERATED_DIR := $(APP_DIR)/generated
GENERATED_SCHEDULE_H := $(GENERATED_DIR)/tt_generated_schedule.h
GENERATED_SCHEDULE_C := $(GENERATED_DIR)/tt_generated_schedule.c
GENERATED_REPORT := $(GENERATED_DIR)/tt_generated_report.txt
GENERATED_CSV := $(GENERATED_DIR)/tt_generated_timeline.csv

ifeq ($(PICOLIBC),1)
    CFLAGS += --specs=picolibc.specs -DPICOLIBC_INTEGER_PRINTF_SCANF
endif

CFLAGS += -mthumb -mcpu=cortex-m3 -ffreestanding
CFLAGS += -g3 -Os -ffunction-sections -fdata-sections
CFLAGS += -Wall -Wextra -Wshadow -Wno-unused-value
CFLAGS += -MMD -MP -MF"$(@:.o=.d)" -MT $@
CFLAGS += $(INCLUDE_DIRS)
CFLAGS += -DTT_TRACE_MODE=$(TRACE_MODE)
CFLAGS += -DTT_RUN_STARTUP_TESTS=$(TT_RUN_STARTUP_TESTS)
CFLAGS += -DTT_TASK_MAILBOX_LOG=$(TT_TASK_MAILBOX_LOG)

LDFLAGS := -T $(LINKER_SCRIPT)
LDFLAGS += -Xlinker -Map=$(OUTPUT_DIR)/RTOSDemo.map
LDFLAGS += -Xlinker --gc-sections
ifneq ($(PICOLIBC),1)
    LDFLAGS += -nostartfiles -specs=nano.specs -specs=nosys.specs
endif

INCLUDE_DIRS += -I$(KERNEL_DIR)/include
INCLUDE_DIRS += -I$(KERNEL_PORT_DIR)
INCLUDE_DIRS += -I$(DEMO_PROJECT)
INCLUDE_DIRS += -I$(DEMO_PROJECT)/CMSIS
INCLUDE_DIRS += -I$(DEMO_PROJECT)/TraceRecorderConfig
INCLUDE_DIRS += -I$(FREERTOS_ROOT)/Demo/Common/include
INCLUDE_DIRS += -I$(TRACERECORDER_CFG_DIR)
INCLUDE_DIRS += -I$(TRACERECORDER_DIR)/include
INCLUDE_DIRS += -I$(TRACERECORDER_DIR)/kernelports/FreeRTOS/include
INCLUDE_DIRS += -I$(TRACERECORDER_DIR)/streamports/RingBuffer/include
INCLUDE_DIRS += -I$(APP_DIR)
INCLUDE_DIRS += -I$(GENERATED_DIR)
INCLUDE_DIRS += -I$(TT_DIR)
INCLUDE_DIRS += -I$(TRACE_DIR)

SOURCE_FILES += $(KERNEL_DIR)/tasks.c
SOURCE_FILES += $(KERNEL_DIR)/list.c
SOURCE_FILES += $(KERNEL_DIR)/queue.c
SOURCE_FILES += $(KERNEL_DIR)/timers.c
SOURCE_FILES += $(KERNEL_DIR)/event_groups.c
SOURCE_FILES += $(KERNEL_DIR)/stream_buffer.c
SOURCE_FILES += $(KERNEL_DIR)/portable/MemMang/heap_4.c
SOURCE_FILES += $(KERNEL_PORT_DIR)/port.c

# Demo startup/runtime files from the Cortex-M3 QEMU demo.
SOURCE_FILES += $(DEMO_PROJECT)/main.c
SOURCE_FILES += $(APP_DIR)/main_blinky.c
SOURCE_FILES += $(DEMO_BUILD_DIR)/startup_gcc.c
SOURCE_FILES += $(APP_DIR)/timer_irq_stubs.c
SOURCE_FILES += $(DEMO_BUILD_DIR)/RegTest.c
SOURCE_FILES += $(DEMO_BUILD_DIR)/printf-stdarg.c

# App/ communication code and tests that run on target.
SOURCE_FILES += $(APP_DIR)/timeline_comm.c
SOURCE_FILES += $(APP_DIR)/test_timeline_comm.c
SOURCE_FILES += $(APP_DIR)/test_tt_scheduler_qemu.c
SOURCE_FILES += $(GENERATED_SCHEDULE_C)

# Timeline scheduler and trace modules.
SOURCE_FILES += $(TT_DIR)/tt_scheduler.c
SOURCE_FILES += $(TT_DIR)/tt_error_handling.c
SOURCE_FILES += $(TT_DIR)/tt_hooks.c
SOURCE_FILES += $(TT_DIR)/tt_tasks.c
SOURCE_FILES += $(TRACE_DIR)/tt_trace.c

# Percepio TraceRecorder files used by demo main.c.
SOURCE_FILES += $(TRACERECORDER_DIR)/kernelports/FreeRTOS/trcKernelPort.c
SOURCE_FILES += $(TRACERECORDER_DIR)/streamports/RingBuffer/trcStreamPort.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcAssert.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcCounter.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcDependency.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcDiagnostics.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcEntryTable.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcError.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcEvent.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcEventBuffer.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcExtension.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcHardwarePort.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcHeap.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcInternalEventBuffer.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcInterval.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcISR.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcMultiCoreEventBuffer.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcObject.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcPrint.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcRunnable.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcSnapshotRecorder.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcStackMonitor.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcStateMachine.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcStaticBuffer.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcStreamingRecorder.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcString.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcTask.c
SOURCE_FILES += $(TRACERECORDER_DIR)/trcTimestamp.c

VPATH := $(sort $(dir $(SOURCE_FILES)))
OBJS := $(addprefix $(OUTPUT_DIR)/,$(notdir $(SOURCE_FILES:.c=.o)))
DEPS := $(OBJS:.o=.d)

all: run

build: $(IMAGE)

run: $(IMAGE)
	$(QEMU) $(QEMU_ARGS)

run-runtime:
	$(MAKE) TT_RUN_STARTUP_TESTS=0 TT_TASK_MAILBOX_LOG=0 clean run

run-runtime-mailbox-log:
	$(MAKE) TT_RUN_STARTUP_TESTS=0 TT_TASK_MAILBOX_LOG=1 clean run

run-tests:
	$(MAKE) TT_RUN_STARTUP_TESTS=1 TT_TASK_MAILBOX_LOG=0 clean run

run-gdb: $(IMAGE)
	$(QEMU) $(QEMU_ARGS) -s -S

gdb_server_bg: $(IMAGE)
	@mkdir -p $(OUTPUT_DIR)
	@if [ -f $(QEMU_GDB_PID) ] && kill -0 $$(cat $(QEMU_GDB_PID)) 2>/dev/null; then \
		echo "QEMU GDB server already running (pid=$$(cat $(QEMU_GDB_PID)))."; \
		exit 0; \
	fi
	@echo "Starting QEMU GDB server on localhost:$(GDB_PORT)"
	@$(QEMU) $(QEMU_GDB_ARGS) > $(QEMU_GDB_LOG) 2>&1 & echo $$! > $(QEMU_GDB_PID)
	@for i in {1..40}; do \
		if (echo > /dev/tcp/127.0.0.1/$(GDB_PORT)) >/dev/null 2>&1; then \
			echo "QEMU GDB server ready."; \
			exit 0; \
		fi; \
		sleep 0.1; \
	done; \
	echo "Failed to start QEMU GDB server on localhost:$(GDB_PORT)."; \
	if [ -f $(QEMU_GDB_LOG) ]; then \
		echo "--- $(QEMU_GDB_LOG) ---"; \
		cat $(QEMU_GDB_LOG); \
	fi; \
	exit 1

gdb_server_stop:
	@if [ -f $(QEMU_GDB_PID) ]; then \
		pid=$$(cat $(QEMU_GDB_PID)); \
		if kill -0 $$pid 2>/dev/null; then \
			kill $$pid; \
			echo "Stopped QEMU GDB server (pid=$$pid)."; \
		else \
			echo "QEMU GDB server PID file existed, but process was not running."; \
		fi; \
		rm -f $(QEMU_GDB_PID); \
	else \
		echo "QEMU GDB server is not running."; \
	fi

gdb_attach: $(IMAGE)
	$(GDB) $(IMAGE) \
		-ex "target remote localhost:$(GDB_PORT)" \
		-ex "monitor reset halt"

test-qemu: TT_RUN_STARTUP_TESTS := 1
test-qemu: TT_TASK_MAILBOX_LOG := 0
test-qemu:
	$(MAKE) TT_RUN_STARTUP_TESTS=1 TT_TASK_MAILBOX_LOG=0 clean
	$(MAKE) TT_RUN_STARTUP_TESTS=1 TT_TASK_MAILBOX_LOG=0 test-qemu-internal

test-qemu-internal: $(IMAGE)
	@mkdir -p $(OUTPUT_DIR)
	@rm -f $(TEST_LOG) $(TEST_ERR)
	@echo "Running QEMU tests (timeout=$(TEST_TIMEOUT)s, qemu=$(QEMU))"
	@status=0; \
	timeout $(TEST_TIMEOUT)s $(QEMU) $(QEMU_TEST_ARGS) > $(TEST_ERR) 2>&1 || status=$$?; \
	log_bytes=$$(wc -c < $(TEST_LOG) 2>/dev/null || echo 0); \
	err_bytes=$$(wc -c < $(TEST_ERR) 2>/dev/null || echo 0); \
	if [ "$$log_bytes" -gt 0 ]; then \
		cat $(TEST_LOG); \
	fi; \
	if [ $$status -ne 0 ] && [ $$status -ne 124 ]; then \
		echo "QEMU exited with error $$status"; \
		if [ "$$err_bytes" -gt 0 ]; then \
			echo "--- qemu stderr ---"; \
			cat $(TEST_ERR); \
		fi; \
		if [ "$$log_bytes" -eq 0 ]; then \
			echo "qemu_test.log is empty (no output captured)."; \
		fi; \
		exit $$status; \
	fi; \
	if [ "$$log_bytes" -eq 0 ]; then \
		echo "QEMU tests: FAIL (empty log; no runtime output captured)"; \
		if [ "$$err_bytes" -gt 0 ]; then \
			echo "--- qemu stderr ---"; \
			cat $(TEST_ERR); \
		fi; \
		echo "Hint: check TEST_TIMEOUT, QEMU path, and serial settings."; \
		exit 1; \
	fi; \
	if grep -q "TT SCHED TESTS: PASS" $(TEST_LOG) && \
	   ! grep -q "FAIL" $(TEST_LOG); then \
		echo "QEMU tests: PASS"; \
		exit 0; \
	fi; \
	echo "QEMU tests: FAIL (see $(TEST_LOG))"; \
	exit 1

generate-schedule: $(GENERATED_SCHEDULE_C) $(GENERATED_SCHEDULE_H) $(GENERATED_REPORT) $(GENERATED_CSV)

$(GENERATED_SCHEDULE_C) $(GENERATED_SCHEDULE_H) $(GENERATED_REPORT) $(GENERATED_CSV): \
		$(SCHEDULE_JSON) \
		$(TIMELINE_GENERATOR)
	@mkdir -p $(GENERATED_DIR)
	@echo "Generating timeline from $(SCHEDULE_JSON)"
	@python3 $(TIMELINE_GENERATOR) --input $(SCHEDULE_JSON) --out-dir $(GENERATED_DIR)

$(OUTPUT_DIR):
	mkdir -p $(OUTPUT_DIR)

$(OUTPUT_DIR)/%.o: %.c Makefile $(GENERATED_SCHEDULE_H) | $(OUTPUT_DIR)
	@mkdir -p $(OUTPUT_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(IMAGE): $(LINKER_SCRIPT) $(OBJS) Makefile
	@echo ""
	@echo "--- Final linking ---"
	@echo ""
	$(LD) $(CFLAGS) $(LDFLAGS) $(OBJS) -o $(IMAGE)
	$(SIZE) $(IMAGE)

test-host:
	@echo "Host-only tests removed; running QEMU tests."
	$(MAKE) test-qemu

clean:
	rm -f $(IMAGE) $(OUTPUT_DIR)/RTOSDemo.map $(OUTPUT_DIR)/*.o $(OUTPUT_DIR)/*.d $(GENERATED_DIR)/*.csv $(GENERATED_DIR)/*.txt $(GENERATED_DIR)/*.h $(GENERATED_DIR)/*.c

gdb_start: gdb_server_bg gdb_attach
print-%:
	@echo $* = $($*)

-include $(DEPS)


.PHONY: all build run run-runtime run-runtime-mailbox-log run-tests run-gdb gdb_server_bg gdb_server_stop gdb_attach gdb_start test-qemu test-qemu-internal generate-schedule clean print-% test-host
