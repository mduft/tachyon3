#!/usr/bin/env bash
set -u

serial=
while [[ $# -gt 0 ]]; do
    if [[ $1 == -serial && ${2:-} == file:* ]]; then
        serial=${2#file:}
        break
    fi
    shift
done
[[ -n $serial ]] || exit 2

case ${FAKE_QEMU_CASE:-} in
    pass)
        echo 'info: TACHYON_TEST_PASS' > "$serial"
        exit 33
        ;;
    pass-extra)
        printf 'info: TACHYON_TEST_EXTRA\ninfo: TACHYON_TEST_PASS\n' > "$serial"
        exit 33
        ;;
    missing-extra)
        echo 'info: TACHYON_TEST_PASS' > "$serial"
        exit 33
        ;;
    time-jump)
        printf '[5000000] info: a\n[10] info: TACHYON_TEST_PASS\n' > "$serial"
        exit 33
        ;;
    logged-error)
        printf 'error: test failure\ninfo: TACHYON_TEST_PASS\n' > "$serial"
        exit 33
        ;;
    missing-marker)
        echo 'info: incomplete' > "$serial"
        exit 33
        ;;
    marker-substring)
        echo 'info: NOT_TACHYON_TEST_PASS' > "$serial"
        exit 33
        ;;
    wrong-status)
        echo 'info: TACHYON_TEST_PASS' > "$serial"
        exit 0
        ;;
    abort)
        printf 'error: thread 1 in process 0 aborted!\n' > "$serial"
        exit 35
        ;;
    timeout)
        sleep 3
        ;;
    *)
        exit 2
        ;;
esac
