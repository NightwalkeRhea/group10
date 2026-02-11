OUTPUT_DIR := ./output
IMAGE := $(OUTPUT_DIR)/RTOSDemo.out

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
QEMU ?= qemu-system-arm

LINKER_SCRIPT := $(DEMO_BUILD_DIR)/mps2_m3.ld
QEMU_ARGS := -machine mps2-an385 -cpu cortex-m3 -kernel $(IMAGE) -monitor none -nographic -serial stdio

ifeq ($(PICOLIBC),1)
    CFLAGS += --specs=picolibc.specs -DPICOLIBC_INTEGER_PRINTF_SCANF
endif

CFLAGS += -mthumb -mcpu=cortex-m3 -ffreestanding
CFLAGS += -g3 -Os -ffunction-sections -fdata-sections
CFLAGS += -Wall -Wextra -Wshadow -Wno-unused-value
CFLAGS += -MMD -MP -MF"$(@:.o=.d)" -MT $@
CFLAGS += $(INCLUDE_DIRS)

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
INCLUDE_DIRS += -I$(APP_DIR)/generated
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

# Your App/ communication code and tests that run on target.
SOURCE_FILES += $(APP_DIR)/timeline_comm.c
SOURCE_FILES += $(APP_DIR)/test_timeline_comm.c

# Timeline scheduler and trace modules.
SOURCE_FILES += $(TT_DIR)/tt_scheduler.c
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

run-gdb: $(IMAGE)
	$(QEMU) $(QEMU_ARGS) -s -S

$(OUTPUT_DIR):
	mkdir -p $(OUTPUT_DIR)

$(OUTPUT_DIR)/%.o: %.c Makefile | $(OUTPUT_DIR)
	@mkdir -p $(OUTPUT_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(IMAGE): $(LINKER_SCRIPT) $(OBJS) Makefile
	@echo ""
	@echo "--- Final linking ---"
	@echo ""
	$(LD) $(CFLAGS) $(LDFLAGS) $(OBJS) -o $(IMAGE)
	$(SIZE) $(IMAGE)

test-host:
	$(MAKE) -C $(PROJECT_ROOT)/tests

clean:
	rm -f $(IMAGE) $(OUTPUT_DIR)/RTOSDemo.map $(OUTPUT_DIR)/*.o $(OUTPUT_DIR)/*.d

print-%:
	@echo $* = $($*)

-include $(DEPS)

.PHONY: all build run run-gdb clean print-% test-host
