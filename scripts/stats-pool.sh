#!/usr/bin/env bash
# Affiche l'activite des portefeuilles de frais EPZminer sur les pools :
#   - Zecnero   : pool.zecnero.org (API /api/miner/<adresse>)
#   - Epic Cash : epic.iniaku.my.id (dashboard /wallet?account=<portefeuille>)
#
# Les portefeuilles de frais du projet sont les memes que ceux de l'utilisateur :
# le client de frais EPZminer se connecte avec le portefeuille seul (sans nom de
# worker), il apparait donc sur les pools sous le worker "default". Les autres
# workers sont les rigs de l'utilisateur. Un utilisateur ne declenche sa premiere
# fenetre de frais qu'apres ~99 min de minage (fenetre de 60 s, 1 % par defaut).
# Les frais mines sur un AUTRE pool que ceux-ci n'apparaissent pas ici (ils sont
# payes sur le meme portefeuille par l'autre pool).
#
# Usage : scripts/stats-pool.sh [portefeuille_epic] [portefeuille_zmr]
# Variables : EPZ_EPIC_WALLET, EPZ_ZMR_WALLET, EPZ_EPIC_POOL_URL, EPZ_ZMR_POOL_URL
set -uo pipefail

EPIC_POOL="${EPZ_EPIC_POOL_URL:-https://epic.iniaku.my.id}"
ZMR_POOL="${EPZ_ZMR_POOL_URL:-https://pool.zecnero.org}"
EPIC_WALLET="${1:-${EPZ_EPIC_WALLET:-esZPrcqMTYSzbNiWZBX6y5jtLChE4Au8kUmiphgFi398UbP81Lym@epicbox.stackwallet.com}}"
ZMR_WALLET="${2:-${EPZ_ZMR_WALLET:-nu1znk0r67cdn6av35nnn5nefftcama2dtexmexcr8e8nfuvlq72rrjg8vs83mml9smfyxq04kxyagm02d0859d74c5hput4643uys4u9d7}}"

command -v python3 >/dev/null 2>&1 || { echo "python3 requis pour make stats-pool" >&2; exit 1; }
command -v curl >/dev/null 2>&1 || { echo "curl requis pour make stats-pool" >&2; exit 1; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# Recuperation ; les erreurs sont signalees par la partie Python.
if ! curl -fsS --connect-timeout 5 --max-time 20 -G "$EPIC_POOL/wallet" \
	--data-urlencode "account=$EPIC_WALLET" -o "$TMP/epic.html" 2>"$TMP/epic.err"; then
	: > "$TMP/epic.html"
fi
if ! curl -fsS --connect-timeout 5 --max-time 20 "$ZMR_POOL/api/miner/$ZMR_WALLET" \
	-o "$TMP/zmr.json" 2>"$TMP/zmr.err"; then
	: > "$TMP/zmr.json"
fi

python3 - "$TMP/epic.html" "$TMP/zmr.json" "$EPIC_WALLET" "$ZMR_WALLET" "$EPIC_POOL" "$ZMR_POOL" <<'PY'
import html
import json
import re
import sys
import time

epic_path, zmr_path, epic_wallet, zmr_wallet, epic_pool, zmr_pool = sys.argv[1:7]


def short(w, head=20, tail=8):
    if len(w) <= head + tail + 3:
        return w
    return w[:head] + "..." + w[-tail:]


def fmt_hash(h):
    try:
        h = float(h or 0)
    except (TypeError, ValueError):
        h = 0.0
    if h >= 1e9:
        return "%.2f GH/s" % (h / 1e9)
    if h >= 1e6:
        return "%.2f MH/s" % (h / 1e6)
    if h >= 1e3:
        return "%.2f kH/s" % (h / 1e3)
    return "%.1f H/s" % h


def fmt_age_sec(sec):
    try:
        sec = int(max(0.0, float(sec)))
    except (TypeError, ValueError):
        return "?"
    if sec < 60:
        return "il y a %d s" % sec
    if sec < 3600:
        return "il y a %d min" % (sec // 60)
    if sec < 86400:
        return "il y a %d h %02d" % (sec // 3600, (sec % 3600) // 60)
    return "il y a %d j" % (sec // 86400)


def fmt_age_ts(ts):
    try:
        return fmt_age_sec(time.time() - float(ts))
    except (TypeError, ValueError):
        return "?"


def fmt_coin(v, digits=6):
    try:
        return ("%." + str(digits) + "f") % float(v)
    except (TypeError, ValueError):
        return "?"


def is_default(name):
    n = (name or "").strip().lower()
    return n in ("default", "", "-", "none", "worker")


print("=== Portefeuilles de frais EPZminer sur les pools ===")

# ------------------------------------------------------------------ Zecnero
print()
print("--- Zecnero (rx/zecnero2) : %s ---" % zmr_pool)
print("Portefeuille : %s" % short(zmr_wallet, 24, 8))
zmr = None
try:
    raw = open(zmr_path, encoding="utf-8", errors="ignore").read().strip()
    if raw:
        zmr = json.loads(raw)
except Exception:
    zmr = None

if not zmr or "miner" not in zmr:
    print("  Stats indisponibles (pool injoignable ou reponse inattendue).")
else:
    m = zmr.get("miner") or {}
    scale = 1e8
    print("Hashrate 10 min : %s   |   1 h : %s" % (fmt_hash(m.get("hashrate")), fmt_hash(m.get("hashrate_1h"))))
    print("Solde : %s ZMR   |   immature : %s ZMR   |   en cours : %s ZMR   |   confirmes : %s ZMR" % (
        fmt_coin((m.get("balance") or 0) / scale),
        fmt_coin((m.get("immature") or 0) / scale),
        fmt_coin((m.get("in_flight") or 0) / scale),
        fmt_coin((m.get("confirming") or 0) / scale)))
    print("Total paye : %s ZMR   |   blocs trouves : %s" % (
        fmt_coin((m.get("paid") or 0) / scale), m.get("blocks_found", 0)))
    payments = m.get("payments") or []
    if payments:
        p = payments[0]
        print("Dernier paiement : %s ZMR (%s, %s conf., %s)" % (
            fmt_coin((p.get("amount") or 0) / scale), p.get("status", "?"),
            p.get("confirmations", 0), fmt_age_ts(p.get("time"))))

    workers = m.get("workers") or []
    connected = zmr.get("connected") or []
    print("Workers (%d avec partage sur 1 h, %d connecte(s)) :" % (len(workers), len(connected)))
    print("  %-14s %11s %11s %9s   %s" % ("nom", "hashrate", "1 h", "parts 1h", "dernier partage"))
    found_default = False
    for w in workers:
        name = str(w.get("name") or "")
        mark = ""
        if is_default(name):
            found_default = True
            mark = "   <-- frais EPZminer"
        print("  %-14s %11s %11s %9s   %s%s" % (
            name[:14], fmt_hash(w.get("hashrate")), fmt_hash(w.get("hashrate_1h")),
            w.get("shares_1h", 0), fmt_age_ts(w.get("last_share")), mark))
    if not found_default:
        print("  worker 'default' (frais EPZminer) : aucun partage sur la derniere heure")
    else:
        dconn = any(is_default(c.get("worker")) for c in connected)
        if not dconn:
            print("  (worker 'default' pas connecte a l'instant : pas de fenetre de frais en cours)")

# --------------------------------------------------------------- Epic Cash
print()
print("--- Epic Cash (rx/epic) : %s ---" % epic_pool)
print("Portefeuille : %s" % short(epic_wallet, 24, 18))
try:
    page = open(epic_path, encoding="utf-8", errors="ignore").read()
except Exception:
    page = ""

if not page:
    print("  Stats indisponibles (pool injoignable).")
else:
    text = re.sub(r"\s+", " ", html.unescape(re.sub(r"<[^>]+>", " ",
                  re.sub(r"<(script|style).*?</\1>", " ", page, flags=re.S | re.I))))

    def grab(pat):
        mm = re.search(pat, text)
        return mm.groups() if mm else None

    unpaid = grab(r"Unpaid Balance\s+([0-9.,]+)\s+EPIC\s+≈\s+\$([0-9.,]+)")
    paid = grab(r"Total Paid\s+([0-9.,]+)\s+EPIC\s+≈\s+\$([0-9.,]+)")
    hashr = grab(r"Current Hashrate.*?([0-9]+(?:\.[0-9]+)?)\s*(H/s|kH/s|MH/s|GH/s)")
    mined24 = grab(r"Mined\s*[·-]\s*last 24h\s+([0-9.,]+)\s+EPIC")
    avg7 = grab(r"Daily average\s*[·-]\s*7 days\s+([0-9.,]+)\s+EPIC")

    if not unpaid and not paid and not hashr:
        print("  Page du portefeuille injoignable ou format inattendu.")
    else:
        if unpaid:
            print("Solde non paye : %s EPIC (~$%s)" % (unpaid[0], unpaid[1]))
        if paid:
            print("Total paye : %s EPIC (~$%s)" % (paid[0], paid[1]))
        if hashr:
            print("Hashrate actuel : %s %s" % (hashr[0], hashr[1]))
        if mined24:
            line = "Mined 24 h : %s EPIC" % mined24[0]
            if avg7:
                line += "   |   moyenne 7 j : %s EPIC/jour" % avg7[0]
            print(line)
        workers = re.findall(
            r'data-name="([^"]+)"[^>]*?data-algo="([^"]*)"[^>]*?data-hashrate="([^"]*)"[^>]*?data-age="([^"]*)"',
            page, flags=re.S)
        print("Workers (%d) :" % len(workers))
        print("  %-14s %-8s %11s   %s" % ("nom", "algo", "hashrate", "dernier partage"))
        found_default = False
        for dname, algo, hrate, age in workers:
            mm = re.match(r"^(.*?)\s*\(([^)]*)\)$", dname)
            name = mm.group(1) if mm else dname
            mark = ""
            if is_default(name):
                found_default = True
                mark = "   <-- frais EPZminer"
            print("  %-14s %-8s %11s   %s%s" % (
                name[:14], algo[:8], fmt_hash(hrate), fmt_age_sec(age), mark))
        if not found_default:
            print("  worker 'default' (frais EPZminer) : aucun pour l'instant")

print()
print("Rappel : le client de frais EPZminer se connecte avec le portefeuille seul (sans nom")
print("de worker) : il apparait comme worker 'default' (les autres workers sont les rigs).")
print("Fenetres de frais : 60 s apres ~99 min de minage utilisateur (1 % par defaut).")
PY
