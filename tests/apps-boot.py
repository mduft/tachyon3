#!/usr/bin/env python3
"""Verify two application bundles through the normal boot path."""

import collections
import os
import re
import subprocess
import sys
import tempfile
import time


def main():
    qemu, kernel, ramdisk, timeout, application = sys.argv[1:]
    if application not in ("hello", "ipc", "start"):
        raise ValueError("unknown application test")
    with tempfile.TemporaryDirectory(prefix="tachyon-apps-") as directory:
        serial_path = os.path.join(directory, "serial.log")
        error_path = os.path.join(directory, "qemu.log")
        command = [
            qemu, "-machine", "pc,accel=tcg", "-m", os.getenv("BOOT_MEM", "128M"),
            "-smp", os.getenv("BOOT_SMP", "2"), "-display", "none", "-monitor", "none",
            "-serial", f"file:{serial_path}", "-serial", "null", "-no-reboot",
            "-kernel", kernel, "-initrd", ramdisk,
            "-append", f"-init={dict(hello='hello-init', ipc='ipc-init', start='start-init')[application]}.tapp",
        ]
        with open(error_path, "w+", encoding="utf-8") as errors, \
                subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=errors) as guest:
            deadline = time.monotonic() + float(timeout)
            serial = ""
            try:
                while time.monotonic() < deadline:
                    if os.path.exists(serial_path):
                        with open(serial_path, encoding="utf-8", errors="replace") as log:
                            serial = log.read()
                    if "no user processes remain; halting kernel" in serial:
                        break
                    if guest.poll() is not None:
                        raise RuntimeError(f"QEMU exited early with status {guest.returncode}")
                    time.sleep(0.05)
                else:
                    raise RuntimeError("timed out waiting for kernel shutdown")
            except RuntimeError:
                print("--- serial log (last 80 lines) ---", file=sys.stderr)
                print("\n".join(serial.splitlines()[-80:]), file=sys.stderr)
                errors.seek(0)
                print(errors.read(), file=sys.stderr)
                raise
            finally:
                if guest.poll() is None:
                    guest.terminate()
                    try:
                        guest.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        guest.kill()
                        guest.wait()

            try:
                if re.search(r"fatal:|error:|tachyon aborted\.", serial):
                    raise ValueError("kernel or application reported an error")
                if application == "start":
                    markers = re.findall(r"^start test: (init waiting|child denied process service|init finished waiting)\r?$",
                                         serial, re.MULTILINE)
                    if markers != ["init waiting", "child denied process service", "child denied process service",
                                   "init finished waiting"]:
                        raise ValueError(f"unexpected process service results: {markers}")
                    print("Init process service test passed")
                    return
                if application == "ipc":
                    matches = re.findall(r"^ipc (creator|peer) exchanged 64 messages\r?$", serial, re.MULTILINE)
                    if sorted(matches) != ["creator", "peer"]:
                        raise ValueError(f"expected one completed exchange per peer, got {matches}")
                    print("Two-process IPC application test passed")
                    return
                matches = re.findall(r"^hello pid=(\d+) uptime=(\d+)us\r?$", serial, re.MULTILINE)
                readings = collections.defaultdict(list)
                for pid, stamp in matches:
                    readings[int(pid)].append(int(stamp))
                if len(readings) != 2 or any(len(times) != 4 for times in readings.values()):
                    raise ValueError(f"expected four lines each for two processes, got {dict(readings)}")
                if any(not 1000000 <= b - a <= 2500000
                       for times in readings.values() for a, b in zip(times, times[1:])):
                    raise ValueError(f"unexpected per-process logging interval: {dict(readings)}")
                pids = [pid for pid, _ in matches]
                if sum(a != b for a, b in zip(pids, pids[1:])) < 3:
                    raise ValueError(f"process output did not interleave: {pids}")
                for pid, stamp in matches:
                    print(f"hello pid={pid} uptime={stamp}us")
            except ValueError:
                print("--- serial log (last 80 lines) ---", file=sys.stderr)
                print("\n".join(serial.splitlines()[-80:]), file=sys.stderr)
                raise
    print("Two-process hello boot test passed")


if __name__ == "__main__":
    main()
