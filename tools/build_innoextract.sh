#!/bin/bash
# tools/build_innoextract.sh - baut innoextract 1.9 (zlib-Lizenz, https://constexpr.org/innoextract/) als eigenstaendiges
# arm64-Binary fuer das Kit: Boost und liblzma statisch (aus Homebrew: brew install boost xz cmake), danach haengt es nur
# noch an /usr/lib (libSystem, libc++, libiconv). Quelle fest gepinnt, sha256-geprueft.
# Ergebnis: build/innoextract/innoextract + LICENSE (wird von tools/make_kit.sh ins Kit kopiert).
# Zwei kleine Anpassungen an der Quelle (neues Boost/CMake): #include <boost/filesystem.hpp> in slice.cpp,
# cmake_minimum_required in VersionScript.cmake.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$(pwd); D=$ROOT/build/innoextract
VER=1.9
URL=https://constexpr.org/innoextract/files/innoextract-$VER.tar.gz
SHA=6344a69fc1ed847d4ed3e272e0da5998948c6b828cb7af39c6321aba6cf88126
[ -x "$D/innoextract" ] && [ "${1:-}" != rebuild ] && { echo "$D/innoextract"; exit 0; }
export MACOSX_DEPLOYMENT_TARGET=14.0
[ -n "${DEPS_TOOLS:-}" ] && export PATH="$DEPS_TOOLS:$PATH"   # cmake/ninja aus dem CI-Werkzeugordner (wie build_deps.sh)
BREW=/opt/homebrew
mkdir -p "$D"; cd "$D"
if [ ! -f src.tgz ]; then
  curl -fsSL -o src.tgz "$URL" || curl -fsSL -o src.tgz "https://github.com/dscharrer/innoextract/archive/refs/tags/$VER.tar.gz"
fi
[ "$(shasum -a 256 src.tgz | awk '{print $1}')" = "$SHA" ] || { echo "innoextract: sha256 passt nicht"; rm -f src.tgz; exit 1; }
rm -rf src build slib; mkdir src build slib
ln -s $BREW/opt/zstd/lib/libzstd.a $BREW/opt/xz/lib/liblzma.a slib/   # nur statische Fassungen: -lzstd/-llzma finden sonst die dylibs
tar -xzf src.tgz -C src --strip-components=1
grep -q 'boost/filesystem.hpp' src/src/stream/slice.cpp || sed -i '' '1i\
#include <boost/filesystem.hpp>
' src/src/stream/slice.cpp
sed -i "" -E "s/cmake_minimum_required\(VERSION [0-9.]+\)/cmake_minimum_required(VERSION 3.5...3.30)/" src/cmake/VersionScript.cmake
cmake -S src -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DUSE_STATIC_LIBS=ON -DBOOST_ROOT=$BREW/opt/boost -DBoost_NO_SYSTEM_PATHS=ON \
  -DCMAKE_PREFIX_PATH="$BREW/opt/xz;$BREW/opt/boost" -DUSE_LTO=OFF -DSET_WARNINGS=OFF -DCMAKE_BUILD_RPATH= -DCMAKE_EXE_LINKER_FLAGS="-L$D/slib" >build.log 2>&1 || { tail -30 build.log; exit 1; }
cmake --build build >build.log 2>&1 || { tail -30 build.log; exit 1; }
cp build/innoextract innoextract
strip -x innoextract 2>/dev/null || true
cp src/LICENSE LICENSE
if otool -L innoextract | tail -n +2 | grep -v '^\s*/usr/lib/\|^\s*/System/'; then echo "innoextract: haengt an fremden Bibliotheken"; exit 1; fi
codesign --force -s - innoextract
echo "$D/innoextract"; ./innoextract --version | head -1
