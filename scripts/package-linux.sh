#!/usr/bin/env bash
# Construit l'archive Linux generique de EPZminer dans dist/ :
#   dist/epzminer-<version>-linux.tar.gz (+ .sha256)
# Contenu : binaire, bibliotheques RandomX, README Linux, licences et code source.
set -euo pipefail

cd "$(dirname "$(readlink -f "$0")")/.."
ROOT=$(pwd)
VERSION=$(sed -n 's/^#define EPZMINER_VERSION "\(.*\)"/\1/p' src/version.h)
[[ -n $VERSION ]] || { echo "version introuvable dans src/version.h" >&2; exit 1; }
NAME="epzminer-${VERSION}"

for f in build/epzminer build/libepzminer_rxzmr.so build/libepzminer_rxepic.so; do
	[[ -f $f ]] || { echo "fichier manquant : $f (lancer 'make' d'abord)" >&2; exit 1; }
done

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
PKG="$STAGE/$NAME"
mkdir -p "$PKG/source"

install -m 0755 build/epzminer "$PKG/epzminer"
install -m 0755 build/libepzminer_rxzmr.so build/libepzminer_rxepic.so "$PKG/"
install -m 0644 packaging/linux/README.txt "$PKG/README.txt"
install -m 0644 packaging/LICENSE packaging/THIRD_PARTY_NOTICES.txt "$PKG/"

# Code source complet (audit / reconstruction : make -j && make test).
cp -a Makefile README.md LICENSE src scripts packaging third_party "$PKG/source/"
find "$PKG/source" -name '*.o' -o -name '*.d' -o -name '__pycache__' | xargs -r rm -rf

mkdir -p dist
TAR="dist/${NAME}-linux.tar.gz"
tar -C "$STAGE" -czf "$ROOT/$TAR" "$NAME"
( cd dist && sha256sum "${NAME}-linux.tar.gz" > "${NAME}-linux.tar.gz.sha256" )

echo "archive Linux  : $ROOT/$TAR"
echo "sha256         : $(cut -d' ' -f1 "dist/${NAME}-linux.tar.gz.sha256")"
ls -lh "$TAR"
