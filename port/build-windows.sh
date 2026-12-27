#!/bin/sh
# Cross-compiles the Windows application and plug-in on Linux with mingw-w64.
# VCPKG: a checkout of github.com/microsoft/vcpkg. VST3_SDK: Steinberg's SDK.
set -e
cd "$(dirname "$0")/.."
cmake -S . -B build/win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
  -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres \
  -DCMAKE_TOOLCHAIN_FILE="$VCPKG/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=osci-windows \
  -DVCPKG_OVERLAY_TRIPLETS="$PWD/port/triplets" -DVST3_SDK="$VST3_SDK" "$@"
cmake --build build/win
x86_64-w64-mingw32-strip build/win/osci.exe build/win/vst3/osci.vst3/Contents/x86_64-win/osci.vst3 build/win/vst3/oscivsti.vst3/Contents/x86_64-win/oscivsti.vst3
