#!/usr/bin/env bash
# EPZminer - integration HiveOS : statistiques pour l'agent.
#
# Ce script est SOURCE par l'agent HiveOS (stdout redirige vers stderr) : il doit
# definir les variables khs (kH/s) et stats (JSON) dans le shell appelant, sans
# "exit" ni "set -e".
#
# Source principale : l'API locale du mineur (http://127.0.0.1:<port>/1/summary,
# port lu dans la ligne de commande du processus epzminer). Repli : journal
# ${CUSTOM_LOG_BASENAME}.log si l'API est desactivee ou injoignable.
# Les partages et le hashrate sont ceux de l'utilisateur (les partages de frais
# de developpement, module "frais", ne sont pas comptes).

epz_hive_stats_collect() {
    local self_dir manifest log_file ver pid pid_line args port summary
    local hs ac rj stot algo uptime temp api_ok tail_log speed shares et mtime now
    local val la t

    self_dir="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")" 2>/dev/null && pwd)"
    if [[ -z ${CUSTOM_LOG_BASENAME:-} || -z ${CUSTOM_VERSION:-} ]]; then
        manifest="$self_dir/h-manifest.conf"
        [[ -r $manifest ]] || manifest="/hive/miners/custom/epzminer-1.0.2/h-manifest.conf"
        [[ -r $manifest ]] && . "$manifest" 2>/dev/null
    fi
    log_file="${CUSTOM_LOG_BASENAME:-/var/log/miner/epzminer/epzminer}.log"
    ver="${CUSTOM_VERSION:-1.0.2}"

    hs=0
    ac=0
    rj=0
    algo="rx/epic"
    uptime=0
    temp="[]"
    api_ok=0
    pid=""
    args=""
    port=""

    # Processus du mineur (chemin .../epzminer) : PID, arguments et port d'API.
    pid_line="$(ps -eo pid=,args= 2>/dev/null | grep -E '(^|/)epzminer( |$)' | grep -v 'grep' | head -n 1)"
    if [[ -n $pid_line ]]; then
        pid="$(awk '{print $1}' <<< "$pid_line")"
        args="$(sed -E 's/^[[:space:]]*[0-9]+[[:space:]]+//' <<< "$pid_line")"
    fi
    port="$(grep -oE -- '--(api|http)-port(=|[[:space:]])[0-9]+' <<< " $args " | head -n 1 | grep -oE '[0-9]+$')"
    if [[ -z $port ]] && grep -qE -- '--(api-enable|http-enable|http-enabled)([[:space:]]|$)' <<< " $args "; then
        port=4444
    fi

    # 1) API locale du mineur.
    summary=""
    if [[ $port =~ ^[0-9]+$ ]] && (( port > 0 )) && command -v curl >/dev/null 2>&1; then
        summary="$(curl -s --connect-timeout 1 --max-time 3 --noproxy '*' "http://127.0.0.1:${port}/1/summary" 2>/dev/null)"
    fi
    if [[ -n $summary ]]; then
        if command -v jq >/dev/null 2>&1 && jq -e '.hashrate.total' <<< "$summary" >/dev/null 2>&1; then
            hs="$(jq -r '(.hashrate.total[0] // .hashrate.total[1] // .hashrate.total[2] // 0)' <<< "$summary" 2>/dev/null)"
            ac="$(jq -r '(.results.shares_good // 0)' <<< "$summary" 2>/dev/null)"
            rj="$(jq -r '((.results.shares_total // 0) - (.results.shares_good // 0))' <<< "$summary" 2>/dev/null)"
            ver="$(jq -r --arg v "$ver" '(.version // $v)' <<< "$summary" 2>/dev/null)"
            algo="$(jq -r '(.algo // "rx/epic")' <<< "$summary" 2>/dev/null)"
            uptime="$(jq -r '(.connection.uptime // 0)' <<< "$summary" 2>/dev/null)"
            api_ok=1
        elif grep -q '"hashrate"' <<< "$summary" && grep -q '"total":\[' <<< "$summary"; then
            # Repli sans jq : le JSON d'EPZminer est compact et a clefs uniques.
            hs="$(grep -oE '"total":\[[^]]*\]' <<< "$summary" | head -n 1 | sed -E 's/.*\[([0-9]+).*/\1/')"
            ac="$(grep -oE '"shares_good":[0-9]+' <<< "$summary" | head -n 1 | grep -oE '[0-9]+$')"
            stot="$(grep -oE '"shares_total":[0-9]+' <<< "$summary" | head -n 1 | grep -oE '[0-9]+$')"
            [[ $ac =~ ^[0-9]+$ ]] || ac=0
            [[ $stot =~ ^[0-9]+$ ]] || stot=0
            rj=$(( stot > ac ? stot - ac : 0 ))
            val="$(grep -oE '"version":"[^"]*"' <<< "$summary" | head -n 1 | cut -d'"' -f4)"
            [[ -n $val ]] && ver="$val"
            val="$(grep -oE '"algo":"[^"]*"' <<< "$summary" | head -n 1 | cut -d'"' -f4)"
            [[ -n $val ]] && algo="$val"
            val="$(grep -oE '"uptime":[0-9]+' <<< "$summary" | head -n 1 | grep -oE '[0-9]+$')"
            [[ -n $val ]] && uptime="$val"
            api_ok=1
        fi
    fi

    # 2) Repli : journal du mineur.
    if (( api_ok == 0 )) && [[ -r $log_file ]]; then
        tail_log="$(tail -n 400 "$log_file" 2>/dev/null | sed 's/\x1b\[[0-9;]*m//g')"
        speed="$(grep -E 'speed 10s/60s/15m' <<< "$tail_log" | tail -n 1)"
        if [[ -n $speed ]]; then
            hs="$(awk '{ for (i = 1; i <= NF; i++) if ($i == "10s/60s/15m") {
                    v = $(i + 1); u = $(i + 4);
                    m = (u == "kH/s" || u == "KH/s") ? 1000 : (u == "MH/s") ? 1e6 : (u == "GH/s") ? 1e9 : 1;
                    printf "%.0f", v * m; exit }}' <<< "$speed")"
        fi
        shares="$(grep -oE '\]  cpu +(accepted|rejected|lost) \([0-9]+/[0-9]+\)' <<< "$tail_log" | tail -n 1 | grep -oE '[0-9]+/[0-9]+')"
        if [[ -n $shares ]]; then
            ac="${shares%/*}"
            rj="${shares#*/}"
        fi
        la="$(grep -oE 'new job from .* algo rx/[a-z0-9]+' <<< "$tail_log" | tail -n 1 | grep -oE 'rx/[a-z0-9]+' | tail -n 1)"
        [[ -n $la ]] && algo="$la"
        if [[ $pid =~ ^[0-9]+$ ]]; then
            et="$(ps -o etimes= -p "$pid" 2>/dev/null | tr -d ' ')"
            [[ $et =~ ^[0-9]+$ ]] && uptime="$et"
        fi
        # Journal fige depuis plus de 2 min : le mineur ne tourne plus vraiment.
        mtime="$(stat -c %Y "$log_file" 2>/dev/null)"
        now="$(date +%s 2>/dev/null)"
        if [[ $mtime =~ ^[0-9]+$ && $now =~ ^[0-9]+$ ]] && (( now - mtime > 120 )); then
            hs=0
        fi
    fi

    # Temperature CPU (facultative) : commande HiveOS cpu-temp si disponible.
    if command -v cpu-temp >/dev/null 2>&1; then
        t="$(cpu-temp 2>/dev/null | head -n 1 | tr -d ' ')"
        if [[ $t =~ ^[0-9]+([.][0-9]+)?$ ]]; then
            temp="[$t]"
        fi
    fi

    # Nettoyage / normalisation.
    [[ $hs =~ ^[0-9]+([.][0-9]+)?$ ]] || hs=0
    [[ $ac =~ ^[0-9]+$ ]] || ac=0
    [[ $rj =~ ^[0-9]+$ ]] || rj=0
    [[ $uptime =~ ^[0-9]+$ ]] || uptime=0
    hs="$(awk -v h="$hs" 'BEGIN { printf "%.0f", h }')"
    ver="$(tr -cd 'A-Za-z0-9._+-' <<< "$ver")"
    [[ -n $ver ]] || ver="1.0.2"
    algo="$(tr -cd 'A-Za-z0-9._/-' <<< "$algo")"
    [[ -n $algo ]] || algo="rx/epic"

    # Variables lues par l'agent HiveOS : khs en kH/s, stats en JSON.
    khs="$(awk -v h="$hs" 'BEGIN { if (h <= 0) print 0; else printf "%.3f", h / 1000 }')"
    stats="$(printf '{"hs":[%s],"hs_units":"hs","temp":%s,"fan":[],"uptime":%s,"ver":"%s","ar":[%s,%s],"algo":"%s"}' \
        "$hs" "$temp" "$uptime" "$ver" "$ac" "$rj" "$algo")"
}

epz_hive_stats_collect
unset -f epz_hive_stats_collect 2>/dev/null || true
