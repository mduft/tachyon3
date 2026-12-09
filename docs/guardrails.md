# Guardrails

Rules that protect the kernel from silent breakage. Details live in the code.

## Verification
- There is no CI. `make check` is the gate; run it before considering work done.
- After bumping a pin in `tools/toolchain.sh`, run `make doctor && make check`.
  A newer compiler/linker can move symbols between sections (this once put
  data in `.lbss`, which the BSS output section did not cover).
- Boot tests are headless and bounded. Never run interactive QEMU/GDB targets
  from automation; use `make test-boot`, `make test-iso`, `make debug-headless`.
- Any new bug fix should come with a host test (`tests/host*.c`) when the code is
  hardware independent, or a boot/layout/fault test otherwise.
- Host tests run with UBSan when available; findings are bugs, not noise.
- Changes to early boot, memory or SMP code must also pass `make test-matrix`
  and `make test-boot-o2`; optimization and RAM/CPU shape expose latent bugs.
- Fault behavior is part of the contract: user-mode faults abort only the
  offending thread, never the kernel (`make test-fault`).

## Hardware and optimization
- Memory-mapped registers must be accessed through `volatile` types.
- Objects that are only referenced through linker sections must be `used`.
- Every allocation size must be derived from a count that is valid for the
  largest index used (indices are not counts).

## Cleanup rules
- Unused kernel code marks unfinished features: keep it. Makefiles, scripts and
  tests are infrastructure and should be cleaned up aggressively.

## Linker layout
- Every zero-initialized section the toolchain may emit (`.bss*`, `.lbss*`,
  COMMON) must be inside the range the kernel clears and the bootloader
  reserves. Change `config/*.ld` only together with `make test-layout`.
- The kernel image must stay within what the multiboot header declares.
- Map every page of the UAPI code/data sections; pointer strides must advance
  by bytes, not by a page's worth of pointer elements.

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
- Interrupt dispatch and scheduler handoff use the SMP kernel lock. Release it only after
  interrupt return has finished accessing the old context; otherwise another
  CPU may schedule or reap it too early. The lifecycle thread stays on the BSP
  for initialization and terminal shutdown. User processes may run on multiple CPUs;
  mapping changes must complete acknowledged TLB shootdowns before page reuse.
  The dedicated IPI must not save thread state or take the kernel lock; CPUs
  waiting for that lock must poll invalidation requests. Flush global mappings
  only for acknowledged mapping changes, not as a side effect of lock acquisition.
  Nested faults and NMIs are not a supported recovery mechanism.
- Ordinary kernel threads run concurrently without an opt-in scope. Shared
  memory, process/thread and IPC mutations use compatibility scopes; complete
  scopes before scheduling. Keep lock order kernel scope -> subsystem lock ->
  logging/device lock. Clock snapshots and physical allocation are independently
  synchronized. Callers own lifetimes and synchronize their own shared data.
- Temporary paging slots and the global mapping registry remain shared: hold
  the kernel scope across every temporary mapping's entire lifetime. Generic
  resource-lock waiters must poll TLB requests with interrupts disabled.
- A selected thread is not in a ready queue. Remote wakeup must not duplicate
  it; remote exit must request a reschedule rather than retiring its context.
  Yield must not overwrite an already requested termination.
- Save/restore x87/MMX/SSE registers eagerly at interrupt entry/return; keep
  AVX/XSAVE and user FS/GS-base writes disabled until their state is supported.
- Generic timer insertion must preserve the sorted queue and never execute
  callbacks inline. AP registration notifies the BSP; only the BSP programs
  the generic timer and dispatches its callbacks.
- Before BSP halt, drop kernel ownership without holding resource locks and
  request terminal AP stops. A stopped CPU leaves TLB participation under
  kernel ownership, releases ownership, acknowledges, and never resumes.
- AP startup pages and contexts are retained even on timeout: a late AP may
  still execute them. Never allow real-mode emulation to modify conventional
  memory after an AP startup page is claimed.
- The lifecycle thread waits until cleanup is pending; the idle thread only waits
  for interrupts. The scheduler prioritizes pending cleanup, then considers
  runnable priorities in descending order; higher-priority threads can starve
  lower priorities.
- Wait registration and its condition check must run with interrupts disabled.
  Wake only makes a thread runnable; blocking IPC resumes from the saved interrupt
  frame, with no suspended kernel C stack or retained unchecked user pointer.
- A blocking IPC service snapshots its message and revalidates the reply buffer
  on resume; process-count changes wake waiters before interrupts are enabled.
- A fresh thread selected inside an interrupt must inherit interrupt-disable
  nesting until the assembly return, so scheduler locks cannot re-enable interrupts.
- Ordinary spinlocks keep interrupts disabled until release. The scheduler's
  context handoff uses the explicit noirq lock operations because acquisition
  and release can occur under different thread contexts.

## Tooling
- Use the system `gdb` for QEMU sessions; the toolchain gdb cannot parse QEMU's
  target description.
- `tools/toolchain.sh` and `tools/patches/` are maintained by the owner; do not
  change them as a side effect of other work.
- Do not commit or push unless asked.
