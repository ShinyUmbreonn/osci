#!/bin/sh
# Builds the AppImage, the VST3 and osci vst(i) inside Debian 12 (as root), for whatever processor it runs on.
# Old enough for most systems to have a newer C library. VST3_SDK: Steinberg's SDK. Result: out/
set -e
cd "$(dirname "$0")/.."
SDL=3.4.22
A=$(uname -m)
W=${WORK:-/work}
export DEBIAN_FRONTEND=noninteractive APPIMAGE_EXTRACT_AND_RUN=1
apt-get update -qq
apt-get install -y -qq --no-install-recommends g++ make cmake ninja-build pkg-config curl ca-certificates file zip patchelf \
  libpipewire-0.3-dev libsndfile1-dev libcairo2-dev libepoxy-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
  libxfixes-dev libxss-dev libxtst-dev libwayland-dev libxkbcommon-dev libegl-dev libgles-dev libdbus-1-dev libdecor-0-dev libfontconfig-dev nlohmann-json3-dev \
  libgl1-mesa-dri libegl-mesa0 libglx-mesa0 xvfb xauth fonts-noto-core > /dev/null
mkdir -p "$W" out
if [ ! -e "$W/sdl/lib/libSDL3.a" ]; then
  curl -fsSL https://github.com/libsdl-org/SDL/releases/download/release-$SDL/SDL3-$SDL.tar.gz | tar xz -C "$W"
  cmake -S "$W/SDL3-$SDL" -B "$W/sdlbuild" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$W/sdl" -DCMAKE_INSTALL_LIBDIR=lib \
    -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_AUDIO=OFF -DSDL_CAMERA=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF -DSDL_HIDAPI=OFF -DSDL_GPU=OFF -DSDL_TESTS=OFF > "$W/sdl.log" || { tail -40 "$W/sdl.log"; exit 1; }
  cmake --build "$W/sdlbuild" --target install > "$W/sdl.log" || { tail -40 "$W/sdl.log"; exit 1; }
fi
export PKG_CONFIG_PATH="$W/sdl/lib/pkgconfig"
make clean
CXXFLAGS="-O3 -DNDEBUG" make -j"$(nproc)"
make -j"$(nproc)" vst3 VST3_SDK="$VST3_SDK" > "$W/vst.log" || { tail -40 "$W/vst.log"; exit 1; }
make -C vsti clean
make -C vsti -j"$(nproc)" VST3_SDK="$VST3_SDK" > "$W/vsti.log" 2>&1 || { tail -40 "$W/vsti.log"; exit 1; }
make -C vsti build/builtin_test VST3_SDK="$VST3_SDK" > /dev/null

rm -rf "$W/AppDir"
make install PREFIX=/usr DESTDIR="$W/AppDir" > /dev/null
sed 's|@BIN@|osci|' osci.desktop.in > "$W/AppDir/usr/share/applications/osci.desktop"
mkdir -p "$W/AppDir/usr/share/doc/osci" && cp LICENSE "$W/AppDir/usr/share/doc/osci/" && cp fonts/OFL.txt "$W/AppDir/usr/share/doc/osci/Nunito-LICENSE.txt"
[ -e "$W/linuxdeploy" ] || curl -fsSL -o "$W/linuxdeploy" https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$A.AppImage
chmod +x "$W/linuxdeploy"
# PipeWire's library must match the plug-ins and settings of the system it runs on, so that one stays outside.
LDAI_OUTPUT="osci-$A.AppImage" OUTPUT="osci-$A.AppImage" "$W/linuxdeploy" --appdir "$W/AppDir" --desktop-file "$W/AppDir/usr/share/applications/osci.desktop" \
  --icon-file osci.svg --exclude-library 'libpipewire*' --output appimage > "$W/deploy.log" 2>&1 || { tail -40 "$W/deploy.log"; exit 1; }
mv "osci-$A.AppImage" out/
ls "$W/AppDir/usr/lib"

rm -rf "$W/zip" && mkdir -p "$W/zip/osci" && cp -r build/osci.vst3 LICENSE "$W/zip/osci/" && cp fonts/OFL.txt "$W/zip/osci/Nunito-LICENSE.txt"
strip --strip-debug "$W"/zip/osci/osci.vst3/Contents/*/osci.so
rm -f "out/osci-vst3-linux-$A.zip"; O=$PWD/out; (cd "$W/zip" && zip -qr "$O/osci-vst3-linux-$A.zip" osci)
mkdir -p "$W/zip/osci-vsti" && cp -r vsti/build/oscivsti.vst3 "$W"/zip/osci/*.txt "$W/zip/osci/LICENSE" "$W/zip/osci-vsti/"
{ printf 'oscivsti.vst3 contains the CLAP headers:\n\n'; cat vsti/third/clap/LICENSE; printf '\nand nlohmann-json:\n\n'; cat /usr/share/doc/nlohmann-json3-dev/copyright; } > "$W/zip/osci-vsti/LIBRARIES.txt"
strip --strip-debug "$W"/zip/osci-vsti/oscivsti.vst3/Contents/*/oscivsti.so
rm -f "out/osci-vsti-linux-$A.zip"; (cd "$W/zip" && zip -qr "$O/osci-vsti-linux-$A.zip" osci-vsti)

# Try all, on a software OpenGL.
export LIBGL_ALWAYS_SOFTWARE=1 HOME="$W" XDG_CONFIG_HOME="$W/cfg" XDG_RUNTIME_DIR="$W"
"out/osci-$A.AppImage" --fresh --pattern 1 --size 1000x660 --shot "out/shot-linux-$A.png"
S=$VST3_SDK
g++ -std=c++20 -O1 -w -DRELEASE=1 -I"$S" -o "$W/host_test" port/host_test.cpp "$S"/public.sdk/source/common/memorystream.cpp \
  "$S"/pluginterfaces/base/coreiids.cpp "$S"/pluginterfaces/base/funknown.cpp "$S"/public.sdk/source/vst/vstinitiids.cpp "$S"/public.sdk/source/common/commoniids.cpp -lX11 -ldl -pthread
xvfb-run -a -s "-screen 0 1280x800x24" "$W/host_test" "$W/zip/osci/osci.vst3/Contents/$A-linux/osci.so"
vsti/build/builtin_test
xvfb-run -a -s "-screen 0 1280x800x24" "$W/host_test" "$W/zip/osci-vsti/oscivsti.vst3/Contents/$A-linux/oscivsti.so"
rc=0; timeout 8 xvfb-run -a -s "-screen 0 1280x800x24" "out/osci-$A.AppImage" --fresh --pattern 1 || rc=$?
[ $rc = 124 ] && echo "ok    the application's window stays up" || { echo "FAIL  the application's window ($rc)"; exit 1; }
