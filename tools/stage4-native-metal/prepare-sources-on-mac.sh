#!/usr/bin/env bash
# Lay out ~/x1e-native-metal on an Apple Silicon Mac so build-bundle-on-mac.sh can build
# NativeAdrenoMetalV2.bundle (v59, Geekbench 7 Metal 20,619 / OpenCL 15,427 on the Yoga Slim 7x).
#
#   src/                 UniXNU/NativeMetal f884d7e (MIT) + patches/NativeMetal-x1e-v59.patch
#                        + patches/NativeMetal-x1e-smooth.patch: the Rust half of upstream's December 2026 CPU work
#                          (21deec4 bb12492 5d76ba3 d611425 be181ba d24fb76 2312695, metal-plan part of 3d30634,
#                          by Jelly10086) and the frame hold method. build-bundle-on-mac.sh applies the frontend
#                          half (the same commits, 38d0e19 6a24ac4 1d87a67) from patches/frontend-smooth.patch
#                        + patches/NativeMetal-x1e-upstream-1224.patch: fixes of pull requests 81, 92, 98, 102 and 105
#                          (unbound color attachments, integer vertex formats, indirect argument buffers). Its
#                          frontend half is patches/frontend-upstream-1224.patch
#                        + patches/NativeMetal-x1e-upstream-1226.patch: depth and stencil textures with several mip levels
#                          and separate depth and stencil attachments, from pull request 84 (breezeczz) as split out in
#                          sqlsec/Snapdragon-Hackintosh pull request 106 (xiexinhua2006). Its frontend half is in
#                          patches/frontend-upstream-1226.patch, which also holds pull request 118 (Tinnci): waiting for a
#                          command buffer no longer commits it
#                        + patches/NativeMetal-x1e-surface-sync.patch: names the IOSurface behind an imported buffer to the
#                          kernel, which then makes CPU readers wait for the GPU. Called from
#                          patches/frontend-surface-sync.patch
#                        + patches/NativeMetal-x1e-compiler-fixes.patch: shader compiler fixes of upstream after f884d7e: 0f69533 119cfa7
#                          2c77683 728595e 80ef94b bd92010 c9c823b e82098e and pull request 103 (float atomics). Long function names
#                          change the C interface, so patches/frontend-compiler-fixes.patch goes with it
#                        + patches/NativeMetal-x1e-runtime-fixes.patch and patches/frontend-runtime-fixes.patch: fixes of command
#                          submission and resource lifetime, from 2c77683 6790a6d ade6b0b bd92010 dc1a084 e82098e f00ab65 and
#                          sqlsec/Snapdragon-Hackintosh 03937b3
#                        + patches/NativeMetal-x1e-large-dispatch.patch: more than 65535 threadgroups in one dispatch
#                        + patches/NativeMetal-x1e-mip-writes.patch and patches/frontend-mip-writes.patch: compute writes into any mip
#                          level, from sqlsec/Snapdragon-Hackintosh eb81bd3, which adapts 24d1597
#                        + patches/NativeMetal-x1e-threadgroup-memory.patch and patches/frontend-threadgroup-memory.patch: threadgroup
#                          memory slots of more than 4 KiB, from sqlsec/Snapdragon-Hackintosh 7cbb44b
#                        + patches/frontend-compositor-pacing.patch: tells Core Animation alone that the GPU is of family Apple3, or the
#                          compositor waits for the GPU at every 128th change of render target. yzddmr6/onepluspad-2pro-macos
#                          (BSD-2-Clause-Patent) reports that family to every process
#   mesa/                Mesa 85fda3b36405 (MIT) + patches/mesa-85fda3b-x1e-ir3.patch (ir3 offset / subgroup / preamble fixes)
#                        + patches/mesa-85fda3b-x1e-spill.patch: spill analysis keeps live values only (pull request 102)
#   build-mesa-arm64e/   static arm64e Mesa compiler archives the bundle links against
#   venv/                Python with meson's mako dependency
#
# The two patches are cumulative: they replace x1e-native-metal-all.patch, x1e-wave1-16-gpu-opt.patch,
# trackA-rt-pass-opt.patch, ui-smoothness-6layer-b1-b4.patch and air-absdiff-and-opencl.patch, which are kept
# only as history in history/.
#
# Needs on the Mac: Xcode (macOS 27 SDK), Homebrew python (>= 3.10) meson ninja bison llvm@22, rustup nightly with rust-src.
# Usage: MAC_HOST=<ssh alias of your Mac> tools/stage4-native-metal/prepare-sources-on-mac.sh [--force]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
MAC_HOST="${MAC_HOST:-mac-builder}"
FORCE="${1:-}"

WORK_DIR="${X1E_NM_WORK:-x1e-native-metal}"   # relative to the Mac user's home; build-bundle-on-mac.sh expects the default
ssh "$MAC_HOST" "mkdir -p ~/$WORK_DIR/patches"
scp -q "$ROOT/tools/stage4-native-metal/patches/"{NativeMetal-x1e,mesa-85fda3b-x1e}-*.patch \
  "$MAC_HOST":"$WORK_DIR"/patches/
ssh "$MAC_HOST" "FORCE=$FORCE WORK_DIR=$WORK_DIR bash -s" <<'REMOTE_EOF'
set -euo pipefail
WORK="$HOME/$WORK_DIR"
cd "$WORK"
if [ "$FORCE" = --force ]; then rm -rf src mesa build-mesa-arm64e; fi

if [ ! -d src ]; then
  git clone -q https://github.com/UniXNU/NativeMetal.git src
  git -C src checkout -q f884d7ea60213e366d6b3da4d3427ac151b41ad2
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-v59.patch"
fi
# Also brings a source tree laid out before this patch existed up to date.
if ! grep -q nm_v2_device_frame_hold src/objc/NativeAdrenoMetalV2/NativeMetalV2FFI.h; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-smooth.patch"
fi
if ! grep -q NM_VTX_DST_REGID_FLOAT_CONVERT src/schema/include/native_metal/command_batch.h; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-upstream-1224.patch"
fi
if ! grep -q nm_v2_compute_tiled63_mip_layout src/objc/NativeAdrenoMetalV2/NativeMetalV2FFI.h; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-upstream-1226.patch"
fi
if ! grep -q nm_v2_resource_bind_surface src/objc/NativeAdrenoMetalV2/NativeMetalV2FFI.h; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-surface-sync.patch"
fi
if ! grep -q ConstInlineAsm src/cpp/air-to-nir/include/air_to_nir/air_module.hpp; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-compiler-fixes.patch"
fi
if ! grep -q nm_a740_pack_null_texture_descriptor src/cpp/pm4-a740/include/pm4_a740/descriptors_a740.h; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-runtime-fixes.patch"
fi
if ! grep -q max_workgroup_count src/cpp/air-to-nir/src/air_to_nir_cabi.cpp; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-large-dispatch.patch"
fi
if [ ! -f src/cpp/air-to-nir/include/air_to_nir/X1EMipWrite.hpp ]; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-mip-writes.patch"
fi
if [ ! -f src/cpp/air-to-nir/include/air_to_nir/X1EThreadgroup.hpp ]; then
  git -C src apply --whitespace=nowarn "$WORK/patches/NativeMetal-x1e-threadgroup-memory.patch"
fi

if [ ! -d mesa ]; then
  git clone -q --filter=blob:none https://gitlab.freedesktop.org/mesa/mesa.git mesa
  git -C mesa checkout -q 85fda3b36405bcaea8bffc64aa4f2651dc90770d
  git -C mesa apply --whitespace=nowarn "$WORK/patches/mesa-85fda3b-x1e-ir3.patch"
fi
if ! grep -q find_sorted_u32 mesa/src/freedreno/ir3/ir3_spill.c; then
  git -C mesa apply --whitespace=nowarn "$WORK/patches/mesa-85fda3b-x1e-spill.patch"
  rm -f build-mesa-arm64e/src/freedreno/ir3/libfreedreno_ir3.a # built again below
fi

if [ ! -x venv/bin/python3 ]; then
  # Mesa's meson.build needs Python >= 3.10; macOS's /usr/bin/python3 is 3.9, so use Homebrew's.
  /opt/homebrew/bin/python3 -m venv venv
  venv/bin/pip install -q mako pyyaml packaging
fi

if [ ! -f build-mesa-arm64e/src/freedreno/ir3/libfreedreno_ir3.a ]; then
  export PATH="$WORK/venv/bin:/opt/homebrew/opt/bison/bin:/opt/homebrew/bin:$PATH"
  SDK=$(xcrun --sdk macosx --show-sdk-path)
  printf "[binaries]\npython = '%s'\npython3 = '%s'\n" "$WORK/venv/bin/python3" "$WORK/venv/bin/python3" > "$WORK/mesa-native.ini"
  CC="xcrun clang" CXX="xcrun clang++" \
  CFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" CXXFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" \
  LDFLAGS="-target arm64e-apple-macos27.0 -isysroot $SDK" \
  meson setup build-mesa-arm64e mesa --native-file "$WORK/mesa-native.ini" \
    -Dbuildtype=release -Dplatforms= -Dgallium-drivers=softpipe -Dvulkan-drivers= -Dglx=disabled -Degl=disabled \
    -Dopengl=true -Dgles1=disabled -Dgles2=disabled -Dllvm=disabled -Dshared-llvm=disabled -Dfreedreno-kmds= \
    -Dtools=freedreno -Dxmlconfig=disabled -Dzstd=disabled -Dexpat=disabled -Dlibunwind=disabled -Dvalgrind=disabled
  ninja -C build-mesa-arm64e \
    src/c11/impl/libmesa_util_c11.a src/compiler/isaspec/libisaspec.a src/compiler/libcompiler.a \
    src/compiler/nir/libnir.a src/freedreno/common/libfreedreno_common.a src/freedreno/ir3/libfreedreno_ir3.a \
    src/freedreno/isa/libir3decode.a src/freedreno/isa/libir3encode.a src/util/blake3/libblake3.a \
    src/util/libmesa_util.a src/util/libmesa_util_simd.a
fi
echo "~/$WORK_DIR ready: NativeMetal f884d7e and Mesa 85fda3b with their patches"
REMOTE_EOF
