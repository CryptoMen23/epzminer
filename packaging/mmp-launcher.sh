#!/usr/bin/env bash
# Identique a mmp-launch.sh (certaines versions de mmpOS cherchent ce nom).
exec "$(dirname "$(readlink -f "$0")")/mmp-launch.sh" "$@"
