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

ARCH="$(dpkg --print-architecture)"
STAGE_PARENT="$ROOT/build/deb-build"
STAGE="$STAGE_PARENT/papertray_${VERSION}_${ARCH}"
rm -rf "$STAGE_PARENT"
mkdir -p "$STAGE/DEBIAN" \
         "$STAGE/usr/bin" \
         "$STAGE/usr/share/applications" \
         "$STAGE/usr/share/icons/hicolor/scalable/apps" \
         "$STAGE/usr/share/doc/papertray" \
         "$ROOT/dist"

install -Dm755 "$ROOT/build/papertray" "$STAGE/usr/bin/papertray"
if command -v strip >/dev/null 2>&1; then
    strip "$STAGE/usr/bin/papertray" || true
fi
install -Dm644 "$ROOT/pkgbuild/papertray.desktop" "$STAGE/usr/share/applications/papertray.desktop"
install -Dm644 "$ROOT/pkgbuild/papertray.svg" "$STAGE/usr/share/icons/hicolor/scalable/apps/papertray.svg"
install -Dm644 "$ROOT/README.md" "$STAGE/usr/share/doc/papertray/README.md"
install -Dm644 "$ROOT/LICENSE" "$STAGE/usr/share/doc/papertray/copyright"

SHLIB_DEPS=""
if command -v dpkg-shlibdeps >/dev/null 2>&1; then
    mkdir -p "$STAGE_PARENT/debian"
    cat >"$STAGE_PARENT/debian/control" <<'EOF'
Source: papertray
Section: graphics
Priority: optional
Maintainer: Wei Wang <me@wwang.tech>

Package: papertray
Architecture: any
EOF
    SHLIB_DEPS="$(cd "$STAGE_PARENT" && dpkg-shlibdeps -O "$STAGE/usr/bin/papertray" 2>/dev/null | sed -n 's/^shlibs:Depends=//p' || true)"
fi

RUNTIME_DEPS="qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-window, sane-utils, poppler-utils, libglib2.0-bin, xdg-desktop-portal"
if [ -n "$SHLIB_DEPS" ]; then
    DEPENDS_LINE="${SHLIB_DEPS}, ${RUNTIME_DEPS}"
else
    DEPENDS_LINE="libqt6core6t64 | libqt6core6, libqt6gui6t64 | libqt6gui6, libqt6qml6, libqt6quick6, libqt6quickcontrols2-6, libqt6network6t64 | libqt6network6, libqt6dbus6t64 | libqt6dbus6, ${RUNTIME_DEPS}"
fi

INSTALLED_KB="$(du -sk "$STAGE/usr" | awk '{print $1}')"

cat >"$STAGE/DEBIAN/control" <<EOF
Package: papertray
Version: ${VERSION}
Section: graphics
Priority: optional
Architecture: ${ARCH}
Installed-Size: ${INSTALLED_KB}
Maintainer: Wei Wang <me@wwang.tech>
Homepage: https://github.com/tianshanghong/papertray
Depends: ${DEPENDS_LINE}
Recommends: sane-airscan, ocrmypdf, tesseract-ocr, qpdf, gvfs-backends, qt6-wayland, libqt6svg6
Description: Scan, OCR, AI-name, and archive letters and contracts
 Fast native Linux desktop scanner and CLI bridging Simple Scan and NAS or
 Paperless-ngx workflows. Supports SANE USB/AirScan streaming scans, hardware &
 manual duplex, saddle-stitch booklet unfolding, lossless native PDF editing,
 targeted page insert/replace, drag-and-drop reordering, crop size presets,
 flatbed multi-item split, 2-up merge, pixel-burned redaction, searchable PDF/A
 OCR, AI naming/splitting & nested subfolder routing, optional AES-256 PDF
 encryption, and local or SMB archiving.
EOF

OUT_DEB="$ROOT/dist/papertray_${VERSION}_${ARCH}.deb"
dpkg-deb --build --root-owner-group "$STAGE" "$OUT_DEB"
rm -rf "$STAGE_PARENT"
echo "Built $OUT_DEB"
