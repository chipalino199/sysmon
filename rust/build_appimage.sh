#!/usr/bin/env bash
# Сборка Linux AppImage из готового бинарника dist/sysmon.
# Нужен appimagetool (AppImage) — путь в APPIMAGETOOL или в PATH.
set -euo pipefail
cd "$(dirname "$0")"
TOOL="${APPIMAGETOOL:-appimagetool}"
if ! command -v "$TOOL" >/dev/null 2>&1 && [ ! -x "$TOOL" ]; then
    echo "Не найден appimagetool. Скачайте appimagetool-x86_64.AppImage и укажите APPIMAGETOOL=/путь/к/нему."
    exit 1
fi
[ -f dist/sysmon ] || { echo "Нет dist/sysmon — сначала соберите cargo build --release."; exit 1; }
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
APPDIR="$STAGE/SysMon.AppDir"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" \
    "$APPDIR/usr/share/icons/hicolor/256x256/apps" "$APPDIR/usr/share/metainfo"
cp dist/sysmon "$APPDIR/usr/bin/sysmon"
chmod +x "$APPDIR/usr/bin/sysmon"
cp linux/AppRun "$APPDIR/AppRun"
chmod +x "$APPDIR/AppRun"
cp linux/sysmon.desktop "$APPDIR/sysmon.desktop"
cp linux/sysmon.desktop "$APPDIR/usr/share/applications/sysmon.desktop"
cp linux/sysmon.appdata.xml "$APPDIR/usr/share/metainfo/sysmon.appdata.xml"
ICON_SRC="../res/sysmon.ico"
if command -v gm >/dev/null 2>&1; then
    gm convert "${ICON_SRC}[7]" "$APPDIR/sysmon.png"
elif command -v convert >/dev/null 2>&1; then
    convert "${ICON_SRC}[7]" "$APPDIR/sysmon.png"
else
    echo "Нужен ImageMagick/GraphicsMagick для sysmon.ico → sysmon.png"; exit 1
fi
cp "$APPDIR/sysmon.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/sysmon.png"
cp "$APPDIR/sysmon.png" "$APPDIR/.DirIcon"
OUT="dist/SysMon-3.0.0-x86_64.AppImage"
rm -f "$OUT"
ARCH=x86_64 "$TOOL" --appimage-extract-and-run --no-appstream "$APPDIR" "$OUT"
chmod +x "$OUT"
echo "Готово:"
sha256sum "$OUT"
ls -l "$OUT"
