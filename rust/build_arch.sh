#!/usr/bin/env bash
# Сборка пакета Arch Linux / CachyOS: sysmon-3.0.0-1-x86_64.pkg.tar.zst
# Нужны makepkg (pacman) и ImageMagick/GraphicsMagick для sysmon.ico → sysmon.png.
set -euo pipefail
cd "$(dirname "$0")"
[ -f dist/sysmon ] || { echo "Нет dist/sysmon — сначала соберите релизный бинарник."; exit 1; }
command -v makepkg >/dev/null 2>&1 || { echo "Не найден makepkg (pacman)."; exit 1; }
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
cp linux/PKGBUILD "$STAGE/PKGBUILD"
cp dist/sysmon "$STAGE/sysmon"
cp linux/sysmon.desktop linux/sysmon.appdata.xml "$STAGE/"
cp linux/copyright "$STAGE/copyright"
if command -v gm >/dev/null 2>&1; then
    gm convert "../res/sysmon.ico[7]" "$STAGE/sysmon.png"
elif command -v convert >/dev/null 2>&1; then
    convert "../res/sysmon.ico[7]" "$STAGE/sysmon.png"
else
    echo "Нужен ImageMagick/GraphicsMagick для sysmon.ico → sysmon.png"; exit 1
fi
(cd "$STAGE" && PACKAGER="SysMon Project" makepkg --nodeps --force --cleanbuild >/dev/null)
PKG="$(ls "$STAGE"/sysmon-3.0.0-1-x86_64.pkg.tar.* | head -1)"
cp "$PKG" "dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst"
echo "Готово:"
sha256sum "dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst"
ls -l "dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst"
