#!/bin/sh
# Instalador local para Linux (sin privilegios de root).
set -eu

PREFIX="${PREFIX:-$HOME/.local}"
HERE="$(cd "$(dirname "$0")" && pwd)"

install -d "$PREFIX/bin" "$PREFIX/share/applications" \
           "$PREFIX/share/icons/hicolor/scalable/apps"
install -m 755 "$HERE/microview" "$PREFIX/bin/microview"
install -m 644 "$HERE/MicroView.desktop" "$PREFIX/share/applications/MicroView.desktop"
install -m 644 "$HERE/microview.svg" \
    "$PREFIX/share/icons/hicolor/scalable/apps/microview.svg"
update-desktop-database "$PREFIX/share/applications" 2>/dev/null || true
echo "MicroView instalado en $PREFIX/bin/microview"
echo "Búscalo en el menú de aplicaciones como «MicroView»."
