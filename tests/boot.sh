#!/usr/bin/env bash
set -u

# usage: boot.sh <qemu> <kernel|iso> <image> <ramdisk|-> <timeout> [extra-marker...]
# the guest must log TACHYON_TEST_PASS (last, by convention) and every extra marker (extended regexps
# matching a whole log line suffix).
#
# environment:
#   BOOT_EXPECT_STATUS  expected QEMU exit status. default 33 (pass); use 35 for scenarios that
#                       must abort the guest (TACHYON_TEST_PASS is then not required).
#   BOOT_ALLOW_ERRORS   1 to accept 'error:' log lines (deliberate fault scenarios).
#   BOOT_MEM / BOOT_SMP guest RAM (default 128M) and CPU count (default 2).
#   BOOT_APPEND         kernel command line (kernel mode only).
qemu=$1
mode=$2
image=$3
ramdisk=$4
duration=$5
shift 5
expect=${BOOT_EXPECT_STATUS:-33}
allow_errors=${BOOT_ALLOW_ERRORS:-0}
markers=("$@")
[[ $expect -eq 33 ]] && markers=(TACHYON_TEST_PASS "$@")

case $mode in
    kernel) boot_args=(-kernel "$image" -initrd "$ramdisk" -append "${BOOT_APPEND:-}") ;;
    iso)    boot_args=(-cdrom "$image" -boot d) ;;
    *) echo "unknown boot mode: $mode" >&2; exit 1 ;;
esac

if ! command -v "$qemu" >/dev/null; then
    echo "QEMU not found: $qemu" >&2
    exit 1
fi

logs=$(mktemp -d "${TMPDIR:-/tmp}/tachyon-boot.XXXXXXXX") || exit 1
serial="$logs/serial.log"
output="$logs/qemu.log"

timeout --kill-after=5s "${duration}s" "$qemu" \
    -machine pc,accel=tcg -m "${BOOT_MEM:-128M}" -smp "${BOOT_SMP:-2}" \
    -display none -monitor none -serial "file:$serial" -serial null \
    -no-reboot -device isa-debug-exit,iobase=0xf4,iosize=0x04 \
    "${boot_args[@]}" >"$output" 2>&1
status=$?

has_markers() {
    local m
    for m in "${markers[@]}"; do
        grep -Eq "(^|[[:space:]])${m}[[:space:]]*\$" "$serial" || return 1
    done
}

# log timestamps may interleave slightly between CPUs, but must never jump backwards
# by a large amount (that indicates a broken time source).
timestamps_sane() {
    awk -F'[][]' '/^\[[0-9]+\]/ { t = $2 + 0; if (t < prev - 1000000) bad = 1; prev = t } END { exit bad }' "$serial"
}

# lines that mark a failed run. fault scenarios expect them, then the markers decide.
problems() {
    if [[ $allow_errors -eq 1 ]]; then return 1; fi
    grep -Eq 'fatal:|error:|tachyon aborted\.' "$serial"
}

if [[ $status -eq $expect ]] && [[ -f $serial ]] &&
   has_markers && timestamps_sane && ! problems; then
    echo "Headless kernel boot test passed"
    rm -f "$serial" "$output"
    rmdir "$logs"
    exit 0
fi

echo "Headless kernel boot test failed (QEMU/timeout status: $status)" >&2
echo "Logs: $logs" >&2
if [[ -f $serial ]]; then
    if ! timestamps_sane; then
        echo "log timestamps jump backwards by more than 1s (broken time source?)" >&2
    fi
    echo "--- serial log (last 80 lines) ---" >&2
    tail -n 80 "$serial" >&2
    if grep -Eq 'fatal:|error:|tachyon aborted\.|page-fault' "$serial"; then
        echo "--- first problem lines ---" >&2
        grep -En -m8 'fatal:|error:|tachyon aborted\.|page-fault' "$serial" >&2
        # symbolize fault addresses if the debug image and addr2line are around.
        a2l=$(command -v x86_64-pc-elf-addr2line || true)
        if [[ -n $a2l && $mode == kernel && -f $image.dbg ]]; then
            echo "--- symbolized fault addresses ---" >&2
            grep -Eo 'page-fault @ 0x[0-9a-f]+' "$serial" | head -3 | awk '{print $3}' |
                while read -r addr; do
                    echo "$addr: $("$a2l" -f -C -i -e "$image.dbg" "$addr" | paste -sd' ')" >&2
                done
        fi
    fi
fi
if [[ -s $output ]]; then
    echo "--- QEMU output ---" >&2
    cat "$output" >&2
fi
exit 1
