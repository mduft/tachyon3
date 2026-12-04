# Guardrails

Rules that protect the kernel from silent breakage. Details live in the code.

## Verification
- There is no CI. `make check` is the gate; run it before considering work done.
- After bumping a pin in `tools/toolchain.sh`, run `make doctor && make check`.
  A newer compiler/linker can move symbols between sections (this once put
  data in `.lbss`, which the BSS output section did not cover).
- Boot tests are headless and bounded. Never run interactive QEMU/GDB targets
  from automation; use `make test-boot`, `make test-iso`, `make debug-headless`.
- Any new bug fix should come with a host test (`tests/host.c`) when the code is
  hardware independent, or a boot/layout test otherwise.

## Linker layout
- Every zero-initialized section the toolchain may emit (`.bss*`, `.lbss*`,
  COMMON) must be inside the range the kernel clears and the bootloader
  reserves. Change `config/*.ld` only together with `make test-layout`.
- The kernel image must stay within what the multiboot header declares.

## Early memory
- The bootstrap physical-page bitmap size must always match the backing pool it
  describes; never derive it from the storage word type.
- Bitmap ranges are half-open `[start, end)`.
- Nothing may allocate before physical memory management is initialized.

## Test hooks
- Test-only kernel behavior must be guarded by `TACHYON_TEST_BOOT` and must not
  alter normal boot. Pass/fail is reported only via the serial marker lines and
  the QEMU debug-exit device (exit 33 = pass).
- Changing marker text requires updating `tests/boot.sh` callers (Makefile).

## Low-level code
- No SSE/FPU, no red zone in kernel code; keep the existing compile flags.
- Inline assembly must declare all clobbers/outputs (a bad `rdtsc` once produced
  garbage timestamps and broke timers).
- Threads are not freed on exit and the scheduler runs only kernel-priority
  threads; do not assume otherwise.

## Tooling
- Use the system `gdb` for QEMU sessions; the toolchain gdb cannot parse QEMU's
  target description.
- `tools/toolchain.sh` and `tools/patches/` are maintained by the owner; do not
  change them as a side effect of other work.
- Do not commit or push unless asked.
