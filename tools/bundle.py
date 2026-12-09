#!/usr/bin/env python3
"""Build a version 1 Tachyon bundle containing one static ELF image."""
import pathlib
import struct
import sys

if len(sys.argv) != 4:
    raise SystemExit("usage: bundle.py NAME ELF OUTPUT")
name = sys.argv[1].encode("ascii")
if not name or len(name) > 31 or b"\0" in name:
    raise SystemExit("bundle name must be 1-31 ASCII bytes")
image = pathlib.Path(sys.argv[2]).read_bytes()
header = struct.pack("<IIIII32s", 0x31425054, 1, 3, 52, len(image), name)
pathlib.Path(sys.argv[3]).write_bytes(header + image)
