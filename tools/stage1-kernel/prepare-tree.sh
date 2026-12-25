#!/usr/bin/env bash
# Prepare build/xnu-x1e/xnu and build/xnu-x1e/platform from macOS-DroidVM outputs + this repo's patches.
#   xnu:      $DVM/out/k27/xnu (k27 baseline, verified at commit 2681bf7) + patches/xnu-x1e/series
#   platform: $DVM/out/x12377/un/build/platform-12377-arm64e/{ArmCpu,ArmDTPlatform} + patches/drivers/Arm*.patch
# Re-running refuses to overwrite an existing tree unless FORCE=1.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DVM="${DVM_DIR:-$HOME/Documents/Github/xnulinux-dvm}"
WORK="$ROOT/build/xnu-x1e"
XNU_SRC="$DVM/out/k27/xnu"
PLAT_SRC="$DVM/out/x12377/un/build/platform-12377-arm64e"

[ -d "$XNU_SRC/osfmk" ] || { echo "missing $XNU_SRC (run macOS-DroidVM setup-env.py x12377 / product.py kernel first)" >&2; exit 1; }
[ -f "$PLAT_SRC/ArmCpu/ArmCpu.cpp" ] || { echo "missing $PLAT_SRC/ArmCpu (build the DroidVM x12377 platform first)" >&2; exit 1; }
if [ -e "$WORK/xnu" ] && [ "${FORCE:-0}" != 1 ]; then echo "$WORK/xnu exists (FORCE=1 to recreate)" >&2; exit 1; fi

# Later commits there already hold some of these patches, so take the one they were verified on.
base=2681bf7
if ! git -C "$XNU_SRC" cat-file -e "$base^{commit}" 2>/dev/null; then
  echo "warning: DroidVM k27 tree has no commit $base, which the patches were verified on; using its HEAD" >&2
  base=HEAD
fi

rm -rf "$WORK/xnu" "$WORK/platform"
mkdir -p "$WORK/xnu" "$WORK/platform"
git -C "$XNU_SRC" archive "$base" | tar -x -C "$WORK/xnu"
while read -r p; do
  [ -n "$p" ] || continue
  echo "  xnu  <- $p"
  patch -s -p1 -d "$WORK/xnu" < "$ROOT/patches/xnu-x1e/$p"
done < "$ROOT/patches/xnu-x1e/series"

cp -a "$PLAT_SRC/ArmCpu" "$PLAT_SRC/ArmDTPlatform" "$WORK/platform/"
rm -f "$WORK/platform"/*/*.o "$WORK/platform"/*/*.a
for p in "$ROOT"/patches/drivers/ArmCpu-*.patch "$ROOT"/patches/drivers/ArmDTPlatform-*.patch; do
  echo "  plat <- $(basename "$p")"
  patch -s -p1 -d "$WORK/platform" < "$p"
done
echo "ready: $WORK/xnu ($base + $(grep -c . "$ROOT/patches/xnu-x1e/series") patches), $WORK/platform"
