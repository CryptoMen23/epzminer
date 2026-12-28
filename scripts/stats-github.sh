#!/usr/bin/env bash
# Affiche les statistiques GitHub du depot EPZminer :
#   - etoiles, forks, watchers
#   - telechargements de chaque fichier des releases (champ download_count de l'API)
#   - vues et clones du depot (14 derniers jours, API Traffic de GitHub)
#   - sites referents et pages les plus consultees
#
# Prerequis : gh (GitHub CLI) authentifie (gh auth login), avec acces push au depot
# pour les statistiques de trafic.
# Usage : scripts/stats-github.sh [owner/repo]
#         (par defaut : le depot du remote git origin, sinon CryptoMen23/epzminer)
set -uo pipefail

REPO="${1:-}"
if [[ -z $REPO ]]; then
	if url="$(git remote get-url origin 2>/dev/null)"; then
		# https://github.com/owner/repo.git ou git@github.com:owner/repo.git
		REPO="$(sed -E 's#(git@github\.com:|https?://github\.com/)##; s#\.git$##; s#/$##' <<< "$url" |
			awk -F/ 'NF >= 2 { print $1 "/" $2 }')"
	fi
fi
REPO="${REPO:-CryptoMen23/epzminer}"

if ! command -v gh >/dev/null 2>&1; then
	echo "gh (GitHub CLI) introuvable : https://cli.github.com/ puis 'gh auth login'" >&2
	exit 1
fi
if ! gh auth status >/dev/null 2>&1; then
	echo "gh n'est pas authentifie : lancer 'gh auth login'" >&2
	exit 1
fi

# 1) Depot : etoiles, forks, watchers.
if ! gh api "repos/$REPO" >/dev/null 2>&1; then
	echo "Depot introuvable ou inaccessible : $REPO" >&2
	exit 1
fi
info="$(gh api "repos/$REPO" \
	--jq '"\(.full_name)\t\(if .private then "prive" else "public" end)\t\(.stargazers_count)\t\(.forks_count)\t\(.subscribers_count)\t\(.open_issues_count)"' 2>/dev/null)"
if [[ -z $info ]]; then
	echo "Depot introuvable ou inaccessible : $REPO" >&2
	exit 1
fi
IFS=$'\t' read -r full_name visibility stars forks watchers issues <<< "$info"

echo "=== EPZminer - statistiques GitHub : $full_name ($visibility) ==="
echo
printf 'Etoiles : %s   Forks : %s   Watchers : %s   Issues ouvertes : %s\n' \
	"$stars" "$forks" "$watchers" "$issues"

# 2) Telechargements des fichiers de release.
dl="$(gh api "repos/$REPO/releases?per_page=30" \
	--jq '.[] | select(.draft | not) | .tag_name as $t | .assets[] | [$t, .name, (.download_count | tostring)] | @tsv' 2>/dev/null)"
echo
echo "--- Telechargements des releases (API GitHub) ---"
if [[ -z $dl ]]; then
	echo "  (aucune release publiee)"
else
	while IFS=$'\t' read -r tag name count; do
		[[ -n $tag ]] || continue
		printf '  %-8s %-44s %s\n' "$tag" "$name" "${count:-0}"
	done <<< "$dl"
	total_archives="$(awk -F'\t' '$2 !~ /\.sha256$/ { s += $3 } END { print s + 0 }' <<< "$dl")"
	total_all="$(awk -F'\t' '{ s += $3 } END { print s + 0 }' <<< "$dl")"
	nb_archives="$(awk -F'\t' '$2 !~ /\.sha256$/ { n++ } END { print n + 0 }' <<< "$dl")"
	nb_files="$(awk -F'\t' '{ n++ } END { print n + 0 }' <<< "$dl")"
	echo "  Telechargements : $total_archives (archives hors .sha256) | $total_all (tous fichiers)"
	echo "  Fichiers publies : $nb_archives archives + $((nb_files - nb_archives)) .sha256"
	echo "  (un compteur repart a zero quand le fichier est remplace sur la release)"
fi

# 3) Trafic du depot (14 derniers jours).
echo
echo "--- Trafic du depot (14 derniers jours, GitHub ne conserve que 14 jours) ---"
views_summary="$(gh api "repos/$REPO/traffic/views" \
	--jq '"Vues : \(.count)   Visiteurs uniques : \(.uniques)"' 2>/dev/null)"
if [[ -n $views_summary ]]; then
	echo "  $views_summary"
	views_daily="$(gh api "repos/$REPO/traffic/views" \
		--jq '.views[] | select(.count > 0) | [.timestamp[0:10], (.count | tostring), (.uniques | tostring)] | @tsv' 2>/dev/null)"
	if [[ -n $views_daily ]]; then
		while IFS=$'\t' read -r day count uniques; do
			[[ -n $day ]] && printf '    %s  %s vue(s), %s unique(s)\n' "$day" "$count" "$uniques"
		done <<< "$views_daily"
	else
		echo "    (aucune vue sur la periode)"
	fi
else
	echo "  Vues : indisponibles (l'API Traffic exige un acces push au depot)"
fi

clones_summary="$(gh api "repos/$REPO/traffic/clones" \
	--jq '"Clones : \(.count)   Clones uniques : \(.uniques)"' 2>/dev/null)"
if [[ -n $clones_summary ]]; then
	echo "  $clones_summary"
	clones_daily="$(gh api "repos/$REPO/traffic/clones" \
		--jq '.clones[] | select(.count > 0) | [.timestamp[0:10], (.count | tostring), (.uniques | tostring)] | @tsv' 2>/dev/null)"
	if [[ -n $clones_daily ]]; then
		while IFS=$'\t' read -r day count uniques; do
			[[ -n $day ]] && printf '    %s  %s clone(s), %s unique(s)\n' "$day" "$count" "$uniques"
		done <<< "$clones_daily"
	fi
else
	echo "  Clones : indisponibles (l'API Traffic exige un acces push au depot)"
fi

referrers="$(gh api "repos/$REPO/traffic/popular/referrers" \
	--jq '.[] | [.referrer, (.count | tostring), (.uniques | tostring)] | @tsv' 2>/dev/null)"
echo
echo "--- Sites referents ---"
if [[ -n $referrers ]]; then
	while IFS=$'\t' read -r ref count uniques; do
		[[ -n $ref ]] && printf '  %-30s %s vue(s), %s unique(s)\n' "$ref" "$count" "$uniques"
	done <<< "$referrers"
else
	echo "  (aucun referent externe enregistre)"
fi

paths="$(gh api "repos/$REPO/traffic/popular/paths" \
	--jq '.[] | [.path, (.count | tostring), (.uniques | tostring)] | @tsv' 2>/dev/null)"
echo
echo "--- Pages les plus consultees ---"
if [[ -n $paths ]]; then
	count=0
	while IFS=$'\t' read -r path hits uniques; do
		[[ -n $path ]] || continue
		printf '  %-62s %s vue(s), %s unique(s)\n' "$path" "$hits" "$uniques"
		count=$((count + 1))
		(( count >= 10 )) && break
	done <<< "$paths"
else
	echo "  (aucune donnee)"
fi

echo
echo "Notes :"
echo "  - Vues et clones incluent les robots et ne couvrent que 14 jours."
echo "  - L'usage reel du mineur se voit avec 'make stats-pool' : portefeuilles de frais"
echo "    sur les pools (worker 'default', fenetres de 1 % apres ~99 min de minage)."
