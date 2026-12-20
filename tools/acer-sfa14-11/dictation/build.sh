#!/bin/bash
# SPDX-License-Identifier: MIT
# Build on an arm64 Mac. The PyPI wheel supplies headers and dylibs only.
set -euo pipefail
cd "$(dirname "$0")"
work=${ACER_ASR_BUILD:-"$PWD/../../../build/acer-dictation"}
mkdir -p "$work"
work=$(cd "$work" && pwd)
app="$work/AcerDictation.app"
fetch() {
    local file="$work/$1" sum="$2" url="$3"
    if [[ ! -f $file ]]; then
        curl -fL --retry 3 "$url" -o "$file.part"
        echo "$sum  $file.part" | shasum -a 256 -c -
        mv "$file.part" "$file"
    fi
    echo "$sum  $file" | shasum -a 256 -c -
}
raw=https://raw.githubusercontent.com
paraformer=https://huggingface.co/csukuangfj/sherpa-onnx-paraformer-zh-2024-03-09/resolve/906992d326ebf0c5171cde675aa0902be9e5bc6c
fetch model.int8.onnx 90bc03034ae1bef9575f8cc798cd1519c8be8aa9e8b458a033e32017ff4d584c "$paraformer/model.int8.onnx"
fetch tokens.txt 6c0e3b35cece259829e6cb5b8d90d13db88f61ea3a2953d11898e4b2bfd7a2e2 "$paraformer/tokens.txt"
fetch silero-v6.2.onnx 1a153a22f4509e292a94e67d6f9b85e8deb25b4988682b7e174c65279d8788e3 \
    "$raw/snakers4/silero-vad/v6.2/src/silero_vad/data/silero_vad.onnx"
fetch sherpa.whl e5ee190b0ec1ffb00b8bacb1b4b3aed1ad6ae4d4d16b9a4f245244cfe9c18e4a \
    https://files.pythonhosted.org/packages/23/9b/28d6b76762ced68a3f90328b14117edece2e833f276526b4ef24a1d1197e/sherpa_onnx_core-2.0.4-py3-none-macosx_11_0_arm64.whl
fetch Apache.LICENSE cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30 \
    "$raw/k2-fsa/sherpa-onnx/v2.0.4/LICENSE"
fetch Silero.LICENSE 2e63e9a38b6e8fc0c7bc37ce174caca1862870856c6daf5697cfb785e925520b \
    "$raw/snakers4/silero-vad/v6.2/LICENSE"
fetch ONNXRuntime.LICENSE 2f07c72751aed99790b8a4869cf2311df85a860b22ded05fa22803587a48922c \
    "$raw/microsoft/onnxruntime/v1.28.2/LICENSE"
fetch ONNXRuntime-Notices.txt 0e07b95f3a8d6230037707c5c4a2b554d12c4cb67369669ac255635528ffcee2 \
    "$raw/microsoft/onnxruntime/v1.28.2/ThirdPartyNotices.txt"

src="$work/sherpa_onnx"
unzip -qo "$work/sherpa.whl" 'sherpa_onnx/include/*' 'sherpa_onnx/lib/*.dylib' -d "$work"
bin="$app/Contents/MacOS"
res="$app/Contents/Resources"
lib="$app/Contents/Frameworks"
mkdir -p "$bin" "$res" "$lib"
plutil -lint Info.plist
cp Info.plist "$app/Contents/"
cp "$work"/{model.int8.onnx,tokens.txt,silero-v6.2.onnx,Apache.LICENSE,Silero.LICENSE,ONNXRuntime.LICENSE,ONNXRuntime-Notices.txt} "$res/"
cp "$src"/lib/{libonnxruntime,libsherpa-onnx-c-api,libsherpa-onnx-cxx-api}.dylib "$lib/"
for dylib in "$lib"/*.dylib; do
    codesign --force --sign - --timestamp=none "$dylib"
done
xcrun clang++ -std=c++17 -O2 -Wall -Wextra -Werror -arch arm64 -fobjc-arc \
    -I"$src/include" Dictation.mm -L"$lib" -lsherpa-onnx-cxx-api \
    -Wl,-rpath,@executable_path/../Frameworks -framework Cocoa -framework AVFoundation \
    -framework CoreMedia -o "$bin/AcerDictation"
codesign --force --sign - --timestamp=none "$app"
codesign --verify --deep --strict "$app"
echo "$app"
