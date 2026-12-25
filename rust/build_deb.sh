#!/usr/bin/env bash
# Сборка Debian/Ubuntu-пакета sysmon_3.0.0_amd64.deb из dist/sysmon.
# Не требует dpkg-deb: используются ar, tar и xz (стандартные инструменты Linux).
set -euo pipefail
cd "$(dirname "$0")"
[ -f dist/sysmon ] || { echo "Нет dist/sysmon — сначала соберите релизный бинарник."; exit 1; }
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
ROOT="$STAGE/pkg"
mkdir -p "$ROOT/DEBIAN" "$ROOT/usr/bin" "$ROOT/usr/share/applications" \
    "$ROOT/usr/share/icons/hicolor/256x256/apps" "$ROOT/usr/share/metainfo" \
    "$ROOT/usr/share/doc/sysmon"
cp dist/sysmon "$ROOT/usr/bin/sysmon"
chmod 755 "$ROOT/usr/bin/sysmon"
cp linux/sysmon.desktop "$ROOT/usr/share/applications/sysmon.desktop"
cp linux/sysmon.appdata.xml "$ROOT/usr/share/metainfo/sysmon.appdata.xml"
cp linux/copyright "$ROOT/usr/share/doc/sysmon/copyright"
cp linux/copyright "$ROOT/usr/share/doc/sysmon/LICENSE"
ICON_SRC="../res/sysmon.ico"
if command -v gm >/dev/null 2>&1; then
    gm convert "${ICON_SRC}[7]" "$ROOT/usr/share/icons/hicolor/256x256/apps/sysmon.png"
elif command -v convert >/dev/null 2>&1; then
    convert "${ICON_SRC}[7]" "$ROOT/usr/share/icons/hicolor/256x256/apps/sysmon.png"
else
    echo "Нужен ImageMagick/GraphicsMagick для sysmon.ico → sysmon.png"; exit 1
fi
SIZE_KB="$(du -sk "$ROOT" | awk '{print $1}')"
cat > "$ROOT/DEBIAN/control" <<CONTROL
Package: sysmon
Version: 3.0.0-1
Section: utils
Priority: optional
Architecture: amd64
Maintainer: SysMon Project <sysmon@example.invalid>
Installed-Size: $SIZE_KB
Depends: libc6 (>= 2.30), libgcc-s1 | libgcc1, libx11-6, libxcursor1, libxrandr2, libxi6, libxkbcommon0, libxkbcommon-x11-0, libwayland-client0, libegl1, libgl1
Description: SysMon — мониторинг, диагностика и администрирование компьютера
 Программа показывает процессор, память, диск, температуру CPU и процессы,
 ставит оценку от 0 до 100, даёт советы и сохраняет отчёты HTML + CSV.
 Работает без интернета; интерфейс на русском языке.
CONTROL
cat > "$ROOT/DEBIAN/postinst" <<'POSTINST'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q /usr/share/icons/hicolor || true
fi
exit 0
POSTINST
cat > "$ROOT/DEBIAN/postrm" <<'POSTRM'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q /usr/share/icons/hicolor || true
fi
exit 0
POSTRM
chmod 755 "$ROOT/DEBIAN/postinst" "$ROOT/DEBIAN/postrm"
(cd "$ROOT" && find usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums)
(cd "$ROOT" && tar --owner=0 --group=0 --numeric-owner -cJf "$STAGE/data.tar.xz" usr)
(cd "$ROOT/DEBIAN" && tar --owner=0 --group=0 --numeric-owner -cJf "$STAGE/control.tar.xz" .)
printf '2.0\n' > "$STAGE/debian-binary"
OUT="dist/sysmon_3.0.0_amd64.deb"
rm -f "$OUT"
(cd "$STAGE" && ar rcs "$OLDPWD/$OUT" debian-binary control.tar.xz data.tar.xz)
echo "Готово:"
sha256sum "$OUT"
ls -l "$OUT"
