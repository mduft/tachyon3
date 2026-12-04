---
applyTo: "config/**"
---
- Linker script changes must keep `make test-layout` and `make test-boot` passing.
- All zero-initialized sections must be covered by the cleared/reserved BSS range.
