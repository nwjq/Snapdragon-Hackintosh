#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""trust.py <trust cache> <signed binary>...

Adds a module with the CDHashes of own binaries to a trust cache from tools/build-trustcache.py. macOS honours private permissions only for
binaries in there."""
import re
import struct
import subprocess
import sys
from pathlib import Path

target = Path(sys.argv[1])
data = target.read_bytes()
count, = struct.unpack_from("<I", data)
starts = struct.unpack_from(f"<{count}I", data, 4)
modules = [data[a:b] for a, b in zip(starts, (*starts[1:], len(data)))]
hashes = set()
for path in sys.argv[2:]:
    info = subprocess.run(["codesign", "-dvvv", path], capture_output=True, text=True, check=True).stderr
    hashes.add(bytes.fromhex(re.search(r"^CDHash=([0-9a-f]{40})$", info, re.M)[1]))
entries = b"".join(h + bytes((2, 0, 0, 0)) for h in sorted(hashes))   # 2: SHA-256, cut to 20 bytes
modules.insert(0, struct.pack("<I16sI", 2, b"x1e own binaries", len(hashes)) + entries)
offsets = [4 + 4 * len(modules)]
for module in modules:
    offsets.append(offsets[-1] + len(module))
target.write_bytes(struct.pack(f"<{len(offsets)}I", len(modules), *offsets[:-1]) + b"".join(modules))
print(f"{target.name}: {len(hashes)} own binaries added")
