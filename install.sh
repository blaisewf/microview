#!/bin/sh
# Instalador del prototipo Python (sin root).
set -eu

HERE="$(cd "$(dirname "$0")" && pwd)"
APP_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/MicroView"
BIN_DIR="$HOME/.local/bin"
DESKTOP_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
ICON_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/scalable/apps"

mkdir -p "$APP_DIR" "$BIN_DIR" "$DESKTOP_DIR" "$ICON_DIR"
cp "$HERE/microview.py" "$HERE/requirements.txt" "$APP_DIR/"
cp "$HERE/microview.svg" "$ICON_DIR/microview-python.svg"

python3 -m venv "$APP_DIR/.venv"
"$APP_DIR/.venv/bin/pip" install --upgrade pip >/dev/null
"$APP_DIR/.venv/bin/pip" install -r "$APP_DIR/requirements.txt"

cat > "$BIN_DIR/microview-python" <<SCRIPT
#!/bin/sh
exec "$APP_DIR/.venv/bin/python" "$APP_DIR/microview.py" "\$@"
SCRIPT
chmod +x "$BIN_DIR/microview-python"

cat > "$DESKTOP_DIR/microview-python.desktop" <<DESKTOP
[Desktop Entry]
Name=MicroView (Python)
Comment=Microscopio USB a pantalla completa (prototipo)
Exec=$BIN_DIR/microview-python
Type=Application
Categories=Graphics;
Icon=microview-python
Terminal=false
StartupNotify=false
StartupWMClass=MicroView
DESKTOP

chmod +x "$DESKTOP_DIR/microview-python.desktop"
update-desktop-database "$DESKTOP_DIR" 2>/dev/null || true
echo "MicroView (Python) instalado. Búscalo en el menú de aplicaciones."
