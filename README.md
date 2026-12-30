# Scorched Earth — Native Linux Edition

Самостоятельная нативная Linux-версия классической DOS-игры Scorched Earth 1.5 (Wendell Hicken, 1991–1995).
Не использует DOSBox. C++17, SDL2, CMake. Ядро (физика, ландшафт, оружие, ИИ, экономика) не зависит от SDL
и покрыто автоматическими тестами.

![play](docs/screens/e_06_play.png)

## Сборка и запуск (Ubuntu 24.04)

```bash
sudo apt install build-essential cmake libsdl2-dev libfreetype-dev
cmake -S . -B build && cmake --build build -j
./build/scorched-earth            # игра
ctest --test-dir build            # тесты ядра (без SDL)
```
Игре нужны `libsdl2-dev` и `libfreetype-dev`. SDL2_image / SDL2_mixer / SDL2_ttf **не требуются**: картинки — собственный
декодер `.MTN`, шрифт — JetBrains Mono из `assets/fonts` (лицензия OFL 1.1), звук — процедурный синтез через SDL-аудио.
Если `.MTN`-файлы не найдены, игра работает со случайным ландшафтом. Папка ресурсов ищется в `SCORCHED_ASSETS`,
рядом с исполняемым файлом (`assets/`), затем в `/usr/share/scorched-linux/assets`.
Настройки и раскладка клавиш сохраняются в `~/.config/scorched-linux/config.cfg`.

## Управление (по умолчанию, всё переназначается: Settings → Controls)

| Действие | Клавиши |
|---|---|
| Мощность ± | ↑/↓ (W/S), PgUp/PgDn быстро, Shift медленно, Alt по 1 |
| Угол | ←/→ (A/D) |
| Выстрел | Space / Enter, либо двойной клик по полю |
| Смена оружия | Tab / Shift+Tab (E / Q) |
| Панель танка / инвентарь | T / I (ЛКМ / ПКМ по имени игрока) |
| Прицел мышью | ЛКМ по полю (угол и мощность подбираются автоматически) |
| Батарея, парашют, щит, наведение, топливо, триггер | B, P, S+E (в панели), G, F, `-` |
| Инфо о танке 1…10 | 1…9, 0 или клик по танку |
| Отступление, статус, системное меню | R, U, F1 / Esc |
| Полный экран | F11 |

Режимы графики: **Classic** (1× пиксельный, ступенчатое небо, без свечения) и **Enhanced** (2×, сглаживание,
подсветка рельефа, свечение взрывов, частицы, следы снарядов) — переключаются в Settings → Graphics или F1.

## Структура

```
src/core      weapons, config, terrain (+.MTN), physics (снаряды, взрывы, жидкости), game (ходы, экономика), ai, audio
src/render    программный рендерер ARGB + шрифт 5x7
src/app       экраны: меню, магазин, бой, панели
src/platform  main_sdl.cpp — окно, ввод, аудио-устройство (единственный файл, использующий SDL)
tests         core_test (509 проверок), ai_probe, screens (скриншоты сценария без окна)
tools         mtn2png.py — конвертер .MTN в PNG
docs          TECHNICAL_REPORT.md — отчёт по анализу оригинала и переносу
```

## Что реализовано / что нет

См. `docs/TECHNICAL_REPORT.md`, разделы 5–6 (честный список отклонений от оригинала и нереализованного).
