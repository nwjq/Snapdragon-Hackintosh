#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026, Leo Zhang. Derived from UniXNU-oneplus drivers/soc/usb/host/tooling/k27/xhci-abi.py (route-ir0).
"""Point every AppleUSBXHCI transfer at interrupter 0.

usage: usb_route_ir0.py <Apple kernel collection> <output copy>

Qualcomm's DWC3 connects only interrupter 0 to the GIC. AppleUSBXHCI targets interrupter 1 (control, bulk, interrupt)
and 2 (isochronous) with literals: TRB dword 2 bits 31:22 (xHCI 6.4.1) and the interrupter argument of addTD. With them
all 0 the primary handler dispatches the same transfer events. The sites are found by instruction pattern and their
number is checked per function. The output holds Apple code: a build product, never committed.
"""
import os
import struct
import sys
from pathlib import Path

FILESET = 'com.apple.driver.usb.AppleUSBXHCI'
ADD_TD = '__ZN19AppleUSBXHCIRequest5addTDEP14AppleUSBXHCITDjjj'
REQUEST_VTABLE = '__ZTV19AppleUSBXHCIRequest'
SITES = {  # function: (TRB literals, addTD arguments)
    '__ZN19AppleUSBXHCIRequest7prepareEv': (6, 2),
    '__ZN30AppleUSBXHCIIsochronousRequest7prepareEv': (3, 2),
    '__ZN25AppleUSBXHCISparseRequest7prepareEv': (1, 1),
}


def field(word):
    """Interrupter that one instruction puts in bits 31:22, or None."""
    if word & 0xdfe00000 == 0x52a00000:             # MOVZ / MOVK Wd, #imm16, LSL #16
        return {0x40: 1, 0x80: 2}.get(word >> 5 & 0xffff)
    if word & 0xffc0fc00 == 0x32000000:             # ORR Wd, Wn, #one bit
        return {10: 1, 9: 2}.get(word >> 16 & 0x3f)
    return None


def cleared(word):
    if word & 0xff000000 == 0x32000000:             # ORR -> MOV Wd, Wn
        return 0x2a0003e0 | (word >> 5 & 31) << 16 | word & 31
    return word & ~(0xffff << 5)


def main(source, output):
    for place in ('scripts', 'tools/build-support/kc', 'tools'):
        sys.path.insert(0, str(Path(os.environ['DVM_DIR']) / place))
    import fileset_kc
    data = bytearray(Path(source).read_bytes())
    kc = fileset_kc.Kernelcache(bytes(data))
    entry = kc.macho(FILESET)
    code = next(s for s in entry['segments'] if s['name'] == '__TEXT_EXEC')
    symbols = {name: value for name, _k, _s, _d, value in kc.symbols(entry) if value}
    low, high = code['va'], code['va'] + code['size']
    starts = sorted({v for v in symbols.values() if low <= v < high} | {high})
    fixups = {site: (target, div) for site, _raw, target, _a, div, _ad, _k in kc.chained_sites()}
    point = symbols[REQUEST_VTABLE] + 16
    slot = next(i for i in range(512) if fixups.get(point + 8 * i, (0,))[0] == symbols[ADD_TD])
    call = 0xf2e00010 | fixups[point + 8 * slot][1] << 5     # movk x16, #diversity, lsl #48
    load = 0xd2800011 | (8 * slot) << 5                      # mov x17, #vtable offset
    for name, want in SITES.items():
        start = symbols[name]
        count = (starts[starts.index(start) + 1] - start) // 4
        at = kc.file_offset(start, 4 * count)
        words = struct.unpack_from(f'<{count}I', data, at)
        trb = [i for i, w in enumerate(words) if field(w)]
        args = []
        for i, w in enumerate(words):
            if w != call:
                continue
            near = range(max(0, i - 10), i)
            hit = [j for j in near if words[j] & 0xffe0001f == 0x52800003 and words[j] >> 5 & 0xffff in (1, 2)]
            if len(hit) != 1 or load not in [words[j] for j in near]:
                sys.exit(f'{name}+{4 * i:#x}: addTD call without one literal interrupter')
            args += hit
        if (len(trb), len(args)) != want:
            sys.exit(f'{name}: found {len(trb)} TRB and {len(args)} addTD literals, expected {want}')
        for i in trb + args:
            struct.pack_into('<I', data, at + 4 * i, cleared(words[i]))
    Path(output).write_bytes(data)
    print(f'AppleUSBXHCI: {sum(map(sum, SITES.values()))} transfer targets set to interrupter 0')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
