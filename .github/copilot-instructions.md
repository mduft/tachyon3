# Copilot instructions for tachyon3

## Project overview

tachyon3 is an experimental, freestanding x86_64 kernel. It is not a hosted
application: kernel code runs without the standard C runtime, uses hardware
and privileged CPU operations directly, and has a Multiboot-compatible entry
path. The bootstrap starts in 32-bit mode and switches to 64-bit mode before
calling the C boot routine.

The project is still under active development. Check the surrounding code
before assuming a subsystem is complete; several interfaces contain TODOs or
deliberate stubs.

## Repository layout and architecture

- `src/` contains the kernel. `boot.S` is the architecture bootstrap and
  `tachyon.c` sequences kernel initialization.
- `config/` contains Make configuration, linker layouts, and emulator/debugger
  configuration. `config/x86_64.mk` selects the `x86_64-pc-elf-*` cross-tools;
  `config/common-layout.ld` lays out the higher-half kernel and user API
  sections.
- `src/pmem.*`, `src/vmem*`, and `src/spc.*` implement physical memory,
  page-table/virtual-memory management, and address spaces. `src/process.*`,
  `src/thread.*`, and `src/sched.*` build on those for processes, threads, and
  scheduling.
- `src/extp.*` provides linker-section extension points. `INSTALL_EXTENSION`
  registrations are collected by the linker script and invoked by subsystem
  initializers; follow this mechanism for extensible initialization rather
  than adding unrelated central registries.
- `src/uapi.*` provides the user-mode syscall/trampoline mapping. The linker
  places user code and data in dedicated sections; preserve these boundaries
  when changing code used from user mode.
- `src/rd.*` handles the initial ramdisk. `tools/apps/rd/` builds the host-side
  image utility, while `Makefile` assembles the kernel ramdisk.
- `libs/` and `apps/` contain user-side support and sample applications;
  `tools/apps/` contains host utilities built as part of the top-level build.
- `src/contrib/` contains contributed code. Preserve its license and make
  narrowly scoped changes there.

## Build and run

The top-level `Makefile` uses `config/config.mk` and `config/compile.mk`.
`compile.mk` discovers kernel C and assembly sources under `src/`, including
architecture-specific and contributed source directories. The build expects
the toolchain environment generated under `.package/` by
`tools/toolchain.sh`.

Useful commands from the repository root:

- `make` builds the kernel, host tools, libraries, and applications.
- `make iso` builds a GRUB bootable ISO; it requires `grub-mkrescue`.
- `make qemu` boots the kernel directly in QEMU.
- `make qemu-dbg` starts QEMU with its GDB stub; `make gdb` attaches a debugger.
- `make check` is the local gate (there is no CI): `test`, `lint`, a normal
  kernel build, and the boot tests again under the system QEMU when it differs
  from the toolchain QEMU. Run it before declaring work done. `make hooks`
  installs a pre-push hook that runs it.
- `make test` runs `test-host` (host logic tests), `test-layout` (BSS and
  bootloader boundaries), `test-runner` (boot runner result handling),
  `test-boot` (headless QEMU, kernel + user-mode syscall markers) and
  `test-iso` (same via a GRUB ISO) and `test-fault` (deliberate user/kernel
  faults, selected at runtime with the `-boottest=<scenario>` kernel argument;
  scenarios live in `src/boottest.c`).
- `make test-boot-o2` boots an `-O2` kernel and `make test-matrix` boots over
  RAM/CPU combinations with repeats; both are slower and kept out of `make
  check` (`test-boot-o2` is part of `make test`; run the matrix before larger
  changes to early boot, memory or SMP code). `BOOT_MEM`/`BOOT_SMP` override
  the guest RAM/CPU count of `tests/boot.sh`.
- `make doctor` compares `.package` tools to the pins in `tools/toolchain.sh`;
  after bumping a pin, run `make doctor && make check`.
- `make lint` compiles with extra warnings. `make debug-headless GDB_ARGS="-ex
  'hbreak boot_next' -ex continue -ex bt"` runs a non-interactive GDB session
  (system gdb; use `hbreak`, paging is off at reset).
- See `docs/guardrails.md` for invariants that must not be broken.
- `make clean` removes generated build output, including `.build`; use it only
  when a clean rebuild is necessary.
- `doxygen` generates API documentation from `Doxyfile`.

See `README` for toolchain setup, test options, failure logs, and headless
debugging. For code changes, run the narrowest relevant checks that the
available toolchain and host dependencies support. Do not claim runtime
validation if the kernel was only compiled.

## Change guidance

- Keep changes freestanding and x86_64-aware. Avoid hosted-library,
  operating-system, or compiler-runtime assumptions in kernel code.
- Preserve the existing separation between kernel and user sections, the
  higher-half linker layout, and the `-mno-red-zone` kernel build requirement.
  Changes to boot, paging, interrupt, syscall, or linker code should be checked
  against their assembly and linker-script counterparts.
- Follow local C and assembly conventions and nearby APIs. Keep declarations
  in the corresponding headers, use existing memory/logging/synchronization
  helpers, and avoid broad refactors when a focused change is sufficient.
- Document new or changed header interfaces in the existing Doxygen style,
  including relevant parameters, return values, ownership and lifetimes,
  preconditions, concurrency, errors, and ABI semantics. Keep those comments
  current when behavior changes; do not rely on implementation comments as
  a substitute. Keep comments in implementation code focused on non-obvious
  reasoning or invariants.
- Initialization order matters: boot sets up interrupts and logging, then
  physical memory and user API mappings, CPU/process/thread state, timers, and
  later services such as VFS. Before moving initialization, inspect its
  dependencies and extension-point callbacks.
- Treat TODOs and `NOT_IMPLEMENTED` paths as unfinished functionality, not as
  implied behavior. Add focused tests or checks for new behavior where the
  existing build permits them.
- Before editing or cleaning, inspect `git status` and preserve unrelated
  local modifications and generated files.

## Conventions
- Unused kernel code usually marks a not-yet-finished feature: keep it, do not
  remove it as dead code. Infrastructure (makefiles, scripts, tests) should be
  kept lean and cleaned up aggressively.
- Known, accepted oddities: the `ld` "LOAD segment with RWX permissions"
  warning, `-deflog=trace` having no consumer yet, and `cmd_get()` being used
  only by the boot test hooks.
- Everything currently lives on `master`; work in a feature branch when the
  user asks for one, and never push unless asked.
- Commit messages: short imperative subject, an explanatory body for non-trivial
  changes, and the `Co-authored-by: Copilot App <223556219+Copilot@users.noreply.github.com>`
  trailer when committing on the user's behalf. Only commit when asked.
