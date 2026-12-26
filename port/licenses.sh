#!/bin/sh
# The licences of everything linked into the builds. $1: installed vcpkg packages, $2: VST3 SDK
echo "osci is built with the libraries below. Its source and build scripts, with which you can"
echo "rebuild it against changed versions of them: https://github.com/ShinyUmbreonn/osci"
for f in "$1"/share/*/copyright; do
  n=$(basename "$(dirname "$f")")
  case $n in vcpkg-*|pthread*|dirent) continue;; esac
  printf '\n\n==================== %s ====================\n\n' "$n"
  cat "$f"
done
printf '\n\n==================== VST3 SDK ====================\n\n'
cat "$2/LICENSE.txt"
