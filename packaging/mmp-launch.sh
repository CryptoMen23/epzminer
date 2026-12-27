#!/usr/bin/env bash
# Lancement de EPZminer pour mmpOS (certaines versions appellent mmp-launch.sh).
# EPZminer comprend nativement les deux styles d'arguments (mmpOS et XMRig).
cd "$(dirname "$(readlink -f "$0")")" || exit 1
exec ./epzminer "$@"
