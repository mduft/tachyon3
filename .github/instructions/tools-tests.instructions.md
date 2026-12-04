---
applyTo: "tools/**,tests/**"
---
- `tools/toolchain.sh` and `tools/patches/` are owner-maintained; do not edit unless asked.
- Test scripts must be headless and time-bounded, and report failure with a non-zero exit.
- Runner changes need matching cases in `tests/boot-runner-test.sh`.
