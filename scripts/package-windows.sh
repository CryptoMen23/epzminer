#!/usr/bin/env bash
# Construit l'archive Windows x64 de EPZminer dans dist/ :
#   dist/epzminer-<version>-windows-x64.zip (+ .sha256)
# Contenu : epzminer.exe, DLL RandomX, DLL OpenSSL (TLS), README Windows, licences
# et code source complet.
#
# Prerequis : avoir lance 'make windows' (ou scripts/build_windows.sh).
# Les DLL OpenSSL 4.1.1 (Apache-2.0) viennent du paquet MSYS2
# mingw-w64-x86_64-openssl-4.1.1-3 ; elles sont telechargees et verifiees (SHA-256)
# dans build/win64/openssl/ si absentes. Variables :
#   EPZ_WINDOWS_OPENSSL_DIR   dossier contenant libssl-4-x64.dll, libcrypto-4-x64.dll,
#                             openssl-LICENSE.txt (sinon telechargement MSYS2)
#   EPZ_WINDOWS_SKIP_OPENSSL=1  construire l'archive sans DLL OpenSSL (TLS en moins)
set -euo pipefail

cd "$(dirname "$(readlink -f "$0")")/.."
ROOT=$(pwd)
VERSION=$(sed -n 's/^#define EPZMINER_VERSION "\(.*\)"/\1/p' src/version.h)
[[ -n $VERSION ]] || { echo "version introuvable dans src/version.h" >&2; exit 1; }
NAME="epzminer-${VERSION}"
BIN="$ROOT/build/win64"

for f in epzminer.exe libepzminer_rxepic.dll libepzminer_rxzmr.dll; do
	[[ -f $BIN/$f ]] || { echo "fichier manquant : build/win64/$f (lancer 'make windows' d'abord)" >&2; exit 1; }
done
command -v zip >/dev/null 2>&1 || { echo "zip requis pour construire l'archive Windows" >&2; exit 1; }

# ---------------------------------------------------------------- OpenSSL
OSSL_DIR="${EPZ_WINDOWS_OPENSSL_DIR:-$BIN/openssl}"
OSSL_PKG="mingw-w64-x86_64-openssl-4.1.1-3-any.pkg.tar.zst"
OSSL_URL="https://repo.msys2.org/mingw/mingw64/$OSSL_PKG"
OSSL_PKG_SHA="2357ba49658fe45aa101c461ef02749388a60e4e79b30acf908b227846c42c2f"
SSL_SHA="f4d005a4785d8c75bac53a79cfd2e37bc19afb1098665804d387c118268701e9"
CRYPTO_SHA="fd119bf845970f3d68fd6c8d4d1939f9186c4df1adfb62d4f84121b3390e5661"
HAVE_OPENSSL=0

if [[ -f $OSSL_DIR/libssl-4-x64.dll && -f $OSSL_DIR/libcrypto-4-x64.dll && -f $OSSL_DIR/openssl-LICENSE.txt ]] &&
   echo "$SSL_SHA  $OSSL_DIR/libssl-4-x64.dll" | sha256sum -c --status - &&
   echo "$CRYPTO_SHA  $OSSL_DIR/libcrypto-4-x64.dll" | sha256sum -c --status -; then
	HAVE_OPENSSL=1
elif [[ ${EPZ_WINDOWS_SKIP_OPENSSL:-0} != 1 ]]; then
	echo "DLL OpenSSL absentes : telechargement depuis MSYS2 ($OSSL_PKG)..."
	mkdir -p "$OSSL_DIR"
	PKG="$OSSL_DIR/$OSSL_PKG"
	rm -f "$PKG"
	if curl -fsSL --connect-timeout 10 --max-time 180 -o "$PKG" "$OSSL_URL" &&
	   echo "$OSSL_PKG_SHA  $PKG" | sha256sum -c --status -; then
		XDIR="$OSSL_DIR/extract"
		rm -rf "$XDIR"
		mkdir -p "$XDIR"
		tar --zstd -xf "$PKG" -C "$XDIR" \
			mingw64/bin/libssl-4-x64.dll mingw64/bin/libcrypto-4-x64.dll mingw64/share/licenses/openssl/LICENSE
		install -m 0755 "$XDIR/mingw64/bin/libssl-4-x64.dll" "$OSSL_DIR/libssl-4-x64.dll"
		install -m 0755 "$XDIR/mingw64/bin/libcrypto-4-x64.dll" "$OSSL_DIR/libcrypto-4-x64.dll"
		install -m 0644 "$XDIR/mingw64/share/licenses/openssl/LICENSE" "$OSSL_DIR/openssl-LICENSE.txt"
		rm -rf "$XDIR" "$PKG"
		if echo "$SSL_SHA  $OSSL_DIR/libssl-4-x64.dll" | sha256sum -c --status - &&
		   echo "$CRYPTO_SHA  $OSSL_DIR/libcrypto-4-x64.dll" | sha256sum -c --status -; then
			HAVE_OPENSSL=1
		fi
	else
		rm -f "$PKG"
		echo "AVERTISSEMENT : telechargement OpenSSL impossible ou empreinte incorrecte." >&2
		echo "  Definir EPZ_WINDOWS_OPENSSL_DIR=<dossier> ou EPZ_WINDOWS_SKIP_OPENSSL=1." >&2
		exit 1
	fi
fi
if [[ $HAVE_OPENSSL -eq 0 ]]; then
	echo "AVERTISSEMENT : archive construite SANS DLL OpenSSL (stratum+ssl indisponible)." >&2
fi

# ---------------------------------------------------------------- Archive
STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT
PKG="$STAGE/$NAME"
mkdir -p "$PKG/source"

install -m 0755 "$BIN/epzminer.exe" "$PKG/epzminer.exe"
install -m 0755 "$BIN/libepzminer_rxepic.dll" "$BIN/libepzminer_rxzmr.dll" "$PKG/"
if [[ $HAVE_OPENSSL -eq 1 ]]; then
	install -m 0755 "$OSSL_DIR/libssl-4-x64.dll" "$OSSL_DIR/libcrypto-4-x64.dll" "$PKG/"
	install -m 0644 "$OSSL_DIR/openssl-LICENSE.txt" "$PKG/openssl-LICENSE.txt"
fi
install -m 0644 packaging/windows/README.txt "$PKG/README.txt"
install -m 0644 packaging/LICENSE packaging/THIRD_PARTY_NOTICES.txt "$PKG/"

# Code source complet (audit / reconstruction : make windows && make package-windows).
cp -a Makefile README.md LICENSE src scripts packaging third_party "$PKG/source/"
find "$PKG/source" -name '*.o' -o -name '*.d' -o -name '__pycache__' | xargs -r rm -rf

mkdir -p dist
ZIP="dist/${NAME}-windows-x64.zip"
rm -f "$ZIP"
( cd "$STAGE" && zip -r -9 -q "$ROOT/$ZIP" "$NAME" )
( cd dist && sha256sum "${NAME}-windows-x64.zip" > "${NAME}-windows-x64.zip.sha256" )

echo "archive Windows : $ROOT/$ZIP"
echo "sha256          : $(cut -d' ' -f1 "dist/${NAME}-windows-x64.zip.sha256")"
if [[ $HAVE_OPENSSL -eq 1 ]]; then
	echo "OpenSSL         : DLL 4.1.1 incluses (TLS actif)"
else
	echo "OpenSSL         : ABSENTES (stratum+ssl indisponible dans cette archive)"
fi
ls -lh "$ZIP"
