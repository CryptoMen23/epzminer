#!/usr/bin/env bash
# EPZminer - integration HiveOS : lance le mineur avec la configuration generee
# par h-config.sh (un argument par ligne dans $CUSTOM_CONFIG_FILENAME).
# Le journal est copie dans ${CUSTOM_LOG_BASENAME}.log (lu par h-stats.sh et
# par la commande "miner log" de HiveOS).

EPZ_HIVE_DIR="$(cd "$(dirname "$(readlink -f "$0" 2>/dev/null || echo "$0")")" 2>/dev/null && pwd)"
cd "$EPZ_HIVE_DIR" || exit 1

# shellcheck disable=SC1091
. ./h-manifest.conf 2>/dev/null || true

LOG_BASE="${CUSTOM_LOG_BASENAME:-/var/log/miner/epzminer/epzminer}"
LOG="${LOG_BASE}.log"
CONF="${CUSTOM_CONFIG_FILENAME:-$EPZ_HIVE_DIR/epzminer.conf}"

mkdir -p "$(dirname "$LOG_BASE")" 2>/dev/null || true

# Configuration absente (lancement manuel hors HiveOS) : la regenerer depuis la
# flight sheet (/hive-config/rig.conf + wallet.conf).
if [[ ! -s $CONF ]]; then
    (
        set -a
        [[ -r ${RIG_CONF:-/hive-config/rig.conf} ]] && . "${RIG_CONF:-/hive-config/rig.conf}"
        [[ -r ${WALLET_CONF:-/hive-config/wallet.conf} ]] && . "${WALLET_CONF:-/hive-config/wallet.conf}"
        set +a
        CUSTOM_CONFIG_FILENAME="$CONF" bash "$EPZ_HIVE_DIR/h-config.sh"
    ) >> "$LOG" 2>&1 || true
fi

if [[ ! -s $CONF ]]; then
    echo "EPZminer : configuration absente ($CONF) : renseigner la flight sheet HiveOS (Pool URL, Wallet)." | tee -a "$LOG"
    sleep 3
    exit 1
fi

# Un argument par ligne : lecture sans eval ni source (les valeurs de la flight
# sheet ne sont jamais executees comme du shell).
ARGS=()
while IFS= read -r line || [[ -n $line ]]; do
    [[ -n $line ]] && ARGS+=("$line")
done < "$CONF"

if (( ${#ARGS[@]} == 0 )); then
    echo "EPZminer : configuration vide ($CONF)." | tee -a "$LOG"
    sleep 3
    exit 1
fi

export LD_LIBRARY_PATH="$EPZ_HIVE_DIR:${LD_LIBRARY_PATH:-}"

echo "[$(date '+%F %T')] EPZminer ${CUSTOM_VERSION:-} : lancement du mineur" | tee -a "$LOG"
./epzminer "${ARGS[@]}" 2>&1 | tee -a "$LOG"
exit "${PIPESTATUS[0]}"
