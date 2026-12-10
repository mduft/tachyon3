# Copyright (c) 2011 by Markus Duft <markus.duft@ssi-schaefer.com>
# This file is part of the 'tachyon' operating system.

#.----------------------------------.
#| The all target, keep it first!   |
#'----------------------------------'

all: all-kernel all-tools all-libs all-apps

.PHONY: all test test-hello test-ipc test-start test-shell test-fault test-reap test-bundle-fail test-boot-o2 test-matrix test-cpu test-smp check test-host test-layout test-runner test-boot test-iso hooks doctor lint debug-headless

all-tools:
	@for mf in $$(find $(SOURCEDIR)/tools/apps -name Makefile); do $(MAKE) -f $${mf}; done

all-libs: all-tools
	@for mf in $$(find $(SOURCEDIR)/libs -name Makefile); do $(MAKE) -f $${mf}; done

all-apps: all-libs
	@for mf in $$(find $(SOURCEDIR)/apps -name Makefile); do $(MAKE) -f $${mf}; done

#.----------------------------------.
#| Include the platform config.     |
#'----------------------------------'

include config/config.mk

USER_BUILD := $(SOURCEDIR)/.build/user/$(ARCH)
HELLO_ELF := $(USER_BUILD)/hello.elf
HELLO_BUNDLE := $(USER_BUILD)/hello.tapp
IPC_BUNDLE := $(USER_BUILD)/ipc.tapp
INIT_BUNDLE := $(USER_BUILD)/init.tapp
IPC_INIT_BUNDLE := $(USER_BUILD)/ipc-init.tapp
HELLO_INIT_BUNDLE := $(USER_BUILD)/hello-init.tapp
SHELL_BUNDLE := $(USER_BUILD)/shell.tapp
.SECONDARY: $(HELLO_ELF) $(USER_BUILD)/ipc.elf $(USER_BUILD)/init.elf $(USER_BUILD)/ipc-init.elf $(USER_BUILD)/hello-init.elf $(USER_BUILD)/shell.elf
USER_LIB := $(USER_BUILD)/libu.a
all-apps: $(HELLO_BUNDLE) $(IPC_BUNDLE) $(INIT_BUNDLE) $(IPC_INIT_BUNDLE) $(HELLO_INIT_BUNDLE) $(SHELL_BUNDLE)
USER_FLAGS := -std=gnu99 -Wall -Wextra -Werror -ffreestanding -fno-pie -fno-stack-protector \
	-fno-asynchronous-unwind-tables -mno-red-zone -mno-sse -I$(SOURCEDIR)/src -I$(SOURCEDIR)/libs/libu
-include $(USER_BUILD)/hello.d $(USER_BUILD)/ipc.d $(USER_BUILD)/init.d $(USER_BUILD)/ipc-init.d $(USER_BUILD)/hello-init.d $(USER_BUILD)/shell.d $(USER_BUILD)/start-init.d $(USER_BUILD)/start-child.d $(USER_BUILD)/start-unpriv.d $(USER_BUILD)/umain.d

$(USER_BUILD)/hello.o: apps/hello/hello.c libs/libu/libu.h
$(USER_BUILD)/ipc.o: apps/ipc/ipc.c libs/libu/libu.h
$(USER_BUILD)/init.o: apps/init/init.c libs/libu/libu.h
$(USER_BUILD)/ipc-init.o: apps/init/init.c libs/libu/libu.h
$(USER_BUILD)/ipc-init.o: USER_FLAGS += -DINIT_APPLICATION='"ipc.tapp"'
$(USER_BUILD)/hello-init.o: apps/init/init.c libs/libu/libu.h
$(USER_BUILD)/hello-init.o: USER_FLAGS += -DINIT_APPLICATION='"hello.tapp"'
$(USER_BUILD)/shell.o: apps/shell/shell.c libs/libu/libu.h
$(USER_BUILD)/start-init.o: tests/start-init.c libs/libu/libu.h
$(USER_BUILD)/start-child.o: tests/start-child.c libs/libu/libu.h
$(USER_BUILD)/start-unpriv.o: tests/start-unpriv.c libs/libu/libu.h
$(USER_BUILD)/hello.o $(USER_BUILD)/ipc.o $(USER_BUILD)/init.o $(USER_BUILD)/ipc-init.o $(USER_BUILD)/hello-init.o $(USER_BUILD)/shell.o $(USER_BUILD)/start-init.o $(USER_BUILD)/start-child.o $(USER_BUILD)/start-unpriv.o:
	@mkdir -p "$(dir $@)"
	$(CC) $(USER_FLAGS) -MMD -MP -c "$<" -o "$@"

$(USER_BUILD)/umain.o: libs/libu/umain.c libs/libu/libu.h
	@mkdir -p "$(dir $@)"
	$(CC) $(USER_FLAGS) -MMD -MP -c "$<" -o "$@"

$(USER_LIB): $(USER_BUILD)/umain.o
	$(AR) rcs "$@" "$<"

$(USER_BUILD)/%.elf: $(USER_BUILD)/%.o $(USER_LIB) config/user-x86_64.ld
	$(LD) -T config/user-x86_64.ld -z max-page-size=0x1000 -u umain -o "$@" $(filter %.o %.a,$^)

$(USER_BUILD)/%.tapp: $(USER_BUILD)/%.elf tools/bundle.py
	python3 tools/bundle.py "$*" "$<" "$@"

HOST_CC ?= gcc
# sanitizers are used when the host toolchain supports them.
HOST_SANITIZE ?= $(shell echo 'int main(void){return 0;}' | $(HOST_CC) -fsanitize=undefined -x c - -o /dev/null 2>/dev/null && echo -g -fsanitize=undefined -fno-sanitize-recover=undefined)
HOST_TEST := $(SOURCEDIR)/.build/tests/host-tests
BOOT_TEST_DIR := $(SOURCEDIR)/.build/test-boot/$(ARCH)
BOOT_TEST_KERNEL := $(BOOT_TEST_DIR)/$(ARCH)-tachyon
BOOT_TEST_TIMEOUT ?= 30
BOOT_TEST_ISO_TIMEOUT ?= 90
QEMU ?= qemu-system-x86_64

test: test-host test-layout test-runner test-boot test-iso test-hello test-ipc test-start test-shell test-fault test-reap test-bundle-fail test-boot-o2 test-cpu test-smp

# full local gate: tests, a normal (non-test) kernel build, lint, and the boot tests again under the
# system QEMU when it differs from the toolchain one (catches QEMU version dependent behavior).
SYSTEM_QEMU := $(wildcard /usr/bin/qemu-system-x86_64)
check: test lint all-kernel
	@if test -n "$(SYSTEM_QEMU)" && test "$$(command -v $(QEMU))" != "$(SYSTEM_QEMU)"; then \
		echo "re-running boot tests with system QEMU $(SYSTEM_QEMU)"; \
		$(MAKE) test-boot test-iso QEMU="$(SYSTEM_QEMU)" || exit 1; \
	else echo "no distinct system QEMU, skipped second boot run"; fi
	@echo "check passed"

doctor:
	@bash $(SOURCEDIR)/tests/doctor.sh $(SOURCEDIR)/tools/toolchain.sh $(SOURCEDIR)/.package/bin

# extra warnings on top of the regular -Wall -Wextra -Werror build; compile only.
LINT_FLAGS := -Wshadow -Wundef -Wnull-dereference -Wformat=2
lint:
	@set -e; for f in $(SOURCEDIR)/src/*.c; do \
		$(CC) -Wall -Wextra -Werror -I$(SOURCEDIR)/src -ffreestanding -nostdlib -Wno-unused-parameter \
			-std=gnu99 -Wno-cast-function-type -O2 -mcmodel=large -mno-red-zone -mno-sse -D__X86_64__ \
			$(LINT_FLAGS) -c -o /dev/null $$f; \
	done; echo "lint passed"

hooks:
	@printf '#!/bin/sh\nexec make check\n' > "$$(git rev-parse --git-path hooks/pre-push)"
	@chmod +x "$$(git rev-parse --git-path hooks/pre-push)"
	@echo "installed pre-push hook running 'make check'"

BOOT_TEST_ISO := $(BOOT_TEST_DIR)/$(notdir $(KERNEL))-grub2.iso
BOOT_TEST_MARKERS := TACHYON_TEST_USER_SYSCALL 'hello pid=[0-9]+ uptime=[0-9]+us' TACHYON_TEST_FORMAT_%s TACHYON_TEST_REAPED

$(HOST_TEST): tests/host.c src/list.c src/bmap.c src/mem.c src/string.c src/char.c src/trim.c src/path.c src/tmr.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) tests/host.c src/list.c src/bmap.c src/mem.c src/string.c src/char.c src/trim.c src/path.c src/tmr.c -o "$@"

HOST_HEAP_TEST := $(SOURCEDIR)/.build/tests/host-heap-tests
$(HOST_HEAP_TEST): tests/host-heap.c src/heap.c src/mem.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) tests/host-heap.c src/heap.c src/mem.c -o "$@"

HOST_KHEAP_TEST := $(SOURCEDIR)/.build/tests/host-kheap-tests
$(HOST_KHEAP_TEST): tests/host-kheap.c src/kheap.c src/mem.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) tests/host-kheap.c src/kheap.c src/mem.c -o "$@"

HOST_ACPI_TEST := $(SOURCEDIR)/.build/tests/host-acpi-tests
$(HOST_ACPI_TEST): tests/host-acpi.c src/acpi.c src/mem.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) tests/host-acpi.c src/acpi.c src/mem.c -o "$@"

HOST_CPU_TEST := $(SOURCEDIR)/.build/tests/host-cpu-tests
$(HOST_CPU_TEST): tests/host-cpu.c src/cpu.c src/mem.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) tests/host-cpu.c src/cpu.c src/mem.c -o "$@"

HOST_PMEM_TEST := $(SOURCEDIR)/.build/tests/host-pmem-tests
$(HOST_PMEM_TEST): tests/host-pmem.c src/pmem.c src/bmap.c src/mem.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) -Wl,--defsym=_core_lma_ebss=0x200000 \
		tests/host-pmem.c src/pmem.c src/bmap.c src/mem.c -o "$@"

HOST_SMP_LOW_TEST := $(SOURCEDIR)/.build/tests/host-smp-low-tests
$(HOST_SMP_LOW_TEST): tests/host-smp-low.c src/smp_low.c src/mem.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) tests/host-smp-low.c src/smp_low.c src/mem.c -o "$@"

HOST_IMAGE_TEST := $(SOURCEDIR)/.build/tests/host-image-tests
$(HOST_IMAGE_TEST): tests/host-image.c src/image.c src/rd_image.c src/mem.c src/string.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) tests/host-image.c src/image.c src/rd_image.c src/mem.c src/string.c -o "$@"

HOST_VFS_TEST := $(SOURCEDIR)/.build/tests/host-vfs-tests
$(HOST_VFS_TEST): tests/host-vfs.c src/vfs.c src/rd.c src/rd_image.c src/path.c src/mem.c src/string.c $(wildcard src/*.h)
	@mkdir -p "$(dir $@)"
	$(HOST_CC) -std=gnu99 -Wall -Wextra -Werror -Wno-unused-parameter -fno-builtin -Isrc \
		$(HOST_SANITIZE) tests/host-vfs.c src/vfs.c src/rd.c src/rd_image.c src/path.c src/mem.c src/string.c -o "$@"

test-host: $(HOST_TEST) $(HOST_HEAP_TEST) $(HOST_KHEAP_TEST) $(HOST_ACPI_TEST) $(HOST_CPU_TEST) $(HOST_PMEM_TEST) $(HOST_SMP_LOW_TEST) $(HOST_IMAGE_TEST) $(HOST_VFS_TEST)
	@"$(HOST_TEST)"
	@"$(HOST_HEAP_TEST)"
	@"$(HOST_KHEAP_TEST)"
	@"$(HOST_ACPI_TEST)"
	@"$(HOST_CPU_TEST)"
	@"$(HOST_CPU_TEST)" 1
	@"$(HOST_CPU_TEST)" 2
	@"$(HOST_CPU_TEST)" 3
	@"$(HOST_CPU_TEST)" 4
	@"$(HOST_PMEM_TEST)"
	@"$(HOST_SMP_LOW_TEST)"
	@"$(HOST_IMAGE_TEST)"
	@"$(HOST_VFS_TEST)"

test-layout:
	@mkdir -p "$(SOURCEDIR)/.build/tests"
	@$(CC) -c "$(SOURCEDIR)/tests/layout.S" -o "$(SOURCEDIR)/.build/tests/layout.o"
	@$(CPP) $(KCPPFLAGS) -P -D__ASM__ -o "$(SOURCEDIR)/.build/tests/layout.ld" "$(ARCH_LINKSCRIPT)"
	@$(LD) -T "$(SOURCEDIR)/.build/tests/layout.ld" -o "$(SOURCEDIR)/.build/tests/layout" "$(SOURCEDIR)/.build/tests/layout.o"
	@bash "$(SOURCEDIR)/tests/kernel-layout.sh" "$(NM)" "$(SOURCEDIR)/.build/tests/layout"

test-runner:
	@bash $(SOURCEDIR)/tests/boot-runner-test.sh

test-boot: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg"
	@bash $(SOURCEDIR)/tests/boot.sh "$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" \
		"$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" $(BOOT_TEST_MARKERS)

test-cpu: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg"
	@set -e; for smp in 1 2 4; do \
		echo "CPU discovery: $$smp CPUs"; \
		BOOT_SMP=$$smp bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
			"$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
			"ACPI discovered $$smp enabled CPUs" TACHYON_TEST_CPU_LOCALS \
			"APs parked: $$((smp - 1))"; \
	done
	@BOOT_SMP=3 BOOT_APPEND="-smp-test-timeout" bash "$(SOURCEDIR)/tests/boot.sh" \
		"$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_LATE_AP_REJECTED "APs parked: 1"
	@BOOT_APPEND="-rtc-test-delay" bash "$(SOURCEDIR)/tests/boot.sh" \
		"$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_RTC_DELAY
	@BOOT_APPEND="-tsc-test-timeout" BOOT_EXPECT_STATUS=35 BOOT_ALLOW_ERRORS=1 \
		bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" \
		"$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		"TSC calibration timed out or produced inconsistent samples"

test-smp: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg"
	@set -e; for smp in 2 4; do \
		echo "SMP user scheduling: $$smp CPUs"; \
		BOOT_SMP=$$smp BOOT_APPEND="-boottest=smp" bash "$(SOURCEDIR)/tests/boot.sh" \
			"$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
			TACHYON_TEST_SMP_THREADS; \
	done
	@BOOT_EXPECT_STATUS=35 BOOT_ALLOW_ERRORS=1 BOOT_APPEND="-boottest=kernel-lock-schedule" \
		bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" \
		"$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" TACHYON_TEST_FAULT_BEGIN \
		"fatal: cannot schedule while holding a spinlock"
	@BOOT_EXPECT_STATUS=35 BOOT_ALLOW_ERRORS=1 BOOT_APPEND="-boottest=kernel-lock-scope" \
		bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" \
		"$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" TACHYON_TEST_FAULT_BEGIN \
		"fatal: shared-kernel scope must precede subsystem locks"
	@BOOT_EXPECT_STATUS=35 BOOT_ALLOW_ERRORS=1 BOOT_APPEND="-boottest=kernel-scope-schedule" \
		bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" \
		"$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" TACHYON_TEST_FAULT_BEGIN \
		"fatal: cannot schedule inside a shared-kernel scope"
	@set -e; for smp in 2 4; do \
		BOOT_SMP=$$smp BOOT_APPEND="-boottest=kernel-smp" bash "$(SOURCEDIR)/tests/boot.sh" \
			"$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
			TACHYON_TEST_KERNEL_MIGRATION TACHYON_TEST_REAPED; \
	done
	@set -e; for smp in 2 4; do \
		BOOT_SMP=$$smp BOOT_APPEND="-boottest=tlb" bash "$(SOURCEDIR)/tests/boot.sh" \
			"$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
			TACHYON_TEST_REMOTE_TLB TACHYON_TEST_REAPED; \
	done
	@set -e; for smp in 2 4; do \
		BOOT_SMP=$$smp BOOT_APPEND="-boottest=smp-shared" bash "$(SOURCEDIR)/tests/boot.sh" \
			"$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
			TACHYON_TEST_SHARED_THREADS TACHYON_TEST_SMP_THREADS; \
	done
	@set -e; for smp in 2 4; do \
		BOOT_SMP=$$smp BOOT_APPEND="-boottest=kernel-parallel" bash "$(SOURCEDIR)/tests/boot.sh" \
			"$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
			TACHYON_TEST_KERNEL_PARALLEL TACHYON_TEST_REAPED; \
	done
	@set -e; for smp in 2 4; do \
		BOOT_SMP=$$smp BOOT_APPEND="-boottest=remote-thread" bash "$(SOURCEDIR)/tests/boot.sh" \
			"$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
			TACHYON_TEST_REMOTE_THREAD TACHYON_TEST_REAPED TACHYON_TEST_AP_SHUTDOWN; \
	done

# the real deployment path: GRUB2 rescue ISO, multiboot kernel.
test-iso: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg" "$(BOOT_TEST_ISO)"
	@bash $(SOURCEDIR)/tests/boot.sh "$(QEMU)" iso "$(BOOT_TEST_ISO)" - \
		"$(BOOT_TEST_ISO_TIMEOUT)" $(BOOT_TEST_MARKERS) "APs parked: $$(($${BOOT_SMP:-2} - 1))"

test-hello: all-kernel
	@python3 "$(SOURCEDIR)/tests/apps-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" hello

test-ipc: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg"
	@BOOT_APPEND="-boottest=channel" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_IPC_CREATOR TACHYON_TEST_IPC_PEER TACHYON_TEST_REAPED
	@BOOT_APPEND="-boottest=channel-cancel" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_IPC_CANCELLED TACHYON_TEST_REAPED
	@python3 "$(SOURCEDIR)/tests/apps-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" ipc

test-start: all-kernel $(USER_BUILD)/start-init.tapp $(USER_BUILD)/start-child.tapp $(USER_BUILD)/start-unpriv.tapp
	@mkdir -p "$(BOOT_TEST_DIR)/start-test"
	@printf 'invalid bundle' > "$(BOOT_TEST_DIR)/start-test/bad.tapp"
	@$(RD) c "$(BOOT_TEST_DIR)/start-test/start.rd" "$(USER_BUILD)/start-init.tapp" \
		"$(USER_BUILD)/start-child.tapp" "$(USER_BUILD)/start-unpriv.tapp" "$(BOOT_TEST_DIR)/start-test/bad.tapp"
	@python3 "$(SOURCEDIR)/tests/apps-boot.py" "$(QEMU)" "$(KERNEL)" \
		"$(BOOT_TEST_DIR)/start-test/start.rd" "$(BOOT_TEST_TIMEOUT)" start

test-shell: all-kernel
	@python3 "$(SOURCEDIR)/tests/shell-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" exit
	@python3 "$(SOURCEDIR)/tests/shell-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" shutdown
	@python3 "$(SOURCEDIR)/tests/shell-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" reboot
	@python3 "$(SOURCEDIR)/tests/shell-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" acpi-reboot
	@python3 "$(SOURCEDIR)/tests/shell-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" q35-shutdown
	@python3 "$(SOURCEDIR)/tests/shell-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" q35-reboot
	@python3 "$(SOURCEDIR)/tests/shell-boot.py" "$(QEMU)" "$(KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" unsupported
	@$(MAKE) "$(GRUB2_ISO)"
	@python3 "$(SOURCEDIR)/tests/shell-boot.py" "$(QEMU)" "$(GRUB2_ISO)" - "$(BOOT_TEST_ISO_TIMEOUT)" iso

# optimization is where toolchain upgrades tend to bite (section placement, inline asm constraints, UB).
BOOT_TEST_O2_DIR := $(SOURCEDIR)/.build/test-boot-o2/$(ARCH)
test-boot-o2: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_O2_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" \
		KERNEL_CFLAGS="-O2 -g -mcmodel=large -mno-red-zone -mno-sse $(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL)).dbg"
	@bash $(SOURCEDIR)/tests/boot.sh "$(QEMU)" kernel "$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" \
		"$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" $(BOOT_TEST_MARKERS)
	@BOOT_APPEND="-boottest=channel" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_IPC_CREATOR TACHYON_TEST_IPC_PEER TACHYON_TEST_REAPED
	@BOOT_APPEND="-boottest=channel-cancel" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_IPC_CANCELLED TACHYON_TEST_REAPED
	@BOOT_SMP=4 BOOT_APPEND="-boottest=smp" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_SMP_THREADS
	@BOOT_SMP=4 BOOT_APPEND="-boottest=kernel-smp" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_KERNEL_MIGRATION TACHYON_TEST_REAPED
	@BOOT_SMP=4 BOOT_APPEND="-boottest=tlb" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_REMOTE_TLB TACHYON_TEST_REAPED
	@BOOT_SMP=4 BOOT_APPEND="-boottest=smp-shared" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_SHARED_THREADS TACHYON_TEST_SMP_THREADS
	@BOOT_SMP=4 BOOT_APPEND="-boottest=kernel-parallel" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_KERNEL_PARALLEL TACHYON_TEST_REAPED
	@BOOT_SMP=4 BOOT_APPEND="-boottest=remote-thread" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_O2_DIR)/$(notdir $(KERNEL))" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_REMOTE_THREAD TACHYON_TEST_REAPED TACHYON_TEST_AP_SHUTDOWN

# deliberate faults (see src/boottest.c): user mode misbehavior must only kill the offending thread,
# kernel mode faults must abort the guest with a backtrace. one kernel, scenario selected via cmdline.
FAULT_ABORT := thread [0-9]+ in process [0-9]+ aborted!
FAULT_PGFLT := page-fault @ 0x[0-9a-f]+ \(code 0x[0-9a-f]+\) without resolution!
test-fault: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg"
	@set -e; run() { name=$$1; status=$$2; shift 2; echo "fault scenario: $$name"; \
		BOOT_APPEND="-boottest=$$name" BOOT_EXPECT_STATUS=$$status BOOT_ALLOW_ERRORS=1 \
		bash $(SOURCEDIR)/tests/boot.sh "$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" \
		"$(BOOT_TEST_TIMEOUT)" "$$@"; }; \
	run user-null 33 '$(FAULT_PGFLT)' '$(FAULT_ABORT)' TACHYON_TEST_REAPED; \
	run user-kernel-read 33 'present page \(0x[0-9a-f]+\) not accessible in user mode' '$(FAULT_ABORT)' TACHYON_TEST_REAPED; \
	run user-bad-syscall 33 'unhandled system call 99' TACHYON_TEST_USER_SYSCALL TACHYON_TEST_REAPED; \
	run user-bad-pointer 33 '$(FAULT_ABORT)' TACHYON_TEST_REAPED; \
	run user-kernel-pointer 33 '$(FAULT_ABORT)' TACHYON_TEST_REAPED; \
	run user-readonly-ipc 33 'invalid IPC message pointer' '$(FAULT_ABORT)' TACHYON_TEST_REAPED; \
	run user-ipc-payload 33 'invalid IPC message pointer' '$(FAULT_ABORT)' TACHYON_TEST_REAPED; \
	run kernel-null 35 TACHYON_TEST_FAULT_BEGIN '$(FAULT_PGFLT)' 'thread [0-9]+ in process 0 aborted!'; \
	run kernel-stack 35 TACHYON_TEST_FAULT_BEGIN 'thread [0-9]+ in process 0 aborted!'; \
	run kernel-fatal 35 TACHYON_TEST_FAULT_BEGIN 'fatal: deliberate fatal error' 'tachyon aborted\.'

test-reap: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg"
	@BOOT_APPEND="-boottest=reap-wait" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_USER_SYSCALL TACHYON_TEST_REAPED
	@BOOT_APPEND="-boottest=reap-fault-wait" BOOT_ALLOW_ERRORS=1 \
		bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		'$(FAULT_ABORT)' TACHYON_TEST_USER_SYSCALL TACHYON_TEST_REAPED
	@BOOT_APPEND="-boottest=reap-busy" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_USER_SYSCALL TACHYON_TEST_BUSY_DONE TACHYON_TEST_REAPED
	@BOOT_APPEND="-boottest=reap-repeat" bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel \
		"$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" \
		TACHYON_TEST_USER_SYSCALL 'hello pid=[0-9]+ uptime=[0-9]+us' TACHYON_TEST_REAPED

test-bundle-fail: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg"
	@mkdir -p "$(BOOT_TEST_DIR)/bad-bundle"
	@$(RD) c "$(BOOT_TEST_DIR)/bad-bundle/missing.rd" README
	@printf 'invalid bundle' > "$(BOOT_TEST_DIR)/bad-bundle/hello.tapp"
	@$(RD) c "$(BOOT_TEST_DIR)/bad-bundle/invalid.rd" "$(BOOT_TEST_DIR)/bad-bundle/hello.tapp"
	@set -e; for image in missing invalid; do \
		BOOT_APPEND="-boottest=bundle-fail" BOOT_ALLOW_ERRORS=1 \
		bash "$(SOURCEDIR)/tests/boot.sh" "$(QEMU)" kernel "$(BOOT_TEST_KERNEL)" \
			"$(BOOT_TEST_DIR)/bad-bundle/$$image.rd" "$(BOOT_TEST_TIMEOUT)"; \
	done

# boots the isolated test kernel over varying RAM sizes and CPU counts, and repeats each
# configuration to catch timing dependent flakiness (not part of make check).
MATRIX_MEM  ?= 64M 128M 512M
MATRIX_SMP  ?= 1 2 4
MATRIX_REPS ?= 2
test-matrix: all-kernel
	@$(MAKE) -f $(SOURCEDIR)/Makefile BUILDDIR="$(BOOT_TEST_DIR)" \
		KERNEL_CPPFLAGS="$(KERNEL_CPPFLAGS) -DTACHYON_TEST_BOOT" "$(BOOT_TEST_KERNEL).dbg"
	@set -e; for mem in $(MATRIX_MEM); do for smp in $(MATRIX_SMP); do \
		for rep in $$(seq 1 $(MATRIX_REPS)); do echo "matrix: mem=$$mem smp=$$smp run=$$rep"; \
		BOOT_MEM=$$mem BOOT_SMP=$$smp bash $(SOURCEDIR)/tests/boot.sh "$(QEMU)" kernel \
			"$(BOOT_TEST_KERNEL)" "$(KERNEL).rd" "$(BOOT_TEST_TIMEOUT)" $(BOOT_TEST_MARKERS) >/dev/null; \
	done; done; done; echo "Boot test matrix passed"

#.----------------------------------.
#| Set kernel specific variables    |
#'----------------------------------'

KERNEL_SILENT	:= 0
KERNEL_CMD		:= -deflog=trace

ARCH_LINKSCRIPT	:= $(CONFIGDIR)/$(ARCH).ld
ARCH_PPLSCRIPT  := $(BUILDDIR)/$(ARCH).ld

GDB				:= gdb

BASE_CPPFLAGS   := -Wall -Wextra -I$(SOURCEDIR)/src

ifeq ($(KERNEL_SILENT),1)
BASE_CPPFLAGS	+= -DLOG_SILENT -Wno-error=unused-but-set-variable -Wno-error=unused-variable
endif

BASE_CFLAGS		:= $(BASE_CPPFLAGS) -Werror -ffreestanding -nostartfiles -nostdlib -Wno-unused-parameter -std=gnu99 -Wno-cast-function-type
BASE_CXXFLAGS	:= $(BASE_CFLAGS) -fno-rtti -fno-exceptions -Wold-style-cast
BASE_LDFLAGS	 = -T $(ARCH_PPLSCRIPT) -Map=$(KERNEL).map

BASE_QFLAGS		:= -smp 2 -serial file:$(BUILDDIR)/serial-qemu.log -serial file:$(BUILDDIR)/com2-serial-qemu.log
BASE_GDBFLAGS	:= 

GRUB2_CFG		:= $(BUILDDIR)/boot/grub/grub.cfg
GRUB2_PXE		 = $(BUILDDIR)/boot/grub/i386-pc/core.0
GRUB2_ISO		 = $(BUILDDIR)/$(notdir $(KERNEL))-grub2.iso

#.----------------------------------.
#| Build internal/accumulated vars. |
#'----------------------------------'

KCPPFLAGS	:= $(BASE_CPPFLAGS) $(CPPFLAGS) $(KERNEL_CPPFLAGS)
KCFLAGS		:= $(BASE_CFLAGS) $(CFLAGS) $(KERNEL_CFLAGS)
KLDFLAGS	:= $(BASE_LDFLAGS) $(LDFLAGS) $(KERNEL_LDFLAGS)

#.----------------------------------.
#| Specialized Rules                |
#'----------------------------------'

$(ARCH_PPLSCRIPT): $(ARCH_LINKSCRIPT) config/common-layout.ld
	@-$(MAKE_BDIR)
	@if test $(VERBOSE) = 0; then \
		echo "[CPP ] $(notdir $@)"; \
	 else \
	 	echo "$(CPP) $(KCPPFLAGS) -P -D__ASM__ -o \"$@\" \"$<\""; \
	 fi
	@$(CPP) $(KCPPFLAGS) -P -D__ASM__ -o "$@" "$<"

$(KERNEL): $(KERNEL).sym.o
	@-$(MAKE_BDIR)
	@if test $(VERBOSE) = 0; then \
		echo "[LD  ] $(notdir $@)"; \
	 else \
	 	echo "$(LD) $(KLDFLAGS) -o \"$@\" $(OBJECTS)"; \
	 fi
	@$(LD) $(KLDFLAGS) -o "$@" $(filter-out %ksym_dummy.o,$(OBJECTS)) $(KERNEL).sym.o

$(KERNEL).dbg: $(KERNEL)
	@if test $(VERBOSE) = 0; then \
		echo "[SPLT] $(notdir $@)"; \
	 else \
		echo "$(OBJCOPY) --only-keep-debug \"$<\" \"$@\""; \
		echo "$(OBJCOPY) --strip-debug \"$<\""; \
		echo "$(OBJCOPY) --add-gnu-debuglink=\"$@\" \"$<\""; \
		echo "touch \"$@\""; \
	 fi
	@$(OBJCOPY) --only-keep-debug "$<" "$@"
	@$(OBJCOPY) --strip-debug "$<"
	@$(OBJCOPY) --add-gnu-debuglink="$@" "$<"
	@touch "$@"

$(KERNEL).rd: all-tools all-apps
	@$(RD) c $(KERNEL).rd README LICENSE $(HELLO_BUNDLE) $(IPC_BUNDLE) $(INIT_BUNDLE) $(IPC_INIT_BUNDLE) $(HELLO_INIT_BUNDLE) $(SHELL_BUNDLE)
	@printf "ramdisk ready:\n"
	@$(RD) t $(KERNEL).rd | while read line; do echo "  $$line"; done

all-kernel: $(KERNEL) $(KERNEL).dbg $(KERNEL).rd
	@printf "kernel ready: " 
	@(cd $(dir $(KERNEL)) && ls -hs $(notdir $(KERNEL)))

#.----------------------------------.
#| Kernel Symbol Table dumping      |
#'----------------------------------'

$(KERNEL).sym.dmp: $(OBJECTS) $(ARCH_PPLSCRIPT)
	@-rm -f "$@"
	@-rm -f "$@.bin"
	@$(LD) $(KLDFLAGS) -o "$@.bin" $(OBJECTS)
	@echo "declare -a names" >> "$@"
	@echo "declare -a sizes" >> "$@"
	@$(NM) -n -S --defined-only "$@.bin" | sed -e 's,\(^[0-9a-fA-F]*[ \t]*\)\([tT].*$$\),\10a \2,g' | grep -E '^[0-9a-fA-F]*[ \t]+[0-9a-fA-F]*[ \t]+[Tt]' | while read addr size type name; do \
		test -z "$${size}" && size=2; \
		test -z "$${idx}" && idx=0; \
		echo "names[$${idx}]=\"$${name}\"" >> "$@"; \
        echo "addrs[$${idx}]=$${addr}" >> "$@"; \
		echo "sizes[$${idx}]=$${size}" >> "$@"; \
		((idx += 1)); \
	done;
	@-rm -f "$@.bin"

$(KERNEL).sym.S: $(KERNEL).sym.dmp
	@-rm -f "$@"
	@echo "# GENERATED BY THE MAKEFILE!" >> "$@"
	@echo ".section .rodata" >> "$@"
	@source "$<"; \
	 x=0; while [[ $${x} -lt $${#names[@]} ]]; do \
	 	echo ".sym$${x}: .string \"$${names[$${x}]}\"" >> "$@"; ((x += 1)); \
	 done;
	@echo ".global ksym_table" >> "$@"
	@echo "ksym_table:" >> "$@"
	@source "$<"; \
	 case "$(ARCH)" in x86) op=".long" ;; x86_64) op=".quad" ;; esac; \
	 x=0; while [[ $${x} -lt $${#names[@]} ]]; do \
        if [[ $${x} -gt 0 ]]; then \
            ((y=x-1)); \
            echo "ibase=16" > "$@.calc"; \
            echo "$${addrs[$${x}]} - ($${addrs[$${y}]}+$${sizes[$${y}]})" | tr '[a-z]' '[A-Z]' >> "$@.calc"; \
            echo "quit" >> "$@.calc"; \
            cross=`bc -s -q "$@.calc"`; \
            addrs[$${x}]=$${addrs[$${x}]}; \
            sizes[$${x}]=$${sizes[$${x}]}; \
            if [[ $${cross} -lt 0 && $${cross} -gt -11 ]]; then \
                sizes[$${y}]=$${sizes[$${y}]}$${cross}; \
			else \
				sizes[$${y}]="$${sizes[$${y}]}-1"; \
            fi; \
            rm -f "$@.calc"; \
        fi; \
		((x += 1)); \
		printf "[SYM ] Generated %5d of %5d\r" $${x} $${#names[@]}; \
     done; \
	 printf "\n"; \
	 x=0; while [[ $${x} -lt $${#names[@]} ]]; do \
	 	echo "	$${op} 0x$${addrs[$${x}]}" >> "$@"; \
		echo "	$${op} 0x$${sizes[$${x}]}" >> "$@"; \
		echo "	$${op} .sym$${x}" >> "$@"; \
		((x += 1)); \
		printf "[SYM ] Wrote     %5d of %5d\r" $${x} $${#names[@]}; \
	 done; \
	 printf "\n";

$(KERNEL).bochs-sym: $(KERNEL).sym.dmp
	@-rm -f "$@"
	@echo "[BSYM] $(notdir $(KERNEL))";
	@source "$<"; \
	 x=0; while [[ $${x} -lt $${#names[@]} ]]; do \
	 	echo "$${addrs[$${x}]} $${names[$${x}]}" >> "$@"; \
		((x += 1)); \
	 done;

$(KERNEL).sym.o: $(KERNEL).sym.S
	@-$(MAKE_BDIR)
	@if test $(VERBOSE) = 0; then \
		echo "[SYM ] $(notdir $(KERNEL))"; \
	 else \
	 	echo "$(CC) $(KCFLAGS) -D__ASM__ -c -o \"$@\" \"$<\""; \
	 fi
	@$(CC) $(KCFLAGS) -D__ASM__ -c -o "$@" "$<"

#.----------------------------------.
#| Helper rules                     |
#'----------------------------------'

#
# qemu direct kernel boot.
#

KQFLAGS := $(BASE_QFLAGS) $(QFLAGS)

qemu: all-kernel
	@arch=$(ARCH); arch=$${arch%%-*}; qe=$$(type -p qemu-system-$${arch}); test -z "$${qe}" && qe=qemu; \
	 echo "using $${qe}..."; $${qe} $(KQFLAGS) -kernel $(KERNEL) -append "$(KERNEL_CMD)" -initrd "$(KERNEL).rd";

qemu-dbg:
	@$(MAKE) -f $(SOURCEDIR)/Makefile qemu QFLAGS="$(QFLAGS) -s -S"

# non-interactive debugging, use hbreak (paging is not up at the reset vector):
#   make debug-headless GDB_ARGS="-ex 'hbreak boot_next' -ex continue -ex bt"
export GDB_ARGS
DEBUG_TIMEOUT ?= 60
debug-headless: all-kernel
	@bash "$(SOURCEDIR)/tests/debug.sh" "$(QEMU)" "$(KERNEL)" "$(KERNEL).dbg" "$(KERNEL).rd" "$(DEBUG_TIMEOUT)"

gdb:
	@gdb=$$(type -p cgdb); test -x "$${gdb}" || gdb=$(GDB); test -x "$${gdb}" || gdb=gdb; \
	 echo "using $${gdb}..."; \
	 case "$${gdb}" in *"cgdb") gdb="$${gdb} -d $(GDB)";; esac; \
	$${gdb} -x $(SOURCEDIR)/config/misc/gdb-qemu.gdbinit $(KERNEL)
	
#
# grub2 network boot
#

qemu-netboot-grub2: all-kernel $(GRUB2_CFG) $(GRUB2_PXE)
	@arch=$(ARCH); arch=$${arch%%-*}; qe=$$(type -p qemu-system-$${arch}); test -z "$${qe}" && qe=qemu; \
	 echo "using $${qe}..."; $${qe} $(KQFLAGS) -net nic -net user,tftp=$(BUILDDIR),bootfile=$(subst $(BUILDDIR),,$(GRUB2_PXE)) -boot n;

qemu-netboot-grub2-dbg:
	@$(MAKE) -f $(SOURCEDIR)/Makefile qemu-netboot-grub2 QFLAGS="$(QFLAGS) -s -S"

#
# direct network boot - multiboot loaded by gPXE.
#

qemu-netboot: all-kernel
	@arch=$(ARCH); arch=$${arch%%-*}; qe=$$(type -p qemu-system-$${arch}); test -z "$${qe}" && qe=qemu; \
	 echo "using $${qe}..."; $${qe} $(KQFLAGS) -net nic -net user,tftp=$(BUILDDIR),bootfile=/$(notdir $(KERNEL)) -boot n;

qemu-netboot-dbg:
	@$(MAKE) -f $(SOURCEDIR)/Makefile qemu-netboot QFLAGS="$(QFLAGS) -s -S"

#
# cdrom iso boot.
#

qemu-cd: $(GRUB2_ISO)
	@arch=$(ARCH); arch=$${arch%%-*}; qe=$$(type -p qemu-system-$${arch}); test -z "$${qe}" && qe=qemu; \
	 echo "using $${qe}..."; $${qe} $(KQFLAGS) -cdrom $(GRUB2_ISO) -boot d;

qemu-cd-dbg:
	@$(MAKE) -f $(SOURCEDIR)/Makefile qemu-cd-dbg QFLAGS="$(QFLAGS) -s -S"

#
# BOCHS related stuff
#

BOCHS_RC	:= $(BUILDDIR)/bochsrc.txt

$(BOCHS_RC): $(SOURCEDIR)/config/misc/bochsrc.in $(GRUB2_ISO) $(KERNEL).bochs-sym
	@-$(MAKE_BDIR)
	@sed -e "s,@GRUB2_ISO@,$(GRUB2_ISO),g" -e "s,@SERIAL_FILE@,$(BUILDDIR)/serial-bochs.log,g" -e "s,@LOG_FILE@,$(BUILDDIR)/debug-bochs.log,g" -e "s,@SYM_FILE@,$(KERNEL).bochs-sym,g" < "$<" > "$@"

bochs-cd: $(BOCHS_RC) $(GRUB2_ISO)
	@bochs="$$(type -p bochs)"; test -x "$${bochs}" || { echo "bochs not found!"; exit 1; }; \
	 $${bochs} -qf $(BOCHS_RC) || true

#
# GRUB2 related stuff
#

$(GRUB2_CFG): $(SOURCEDIR)/config/misc/grub2.cfg
	@-$(MAKE_BDIR)
	@sed -e "s,@KERNEL@,$(notdir $(KERNEL)),g" < "$<" > "$@"

$(GRUB2_PXE):
	@mknet=$$(type -p grub-mknetdir); test -x "$${mknet}" || { echo "grub-mknetdir not found!"; exit 1; }; \
	 $${mknet} --net-directory=$(BUILDDIR);

$(GRUB2_ISO): $(GRUB2_CFG) $(KERNEL) $(KERNEL).rd
	@-rm -f "$@"
	@mkresc=$$(type -p grub-mkrescue); test -x "$${mkresc}" || { echo "grub-mkrescue not found!"; exit 1; }; \
	 $${mkresc} -o "$@" --modules="biosdisk iso9660 multiboot" $(BUILDDIR)
	@echo "iso image \"$@\" built..."

iso: $(GRUB2_ISO)

