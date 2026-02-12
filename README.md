# scheduler-FreeRTOS
 This project aims to develop a precise, timeline-based scheduler that replaces the standard priority-based FreeRTOS scheduler. 

# Note
Guys to avoid having conflicts in the sources (maybe you want to remove something later) please either create a new branch and commit/push your work there, or fork it and we can merge them frequently. 

## Current Implementation (Cortex-M3 QEMU)

- Target demo path: `FreeRTOS/FreeRTOS/Demo/CORTEX_MPS2_QEMU_IAR_GCC`
- Tick baseline: `configTICK_RATE_HZ = 1000` (`1 tick = 1 ms`)
- Runtime entry:
  - tests run first from `App/main_blinky.c`
  - generated timeline is configured with `vGeneratedConfigureScheduler()`
  - timeline runtime starts with `vTT_Start()`
- Tick hook integration:
  - `vApplicationTickHook()` in `FreeRTOS/FreeRTOS/Demo/CORTEX_MPS2_QEMU_IAR_GCC/main.c`
  - forwards to `vTT_TickHook()`

## Build and Test Commands

```bash
# Main target-side regression run (mailbox + TT scheduler tests)
make -C App test-qemu

# Test entrypoint used by tests/
make -C tests

# Regenerate schedule from JSON input
bash App/config_framework/run_framework.sh

# Rebuild + rerun after generation
make -C App test-qemu
```

## Trace Modes

- `TRACE_MODE=1` (default): ring buffer + drain task + human-readable output
- `TRACE_MODE=0`: ring buffer only (no formatted trace print path)

```bash
make -C App test-qemu TRACE_MODE=0
```

## Runtime Safety Rules

- Forced termination is cooperative-safe:
  - scheduler sets kill/deadline flags
  - TT tasks must check `vTT_KillRequested()` at safe points
  - TT tasks must complete with `vTT_MarkDoneAndPark()`
- No blocking inside critical sections.
- Keep critical sections short and bounded.

## Required Trace Event Coverage

- task start
- task end
- deadline miss
- forced termination reason
- idle start/end


# 🕒 Project 1 — Precise Timeline-Based Scheduler for FreeRTOS

## 📌 Overview

This project implements a deterministic, timeline-driven scheduler for FreeRTOS, replacing the default priority-based scheduling model.

The scheduler follows a time-triggered architecture based on:

- A Major Frame
- Multiple Sub-Frames
- Statically defined task execution windows

Each task executes at a predefined time inside a cyclic schedule, guaranteeing:

- Deterministic behavior
- Repeatable execution
- Predictable timing
- No dynamic priority manipulation

The schedule is replayed identically at every major frame repetition.

---

# 🏗️ Scheduling Model

## 🧭 Major Frame Structure

The scheduler operates within a compile-time defined major frame (e.g., 100 ms or 1 s).

The major frame is divided into sub-frames, each representing a fixed execution window.

Example:

Major Frame = 100 ms  
Sub-frames  = 10 × 10 ms  

The entire schedule repeats cyclically.

---

# 🧩 Task Model

- Each task is implemented as a single-run function
- No internal periodic loops
- No self-rescheduling
- Communication via polling only
- Activation and termination fully controlled by the scheduler

---

# 🧱 Task Categories

## 🛑 Hard Real-Time (HRT) Tasks

- Assigned to a specific sub-frame
- Have predefined start and end times
- Spawned at the beginning of their slot
- Non-preemptive
- If still running at deadline → terminated

Example:

Task_A → Sub-frame 2 (20–30 ms)  
Start = 21 ms  
End   = 27 ms  

Finish at 26 ms → OK  
Still running at 27 ms → Terminated  

---

## 🌿 Soft Real-Time (SRT) Tasks

- Executed during idle time left by HRT tasks
- Fixed compile-time execution order
- Preemptible by HRT tasks
- No completion guarantees

Example:

Sub-frame 5 (40–50 ms)  
HRT Task_B uses 4 ms  
Remaining 6 ms used by:  
Task_X → Task_Y → Task_Z  

---

# 🔁 Major Frame Repetition

At the end of each major frame:

- All tasks are reset or recreated
- Internal state is restored
- The timeline restarts identically

This guarantees deterministic repetition across frames.

---

# ⚙️ Configuration Interface

All scheduling parameters are defined in a dedicated configuration structure.

Example:

```c
typedef struct {
    const char* task_name;
    TaskFunction_t function;
    TaskType_t type; // HARD_RT or SOFT_RT
    uint32_t ulStart_time;
    uint32_t ulEnd_time;
    uint32_t ulSubframe_id;
} TimelineTaskConfig_t;
```

A system call such as:

```c
vConfigureScheduler(TimelineConfig_t *cfg);
```

Must:

- Parse configuration
- Create required FreeRTOS structures
- Initialize the timeline scheduling environment

Efficient internal task representation is a key design objective of this project.

---

# 📋 Mandatory Requirements (Applicable to All Projects)

The following requirements are strictly mandatory.

---

## ⏱️ Non-Functional Requirements

- Release Jitter ≤ 1 tick
- CPU Overhead ≤ 10% (with ≤ 8 tasks)
- Must run on QEMU Cortex-M
- Thread-safe implementation using FreeRTOS primitives only
- Clear API documentation and timing model description
- Strict adherence to FreeRTOS coding guidelines

---

## ⚠️ Error Handling & Edge Cases

- All errors handled via dedicated hook functions
- Follow FreeRTOS error-handling style
- Must handle:
  - Deadline violations
  - Task overruns
  - Invalid configurations
  - Memory allocation failures

---

## 📊 Trace and Monitoring System

A dedicated trace module must be implemented.

### Required Logged Information

- Task start tick
- Task end tick
- Deadline misses
- Forced terminations
- CPU idle time

### Example Output

```
[ 21 ms ] Task_A start
[ 26 ms ] Task_A end
[ 40 ms ] Task_B start
[ 47 ms ] Task_B deadline miss → terminated
```

Tick-level example:

```
[   0] A RELEASE
[   0] A START
[   5] A COMPLETE
[  10] A RELEASE
[  25] A DEADLINE_MISS
```

Trace must support validation and regression testing.

---

## 🧪 Production & Regression Testing

An automated test suite must be developed.

The suite must include:

- Stress tests (e.g., overlapping HRT tasks)
- Edge-case tests (minimal timing gaps)
- Timing consistency checks
- Determinism verification

Each test must:

- Produce human-readable summaries
- Include automatic pass/fail verification

Example:

Test 3 – Overlapping HRT Tasks: FAILED (Task_A killed at 32 ms)  
Test 4 – SRT Preemption: PASSED  

---

## ⚙️ Configuration Framework (Optional)

A high-level configuration tool (e.g., Python script) may be implemented to:

- Describe scheduling scenarios
- Perform schedulability analysis
- Generate FreeRTOS skeleton code

---

# 📦 Deliverables

- Modified FreeRTOS kernel with timeline scheduler
- Configuration data structures and scheduler API
- Trace and monitoring system (tick resolution)
- Automated regression test suite
- Documentation and example configurations

---

# 🛠️ Development Tools & License

- GitLab usage is mandatory
- Each group member will receive credentials
- All files must follow the FreeRTOS license schema

---

# 📌 Summary

Project 1 replaces FreeRTOS's dynamic priority-based scheduler with a deterministic, cyclic, time-triggered scheduler.

The system guarantees:

- Predictability
- Determinism
- Controlled execution windows
- Bounded timing behavior

While fully respecting FreeRTOS architecture and coding standards.
