#!/bin/sh
# The licences of everything linked into the builds. $1: installed vcpkg packages, $2: VST3 SDK
echo "osci is free software under the GNU General Public License, version 3 (see LICENSE.txt)."
echo "Source and build scripts: https://github.com/ShinyUmbreonn/osci"
echo "It is built with the libraries below, which have their own licences."
for f in "$1"/share/*/copyright; do
  n=$(basename "$(dirname "$f")")
  case $n in vcpkg-*|pthread*|dirent) continue;; esac
  printf '\n\n==================== %s ====================\n\n' "$n"
  cat "$f"
done
printf '\n\n==================== VST3 SDK ====================\n\n'
cat "$2/LICENSE.txt"
printf '\n\n==================== CLAP ====================\n\n'
cat "$(dirname "$0")/../vsti/third/clap/LICENSE"
printf '\n\n==================== stb_image ====================\n\n'
sed -n '/^ALTERNATIVE A/,/^\*\//p' "$(dirname "$0")/../third/stb_image.h" | sed '$d'
printf '\n\n==================== cgltf ====================\n\n'
sed -n '/^\/\* cgltf is distributed/,/\*\//p' "$(dirname "$0")/../third/cgltf.h"
printf '\n\n==================== Nunito, the font ====================\n\n'
cat "$(dirname "$0")/../fonts/OFL.txt"
