#!/usr/bin/env bash
# Compares the installed .package toolchain against the pins in tools/toolchain.sh.
#
# usage: doctor.sh <toolchain.sh> <package-bin-dir>
# Exits non-zero when a required tool is missing or does not match its pin.
set -u

script=$1
bindir=$2
fail=0

pin() {
    # prints the pinned version of package $1
    sed -n "s/^ *\"$1:\([^:]*\):.*/\1/p" "$script" | head -n1
}

check() {
    local name=$1 bin=$2 pkg=$3 want have
    want=$(pin "$pkg")
    if [[ ! -x "$bindir/$bin" ]]; then
        printf 'MISSING  %-8s %s not found in %s (pin %s)\n' "$name" "$bin" "$bindir" "$want"
        fail=1
        return
    fi
    have=$("$bindir/$bin" --version 2>&1 | head -n1)
    if [[ "$have" == *"$want"* ]]; then
        printf 'ok       %-8s %s\n' "$name" "$have"
    else
        printf 'MISMATCH %-8s pin %s, installed: %s\n' "$name" "$want" "$have"
        fail=1
    fi
}

if [[ ! -d "$bindir" ]]; then
    echo "MISSING  $bindir: run tools/toolchain.sh to build the toolchain"
    exit 1
fi

check binutils x86_64-pc-elf-ld binutils
check gcc x86_64-pc-elf-gcc gcc
check qemu qemu-system-x86_64 qemu
check grub grub-mkrescue grub
check xorriso xorriso xorriso

# informational: the system tools used for agent-driven verification
sys_qemu=$(command -v /usr/bin/qemu-system-x86_64 || true)
sys_gdb=$(command -v /usr/bin/gdb || true)
[[ -n "$sys_qemu" ]] && echo "info     system qemu: $("$sys_qemu" --version | head -n1)" || echo "info     no system qemu (check runs boot tests with the toolchain qemu only)"
if [[ -n "$sys_gdb" ]]; then
    echo "info     system gdb: $("$sys_gdb" --version | head -n1)"
else
    echo "WARN     no /usr/bin/gdb: make debug-headless needs a gdb that can parse QEMU's XML"
fi

if [[ $fail -ne 0 ]]; then
    echo "doctor: toolchain differs from tools/toolchain.sh pins; rebuild it or fix the pins, then run 'make check'"
fi
exit $fail
