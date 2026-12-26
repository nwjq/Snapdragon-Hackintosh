#!/bin/bash
# SPDX-License-Identifier: MIT
# Turn a picture into the two boot screen files that AcerSplash.h reads:
#   Boot.bmp          for the loader, next to unixnu.toml on the boot volume
#   boot-picture.bin  for the display driver, ACER_BOOT_PICTURE of build.sh
set -euo pipefail
[[ $# == 2 && -f $1 && -d $2 ]] || { echo "Usage: $0 PICTURE FOLDER" >&2; exit 2; }
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
size() { sips -g "$1" "$work/fit.bmp" | awk 'END { print $2 }'; }

# Fit the 2560x1600 panel. A picture that already does keeps its exact pixels.
sips --matchTo '/System/Library/ColorSync/Profiles/sRGB Profile.icc' -s format bmp "$1" --out "$work/fit.bmp" >/dev/null
w=$(size pixelWidth) h=$(size pixelHeight)
if (( w * 1600 > h * 2560 && w != 2560 )); then
  sips --resampleWidth 2560 "$work/fit.bmp" >/dev/null
elif (( w * 1600 <= h * 2560 && h != 1600 )); then
  sips --resampleHeight 1600 "$work/fit.bmp" >/dev/null
fi

python3 -I - "$work/fit.bmp" "$work/panel.bmp" "$2/boot-picture.bin" <<'PY'
import re
import struct
import sys

W, H = 2560, 1600
data = open(sys.argv[1], "rb").read()
start, _, w, h, _, depth = struct.unpack_from("<IIiiHH", data, 10)
step, stride = depth // 8, (w * depth + 31) // 32 * 4
assert depth in (24, 32) and 0 < w <= W and 0 < abs(h) <= H
panel = bytearray(W * H * 3)
for y in range(abs(h)):
    at = start + stride * (y if h < 0 else h - 1 - y)
    row = data[at:at + w * step]
    if depth == 32:  # sips keeps transparency: put it on black
        row = bytes(c * row[i | 3] // 255 for i, c in enumerate(row) if i & 3 != 3)
    at = ((H - abs(h)) // 2 + y) * W * 3 + (W - w) // 2 * 3
    panel[at:at + w * 3] = row
with open(sys.argv[2], "wb") as f:
    f.write(struct.pack("<2sIIIIiiHHIIIIII", b"BM", 54 + len(panel), 0, 54, 40, W, -H, 1, 24, 0, len(panel), 0, 0, 0, 0))
    f.write(panel)

table, rows = [20 + 4 * H], bytearray()
for y in range(H):
    row = panel[y * W * 3:(y + 1) * W * 3]
    lit = bytes(b | g | r for b, g, r in zip(row[::3], row[1::3], row[2::3]))
    # A new span costs more than one black pixel in the middle of another.
    for span in re.finditer(rb"[^\0]+(?:\0[^\0]+)*", lit):
        rows += struct.pack("<HH", span.start(), len(span[0])) + row[3 * span.start():3 * span.end()]
    table.append(table[0] + len(rows))
with open(sys.argv[3], "wb") as f:
    f.write(struct.pack("<8sII", b"ACERPIC1", W, H) + struct.pack(f"<{H + 1}I", *table) + rows)
PY

# The loader has a 1360x779 screen, which the firmware shows on panel rows 67
# to 1532. Cut the same rows out, so that the picture stays where it is.
sips --cropToHeightWidth 1466 2560 "$work/panel.bmp" --out "$work/rows.bmp" >/dev/null
sips --resampleHeightWidth 779 1360 "$work/rows.bmp" --out "$2/Boot.bmp" >/dev/null
wc -c "$2/Boot.bmp" "$2/boot-picture.bin"
