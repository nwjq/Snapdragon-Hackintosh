#!/usr/bin/env python3
"""Route the indirect branches of the linked Rust code of an arm64e image through the stripping trampolines.

  rust-pac-rewrite.py IMAGE MAP ARCHIVE_NAME

rustc's arm64e code calls function pointers with a plain blr/br, which faults on the signed pointers the rest of an arm64e process hands
out (drivers/AdrenoMetal/bridge/RustPacBoundary.c). Every blr Xn / br Xn inside a function the link map attributes to an object of
ARCHIVE_NAME becomes bl / b to nmb_pac_call_xN (xpaci; br), in place, before the image is signed. Intra-function jump-table `br Xn`
(its target last written by `add Xn, Xn, Xm, {lsl,uxtw,sxtw} #2`, possibly a few scheduled instructions earlier) is skipped because
nmb_pac_call_xN clobbers x16 across switch cases.
blr/br x30 is left alone and counted."""
import re
import struct
import sys
from pathlib import Path

LOOKBACK = 8


def writes(word, reg):
    """Whether `word` may write Xreg. Only the forms the scheduler moves between a jump table's add and br are cleared; any other
    instruction naming reg in a destination field counts as a write."""
    if (word & 0x3B000000) == 0x39000000 or (word & 0x3B200000) == 0x38000000:  # single load/store
        store = ((word >> 22) & 3) == 0
        writeback = (word & 0x3B000000) == 0x38000000 and (word >> 10) & 1
        return (not store and not word & (1 << 26) and (word & 31) == reg) or (bool(writeback) and ((word >> 5) & 31) == reg)
    if (word & 0x3A000000) == 0x28000000:  # load/store pair
        load = word & (1 << 22) and not word & (1 << 26)
        return (bool(load) and reg in (word & 31, (word >> 10) & 31)) or (bool(word & (1 << 23)) and ((word >> 5) & 31) == reg)
    return (word & 31) == reg


def branches(word):
    return (word & 0x1C000000) == 0x14000000


def jump_table(data, off, room, reg):
    """Whether the br Xreg at `off` ends a switch: walk back, within the function, to the instruction that last wrote Xreg.
      add xN, xN, xM, lsl #2          -> 0x8B000800 | (M << 16) | (N << 5) | N
      add xN, xN, wM/xM, uxtw/sxtw #2 -> 0x8B204800 (uxtw) / 0x8B20C800 (sxtw)"""
    for back in range(4, min(room, LOOKBACK * 4) + 1, 4):
        word = struct.unpack_from('<I', data, off - back)[0]
        same = ((word >> 5) & 31) == reg
        if same and ((word & 0xFFE0FC1F) == (0x8B000800 | reg) or (word & 0xFFE07C1F) == (0x8B204800 | reg)):
            return True
        if branches(word) or writes(word, reg):
            return False
    return False


if len(sys.argv) != 4:
    sys.exit(__doc__)
image, link_map, archive = Path(sys.argv[1]), Path(sys.argv[2]).read_text(errors='replace'), sys.argv[3]
data = bytearray(image.read_bytes())

files, text, symbols, part = set(), None, [], None
for line in link_map.splitlines():
    if line.startswith('# Object files:'): part = 'files'; continue
    if line.startswith('# Sections:'): part = 'sections'; continue
    if line.startswith('# Symbols:'): part = 'symbols'; continue
    if line.startswith('# Dead Stripped'): part = None; continue
    if line.startswith('#') or not line.strip(): continue
    if part == 'files':
        m = re.match(r'\[\s*(\d+)\]\s+(.*)$', line)
        if m and archive in m.group(2): files.add(int(m.group(1)))
    elif part == 'sections':
        f = line.split()
        if len(f) >= 4 and f[2] == '__TEXT' and f[3] == '__text': text = (int(f[0], 16), int(f[1], 16))
    elif part == 'symbols':
        m = re.match(r'(0x[0-9A-Fa-f]+)\s+(0x[0-9A-Fa-f]+)\s+\[\s*(\d+)\]\s+(.*)$', line)
        if m: symbols.append((int(m.group(1), 16), int(m.group(2), 16), int(m.group(3)), m.group(4)))
if not files or not text:
    sys.exit('the map names no object of %s or no __TEXT,__text' % archive)
tramp = {}
for address, size, index, name in symbols:
    m = re.fullmatch(r'_nmb_pac_call_x(\d+)', name)
    if m: tramp[int(m.group(1))] = address
if sorted(tramp) != list(range(30)):
    sys.exit('trampolines missing: %s' % sorted(set(range(30)) - set(tramp)))

# __TEXT segment: virtual address to file offset.
ncmds = struct.unpack_from('<I', data, 16)[0]
at, segment = 32, None
for _ in range(ncmds):
    cmd, size = struct.unpack_from('<II', data, at)
    if cmd == 0x19 and data[at + 8:at + 24].rstrip(b'\0') == b'__TEXT':
        vmaddr, vmsize, fileoff = struct.unpack_from('<QQQ', data, at + 24)
        segment = (vmaddr, vmsize, fileoff)
    at += size
vmaddr, vmsize, fileoff = segment
lo, hi = text[0], text[0] + text[1]
counts = {'blr': 0, 'br': 0, 'jt': 0, 'x30': 0}
for address, size, index, name in symbols:
    if index not in files or not lo <= address < hi:
        continue
    for pc in range(address, min(address + size, hi), 4):
        off = pc - vmaddr + fileoff
        word = struct.unpack_from('<I', data, off)[0]
        kind = {0xD63F0000: 'blr', 0xD61F0000: 'br'}.get(word & 0xFFFFFC1F)
        if not kind:
            continue
        reg = (word >> 5) & 31
        if reg == 30:
            counts['x30'] += 1
            continue
        if kind == 'br' and jump_table(data, off, pc - address, reg):
            counts['jt'] += 1
            continue
        delta = (tramp[reg] - pc) >> 2
        if not -(1 << 25) <= delta < (1 << 25):
            sys.exit('trampoline out of branch range at %#x' % pc)
        struct.pack_into('<I', data, off, (0x94000000 if kind == 'blr' else 0x14000000) | (delta & 0x3FFFFFF))
        counts[kind] += 1
image.write_bytes(data)
print('PASS: Rust indirect branches routed through the PAC trampolines: %d blr, %d br, %d jt skipped, %d x30 left (%d objects)'
      % (counts['blr'], counts['br'], counts['jt'], counts['x30'], len(files)))
