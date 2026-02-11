# Fake-FreeRTOS Migration Plan

Goal: keep `App/` + `time_triggered/` using real FreeRTOS, while shrinking `tests/fake_freertos/` until host tests can use a smaller shim or target tests only.

## Current Mapping (fake -> real API)

- `xTaskGetTickCountFromISR` -> `xTaskGetTickCountFromISR`
- `xTaskGetTickCount` -> `xTaskGetTickCount`
- `xTaskGetCurrentTaskHandle` -> `xTaskGetCurrentTaskHandle`
- `xTaskCreateStatic` -> `xTaskCreateStatic`
- `xTaskCreate` -> `xTaskCreate`
- `vTaskDelete` -> `vTaskDelete`
- `vTaskDelay` -> `vTaskDelay`
- `portYIELD_FROM_ISR(x)` -> `portYIELD_FROM_ISR(x)`
- `pdPASS/pdFAIL`, `pdTRUE/pdFALSE` -> same names in real FreeRTOS headers

## Step-by-step Removal

1. Keep fake headers only for explicit legacy host tests.
   - `tests/Makefile` default now runs QEMU integration tests (`make -C tests`).
   - Legacy host tests require opt-in:
     - `make -C tests legacy-host ENABLE_LEGACY_FAKE=1`
     - `make -C tests legacy-run ENABLE_LEGACY_FAKE=1`
2. Remove direct `projdefs.h` includes from runtime code when `FreeRTOS.h` already provides needed macros.
3. Minimize fake headers to only host-test needs:
   - Prefer real function signatures and macro shapes.
   - Remove duplicate definitions that are already provided by real headers.
4. Decide test strategy:
   - Option A: host unit tests keep a tiny shim layer.
   - Option B: move scheduler tests to target-side integration tests in `App/`.

## TODO

- Continue reducing `tests/fake_freertos/FreeRTOS.h` and `task.h` as legacy usage shrinks.
  - Current cleanup done: `configMAX_PRIORITIES` moved to `tests/FreeRTOSConfig.h`, `pd*` macros centralized in `tests/fake_freertos/projdefs.h`.
- Evaluate moving host tests from fake headers to a dedicated shim layer (`tests/freertos_shim/`) with explicit names.
- Keep running:
  - `make -C tests` (QEMU path, default)
  - `make -C tests legacy-run ENABLE_LEGACY_FAKE=1` (optional legacy host path)
