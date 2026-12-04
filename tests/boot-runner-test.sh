#!/usr/bin/env bash
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$root/.build/tests"
work=$(mktemp -d "$root/.build/tests/boot-runner.XXXXXXXX")

cleanup() {
    for dir in "$work"/tachyon-boot.*; do
        if [[ -d $dir ]]; then
            rm -f "$dir/serial.log" "$dir/qemu.log"
            rmdir "$dir"
        fi
    done
    rm -f "$work/output"
    rmdir "$work"
}
trap cleanup EXIT

for scenario in pass pass-extra logged-error missing-marker marker-substring wrong-status timeout missing-extra time-jump; do
    extra=()
    [[ $scenario == *-extra ]] && extra=(TACHYON_TEST_EXTRA)
    if TMPDIR="$work" FAKE_QEMU_CASE="$scenario" \
        bash "$root/tests/boot.sh" "$root/tests/fake-qemu.sh" kernel image ramdisk 1 ${extra[@]+"${extra[@]}"} >"$work/output" 2>&1; then
        if [[ $scenario != pass* ]]; then
            echo "Boot runner incorrectly passed: $scenario" >&2
            cat "$work/output" >&2
            exit 1
        fi
    elif [[ $scenario == pass* ]]; then
        echo "Boot runner rejected a successful guest" >&2
        cat "$work/output" >&2
        exit 1
    else
        case $scenario in
            logged-error|missing-marker|marker-substring|missing-extra|time-jump) status=33 ;;
            wrong-status) status=0 ;;
            timeout) status=124 ;;
        esac
        if ! grep -Fq "QEMU/timeout status: $status" "$work/output" ||
           ! grep -Fq "Logs: $work/tachyon-boot." "$work/output"; then
            echo "Boot runner did not report the expected failure: $scenario" >&2
            cat "$work/output" >&2
            exit 1
        fi
    fi
done
echo "Boot runner tests passed"
