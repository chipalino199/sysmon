#!/usr/bin/env bash
# Кросс-сборка SysMon 3.0 для Windows (x86_64) на Linux.
# Нужны: rustup target x86_64-pc-windows-gnu, llvm-mingw (или MinGW-w64) в PATH
# или в переменной MINGW_BIN, а также исходники C++-установщика из 6_Продукт/src.
# Результат: dist/windows/SysMon.exe и dist/windows/SysMon_Setup.exe.
set -euo pipefail
cd "$(dirname "$0")"
ROOT="$(cd .. && pwd)"
if [ -n "${MINGW_BIN:-}" ]; then export PATH="$MINGW_BIN:$PATH"; fi
export CARGO_TARGET_X86_64_PC_WINDOWS_GNU_LINKER="${CARGO_TARGET_X86_64_PC_WINDOWS_GNU_LINKER:-x86_64-w64-mingw32-gcc}"
export WINDRES="${WINDRES:-x86_64-w64-mingw32-windres}"
command -v "$WINDRES" >/dev/null || { echo "Не найден windres ($WINDRES). Укажите MINGW_BIN."; exit 1; }
echo "[1/3] cargo build --release --target x86_64-pc-windows-gnu"
cargo build --release --target x86_64-pc-windows-gnu
STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
cp target/x86_64-pc-windows-gnu/release/sysmon.exe "$STAGE/SysMon.exe"
cp windows/Setup.rc windows/Guide_ru.txt "$STAGE/"
cp "$ROOT/res/sysmon.ico" "$ROOT/res/app.manifest" "$ROOT/res/PressStart2P.ttf" "$ROOT/res/Handjet.ttf" "$STAGE/"
cp "$ROOT/src/Setup.cpp" "$ROOT/src/ui_kit.h" "$STAGE/"
sed -i 's/static const wchar_t\* APP_VER = L"2.0";/static const wchar_t* APP_VER = L"3.0";/' "$STAGE/Setup.cpp"
echo "[2/3] ресурсы установщика"
(cd "$STAGE" && "$WINDRES" -O coff -i Setup.rc -o Setup_res.o)
echo "[3/3] установщик SysMon_Setup.exe"
(cd "$STAGE" && x86_64-w64-mingw32-g++ -std=c++17 -O2 -mwindows -static \
  -finput-charset=UTF-8 -fexec-charset=UTF-8 -I. Setup.cpp Setup_res.o \
  -o SysMon_Setup.exe -lgdiplus -lgdi32 -lmsimg32 -lshell32 -luser32 -lole32 -luuid -ladvapi32)
x86_64-w64-mingw32-strip "$STAGE/SysMon.exe" "$STAGE/SysMon_Setup.exe" 2>/dev/null || true
mkdir -p dist/windows
cp "$STAGE/SysMon.exe" "$STAGE/SysMon_Setup.exe" dist/windows/
echo "Готово:"
sha256sum dist/windows/SysMon.exe dist/windows/SysMon_Setup.exe
