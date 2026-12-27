#!/usr/bin/env bash
# EPZminer pour mmpOS : statistiques affichees sur le tableau de bord.
# mmpOS l'appelle ainsi : mmp-stats.sh DEVICE_NUM LOG_FILE
# Lit l'API HTTP locale du mineur (127.0.0.1, /1/summary), sinon retombe sur le journal.
DEVICE_NUM=${1:-}
LOG_FILE=${2:-}

cd "$(dirname "$(readlink -f "$0")")" || exit 1
. ./mmp-external.conf

api_port=$(ps -eo args= 2> /dev/null | grep -E '(^|/)epzminer( |$)' | grep -oE -- '--(http|api)-port[= ][0-9]+' | head -n 1 | grep -oE '[0-9]+$')
[[ $api_port =~ ^[0-9]+$ ]] || api_port=
summary=
if [[ -n $api_port ]]; then
	summary=$(curl -s --connect-timeout 2 --max-time 4 --noproxy '*' "http://127.0.0.1:${api_port}/1/summary")
fi

hash=0 ac=0 rj=0 ver=${EXTERNAL_VERSION:-}
if [[ -n $summary ]] && jq -e '.hashrate.total' <<< "$summary" > /dev/null 2>&1; then
	hash=$(jq -r '(.hashrate.total[0] // .hashrate.total[1] // .hashrate.total[2] // 0)' <<< "$summary")
	ac=$(jq -r '(.results.shares_good // 0)' <<< "$summary")
	rj=$(jq -r '((.results.shares_total // 0) - (.results.shares_good // 0))' <<< "$summary")
	ver=$(jq -r --arg v "$ver" '(.version // $v)' <<< "$summary")
elif [[ -n $LOG_FILE && -r $LOG_FILE ]]; then
	# Repli journal : lignes « speed 10s/60s/15m ... » et « accepted (a/r) diff ... »
	tail_log=$(tail -n 400 "$LOG_FILE" 2> /dev/null | sed 's/\x1b\[[0-9;]*m//g')
	speed=$(grep -E 'speed 10s/60s/15m' <<< "$tail_log" | tail -n 1)
	if [[ -n $speed ]]; then
		hash=$(awk '{for (i = 1; i <= NF; i++) if ($i == "10s/60s/15m") {
			u = $(i + 4); m = (u == "kH/s") ? 1e3 : (u == "MH/s") ? 1e6 : (u == "GH/s") ? 1e9 : 1
			for (j = i + 1; j <= i + 3; j++) if ($j ~ /^[0-9.]+$/) { printf "%.1f", $j * m; exit }
			print 0; exit }}' <<< "$speed")
	fi
	shares=$(grep -oE 'accepted \([0-9]+/[0-9]+\)' <<< "$tail_log" | tail -n 1 | grep -oE '[0-9]+/[0-9]+')
	if [[ -n $shares ]]; then
		ac=${shares%/*} rj=${shares#*/}
	fi
fi
[[ $hash =~ ^[0-9]+(\.[0-9]+)?$ ]] || hash=0
[[ $ac =~ ^[0-9]+$ ]] || ac=0
[[ $rj =~ ^[0-9]+$ ]] || rj=0

jq -nc --argjson hash "${hash:-0}" --arg ac "$ac" --arg rj "$rj" \
	--arg name "${EXTERNAL_NAME:-epzminer}" --arg ver "$ver" \
	'{busid: ["cpu"], hash: [$hash], units: "hs", air: [$ac, "0", $rj], miner_name: $name, miner_version: $ver}'
