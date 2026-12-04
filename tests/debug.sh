#!/usr/bin/env bash
# Non-interactive GDB session against a paused headless QEMU guest.
#
# usage: [GDB_ARGS="..."] debug.sh <qemu> <kernel> <kernel.dbg> <ramdisk> <timeout> [gdb-arg...]
#
# The gdb arguments (shell-quoted in $GDB_ARGS, or as arguments) are passed to gdb in batch mode,
# e.g. GDB_ARGS="-ex 'hbreak boot_next' -ex continue -ex bt". Use hbreak: paging is off at the reset vector.
# GDB is taken from $GDB, else the system gdb: the toolchain's gdb cannot parse QEMU's XML target description.
set -u

qemu=$1
kernel=$2
dbg=$3
ramdisk=$4
duration=$5
shift 5
[[ $# -gt 0 ]] || eval "set -- ${GDB_ARGS:-}"

gdb=${GDB:-/usr/bin/gdb}
command -v "$gdb" >/dev/null || gdb=gdb
port=${DEBUG_PORT:-$((20000 + RANDOM % 20000))}
work=$(mktemp -d "${TMPDIR:-/tmp}/tachyon-debug.XXXXXXXX") || exit 1

"$qemu" -machine pc,accel=tcg -m "${BOOT_MEM:-128M}" -smp "${BOOT_SMP:-2}" -display none -monitor none \
    -serial "file:$work/serial.log" -serial null -no-reboot -S -gdb "tcp:127.0.0.1:$port" \
    -kernel "$kernel" -initrd "$ramdisk" >"$work/qemu.log" 2>&1 &
qpid=$!
trap 'kill $qpid 2>/dev/null; wait $qpid 2>/dev/null' EXIT

for _ in $(seq 50); do
    (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null && break
    sleep 0.1
done

timeout --kill-after=5s "${duration}s" "$gdb" -q -batch -nx \
    -ex "set pagination off" -ex "set confirm off" \
    -ex "file $dbg" -ex "target remote 127.0.0.1:$port" "$@"
status=$?

echo "--- serial log (last 40 lines) ---"
tail -n 40 "$work/serial.log" 2>/dev/null
rm -rf "$work"
exit $status
