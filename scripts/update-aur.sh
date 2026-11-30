#!/bin/sh
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
VERSION="${1:-}"
if [ -z "$VERSION" ]; then
    VERSION="$(sed -n 's/.*setApplicationVersion(QStringLiteral("\([^"]*\)")).*/\1/p' "$ROOT/src/main.cpp" | head -n1)"
fi
VERSION="${VERSION#v}"
if [ -z "$VERSION" ]; then
    echo "Usage: $0 [version]" >&2
    exit 1
fi

TARBALL_URL="https://github.com/tianshanghong/papertray/archive/refs/tags/v${VERSION}.tar.gz"
TMP_TAR="$(mktemp /tmp/papertray-aur-XXXXXX.tar.gz)"
trap 'rm -f "$TMP_TAR"' EXIT

echo "Fetching $TARBALL_URL..."
curl -fsSL -o "$TMP_TAR" "$TARBALL_URL"
SHA="$(sha256sum "$TMP_TAR" | awk '{print $1}')"

sed -i "s/^pkgver=.*/pkgver=${VERSION}/" "$ROOT/aur/PKGBUILD"
sed -i "s/^pkgrel=.*/pkgrel=1/" "$ROOT/aur/PKGBUILD"
sed -i "s/^sha256sums=.*/sha256sums=('${SHA}')/" "$ROOT/aur/PKGBUILD"

(
    cd "$ROOT/aur"
    makepkg --printsrcinfo > .SRCINFO
)

echo "Updated aur/PKGBUILD and aur/.SRCINFO for v${VERSION} (sha256: ${SHA})"
