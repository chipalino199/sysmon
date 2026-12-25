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
dist/windows/     SysMon.exe и SysMon_Setup.exe (Rust 3.0, Windows x86_64)
```

## Сборка и запуск (Linux)

```bash
cargo run --release     # собрать и запустить
cargo test              # 7 модульных тестов
cargo build --release   # бинарник target/release/sysmon
./dist/sysmon           # готовый бинарник из архива
```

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
