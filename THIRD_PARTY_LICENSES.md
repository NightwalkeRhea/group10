# Third-Party Licensing Notes

This repository contains third-party code under `FreeRTOS/` and related bundled components.

## Scope

- Project-owned files in top-level modules such as `App/`, `time_triggered/`, `scheduler-log/`, and `tests/`
  are intended to be MIT-licensed (see `LICENSE`).
- Third-party sources keep their upstream licenses and notices.

## FreeRTOS

- The FreeRTOS kernel and most demo files are under MIT-style licensing from the FreeRTOS project.
- Additional bundled third-party components under `FreeRTOS/FreeRTOS-Plus/ThirdParty/` may use different
  licenses. Refer to the license/readme files shipped in each upstream directory.

## Rule of precedence

When a file or folder includes its own license header or license text, that upstream license takes precedence
for that file/folder.
