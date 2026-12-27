#!/usr/bin/env bash
# EPZminer - integration HiveOS : genere la configuration ($CUSTOM_CONFIG_FILENAME)
# a partir de la flight sheet du mineur personnalise.
#
# Nommage HiveOS : l'archive s'appelle epzminer-<version>-hiveos.tar.gz. HiveOS en
# deduit le nom du mineur (epzminer-<version>, prefixe avant le dernier "-") et sa
# version ("hiveos") ; l'archive contient donc un dossier epzminer-<version>/ et
# CUSTOM_CONFIG_FILENAME pointe vers /hive/miners/custom/epzminer-<version>/.
#
# Ce script est SOURCE par HiveOS : pas de "set -e", pas de "exit" quand il est
# source, et toutes les variables de travail restent locales a une fonction.
#
# Champs de la flight sheet HiveOS :
#   Pool URL                   -> CUSTOM_URL         -> -o <url>
#   Wallet and worker template -> CUSTOM_TEMPLATE    -> -u <portefeuille>
#   Pass                       -> CUSTOM_PASS        -> -p <pass> (defaut : x)
#   Extra config arguments     -> CUSTOM_USER_CONFIG -> ajoutes tels quels
#
# L'algorithme (-a rx/epic ou rx/zecnero2) est deduit du portefeuille / de l'URL
# (nu1... ou zecnero -> rx/zecnero2 ; es.../@epicbox/epic -> rx/epic), ou force
# par CUSTOM_ALGO ou par un -a/--algo place avant tout -o dans les arguments
# supplementaires. Sans algorithme detectable, EPZminer deduit lui-meme.
#
# %WORKER_NAME% est remplace par le nom du worker HiveOS dans le portefeuille et
# dans les arguments supplementaires (utile pour un deuxieme pool EPIC + Zecnero).
#
# Un deuxieme pool se declare dans "Extra config arguments", par exemple :
#   -o stratum.zecnero.org:3333 -a rx/zecnero2 -u nu1...%WORKER_NAME% -p x -t 16
# Un port d'API locale est ajoute par defaut (--api-port 4444) pour les
# statistiques HiveOS ; ajouter --api-port N dans les arguments pour le changer
# (ou --api-port 0 pour desactiver l'API : les statistiques lisent alors le journal).

epz_hive_config_gen() {
    local self_dir conf url template pass extra custom_algo worker
    local algo extra_algo any_algo seen_pool has_api token val low
    local line
    local -a args=() toks=() part=()
    local n i

    self_dir="$(cd "$(dirname "${BASH_SOURCE[0]:-$0}")" 2>/dev/null && pwd)"

    conf="${CUSTOM_CONFIG_FILENAME:-}"
    if [[ -z $conf && -n $self_dir && -f "$self_dir/h-manifest.conf" ]]; then
        conf="$(sed -n 's/^[[:space:]]*CUSTOM_CONFIG_FILENAME=//p' "$self_dir/h-manifest.conf" | tail -n 1 | tr -d "\"'")"
    fi
    [[ -n $conf ]] || conf="${self_dir:-/hive/miners/custom/epzminer-1.0.2}/epzminer.conf"

    url="${CUSTOM_URL:-}"
    template="${CUSTOM_TEMPLATE:-}"
    pass="${CUSTOM_PASS:-}"
    extra="${CUSTOM_USER_CONFIG:-}"
    custom_algo="${CUSTOM_ALGO:-}"

    # %WORKER_NAME% : developpe par HiveOS dans certains cas seulement.
    if [[ $template == *%WORKER_NAME%* || $extra == *%WORKER_NAME%* ]]; then
        worker="${WORKER_NAME:-}"
        [[ -n $worker ]] || worker="$(hostname -s 2>/dev/null || hostname 2>/dev/null || echo hive)"
        template="${template//%WORKER_NAME%/$worker}"
        extra="${extra//%WORKER_NAME%/$worker}"
    fi

    [[ -n $pass ]] || pass="x"

    # Decoupage des arguments supplementaires en jetons (sans expansion de motifs).
    toks=()
    while IFS= read -r line || [[ -n $line ]]; do
        part=()
        read -r -a part <<< "$line" || true
        if (( ${#part[@]} )); then
            toks+=("${part[@]}")
        fi
    done <<< "$extra"

    # Analyse : algorithme du pool principal (avant tout -o) et presence d'un port d'API.
    any_algo=""
    extra_algo=""
    seen_pool=0
    has_api=0
    n=${#toks[@]}
    i=0
    while (( i < n )); do
        token="${toks[$i]}"
        case $token in
            -o|--url|--pool)
                seen_pool=1
                ;;
            --url=*|--pool=*)
                seen_pool=1
                ;;
            --coin)
                i=$((i + 1))
                ;;
            --coin=*)
                ;;
            -a|--algo|--algorithm)
                if (( i + 1 < n )); then
                    val="${toks[$((i + 1))]}"
                    [[ -z $any_algo ]] && any_algo="$val"
                    if (( seen_pool == 0 )) && [[ -z $extra_algo ]]; then
                        extra_algo="$val"
                    fi
                    i=$((i + 1))
                fi
                ;;
            --algo=*|--algorithm=*)
                val="${token#*=}"
                [[ -z $any_algo ]] && any_algo="$val"
                if (( seen_pool == 0 )) && [[ -z $extra_algo ]]; then
                    extra_algo="$val"
                fi
                ;;
            --api-port|--http-port)
                has_api=1
                i=$((i + 1))
                ;;
            --api-port=*|--http-port=*)
                has_api=1
                ;;
            --api-enable|--http-enable|--http-enabled)
                has_api=1
                ;;
        esac
        i=$((i + 1))
    done

    # Algorithme : -a des arguments supplementaires, puis CUSTOM_ALGO, puis deduction.
    algo=""
    if [[ -n $extra_algo ]]; then
        low="${extra_algo,,}"
        case $low in
            rx/epic|rx/epiccash|epic|epiccash) algo="rx/epic" ;;
            rx/zecnero2|randomx/zecnero2|rx/zmr2|zecnero2|zecnero|zmr) algo="rx/zecnero2" ;;
        esac
    fi
    if [[ -z $algo && -n $custom_algo ]]; then
        low="${custom_algo,,}"
        case $low in
            *epic*) algo="rx/epic" ;;
            *zec*|*zmr*) algo="rx/zecnero2" ;;
        esac
    fi
    if [[ -z $algo ]]; then
        local lwal="${template,,}" lurl="${url,,}"
        if [[ $lwal == nu1* || $lwal == nutest1* || $lwal == *zecnero* || $lurl == *zecnero* ]]; then
            algo="rx/zecnero2"
        elif [[ $lwal == *epic* || $lwal == es* || $lurl == *epic* ]]; then
            algo="rx/epic"
        fi
    fi

    # Assemblage des arguments (un argument par ligne dans le fichier de config).
    args=()
    if [[ -n $url ]]; then
        args+=(-o "$url")
        [[ -n $algo ]] && args+=(-a "$algo")
        [[ -n $template ]] && args+=(-u "$template")
        args+=(-p "$pass")
    else
        # Pas de pool dans la flight sheet : le portefeuille devient la valeur par
        # defaut et le ou les pools doivent etre donnes dans les arguments.
        [[ -n $template ]] && args+=(-u "$template")
        [[ -n $pass ]] && args+=(-p "$pass")
        [[ -n $algo ]] && args+=(-a "$algo")
    fi

    # API locale : necessaire aux statistiques HiveOS (h-stats.sh lit /1/summary).
    if (( has_api == 0 )); then
        args+=(--api-port 4444)
    fi

    if (( n )); then
        args+=("${toks[@]}")
    fi

    mkdir -p "$(dirname "$conf")" 2>/dev/null || true
    if (( ${#args[@]} )); then
        if ! printf '%s\n' "${args[@]}" > "$conf" 2>/dev/null; then
            echo "EPZminer : impossible d'ecrire la configuration $conf" >&2
            return 1
        fi
    else
        if ! : > "$conf" 2>/dev/null; then
            echo "EPZminer : impossible d'ecrire la configuration $conf" >&2
            return 1
        fi
    fi

    echo "EPZminer ${CUSTOM_VERSION:-} : configuration ecrite dans $conf"
    echo "  ./epzminer ${args[*]}"
    return 0
}

epz_hive_config_gen
EPZ_HIVE_RC=$?
unset -f epz_hive_config_gen 2>/dev/null || true
if [[ ${BASH_SOURCE[0]:-$0} != "$0" ]]; then
    # Source par HiveOS : ne jamais interrompre l'agent.
    unset EPZ_HIVE_RC
    return 0
fi
exit "$EPZ_HIVE_RC"
