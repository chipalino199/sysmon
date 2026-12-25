# SysMon 3.0 (Rust) — Windows и Linux

Rust-порт программы SysMon: мониторинг, диагностика и администрирование компьютера в одном
окне, с сохранённым чёрно-белым пиксельным фронтендом. Один и тот же код собирается под
Linux x86_64 и Windows x86_64.

## Структура

```
src/main.rs       окно, отрисовка (egui), состояние, модальные окна, настройки оверлея
src/theme.rs      темы, шрифты, маскот, вспомогательная отрисовка
src/monitor.rs    фоновый сбор показателей, температуры, процессов, автозагрузка, очистка temp
src/report.rs     HTML-отчёт нового дизайна (встроенные шрифты, SVG-график) и CSV
src/settings.rs   settings.ini: [ui] тема/масштаб, [overlay] настройки оверлея
assets/           PressStart2P.ttf, Handjet.ttf, лицензии OFL, sysmon.ico, app.manifest
build.rs          встраивание иконки, манифеста и VERSIONINFO 3.0 в Windows-exe (windres)
build_windows.sh  кросс-сборка Windows-exe и установщика SysMon_Setup.exe на Linux
windows/          Setup.rc и Guide_ru.txt для установщика 3.0
dist/sysmon       готовый бинарник x86_64 Linux
dist/SysMon-3.0.0-x86_64.AppImage  готовое Linux-приложение (AppImage)
linux/            AppRun, sysmon.desktop, sysmon.appdata.xml, copyright для AppImage и .deb
build_appimage.sh сборка Linux AppImage (нужен appimagetool)
build_deb.sh      сборка Debian/Ubuntu-пакета sysmon_3.0.0_amd64.deb (ar + tar + xz)
build_arch.sh     сборка пакета Arch/CachyOS sysmon-3.0.0-1-x86_64.pkg.tar.zst (makepkg)
linux/PKGBUILD    рецепт пакета Arch Linux / CachyOS
dist/sysmon_3.0.0_amd64.deb  готовый пакет для Ubuntu 20.04+ / Debian 11+
dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst  готовый пакет pacman для Arch/CachyOS
dist/windows/     SysMon.exe и SysMon_Setup.exe (Rust 3.0, Windows x86_64)
```

## Сборка и запуск (Linux)

```bash
cargo run --release     # собрать и запустить
cargo test              # 7 модульных тестов
cargo build --release   # бинарник target/release/sysmon
./dist/sysmon           # готовый бинарник из архива
```

## Приложение для Linux (AppImage)

Готовый файл `dist/SysMon-3.0.0-x86_64.AppImage` — одно приложение для Linux x86_64:

```bash
chmod +x SysMon-3.0.0-x86_64.AppImage
./SysMon-3.0.0-x86_64.AppImage              # запуск
./SysMon-3.0.0-x86_64.AppImage --install    # ярлык в меню приложений и ~/.local/bin
./SysMon-3.0.0-x86_64.AppImage --uninstall  # удалить ярлык (настройки и отчёты остаются)
```

Пересборка AppImage (нужен `appimagetool-x86_64.AppImage`):

```bash
APPIMAGETOOL=/путь/к/appimagetool-x86_64.AppImage ./build_appimage.sh
# → dist/SysMon-3.0.0-x86_64.AppImage
```

## Пакет для Ubuntu / Debian (.deb)

Готовый `dist/sysmon_3.0.0_amd64.deb` (2,4 МБ) ставит `/usr/bin/sysmon`, ярлык в меню
приложений и иконку; зависимости — стандартные библиотеки X11/Wayland/OpenGL и glibc 2.30+:

```bash
sudo apt install ./dist/sysmon_3.0.0_amd64.deb   # или двойной щелчок по файлу
sysmon                                            # запуск из терминала / меню приложений
sudo apt remove sysmon                            # удаление
```

Пересборка пакета: `./build_deb.sh` (нужны `dist/sysmon`, `ar`, `tar`, `xz`). Бинарник
для Linux и AppImage собран в Ubuntu 20.04 (glibc 2.31), поэтому работает на Ubuntu 20.04+,
Debian 11+ и других современных x86_64-дистрибутивах.

## Пакет для Arch Linux / CachyOS (.pkg.tar.zst)

Готовый `dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst` (2,8 МБ):

```bash
sudo pacman -U ./dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst
sysmon                         # запуск из меню приложений или терминала
sudo pacman -R sysmon          # удаление
```

Пересборка: `./build_arch.sh` (нужны `makepkg`/pacman и ImageMagick/GraphicsMagick).

## Сборка для Windows

На Linux нужны цель `rustup target add x86_64-pc-windows-gnu` и кросс-компилятор MinGW-w64
(например, llvm-mingw). Скрипт `build_windows.sh` собирает `SysMon.exe` с иконкой, манифестом
и версией 3.0, а затем установщик `SysMon_Setup.exe` (мастер из `6_Продукт/src/Setup.cpp` с
обновлёнными версией и инструкцией; внутрь вшивается Rust-версия):

```bash
MINGW_BIN=/путь/к/llvm-mingw/bin ./build_windows.sh
# результат: dist/windows/SysMon.exe и dist/windows/SysMon_Setup.exe
```

На Windows с установленным MinGW-w64 (x86_64) можно собрать проще:
`cargo build --release` (если `windres` доступен в PATH или задан в переменной `WINDRES`).

## Флаги

- `--version` — вывести версию;
- `--report` — сформировать HTML + CSV отчёт без графического окна;
- `--overlay-settings` — открыть окно настроек оверлея при старте.

## Где хранятся данные

| Что | Linux | Windows |
|---|---|---|
| Настройки | `~/.config/sysmon/settings.ini` | `%APPDATA%\SysMon\settings.ini` |
| Журнал оценок | `~/.config/sysmon/history.csv` | `%APPDATA%\SysMon\history.csv` |
| Отчёты HTML/CSV | `~/Документы/SysMon` | `Документы\SysMon` |
| Автозагрузка | `~/.config/autostart/*.desktop` | папка «Автозагрузка» (`%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup`) |
| Очистка temp | `$TMPDIR` или `/tmp` | `%TEMP%` |

Переменные для тестов: `SYSMON_CONFIG_DIR`, `SYSMON_REPORT_DIR`, `SYSMON_NO_OPEN=1`.

## Отличия от C++-версии

- Фронтенд перенесён максимально близко: те же шрифты, сетка, карточки, кольца, вкладки,
  диалоги и тосты; раскладка считается по тем же формулам масштаба.
- Добавлена температура CPU на главный экран (чип в шапке, строка в карточке процессора,
  блок «Система», отчёт и журнал истории). На Linux — hwmon/thermal, на Windows — датчики
  `sysinfo` (ACPI/thermal zone).
- Плавный график: кривая Catmull-Rom, плавный сдвиг, ограничение ~30 к/с и фоновый сбор
  данных, чтобы интерфейс не подвисал.
- Новый чёрно-белый пиксельный дизайн HTML-отчёта (встроенные шрифты, полосы с порогами,
  рекомендации, SVG-график, температура) + CSV.
- Переработанные настройки оверлея: окно с живым предпросмотром, выбор датчиков, угол, размер,
  период, ползунок прозрачности, компактный режим, подписи, сброс; HUD в выбранном углу окна.
- Кроссплатформенные ветки в `monitor.rs`/`settings.rs`: на Windows системный диск `%SystemDrive%`,
  сеть через `sysinfo::Networks`, завершение процессов `taskkill`, автозагрузка из папки
  «Автозагрузка» с суффиксом `.disabled` для отключённых записей.
