#!/usr/bin/env bash
# Construit les deux bibliotheques RandomX pour Windows x64 (MinGW-w64) :
#   build/win64/libepzminer_rxepic.dll  Epic Cash rx/epic (RandomX v1.2.1 + config Epic Cash)
#   build/win64/libepzminer_rxzmr.dll   Zecnero rx/zecnero2 (RandomX v2.0.1 + sel ZecneroRX\x01)
# Les bibliotheques sont liees statiquement a la runtime GCC (aucune DLL tierce requise).
#
# Usage : scripts/build_randomx_windows.sh
# Variables : MINGW_CXX, MINGW_CC, MINGW_PATH (dossier bin du toolchain, optionnel)
set -euo pipefail

cd "$(dirname "$(readlink -f "$0")")/.."
ROOT=$(pwd)
RX_V1_SRC="$ROOT/third_party/randomx-v1/src"
RX_V2_SRC="$ROOT/third_party/randomx-v2/src"
EPIC_OVR="$ROOT/third_party/overrides/epic"
THP_OVR="$ROOT/third_party/overrides/thp"
BUILD="$ROOT/build/win64"

if [[ -n ${MINGW_PATH:-} ]]; then
	export PATH="$MINGW_PATH:$PATH"
fi
CXX=${MINGW_CXX:-x86_64-w64-mingw32-g++}
CC=${MINGW_CC:-x86_64-w64-mingw32-gcc}
command -v "$CXX" >/dev/null 2>&1 || {
	echo "toolchain MinGW-w64 introuvable ($CXX)." >&2
	echo "Installer g++-mingw-w64-x86-64-posix ou definer MINGW_PATH / MINGW_CXX / MINGW_CC." >&2
	exit 1
}

CXX_SOURCES=(
  aes_hash.cpp argon2_ref.c argon2_ssse3.c argon2_avx2.c bytecode_machine.cpp
  cpu.cpp dataset.cpp soft_aes.cpp virtual_memory.c vm_interpreted.cpp
  allocator.cpp assembly_generator_x86.cpp instruction.cpp randomx.cpp
  superscalar.cpp vm_compiled.cpp vm_interpreted_light.cpp argon2_core.c
  blake2_generator.cpp instructions_portable.cpp reciprocal.c
  virtual_machine.cpp vm_compiled_light.cpp blake2/blake2b.c
  jit_compiler_x86.cpp
)

build_variant() {
  local name=$1 out=$2 src_root=$3 overlay=$4
  local dir="$BUILD/rx-$name"
  rm -rf "$dir"
  mkdir -p "$dir/src" "$dir/obj" "$BUILD"
  cp -a "$src_root/." "$dir/src/"
  if [[ -n $overlay ]]; then
    cp "$overlay/configuration.h" "$dir/src/configuration.h"
    cp "$overlay/aes_hash.cpp" "$dir/src/aes_hash.cpp"
  fi
  # Patch local commun aux deux moteurs : sous Linux, pages transparentes ; sous
  # Windows le fichier garde le comportement d'origine (VirtualAlloc).
  cp "$THP_OVR/allocator.cpp" "$dir/src/allocator.cpp"

  local objlist=()
  local src obj
  for src in "${CXX_SOURCES[@]}"; do
    obj="$dir/obj/${src//\//_}.o"
    case "$src" in
      *.c)
        local extra=()
        [[ $src == argon2_ssse3.c ]] && extra+=(-mssse3)
        [[ $src == argon2_avx2.c ]] && extra+=(-mavx2)
        "$CC" -O3 -DNDEBUG -pthread -I"$dir/src" "${extra[@]}" -c "$dir/src/$src" -o "$obj"
        ;;
      *)
        "$CXX" -O3 -DNDEBUG -std=c++17 -maes -pthread -I"$dir/src" \
          -DRANDOMX_EXPORT='__declspec(dllexport)' -c "$dir/src/$src" -o "$obj"
        ;;
    esac
    objlist+=("$obj")
  done

  # Trampolines JIT (assembleur preprocesse, comme sous Linux). Le fichier .S gere
  # deja l'ABI Windows (WINABI) et la convention de nommage PE.
  obj="$dir/obj/jit_compiler_x86_static.S.o"
  "$CC" -O3 -DNDEBUG -c -x assembler-with-cpp "$dir/src/jit_compiler_x86_static.S" -o "$obj"
  objlist+=("$obj")

  "$CXX" -shared -static -static-libgcc -static-libstdc++ -o "$BUILD/$out" "${objlist[@]}"
  echo "construit $BUILD/$out"
}

build_variant rxepic libepzminer_rxepic.dll "$RX_V1_SRC" "$EPIC_OVR"
build_variant rxzmr  libepzminer_rxzmr.dll  "$RX_V2_SRC" ""
