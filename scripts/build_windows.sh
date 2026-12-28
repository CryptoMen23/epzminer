#!/usr/bin/env bash
# Construit EPZminer pour Windows x64 (MinGW-w64) dans build/win64/ :
#   build/win64/epzminer.exe
#   build/win64/libepzminer_rxepic.dll
#   build/win64/libepzminer_rxzmr.dll
# Le binaire est lie statiquement a la runtime GCC/winpthreads : seules les DLL
# systeme (KERNEL32, msvcrt, WS2_32) sont requises. OpenSSL (TLS) est charge
# dynamiquement s'il est present (DLL libssl/libcrypto a cote de l'exe).
#
# Usage : scripts/build_windows.sh [--rebuild-rx]
# Variables : MINGW_PATH (dossier bin du toolchain), MINGW_CXX, MINGW_CC
set -euo pipefail

cd "$(dirname "$(readlink -f "$0")")/.."
ROOT=$(pwd)
BUILD="$ROOT/build/win64"
OBJ="$BUILD/obj"
VERSION=$(sed -n 's/^#define EPZMINER_VERSION "\(.*\)"/\1/p' src/version.h)
[[ -n $VERSION ]] || { echo "version introuvable dans src/version.h" >&2; exit 1; }

if [[ -n ${MINGW_PATH:-} ]]; then
	export PATH="$MINGW_PATH:$PATH"
fi
CXX=${MINGW_CXX:-x86_64-w64-mingw32-g++}
CC=${MINGW_CC:-x86_64-w64-mingw32-gcc}
if ! command -v "$CXX" >/dev/null 2>&1 || ! command -v "$CC" >/dev/null 2>&1; then
	echo "toolchain MinGW-w64 introuvable ($CXX / $CC)." >&2
	echo "Installer par exemple : sudo apt install g++-mingw-w64-x86-64-posix" >&2
	echo "ou definir MINGW_PATH=/chemin/vers/mingw/bin (ou MINGW_CXX / MINGW_CC)." >&2
	exit 1
fi

SRC=(
  src/util.cpp src/json.cpp src/log.cpp src/msr.cpp src/rx.cpp src/net.cpp src/core.cpp
  src/donate.cpp src/stratum.cpp src/protocol.cpp src/api.cpp src/cli.cpp src/topology.cpp
  src/platform_win.cpp src/main.cpp
)

mkdir -p "$BUILD"
rm -rf "$OBJ"
mkdir -p "$OBJ"

echo "compilation epzminer.exe ($("$CXX" -dumpversion))..."
for src in "${SRC[@]}"; do
	obj="$OBJ/$(basename "${src%.cpp}").o"
	"$CXX" -O3 -DNDEBUG -std=c++17 -Wall -Wextra -pthread -c "$src" -o "$obj"
done

"$CXX" -O3 -static -o "$BUILD/epzminer.exe" "$OBJ"/*.o -lws2_32
echo "construit $BUILD/epzminer.exe"

NEED_RX=0
if [[ ! -f $BUILD/libepzminer_rxepic.dll || ! -f $BUILD/libepzminer_rxzmr.dll ]]; then
	NEED_RX=1
elif [[ -n "$(find third_party/randomx-v1/src third_party/randomx-v2/src third_party/overrides \
	scripts/build_randomx_windows.sh -newer "$BUILD/libepzminer_rxzmr.dll" -print -quit 2>/dev/null)" ]]; then
	NEED_RX=1
fi
if [[ ${1:-} == --rebuild-rx ]]; then NEED_RX=1; fi
if [[ $NEED_RX -eq 1 ]]; then
	MINGW_PATH=${MINGW_PATH:-} MINGW_CXX="$CXX" MINGW_CC="$CC" "$ROOT/scripts/build_randomx_windows.sh"
else
	echo "bibliotheques RandomX deja a jour dans $BUILD"
fi

for f in "$BUILD/epzminer.exe" "$BUILD/libepzminer_rxepic.dll" "$BUILD/libepzminer_rxzmr.dll"; do
	[[ -f $f ]] || { echo "fichier manquant : $f" >&2; exit 1; }
done
ls -lh "$BUILD/epzminer.exe" "$BUILD"/libepzminer_rx*.dll
