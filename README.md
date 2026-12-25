# SysMon 3.0 (Rust, Windows и Linux)

Бесплатная мультиплатформенная программа для **Windows и Linux**: мониторинг, диагностика и администрирование компьютера в одном окне. Показывает процессор, память, виртуальную память, диск, **температуру CPU** и процессы, ставит оценку от 0 до 100, подсказывает, что делать, строит плавный график за 90 секунд и сохраняет отчёты HTML + CSV. Интерфейс — чёрно-белый пиксельный, с маскотом Пикселем, светлой и тёмной темами.

Анонимный учебный проект «Программы системного администрирования и их устройство».

**Скачать:** [сайт проекта](https://sysmonproject.netlify.app) · [опрос](https://projectopros.netlify.app)

## Новости

- **26.12.2026 · Все файлы.** В репозитории `rust/dist/` и на сайте — шесть файлов: `SysMon_Setup.exe`, `SysMon.exe`, `SysMon-3.0.0-x86_64.AppImage`, `sysmon_3.0.0_amd64.deb`, `sysmon-3.0.0-1-x86_64.pkg.tar.zst` (Arch/CachyOS) и `sysmon-linux-x86_64`; на сайте добавлен блок «Все файлы для скачивания» с SHA-256.
- **26.12.2026 · Linux AppImage и .deb.** AppImage `SysMon-3.0.0-x86_64.AppImage` (4,09 МБ) пересобран на Ubuntu 20.04 (glibc 2.31) и работает на Ubuntu 20.04+, Debian 11+, CachyOS/Arch и других современных x86_64-дистрибутивах: запуск двойным щелчком или `./SysMon-3.0.0-x86_64.AppImage`, `--install` добавляет ярлык в меню приложений, `--uninstall` удаляет его. Для Ubuntu/Debian добавлен пакет `sysmon_3.0.0_amd64.deb` (2,4 МБ): `sudo apt install ./sysmon_3.0.0_amd64.deb`, запуск из меню или командой `sysmon`, удаление `sudo apt remove sysmon`. Бинарник `sysmon-linux-x86_64` и сборка через git остаются доступны.
- **26.12.2026 · Публикация.** SysMon 3.0 для Windows и Linux: установщик `SysMon_Setup.exe` теперь содержит **Rust-версию 3.0** (а не C++ 2.0), для Linux — приложение `SysMon-3.0.0-x86_64.AppImage`, бинарник `sysmon-linux-x86_64` и `git clone` + `cargo run --release`. Отзывы через GitHub Issues, ссылки на опрос/сайт/репозиторий в проекте, QR на сайт скачивания в углу каждого слайда презентации, версия 3.0 в презентации и опросе, новая иконка сайта.
- **26.12.2026 · Сборка для Windows.** Добавлены платформенные ветки Windows (пути `%APPDATA%\SysMon`, `Документы\SysMon`, папка «Автозагрузка», `taskkill`, сеть `sysinfo::Networks`, системный диск `%SystemDrive%`), `build.rs` с иконкой/манифестом/версией 3.0 и кросс-сборка `build_windows.sh`. Windows-exe и установщик проверены под Wine 11.23: отчёт HTML + CSV с оценкой 90, GUI запускается; нативная Windows 7/10/11 — следующий шаг проверки.
- **26.12.2026 · Обновление 3.0.** Переписали программу на Rust с сохранением фронтенда, добавили температуру CPU на главный экран, плавный график (Catmull-Rom, фоновый сбор, ~30 к/с), новый чёрно-белый пиксельный HTML-отчёт, переработанные настройки оверлея с живым предпросмотром; 7 тестов `cargo test`, скриншоты в `docs/screenshots/`.
- **25.12.2026 · Релиз 3.0.** Перенос на Rust (eframe/egui + sysinfo), температура, плавный график, новый отчёт и оверлей.
- **25.12.2026 · Архив 2.0.** Все 9 сценариев C++-версии 2.0 заново проверены в Wine 11.23; исходники C++ сохранены в `src/`, `src/res/`, `build.bat` для истории.

Полная лента новостей: [NEWS.md](NEWS.md).

## Скриншоты

| Светлая тема | Тёмная тема |
|---|---|
| ![Светлая тема](docs/screenshots/light.png) | ![Тёмная тема](docs/screenshots/dark.png) |

| Настройки оверлея | Оверлей-HUD |
|---|---|
| ![Настройки оверлея](docs/screenshots/overlay.png) | ![Оверлей-HUD](docs/screenshots/overlay_hud.png) |

| HTML-отчёт нового дизайна | Подтверждение завершения процесса |
|---|---|
| ![HTML-отчёт](docs/screenshots/report.png) | ![Подтверждение](docs/screenshots/confirm.png) |

Снимки сделаны при запуске Rust-версии на Linux (X11/XWayland). Windows-версия 3.0 использует тот же интерфейс; в тестовом запуске использовались изолированные папки настроек и отчётов.

## Что нового в 3.0

- **Rust-порт:** исходники в `rust/` (eframe/egui 0.27, sysinfo 0.33, chrono 0.4); фронтенд сохранён: те же шрифты Press Start 2P и Handjet, сетка, карточки-кольца, вкладки, диалоги и тосты.
- **Linux AppImage:** `rust/dist/SysMon-3.0.0-x86_64.AppImage` — готовое приложение (`.desktop`, иконка-маскот, `AppRun`); поддерживает `--install` и `--uninstall` для интеграции в меню без прав администратора.
- **Windows 3.0:** `rust/dist/windows/SysMon_Setup.exe` — собственный мастер установки (ярлыки, удаление через «Приложения»), внутри Rust-версия `SysMon.exe`; рядом портативный `SysMon.exe`. В exe встроены иконка, манифест и версия 3.0.0.0.
- **Температура CPU на главном экране:** чип в шапке (`Темп. XX °C`), строка в карточке процессора, блок «Система», отчёт и журнал `history.csv`. На Linux — `/sys/class/hwmon` и `/sys/class/thermal`, на Windows — датчики `sysinfo` (ACPI/thermal zone).
- **Плавнее:** сбор показателей и процессов идёт в фоновом потоке; кольца и оценка сглаживаются; график — плавная кривая Catmull-Rom с плавным сдвигом; кадры ограничены ~30 к/с и запрашиваются только при анимации (в Linux-тесте в простое ~7,7 % одного ядра, ~77 МБ RSS).
- **Новый дизайн отчётов:** HTML-отчёт в чёрно-белом пиксельном стиле со встроенными шрифтами (работает офлайн), крупной оценкой, полосами показателей с порогами, рекомендациями, SVG-графиком и температурой; CSV для Excel сохранён.
- **Настройки оверлея переработаны:** окно с живым предпросмотром, выбор датчиков, угол 2×2, размер, период 0,5/1/2 с, ползунок прозрачности 40–100 %, компактный режим, подписи, кнопка «Сбросить». HUD рисуется в выбранном углу окна.
- **Флаги:** `--version`, `--report` (отчёт без окна), `--overlay-settings` (сразу открыть настройки оверлея).

## Скачать

Все файлы лежат в репозитории в папке `rust/dist/` и на сайте скачивания. Для Linux-бинарника, AppImage и `.deb` сборка выполнена в Ubuntu 20.04 (glibc 2.31, символы до `GLIBC_2.30`).

| Платформа | Файл | Что это | Размер | SHA-256 |
|---|---|---|---|---|
| Windows | [`rust/dist/windows/SysMon_Setup.exe`](rust/dist/windows/SysMon_Setup.exe) | установщик 3.0 (Rust внутри, ярлыки, удаление) | 6 257 152 Б | `cb07f932ee1d14b7af439482c08aa5bfece238f80925ea817d2576fca8900bb0` |
| Windows | [`rust/dist/windows/SysMon.exe`](rust/dist/windows/SysMon.exe) | портативная версия 3.0 | 5 423 616 Б | `150d1c50090ea8b7e05a89ceef79f7329fcf1c6d21ce4a56dd5bf83f4b04a756` |
| Linux | [`rust/dist/SysMon-3.0.0-x86_64.AppImage`](rust/dist/SysMon-3.0.0-x86_64.AppImage) | AppImage — приложение для большинства дистрибутивов | 4 090 360 Б | `095bb53f62a4162aedc7ade6e71e01abe4b49c9d60c8c4e0eafd50d545e9c37e` |
| Ubuntu / Debian | [`rust/dist/sysmon_3.0.0_amd64.deb`](rust/dist/sysmon_3.0.0_amd64.deb) | пакет `.deb` (Ubuntu 20.04+ / Debian 11+) | 2 465 808 Б | `29fc3ada7a34a383ee089f45e51ba08a7484cc5926fd6d3386368be3b0c3ba64` |
| Arch / CachyOS | [`rust/dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst`](rust/dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst) | пакет pacman | 2 939 207 Б | `dfa6c19f27ed9b53922490738212181e217701605a94b1c313ac1121bd2a0c8f` |
| Linux | [`rust/dist/sysmon-linux-x86_64`](rust/dist/sysmon-linux-x86_64) | обычный бинарник x86_64 (он же `rust/dist/sysmon`) | 8 044 960 Б | `32145cbc61b1c2170df6b3b331939ce0bb43329244c550155eefedb0bb66cb30` |

### Windows 7 / 10 / 11 (x86_64)

| Файл | Что это | Размер | SHA-256 |
|---|---|---|---|
| [`rust/dist/windows/SysMon_Setup.exe`](rust/dist/windows/SysMon_Setup.exe) | установщик SysMon 3.0 (Rust внутри) | 6 257 152 Б | `cb07f932ee1d14b7af439482c08aa5bfece238f80925ea817d2576fca8900bb0` |
| [`rust/dist/windows/SysMon.exe`](rust/dist/windows/SysMon.exe) | портативная версия 3.0 | 5 423 616 Б | `150d1c50090ea8b7e05a89ceef79f7329fcf1c6d21ce4a56dd5bf83f4b04a756` |

Установщик создаёт ярлыки в меню «Пуск» и на рабочем столе, ставит программу в профиль пользователя (права администратора не нужны) и регистрирует удаление в «Параметры → Приложения». Цифровой подписи нет: при предупреждении SmartScreen выберите «Подробнее» → «Выполнить в любом случае». Проверка: `Get-FileHash .\SysMon_Setup.exe -Algorithm SHA256`.

### Linux x86_64

Готовое приложение (AppImage): [`rust/dist/SysMon-3.0.0-x86_64.AppImage`](rust/dist/SysMon-3.0.0-x86_64.AppImage) — 4 090 360 байт, SHA-256 `095bb53f62a4162aedc7ade6e71e01abe4b49c9d60c8c4e0eafd50d545e9c37e`.

Пакет для Ubuntu 20.04+ / Debian 11+: [`rust/dist/sysmon_3.0.0_amd64.deb`](rust/dist/sysmon_3.0.0_amd64.deb) — 2 465 808 байт, SHA-256 `29fc3ada7a34a383ee089f45e51ba08a7484cc5926fd6d3386368be3b0c3ba64`.

```bash
sudo apt install ./sysmon_3.0.0_amd64.deb   # или двойной щелчок по файлу
sysmon                                      # запуск из меню приложений или терминала
sudo apt remove sysmon                      # удаление
```

Бинарник для Linux и AppImage собраны в Ubuntu 20.04 (glibc 2.31) и требуют glibc 2.30+ (Ubuntu 20.04+, Debian 11+); проверено также на CachyOS/Arch.

Пакет для Arch Linux / CachyOS: [`rust/dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst`](rust/dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst) — 2 939 207 байт, SHA-256 `dfa6c19f27ed9b53922490738212181e217701605a94b1c313ac1121bd2a0c8f`.

```bash
sudo pacman -U ./sysmon-3.0.0-1-x86_64.pkg.tar.zst
sysmon
sudo pacman -R sysmon
```

```bash
chmod +x SysMon-3.0.0-x86_64.AppImage
./SysMon-3.0.0-x86_64.AppImage              # запуск (или двойной щелчок)
./SysMon-3.0.0-x86_64.AppImage --install    # ярлык в меню приложений и ~/.local/bin
./SysMon-3.0.0-x86_64.AppImage --uninstall  # удалить ярлык и копию из ~/.local/bin
```

Для запуска AppImage нужен FUSE 2 (`libfuse2`); если FUSE недоступен, работает `./SysMon-3.0.0-x86_64.AppImage --appimage-extract-and-run`. AppImage и `.deb` собраны под glibc 2.31 (Ubuntu 20.04) и работают на Ubuntu 20.04+, Debian 11+ и большинстве современных x86_64-дистрибутивов.

Сборка из исходников через git:

```bash
# 1. Клонировать репозиторий
git clone https://github.com/chipalino199/sysmon.git sysmon-rust
cd sysmon-rust/rust

# 2. Зависимости (пример для CachyOS / Arch Linux)
sudo pacman -S --needed base-devel rust libx11 libxcursor libxrandr libxi \
    libxkbcommon wayland mesa

# 3. Собрать и запустить
cargo run --release
```

Для Ubuntu/Debian: `sudo apt install build-essential pkg-config libx11-dev libxcursor-dev libxrandr-dev libxi-dev libxkbcommon-dev libwayland-dev libgl1-mesa-dev`.

Первый `cargo build` скачивает крейты из crates.io (нужен интернет один раз), затем сборка работает офлайн. Готовый бинарник после сборки: `rust/target/release/sysmon`. В репозитории также лежит готовый бинарник x86_64 Linux `rust/dist/sysmon`:

```bash
chmod +x rust/dist/sysmon
./rust/dist/sysmon
```

Файл для GitHub Releases: `sysmon-linux-x86_64` (тот же бинарник), SHA-256:
`32145cbc61b1c2170df6b3b331939ce0bb43329244c550155eefedb0bb66cb30`, размер 8 044 960 байт. Основной файл для Linux — AppImage `SysMon-3.0.0-x86_64.AppImage` (SHA-256 `095bb53f62a4162aedc7ade6e71e01abe4b49c9d60c8c4e0eafd50d545e9c37e`).

### Сборка Windows-версии из исходников

На Linux: `rustup target add x86_64-pc-windows-gnu`, затем

```bash
cd rust
MINGW_BIN=/путь/к/llvm-mingw/bin ./build_windows.sh
# → dist/windows/SysMon.exe и dist/windows/SysMon_Setup.exe
```

На Windows с MinGW-w64 (x86_64) достаточно `cargo build --release` (нужен `windres` в PATH или в `WINDRES`). Подробнее — в `rust/README.md`.

## Ссылки проекта

- Сайт скачивания: https://sysmonproject.netlify.app
- Опрос: https://projectopros.netlify.app
- Репозиторий GitHub: https://github.com/chipalino199/sysmon

## Возможности

- **Мониторинг:** процессор, ОЗУ, виртуальная память, диск, температура CPU, график за 90 секунд, сеть, питание, загрузка по ядрам.
- **Диагностика:** оценка 0–100 по порогам «внимание / критично» (штрафы −10 / −25 / −5) и рекомендации на русском языке.
- **Администрирование:** список процессов с ЦП и памятью, завершение после подтверждения (PID 0, 1, 4 и собственная программа защищены), очистка временных файлов старше 7 дней с показом объёма, автозагрузка (Linux — `~/.config/autostart`, Windows — папка «Автозагрузка»).
- **Отчёты:** HTML нового дизайна и CSV в `~/Документы/SysMon` (Linux) или `Документы\SysMon` (Windows); журнал оценок `history.csv`.
- **Оверлей:** настройки с предпросмотром и HUD в углу окна; FPS/1% low/время кадра без перехвата кадров показывают «—».
- **Интерфейс:** светлая и тёмная темы (`T`), масштаб (`Ctrl +/-/0`), обновление `F5`, завершение `Del`, выбор `↑/↓`, вкладки `Tab`.

## Данные и настройки

- **Linux:** `~/.config/sysmon/settings.ini` (тема, масштаб, `[overlay]`), `~/.config/sysmon/history.csv`, отчёты в `~/Документы/SysMon/` (учитывается `XDG_DOCUMENTS_DIR`), автозагрузка `~/.config/autostart/*.desktop`, временная папка системы.
- **Windows:** `%APPDATA%\SysMon\settings.ini` и `history.csv`, отчёты в `Документы\SysMon`, автозагрузка в `%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup` (отключённые записи получают суффикс `.disabled`), временная папка `%TEMP%`.

Переменные для тестов: `SYSMON_CONFIG_DIR`, `SYSMON_REPORT_DIR`, `SYSMON_NO_OPEN=1`.

## Проверка

```bash
cd rust
cargo fmt --check
cargo check --all-targets
cargo test          # 7 тестов: диагностика, очистка temp, защита PID, HTML-отчёт, CSV, раскладка, оверлей
cargo build --release
./target/release/sysmon --version
```

Windows-сборка проверена кросс-компиляцией и запуском под Wine 11.23: `SysMon.exe --report` создал HTML + CSV (оценка 90, система Windows, диск `C:\`, температура CPU 67 °C), GUI запустился и проработал без ошибок. Примеры отчёта — `docs/windows/` (в архиве проекта — `11_Тестирование/windows/`). Подробный отчёт о проверке на Linux: `11_Тестирование/Отчёт_о_тестировании_Rust.md` (в архиве проекта).

## Структура репозитория

```
rust/                    Rust-версия 3.0: Cargo.toml, src/, assets/, dist/sysmon
  src/main.rs            окно, отрисовка, состояние, модальные окна, настройки оверлея
  src/theme.rs           темы, шрифты, маскот, помощники отрисовки
  src/monitor.rs         показатели, температуры, процессы, автозагрузка, очистка temp (Windows/Linux)
  src/report.rs          HTML-отчёт нового дизайна и CSV
  src/settings.rs        settings.ini: [ui] и [overlay]
  build.rs               иконка, манифест и VERSIONINFO 3.0 для Windows-exe
  build_windows.sh       кросс-сборка Windows-exe и установщика SysMon_Setup.exe
  windows/               Setup.rc и Guide_ru.txt для установщика 3.0
  linux/                 AppRun, sysmon.desktop, sysmon.appdata.xml для AppImage
  build_appimage.sh      сборка Linux AppImage (appimagetool)
  build_deb.sh           сборка .deb для Ubuntu/Debian (ar, tar, xz)
  build_arch.sh          сборка пакета Arch/CachyOS (makepkg)
  linux/PKGBUILD         рецепт пакета pacman
  dist/windows/          SysMon.exe и SysMon_Setup.exe (Windows x86_64, Rust 3.0)
  dist/SysMon-3.0.0-x86_64.AppImage  готовое Linux-приложение
  dist/sysmon-linux-x86_64  бинарник Linux x86_64 (копия dist/sysmon)
  dist/sysmon_3.0.0_amd64.deb  пакет для Ubuntu 20.04+ / Debian 11+
  dist/sysmon-3.0.0-1-x86_64.pkg.tar.zst  пакет для Arch Linux / CachyOS
docs/screenshots/        скриншоты Rust-версии
docs/windows/            примеры HTML/CSV-отчёта Windows-версии
docs/icon.svg            иконка (пиксельный маскот SysMon)
src/ build.bat res/      LEGACY: исходники C++/WinAPI-версии 2.0 для Windows
RELEASE_NOTES_v3.0_Rust.md  описание релиза 3.0
RELEASE_NOTES_v2.0.md       архивные заметки о C++-версии 2.0
LICENSE                  MIT
```

## Безопасность и ограничения

- Опасные действия (завершение процесса, удаление файлов) — только после подтверждения; временные файлы — только старше 7 дней, символические ссылки пропускаются.
- Программа не использует сеть и ничего не отправляет; отчёты и настройки остаются на компьютере.
- Linux проверен нативно (CachyOS, X11/XWayland); Linux-бинарник и AppImage пересобраны в Ubuntu 20.04 (glibc 2.31, символы до GLIBC_2.30). AppImage проверен: `--version`, `--report`, `--install`/`--uninstall` во временном HOME. Пакет `sysmon_3.0.0_amd64.deb` установлен и удалён через `dpkg` в чистом Ubuntu 20.04 (bwrap), `sysmon --version` работает. Пакет `sysmon-3.0.0-1-x86_64.pkg.tar.zst` проверен `pacman -Qip` и `bsdtar -tf`. Windows 3.0 проверен под Wine 11.23 (отчёт и запуск GUI); на нативной Windows 7/10/11 сборку, мастер установки и удаление ещё предстоит прогнать. Установщик и exe не подписаны — возможен SmartScreen.
- Завершение процессов: Linux — `kill -TERM`, Windows — `taskkill /F`; для чужих процессов могут понадобиться права.
- Температура на Windows зависит от доступных датчиков ACPI/thermal zone; если их нет — «—».
- Значения FPS и производных в оверлее без перехвата кадров недоступны (показывают «—»).

## Лицензия

[MIT](LICENSE). Автор — анонимный участник учебного проекта.
