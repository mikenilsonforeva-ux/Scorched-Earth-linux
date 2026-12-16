# MECHANICS_STATUS.md — Состояние механик (Linux-порт vs оригинал)

Дата: 2026-12-10
Ветка: `integration/agents-dec-2026` (проверено `git branch --show-current`)
Коммит: `4c0fb42 Add reverse engineering research and Claude task specification`
Источник правды по оригиналу: `docs/reverse-engineering/source-reports/*`, `docs/reverse-engineering/data/*` (TSV/exports).
Статусы: **CONFIRMED** / **HIGH CONFIDENCE** / **HYPOTHESIS** / **UNKNOWN**.

> Важно (из README): в отчётах адреса вида `seg:off`, имена `FUN_...` — идентификаторы Ghidra. Отличать оригинальный анализ и FPU-вариант (в summary: original NUM_FUNCTIONS 1218 / FPU 1178 — разные результаты). При противоречиях фиксировать, не “угадывать”.

---

## 0. Инфраструктура проекта (сборка/тесты/запуск) — факты

| Пункт | Факт (проверено) | Статус |
|---|---|---|
| CMake | `cmake --version 3.28.3`, `ctest --version 3.28.3`. Конфигурация: `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release` прошла успешно. | CONFIRMED |
| Сборка | `cmake --build build -j2`: успешно (scorched_core, core_test, ai_probe, screens, scorched-earth собраны). | CONFIRMED |
| Тесты | `ctest --test-dir build --output-on-failure`: 1/1 passed (`core`). Вывод README/доков: “509 проверок”. В `tests/core_test.cpp` счётчики `checks/fails` и итог `"%d checks, %d failures"`. Локальный запуск в этой среде дал “509 checks, 0 failures”. | CONFIRMED (по фактическому прогону) |
| Запуск игры | Не запускал GUI-исполняемый файл в этой сессии (нет требования в текущем шаге; сборка `scorched-earth` есть). | UNKNOWN (не проверялось в этой сессии) |
| Git состояние | `git status --short`: `?? PROJECT_AUDIT.md`, `?? SESSION_NOTES.md`, `?? opencode.jsonc` (untracked). Никаких изменений в отслеживаемых файлах в этой сессии не делалось. | CONFIRMED |

---

## 1. RNG / инфраструктура (оригинал)

| Механика (оригинал) | Доказательная база (источник) | Состояние в Linux-порте (файлы) | Статус соответствия | Комментарий/риски |
|---|---|---|---|---|
| Borland LCG / R250 (описание в отчётах) | `docs/reverse-engineering/source-reports/INFRASTRUCTURE.md`, summaries, exports | Не найдено прямых имён LCG/R250 в `src/core/*` (по чтению ключевых файлов). Используется `rng` из `common.h`/реализация в кодовой базе (не раскрыта в просмотренных фрагментах), тесты используют seed. | UNKNOWN/HYPOTHESIS (реализация не проверена) | CLAUDE_TASK_SPEC требует: если подтверждённая реализация оригинала используется, порт должен иметь совместимый режим + фиксируемый seed для тестов. Требуется точная проверка `src/core/common.*` / реализации RNG. **Не менять без доказательств.** |

### 1.1 S1 — RNG initialization cold-start (runtime capture, 2026-12-16) — PASS

**Статус:** **PASS** (оба холодных запуска прошли runtime gates и завершились штатно).

**Доказательства (опубликованы):** `docs/reverse-engineering/evidence/capture-2026-12-16/S1-completed/` (копия исходных артефактов из `/tmp/opencode/capture/s1/`; SHA-256 проверены, см. `manifest_sha256_verified.json` и README). Предыдущая попытка со статусом STOPPED сохранена отдельно в `docs/reverse-engineering/evidence/capture-2026-12-16/S1/` (историческая запись, не перезаписана).

**Подтверждено runtime (CONFIRMED):**
- Два независимых холодных запуска DOSBox-X (разные PID/логи; run1 завершён до старта run2).
- Runtime gates на каждый запуск: init BP hit `341C:0004` (CS:IP match, bytes match relocated `FUN_3bf9_0004`), `DS=575B`, stack return `2BC4:01E3`; post-init BP hit `2BC4:01E3` (bytes match).
- Оба процесса завершились штатно (`exit_code=0`, MCP EOF, `EXEC QUIT`).
- Pre-init: R250 state/index/LCG low/high совпадают между run1 и run2.
- Post-init: R250 state различается (248 word diff), LCG low/high различаются; R250 index одинаков (0) в обоих.
- DOS date совпала, DOS time различалась (наблюдение read-only через debugger).

**Не подтверждено / не измерено (NOT TESTED / NO CLAIM):**
- **S2 не выполнялся** (gameplay/потребление RNG не измерялось).
- Детерминированность при полностью одинаковых условиях **не проверена**.
- Влияние DOS time/seed на различия **не доказано** (наблюдается лишь корреляция по времени; причинный вывод запрещён).
- Результаты S1 **не являются основанием менять RNG Linux-порта**.

**Примечание по артефактам:** в исходном `comparison.md` была ошибка форматирования (поля DOS date/time показывали словари регистров). Исправлен генератор (`tools/capture/generate_s1_comparison.py`), `comparison.md` пересобран из `comparison.json`; исходные измерения/JSON не изменялись.

---

## 2. Оружие и оборудование (таблица/каталог)

| Механика | Оригинал (источник/адреса) | Linux-порт | Статус | Комментарий |
|---|---|---|---|---|
| Таблица оружия/аксессуаров (48 записей, структура +0x00..+0x20 и т.д.) | `source-reports/WEAPONS.md` (стр. layout), `data/database/weapon_table.tsv`, `weapon_behavior.tsv` | `src/core/weapons.h/.cpp`: `ItemDef`, `NUM_ITEMS`, список `kItems[NUM_ITEMS]` (включая аксессуары), `shieldStrength()` | CONFIRMED (наличие таблицы/ID) / HIGH CONFIDENCE (семантика p1/p2 — “our own tuning…” в комментариях) | В `weapons.cpp` комментарий: “numbers from SCORCH.DOC tables; p1/p2 are our own tuning of behaviours the manual describes only in words.” Это **не** прямое восстановление адресных обработчиков оригинала, а порт-реализация. Требуется пометка различий (bundle/arms упоминались в WEAPONS.md как отличия Smoke Tracer/Liquid Dirt/Dirt Charge/laser stub — надо сверить с текущими `kItems`). |
| Идентификаторы/семейства (WKind) | WEAPONS.md описывает handler families | `WKind` в `weapons.h`, обработка в `Game::fire/instantWeapon/impact/stepProj` (`src/core/game.cpp`, фрагменты в physics.cpp файле смешаны в текущем layout) | HIGH CONFIDENCE | Разные “kind” обрабатываются разными ветками — архитектурно ближе к идее разных обработчиков, но логика реализована в C++ (не 1:1 копия сегментов). |
| Shield strength (числа) | DAMAGE_SHIELDS/WEAPONS описывают типы щитов; точные HP поглощения — в коде оригинала (segments 4191/3a16 упоминаются в DAMAGE_SHIELDS.md) | `shieldStrength()` в `weapons.cpp`: MagDef 40, Shield 100, Force 150, Heavy 300, SuperMag 400 (комментарий “Approximations…” в `weapons.h`) | HYPOTHESIS | Явно помечено как аппроксимации в коде/хедерах. |

---

## 3. Физика снарядов и игровой цикл (баллистика)

| Механика | Оригинал | Linux-порт | Статус | Комментарий |
|---|---|---|---|---|
| Модель step/интеграция (vx/vy, гравитация, ветер, dt) | `PHYSICS_PROJECTILES.md`: `FUN_2a4a_0b1f`, gravity/wind/time-step таблица (ce9c, cea4, ceac и т.д.), clamp скорости | `src/core/physics.cpp`: `ballStep()` использует `p.windAccel*dt`, `p.gravity*dt`, вязкость `p.viscosity`, отражения/стены `Walls`, границы (`BallStatus`). | HIGH CONFIDENCE (структурно похоже: интеграция + ветер+гравитация), но числа/порядок/единицы могут отличаться | В коде: `b.vx += p.windAccel*dt; b.vy += p.gravity*dt;` затем вязкость, затем позиция. Это аналог “ускорение влияет на скорость, скорость на позицию”, но точное соответствие оригинальным константам/масштабам (`0.02` dt и др.) **не доказано** без эталонных измерений. Статус: реализация отличается по деталям/параметрам (портовая модель). |
| Предсказание траектории | Не описано явно как в оригинале (в отчётах focus на runtime) | `Game::predict()` в `physics.cpp` | HYPOTHESIS (функциональность есть, соответствие оригиналу UNKNOWN) | Нужны эталонные траектории DOSBox-X для сверки. |
| Жизненный цикл снарядов/роллеры/копание/жидкости и т.д. | Описано в PHYSICS_PROJECTILES.md и WEAPONS.md (handlers, callbacks) | Реализовано в `Game::stepProj/impact/spawnProj/instantWeapon/stepFluids` (большой объём в `physics.cpp`) | HIGH CONFIDENCE (много механик присутствует в коде), точное поведение vs оригинал | Требуется построчная сверка ключевых кейсов (LeapFrog/MIRV/rollers/diggers/fluids) с отчётами и эталонами; сейчас многие параметры — “tuning”. |

---

## 4. Урон, щиты, смерть, падения

| Механика | Оригинал | Linux-порт | Статус | Комментарий |
|---|---|---|---|---|
| Falloff урона от расстояния (linear по радиусу, ground-zero 100 в отчёте) | `DAMAGE_SHIELDS.md`: `FUN_4d1e_015a` формула `(R-d)*100/R`, затем `FUN_4912_04b2` | `Game::explode()` в `physics.cpp`: `reach=r+6`, `dmg = r*2.5f*dmgMul*(1-d/reach)`, при `d<4` `dmg = r*2.5f*dmgMul` | **НЕ СОВПАДАЕТ** (другая формула/масштаб) | Это ключевое расхождение. Оригинал: урон пропорционален `(R-d)/R*100`. Порт: другая зависимость и множители (r*2.5 и т.п.). **CONFIRMED расхождение** по коду и отчёту. |
| Поглощение щитом, остаток урону, уничтожение щита | `DAMAGE_SHIELDS.md`: `FUN_4191_0034` — если dmg < shieldHP то 0 проходит; иначе remainder проходит, shield обнуляется | `Game::damageTank()` в `physics.cpp`: если `shieldEnergy>0` (и не особый случай) `absorbed = min(shieldEnergy,dmg); shieldEnergy-=absorbed; dmg-=absorbed; ... if shieldEnergy<=0 shieldType=-1` | HIGH CONFIDENCE (логика близка: поглощение до исчерпания, остаток идёт в HP) | Детали (когда “own shot ignores shield”, флаги flame и т.д.) отличаются от описания оригинала — нужно сверять случаи. |
| Батареи восстанавливают HP перед смертью | `DAMAGE_SHIELDS.md`: `FUN_3a16_0fe8` + батареи (`DAT_5f38_5188`), каждая батарея +10 HP до смерти | Не очевидно из просмотренных фрагментов `physics.cpp` (нет явного кода “consume battery to prevent death”). Поиск по “BATTERY” в damage/death пути нужен. | UNKNOWN | Требует проверки реализации в `game.cpp`/`ai.cpp`/других местах. |
| Смерть танка, очки | `DAMAGE_SHIELDS.md` упоминает HP/init; scoring описан частично | `killTank()`, `applyScoreDamage()` в `physics.cpp` | HIGH CONFIDENCE (механика очков/смерти есть), соответствие формул оригиналу | Формулы очков/штрафов в порте — свои (см. код), оригинальные формулы не сверены. |

---

## 5. Огонь/управление выстрелом, оборудование (guidance и т.д.)

| Механика | Оригинал | Linux-порт | Статус | Комментарий |
|---|---|---|---|---|
| Расход боеприпасов / выбор оружия | FIRE_CONTROL.md + WEAPONS | `Game::fire()` в `physics.cpp`: проверяет `pl.inv[t.weapon]`, списывает, fallback на BABY_MISSILE и т.д. | HIGH CONFIDENCE (базовый расход есть) | Нужно сверить спец-случаи (Tracer/Smoke Tracer, контактный триггер и т.д.) с FIRE_CONTROL.md. |
| Guidance режимы (Heat/Bal/Horz/Vert/Lazy Boy и т.д.) | `FIRE_CONTROL.md`, `PHYSICS_PROJECTILES.md` (equipment indices, guidance logic) | `needsTarget()/needsBatteries()`, `spawnProj()` (guidance выбор, Ballistic Guidance подбирает power перебором `predict()`), `guide()` в stepProj (Heat/Horz/Vert/Lazy Boy логика) | HIGH CONFIDENCE (логика присутствует), детали | Баллистическое наведение в порте реализовано как подбор мощности по `predict()` (игровая логика в порте) — нужно сверить с описанием оригинала (“Bal Guidance описан как помощь в расчёте мощности перед выстрелом…” в CLAUDE_TASK_SPEC). |
| Batteries для Plasma/Laser | FIRE_CONTROL/WEAPONS | `needsBatteries()`, `fire()`/`instantWeapon()`: для Plasma/Laser списание батарей (`pl.inv[BATTERY]`, `fp.batteries`) | HIGH CONFIDENCE | Сверить формулы урона/радиуса с оригиналом/WEAPONS. |
| Contact Trigger, Parachute, Auto Defense, Fuel Tank и др. | FIRE_CONTROL.md перечисляет | Частично видно: `trigger` usage в `spawnProj()` (списывает CONTACT_TRIGGER), parachute упоминается в тестах (`testShields` в core_test). | HIGH CONFIDENCE частично / UNKNOWN для ряда пунктов | Нужна системная сверка по каждому пункту FIRE_CONTROL.md. |

---

## 6. AI

| Механика | Оригинал | Linux-порт | Статус | Комментарий |
|---|---|---|---|---|
| 7 персон + диспетчеризация/структуры | `AI.md` (persona table, fields, delegation, helpers) | `src/core/ai.cpp` (не просмотрен полностью в этой сессии), `AiType` в `weapons.h/common`? (нужно проверить), тесты `testAiGames` в core_test | HIGH CONFIDENCE (есть AI и тесты игр), семантика | README/TECHNICAL_REPORT не раскрывают детали; требуется сверка `ai.cpp` с AI.md (имена/стратегии — помечены как high-confidence hypothesis в AI.md, сохранять оговорку). |

---

## 7. Сохранение/загрузка, конфиг, локализация (не в оригинальном scope, но в порте)

| Пункт | Состояние | Статус |
|---|---|---|
| Save/Load, Config, i18n | Есть в тестах (`testConfig`, save/load блоки в core_test) и реализация (`config.*`, `i18n.*`) | CONFIRMED (функциональность покрыта тестами) |

---

## Краткие выводы по MECHANICS_STATUS (важные расхождения)

- **CONFIRMED расхождение (критично):** формула урона взрыва в порте (`explode()` в `physics.cpp`) отличается от оригинала (`FUN_4d1e_015a`: dmg = round((R-d)*100/R), далее через shields/HP). Порт использует `r*2.5f*dmgMul*(1-d/reach)` и особый случай `d<4`. Это требует эталонных измерений и решения (не “подгонять” без данных).
- **Аппроксимации в данных:** `shieldStrength()` помечены как approximations; `weapons.cpp` помечает `p1/p2` как “our own tuning…”. Эти места нельзя считать восстановленными из оригинала.
- **RNG/Borland LCG/R250:** в просмотренных файлах не подтверждено соответствие; требуется отдельная проверка реализации RNG и политика совместимого режима/seed.
- **Тесты:** фактически 509 checks / 0 failures при `ctest` (совпадает с README/TECHNICAL_REPORT упоминаниями).