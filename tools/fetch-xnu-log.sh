#!/usr/bin/env bash
# 读取 X1ENVMeBlock 写在 iSC 分区尾部的内核日志环（magic "X1ELOG01"，每个 512 KiB），解码成纯文本。
# 两次开机轮流写两个环：最近一次写到输出文件，再前一次写到“输出文件.previous”，死机重启后看后者。
# 用法（在 Yoga 的 Linux 上，macOS 起不来时最有用）：
#   sudo tools/fetch-xnu-log.sh [输出文件] [磁盘设备，默认 /dev/nvme0n1]
# 日志环位置取自 config/machine.env 的 X1E_NVME_LOG_RING_LBA（512 字节扇区）。只读，不写盘。
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
ENV_FILE="${X1E_MACHINE_ENV:-$ROOT/config/machine.env}"
[ -f "$ENV_FILE" ] || { echo "缺少 $ENV_FILE" >&2; exit 1; }
# shellcheck disable=SC1090
source "$ENV_FILE"
OUT="${1:-xnu-klog-$(date +%Y%m%d-%H%M%S).txt}"
DISK="${2:-/dev/nvme0n1}"
: "${X1E_NVME_LOG_RING_LBA:?config/machine.env 未设置 X1E_NVME_LOG_RING_LBA}"

dd if="$DISK" bs=512 skip="$X1E_NVME_LOG_RING_LBA" count=2048 status=none of="$OUT.raw"
python3 - "$OUT.raw" "$OUT" <<'PY'
import struct, sys
data = open(sys.argv[1], "rb").read()
rings = [data[at:at + 512 * 1024] for at in (0, 512 * 1024)]
rings = [r for r in rings if len(r) == 512 * 1024 and r[:8] == b"X1ELOG01"]
if not rings:
    sys.exit("no log flushed yet, or X1E_NVME_LOG_RING_LBA is wrong")
rings.sort(key=lambda r: struct.unpack_from("<I", r, 24)[0], reverse=True)
for raw, name in zip(rings, (sys.argv[2], sys.argv[2] + ".previous")):
    seq, pos, cap, wrapped, boot = struct.unpack_from("<IIIII", raw, 8)
    body = raw[64:64 + cap]
    text = body[pos % cap:] + body[:pos % cap] if (wrapped or pos > cap) else body[:pos]
    clean = text.replace(b"\r", b"").replace(b"\x00", b"")
    open(name, "wb").write(clean)
    print(f"OK boot={boot} seq={seq} pos={pos} cap={cap} wrapped={wrapped} -> {name} ({len(clean.splitlines())} lines)")
PY
rm -f "$OUT.raw"
