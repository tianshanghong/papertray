#!/bin/sh
set -eu

ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
VERSION="${1:-}"
if [ -z "$VERSION" ]; then
    VERSION="$(sed -n 's/.*setApplicationVersion(QStringLiteral("\([^"]*\)")).*/\1/p' "$ROOT/src/main.cpp" | head -n1)"
fi
VERSION="${VERSION#v}"
if [ -z "$VERSION" ]; then
    echo "Could not determine version" >&2
    exit 1
fi

if [ ! -x "$ROOT/build/papertray" ]; then
    "$ROOT/bin/build"
fi

ARCH="$(uname -m)"
PKG_NAME="papertray-${VERSION}-linux-${ARCH}"
STAGE_PARENT="$ROOT/build/tar-stage"
STAGE="$STAGE_PARENT/$PKG_NAME"
rm -rf "$STAGE_PARENT"
mkdir -p "$STAGE/bin" \
         "$STAGE/share/applications" \
         "$STAGE/share/icons/hicolor/scalable/apps" \
         "$ROOT/dist"

install -Dm755 "$ROOT/build/papertray" "$STAGE/bin/papertray"
if command -v strip >/dev/null 2>&1; then
    strip "$STAGE/bin/papertray" || true
fi
install -Dm644 "$ROOT/pkgbuild/papertray.desktop" "$STAGE/share/applications/papertray.desktop"
install -Dm644 "$ROOT/pkgbuild/papertray.svg" "$STAGE/share/icons/hicolor/scalable/apps/papertray.svg"
install -Dm644 "$ROOT/LICENSE" "$STAGE/LICENSE"
install -Dm644 "$ROOT/README.md" "$STAGE/README.md"

cat >"$STAGE/install.sh" <<'EOF'
#!/bin/sh
set -eu

HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
PREFIX="${PREFIX:-/usr/local}"

install -Dm755 "$HERE/bin/papertray" "$PREFIX/bin/papertray"
install -Dm644 "$HERE/share/applications/papertray.desktop" "$PREFIX/share/applications/papertray.desktop"
install -Dm644 "$HERE/share/icons/hicolor/scalable/apps/papertray.svg" "$PREFIX/share/icons/hicolor/scalable/apps/papertray.svg"

if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t "$PREFIX/share/icons/hicolor" >/dev/null 2>&1 || true
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$PREFIX/share/applications" >/dev/null 2>&1 || true
fi

echo "Installed papertray into $PREFIX"
EOF
chmod +x "$STAGE/install.sh"

OUT_TAR="$ROOT/dist/${PKG_NAME}.tar.gz"
tar -C "$STAGE_PARENT" -czf "$OUT_TAR" "$PKG_NAME"
rm -rf "$STAGE_PARENT"
echo "Built $OUT_TAR"
