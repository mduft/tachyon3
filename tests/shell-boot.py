#!/usr/bin/env python3
"""Exercise the shell through QEMU's PS/2 keyboard and VGA text memory."""
import json
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import time


def install_reset_table(path, kernel, deadline):
    """Give QEMU's legacy FADT a real ACPI reset register for this boot."""
    symbol_lines = subprocess.check_output(["nm", "-n", kernel + ".dbg"], text=True).splitlines()
    symbol = next(int(line.split()[0], 16) for line in symbol_lines if line.endswith(" power_init"))
    while not os.path.exists(path):
        if time.monotonic() >= deadline:
            raise RuntimeError("GDB socket did not appear")
        time.sleep(0.05)
    with socket.socket(socket.AF_UNIX) as sock:
        sock.connect(path)
        sock.settimeout(max(0.1, deadline - time.monotonic()))

        def packet(command):
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise RuntimeError("GDB test timed out")
            sock.settimeout(remaining)
            payload = command.encode("ascii")
            sock.sendall(b"$" + payload + b"#" + f"{sum(payload) & 255:02x}".encode())
            while True:
                char = sock.recv(1)
                if not char:
                    raise RuntimeError("GDB disconnected")
                if char == b"$":
                    break
            data = bytearray()
            while True:
                char = sock.recv(1)
                if not char:
                    raise RuntimeError("GDB disconnected")
                if char == b"#":
                    break
                data += char
            checksum = sock.recv(1) + sock.recv(1)
            if len(checksum) != 2 or int(checksum, 16) != sum(data) & 255:
                raise RuntimeError("bad GDB packet checksum")
            sock.sendall(b"+")
            return data.decode("ascii")

        def read(address, length):
            chunks = []
            while length:
                count = min(length, 512)
                data = packet(f"m{address:x},{count:x}")
                if data.startswith("E"):
                    raise RuntimeError("GDB physical read failed: " + data)
                chunk = bytes.fromhex(data)
                if len(chunk) != count:
                    raise RuntimeError("short GDB physical read")
                chunks.append(chunk)
                address += count
                length -= count
            return b"".join(chunks)

        def write(address, data):
            if packet(f"M{address:x},{len(data):x}:{data.hex()}") != "OK":
                raise RuntimeError("GDB physical write failed")

        def fix_checksum(table, offset):
            table[offset] = 0
            table[offset] = -sum(table) & 255

        if packet(f"Z1,{symbol:x},1") != "OK":
            raise RuntimeError("cannot set power-init breakpoint")
        if not packet("c").startswith(("T05", "S05")):
            raise RuntimeError("power-init breakpoint not reached")
        if packet("Qqemu.PhyMemMode:1") != "OK":
            raise RuntimeError("QEMU physical-memory mode unavailable")
        bios = read(0xe0000, 0x20000)
        rsdp_offset = next((i for i in range(0, len(bios), 16)
                            if bios[i:i + 8] == b"RSD PTR "), None)
        if rsdp_offset is None:
            raise RuntimeError("RSDP not found")
        root_address = struct.unpack_from("<I", bios, rsdp_offset + 16)[0]
        root_header = read(root_address, 36)
        root = bytearray(read(root_address, struct.unpack_from("<I", root_header, 4)[0]))
        fadt_offset = next((i for i in range(36, len(root), 4)
                            if read(struct.unpack_from("<I", root, i)[0], 4) == b"FACP"), None)
        if fadt_offset is None:
            raise RuntimeError("FADT not found")
        fadt_address = struct.unpack_from("<I", root, fadt_offset)[0]
        header = read(fadt_address, 36)
        original_length = struct.unpack_from("<I", header, 4)[0]
        fadt = bytearray(read(fadt_address, original_length))
        fadt.extend(bytes(max(0, 129 - len(fadt))))
        struct.pack_into("<I", fadt, 4, len(fadt))
        flags = struct.unpack_from("<I", fadt, 112)[0]
        struct.pack_into("<I", fadt, 112, flags | (1 << 10))
        fadt[116:128] = struct.pack("<BBBBQ", 1, 8, 0, 1, 0xcf9)
        fadt[128] = 6
        fix_checksum(fadt, 9)
        area = (fadt_address & ~0xffff) + 0x8000
        replacement = next((address for address in range(area, area + 0x8000, 0x1000)
                            if not any(read(address, len(fadt)))), None)
        if replacement is None:
            raise RuntimeError("test FADT area is not empty")
        write(replacement, fadt)
        struct.pack_into("<I", root, fadt_offset, replacement)
        fix_checksum(root, 9)
        write(root_address, root)
        if packet("Qqemu.PhyMemMode:0") != "OK" or packet(f"z1,{symbol:x},1") != "OK":
            raise RuntimeError("could not restore debugger state")
        if packet("D") != "OK":
            raise RuntimeError("could not resume guest")


def main():
    qemu, kernel, ramdisk, timeout, action = sys.argv[1:]
    deadline = time.monotonic() + float(timeout)
    with tempfile.TemporaryDirectory(prefix="tachyon-shell-") as directory:
        qmp_path = os.path.join(directory, "qmp")
        gdb_path = os.path.join(directory, "gdb")
        serial_path = os.path.join(directory, "serial")
        command = [
            qemu, "-machine", ("q35" if action.startswith("q35-") else
                               "pc,acpi=off" if action == "unsupported" else "pc") + ",accel=tcg",
            "-m", os.getenv("BOOT_MEM", "128M"),
            "-smp", os.getenv("BOOT_SMP", "2"), "-display", "none", "-monitor", "none",
            "-serial", f"file:{serial_path}", "-serial", "null", "-no-reboot",
            "-qmp", f"unix:{qmp_path},server=on,wait=off",
        ]
        if action == "iso":
            command += ["-cdrom", kernel, "-boot", "d"]
        else:
            command += ["-kernel", kernel, "-initrd", ramdisk]
        if action == "acpi-reboot":
            command += ["-S", "-gdb", f"unix:{gdb_path},server=on,wait=off"]
        with subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE) as guest:
            sock = socket.socket(socket.AF_UNIX)
            try:
                if action == "acpi-reboot":
                    install_reset_table(gdb_path, kernel, deadline)
                while not os.path.exists(qmp_path):
                    if guest.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("QEMU did not start")
                    time.sleep(0.05)
                sock.connect(qmp_path)
                sock.settimeout(float(timeout))
                stream = sock.makefile("rwb", buffering=0)
                json.loads(stream.readline())

                def qmp(command, arguments=None):
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise RuntimeError("shell test timed out")
                    sock.settimeout(remaining)
                    request = {"execute": command}
                    if arguments is not None:
                        request["arguments"] = arguments
                    stream.write((json.dumps(request) + "\n").encode())
                    while True:
                        response = json.loads(stream.readline())
                        if "error" in response:
                            raise RuntimeError(f"QMP error: {response['error']}")
                        if "return" in response:
                            return response["return"]

                qmp("qmp_capabilities")

                def screen():
                    result = qmp("human-monitor-command",
                                 {"command-line": "xp /2000hx 0xb8000"})
                    values = []
                    for row in result.splitlines():
                        if ":" in row:
                            values.extend(int(value, 16) & 255
                                          for value in re.findall(r"0x([0-9a-fA-F]+)", row.split(":", 1)[1]))
                    return "".join(chr(value) if 32 <= value < 127 else " " for value in values)

                def wait_for(text, count=1):
                    while time.monotonic() < deadline:
                        current = screen()
                        if current.count(text) >= count:
                            return current
                        if guest.poll() is not None:
                            raise RuntimeError("QEMU exited before " + text)
                        time.sleep(0.05)
                    raise RuntimeError("timed out waiting for " + text)

                def wait_for_prompt():
                    while time.monotonic() < deadline:
                        current = screen()
                        if current.rstrip().endswith("tachyon>"):
                            return current
                        time.sleep(0.05)
                    raise RuntimeError("timed out waiting for shell prompt")

                def type_line(text):
                    names = {" ": "spc", ".": "dot", "-": "minus", "/": "slash", "\b": "backspace"}
                    for char in text + "\n":
                        key = "ret" if char == "\n" else names.get(char, char)
                        if char.isupper():
                            key = "shift-" + char.lower()
                        qmp("human-monitor-command",
                            {"command-line": f"sendkey {key} 20"})
                        time.sleep(0.04)

                wait_for("tachyon>")
                if action in ("shutdown", "q35-shutdown", "iso"):
                    type_line("ls")
                    listing = wait_for_prompt()
                    for name in ("README", "LICENSE", "hello.tapp", "ipc.tapp", "init.tapp",
                                 "ipc-init.tapp", "hello-init.tapp", "shell.tapp"):
                        if listing.split().count(name) != 1:
                            raise RuntimeError("ramdisk listing missing or duplicating " + name)
                    type_line("echo shell-test")
                    wait_for("shell-test", 2)
                    if action == "shutdown":
                        type_line("ls /")
                        root_listing = wait_for_prompt()
                        if not re.search(r"tachyon> ls /\s+rd\s+tachyon>", root_listing):
                            raise RuntimeError("VFS root did not list the rd mount: " + root_listing)
                        type_line("ls /rd/../rd")
                        wait_for_prompt()
                        type_line("ls /missing")
                        wait_for("shell: cannot list directory")
                        wait_for_prompt()
                        type_line("ls /rd/README")
                        wait_for("shell: cannot list directory", 2)
                        wait_for_prompt()
                        type_line("echo ab\bC")
                        wait_for("aC", 2)
                        type_line("echo " + "a" * 66 + "\b" + "b")
                        wait_for("a" * 65 + "b", 2)
                        type_line("x" * 128)
                        wait_for("shell: line too long")
                        type_line("echo recovered")
                        wait_for("recovered", 2)
                        type_line("hello.tapp argument")
                        wait_for("shell: arguments are not supported")
                        type_line("missing.tapp")
                        wait_for("shell: cannot start application")
                        wait_for_prompt()
                        type_line("/rd/hello.tapp")
                        wait_for("hello pid=")
                        wait_for_prompt()
                        with open(serial_path, encoding="utf-8", errors="replace") as log:
                            if len(re.findall(r"^hello pid=", log.read(), re.MULTILINE)) != 4:
                                raise RuntimeError("shell prompt returned before the application exited")
                    type_line("shutdown")
                    marker = "powering off"
                elif action in ("reboot", "q35-reboot", "acpi-reboot"):
                    type_line("reboot")
                    marker = "rebooting"
                elif action == "exit":
                    type_line("exit argument")
                    wait_for("shell: arguments are not supported")
                    wait_for_prompt()
                    type_line("echo still-running")
                    wait_for("still-running", 2)
                    wait_for_prompt()
                    type_line("exit")
                    while time.monotonic() < deadline:
                        with open(serial_path, encoding="utf-8", errors="replace") as log:
                            serial = log.read()
                        if "no user processes remain; halting kernel" in serial:
                            break
                        if guest.poll() is not None:
                            raise RuntimeError("QEMU exited instead of halting after shell exit")
                        time.sleep(0.05)
                    else:
                        raise RuntimeError("shell exit did not let init finish and the kernel halt")
                    if any(marker in serial for marker in ("powering off", "rebooting", "error:", "fatal:")):
                        raise RuntimeError("unexpected power operation or error after shell exit")
                    if guest.poll() is not None or screen().rstrip().endswith("tachyon>"):
                        raise RuntimeError("shell exit did not leave the guest halted")
                    print("Shell exit test passed")
                    return
                elif action == "unsupported":
                    type_line("shutdown")
                    wait_for("shell: power operation unavailable")
                    type_line("echo still-running")
                    wait_for("still-running", 2)
                    if guest.poll() is not None:
                        raise RuntimeError("unsupported power operation exited QEMU")
                    print("Shell unsupported power test passed")
                    return
                else:
                    raise ValueError("unknown shell test action")
                remaining = max(0.1, deadline - time.monotonic())
                guest.wait(timeout=remaining)
                with open(serial_path, encoding="utf-8", errors="replace") as log:
                    serial = log.read()
                if guest.returncode != 0 or marker not in serial or "error:" in serial or "fatal:" in serial:
                    raise RuntimeError(f"unexpected QEMU exit {guest.returncode}\n{serial}")
                if action in ("shutdown", "q35-shutdown", "iso") and "ACPI power: shutdown 1" not in serial:
                    raise RuntimeError("shutdown did not use discovered ACPI S5")
                if action == "acpi-reboot" and "reset 1, QEMU reset fallback 0" not in serial:
                    raise RuntimeError("reboot did not use the ACPI reset register")
                print(f"Shell {action} test passed")
            except Exception:
                if os.path.exists(serial_path):
                    with open(serial_path, encoding="utf-8", errors="replace") as log:
                        print("--- serial log ---\n" + log.read(), file=sys.stderr)
                raise
            finally:
                sock.close()
                if guest.poll() is None:
                    guest.terminate()
                    try:
                        guest.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        guest.kill()
                        guest.wait()


if __name__ == "__main__":
    main()
