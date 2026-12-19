#!/bin/bash
# SPDX-License-Identifier: MIT
# Zig 0.15.2 provides LLVM 21 with the Hexagon target on macOS.
set -euo pipefail
cd "$(dirname "$0")/../cdsp-npu"
out=../../build/cdsp-npu
mkdir -p "$out"
zig=${ZIG:-zig}
lib=$("$zig" env | sed -n 's/^ *\.lib_dir = "\(.*\)",$/\1/p')
[[ -f "$lib/include/hexagon_types.h" ]] || { echo 'Set ZIG to Zig 0.15.2' >&2; exit 1; }
"$zig" clang --target=hexagon -isystem "$lib/include" -mv73 -mhvx -mhvx-length=128b \
  -O2 -fPIC -ffreestanding -nostdlib -c npu_skel.c -o "$out/skel.o"
"$zig" ld.lld --shared --hash-style=sysv -T hexagon_skel.lds \
  -o "$out/libx1e_npu_skel.so" "$out/skel.o"
