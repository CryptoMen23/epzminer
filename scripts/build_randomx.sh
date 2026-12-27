#!/usr/bin/env bash
# Build the two RandomX proof-of-work libraries used by epzminer:
#   libepzminer_rxepic.so  Epic Cash rx/epic (RandomX v1.2.1 + config Epic Cash)
#   libepzminer_rxzmr.so   Zecnero rx/zecnero2 (RandomX v2.0.1 + sel ZecneroRX\x01)
# The RandomX libraries are the official proof-of-work implementations (BSD-3),
# not a miner. epzminer's own code (stratum, scheduler, API, stats) is in src/.
set -euo pipefail

cd "$(dirname "$(readlink -f "$0")")/.."
ROOT=$(pwd)
RX_V1_SRC="$ROOT/third_party/randomx-v1/src"
RX_V2_SRC="$ROOT/third_party/randomx-v2/src"
EPIC_OVR="$ROOT/third_party/overrides/epic"
THP_OVR="$ROOT/third_party/overrides/thp"
BUILD="$ROOT/build"

CXX=${CXX:-g++}
CC=${CC:-gcc}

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
  mkdir -p "$dir/src" "$dir/obj"
  cp -a "$src_root/." "$dir/src/"
  if [[ -n $overlay ]]; then
    cp "$overlay/configuration.h" "$dir/src/configuration.h"
    cp "$overlay/aes_hash.cpp" "$dir/src/aes_hash.cpp"
  fi
  # Patch local commun aux deux moteurs : allocations >= 2 Mo en pages transparentes.
  cp "$THP_OVR/allocator.cpp" "$dir/src/allocator.cpp"

  local objlist=()
  local src obj
  for src in "${CXX_SOURCES[@]}"; do
    case "$src" in
      *.c)
        obj="$dir/obj/${src//\//_}.o"
        local extra=()
        [[ $src == argon2_ssse3.c ]] && extra+=(-mssse3)
        [[ $src == argon2_avx2.c ]] && extra+=(-mavx2)
        "$CC" -O3 -DNDEBUG -fPIC -pthread -I"$dir/src" "${extra[@]}" -c "$dir/src/$src" -o "$obj"
        ;;
      *)
        obj="$dir/obj/${src//\//_}.o"
        "$CXX" -O3 -DNDEBUG -std=c++17 -fPIC -maes -pthread -I"$dir/src" -c "$dir/src/$src" -o "$obj"
        ;;
    esac
    objlist+=("$obj")
  done

  # JIT trampolines (preprocessed asm, compiled as C like upstream CMake does).
  # Le fichier .S d'origine n'a pas de section .note.GNU-stack : sans -Wa,--noexecstack
  # le linker marque la bibliotheque comme exigeant une pile executable, ce que
  # dlopen refuse sur certains noyaux/containers ("cannot enable executable stack").
  # RandomX n'execute pas de code sur la pile (son JIT utilise des pages mmap PROT_EXEC).
  obj="$dir/obj/jit_compiler_x86_static.S.o"
  "$CC" -O3 -DNDEBUG -fPIC -Wa,--noexecstack -c -x assembler-with-cpp "$dir/src/jit_compiler_x86_static.S" -o "$obj"
  objlist+=("$obj")

  "$CXX" -shared -pthread -Wl,-z,noexecstack -Wl,-Bsymbolic -Wl,-soname,"$out" -o "$BUILD/$out" "${objlist[@]}"
  echo "built $BUILD/$out"
}

build_variant rxepic libepzminer_rxepic.so "$RX_V1_SRC" "$EPIC_OVR"
build_variant rxzmr  libepzminer_rxzmr.so  "$RX_V2_SRC" ""
