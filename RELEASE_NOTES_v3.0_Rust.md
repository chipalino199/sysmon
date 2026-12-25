# SysMon 3.0 (Rust, Windows и Linux)

Мониторинг, диагностика и администрирование компьютера в одном окне. Версия 3.0 переписана на Rust с сохранением чёрно-белого пиксельного фронтенда и получила новые функции. Один код собирается под Windows x86_64 и Linux x86_64.

**Требования:**
- Windows 7 / 10 / 11 x86_64 — готовый установщик `SysMon_Setup.exe` или портативный `SysMon.exe` (Rust-зависимостей и .NET не требуют);
- Linux x86_64 с X11/Wayland и OpenGL (проверено на CachyOS/Arch, Rust 1.100, eframe/egui 0.27, sysinfo 0.33); для сборки нужны Rust/cargo и библиотеки X11/Wayland/Mesa.

## Что нового

- **Windows 3.0:** установщик `SysMon_Setup.exe` теперь ставит Rust-версию 3.0 (раньше в нём была C++ 2.0). Собственный мастер установки: ярлыки в «Пуск» и на рабочем столе, удаление через «Параметры → Приложения», права администратора не нужны. В `SysMon.exe` встроены иконка, манифест и версия 3.0.0.0.
- **Кроссплатформенность:** пути `%APPDATA%\SysMon` и `Документы\SysMon`, папка «Автозагрузка», `taskkill /F`, сеть через `sysinfo::Networks`, системный диск `%SystemDrive%`; на Linux поведение прежнее (hwmon/thermal, `~/.config/sysmon`, `~/.config/autostart`, `kill -TERM`).
- **Температура CPU на главном экране:** чип «Темп. XX °C» в шапке, строка в карточке процессора, блок «Система», отчёт и `history.csv`. На Linux — `/sys/class/hwmon` и `/sys/class/thermal`, на Windows — датчики `sysinfo` (ACPI/thermal zone).
- **Плавная работа:** фоновый поток сбора показателей и процессов, сглаживание колец и оценки, плавная кривая графика (Catmull-Rom) и плавный сдвиг, ~30 к/с только во время анимации. В Linux-тесте в простое ~7,7 % одного ядра и ~77 МБ RSS.
- **Новый дизайн HTML-отчёта:** чёрно-белый пиксельный стиль, встроенные шрифты (работает офлайн), крупная оценка, полосы с порогами, рекомендации, SVG-график, температура. CSV для Excel сохранён.
- **Переработанные настройки оверлея:** окно с живым предпросмотром, выбор датчиков, угол 2×2, размер, период 0,5/1/2 с, ползунок прозрачности 40–100 %, компактный режим, подписи, сброс; HUD в выбранном углу окна.
- **CLI:** `--version`, `--report` (отчёт без окна), `--overlay-settings` (открыть настройки оверлея при старте).

## Скачать

| Файл | Платформа | Размер | SHA-256 |
|---|---|---|---|
| `SysMon_Setup.exe` (`rust/dist/windows/SysMon_Setup.exe`) | Windows 7/10/11 x64, установщик 3.0 | 6 257 152 Б | `cb07f932ee1d14b7af439482c08aa5bfece238f80925ea817d2576fca8900bb0` |
| `SysMon.exe` (`rust/dist/windows/SysMon.exe`) | Windows x64, портативная 3.0 | 5 423 616 Б | `150d1c50090ea8b7e05a89ceef79f7329fcf1c6d21ce4a56dd5bf83f4b04a756` |
| `sysmon-linux-x86_64` (`rust/dist/sysmon`) | Linux x86_64, 3.0 | 8 047 656 Б | `e87045218b136047aa5dd466fdb20b5cd55b8a6ebceaf652527dc3f4c854c429` |

Проверка Windows: `Get-FileHash .\SysMon_Setup.exe -Algorithm SHA256`. Проверка Linux: `sha256sum sysmon-linux-x86_64`.

Установщик и exe не имеют цифровой подписи: при предупреждении SmartScreen выберите «Подробнее» → «Выполнить в любом случае».

## Скачать и запустить через git

```bash
git clone https://github.com/chipalino199/sysmon.git sysmon-rust
cd sysmon-rust/rust
cargo run --release
```

Linux-бинарник из репозитория:

```bash
chmod +x rust/dist/sysmon
./rust/dist/sysmon
```

Пересборка Windows-версии и установщика на Linux:

```bash
cd rust
MINGW_BIN=/путь/к/llvm-mingw/bin ./build_windows.sh
```

## Проверка

- `cargo fmt --check`, `cargo check --all-targets`, `cargo build --release` — без предупреждений;
- `cargo test` — 7 тестов пройдено;
- Linux: вручную проверены главное окно (светлая/тёмная темы), температура CPU, вкладки, завершение тестового процесса, очистка temp, отчёт, HUD и настройки оверлея; скриншоты в `docs/screenshots/`;
- Windows 3.0: кросс-сборка `x86_64-pc-windows-gnu` (llvm-mingw 23.1.8) и запуск под Wine 11.23 — `SysMon.exe --report` создал HTML + CSV (оценка 90, система Windows, диск `C:\`, температура CPU 67 °C, 4 ядра), GUI запустился и проработал без ошибок; встраивание `SysMon.exe` в `SysMon_Setup.exe` проверено побайтово. Примеры отчёта — `docs/windows/`.

## Новости

Свежая лента обновлений проекта — в файле [NEWS.md](NEWS.md).

## Ограничения

- Windows 3.0 проверен под Wine 11.23; на нативной Windows 7/10/11 мастер установки, ярлыки, удаление, датчики температуры и автозагрузку ещё предстоит проверить.
- Температура на Windows зависит от датчиков ACPI/thermal zone, доступных через `sysinfo`; если их нет — «—».
- FPS, 1% low, время кадра в оверлее без перехвата кадров показывают «—».
- Завершение процессов: Linux — `kill -TERM`, Windows — `taskkill /F`.

Предыдущая версия для Windows (C++/WinAPI): см. `RELEASE_NOTES_v2.0.md` (архив).
