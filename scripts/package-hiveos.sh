#!/usr/bin/env bash
# Construit l'archive HiveOS (mineur personnalise) de EPZminer dans dist/ :
#   dist/epzminer-<version>-hiveos.tar.gz (+ .sha256)
#
# Nommage impose par HiveOS : <nom_du_mineur>-<version>.tar.gz SANS suffixe apres la
# version. HiveOS deduit le nom du mineur et la version en coupant au dernier "-" :
#   epzminer-1.0.2-hiveos.tar.gz -> version "hiveos", mineur "epzminer-1.0.2"
# L'archive doit donc contenir un dossier epzminer-1.0.2/ (nom du mineur HiveOS),
# et h-manifest.conf doit porter CUSTOM_NAME=epzminer-1.0.2 et les memes chemins.
# Le resultat reste installable directement par URL dans HiveOS (le nom du mineur
# est rempli automatiquement a partir de l'URL).
set -euo pipefail

cd "$(dirname "$(readlink -f "$0")")/.."
ROOT=$(pwd)
VERSION=$(sed -n 's/^#define EPZMINER_VERSION "\(.*\)"/\1/p' src/version.h)
[[ -n $VERSION ]] || { echo "version introuvable dans src/version.h" >&2; exit 1; }
[[ $VERSION != *-* ]] || { echo "version avec '-' refusee par HiveOS : $VERSION" >&2; exit 1; }
NAME="epzminer-${VERSION}"
TAR="dist/${NAME}-hiveos.tar.gz"

# Coherence du manifeste avec le nom derive par HiveOS (dernier segment = "hiveos").
MANIFEST="packaging/hiveos/h-manifest.conf"
manifest_val() { sed -n "s/^$1=//p" "$MANIFEST" | tail -n 1; }
[[ "$(manifest_val CUSTOM_NAME)" == "$NAME" ]] || {
	echo "$MANIFEST : CUSTOM_NAME doit valoir $NAME (lu : $(manifest_val CUSTOM_NAME))" >&2; exit 1; }
[[ "$(manifest_val CUSTOM_VERSION)" == "$VERSION" ]] || {
	echo "$MANIFEST : CUSTOM_VERSION doit valoir $VERSION (lu : $(manifest_val CUSTOM_VERSION))" >&2; exit 1; }
[[ "$(manifest_val CUSTOM_CONFIG_FILENAME)" == "/hive/miners/custom/$NAME/epzminer.conf" ]] || {
	echo "$MANIFEST : CUSTOM_CONFIG_FILENAME doit valoir /hive/miners/custom/$NAME/epzminer.conf" >&2; exit 1; }

for f in build/epzminer build/libepzminer_rxzmr.so build/libepzminer_rxepic.so; do
	[[ -f $f ]] || { echo "fichier manquant : $f (lancer 'make' d'abord)" >&2; exit 1; }
done

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
PKG="$STAGE/$NAME"
mkdir -p "$PKG/source"

install -m 0755 build/epzminer "$PKG/epzminer"
install -m 0755 build/libepzminer_rxzmr.so build/libepzminer_rxepic.so "$PKG/"

# Scripts et manifeste HiveOS (h-manifest.conf, h-config.sh, h-run.sh, h-stats.sh).
install -m 0644 packaging/hiveos/h-manifest.conf packaging/hiveos/README.txt "$PKG/"
install -m 0755 packaging/hiveos/h-config.sh packaging/hiveos/h-run.sh packaging/hiveos/h-stats.sh "$PKG/"
install -m 0644 packaging/LICENSE packaging/THIRD_PARTY_NOTICES.txt "$PKG/"

# Code source complet (audit / reconstruction : make -j && make test).
cp -a Makefile README.md LICENSE src scripts packaging third_party "$PKG/source/"
find "$PKG/source" -name '*.o' -o -name '*.d' -o -name '__pycache__' | xargs -r rm -rf

mkdir -p dist
tar -C "$STAGE" -czf "$ROOT/$TAR" "$NAME"
( cd dist && sha256sum "${NAME}-hiveos.tar.gz" > "${NAME}-hiveos.tar.gz.sha256" )

echo "archive HiveOS : $ROOT/$TAR"
echo "sha256         : $(cut -d' ' -f1 "$TAR.sha256")"
ls -lh "$TAR"
