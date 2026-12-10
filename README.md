# САПР топологического проектирования СБИС (Команда 1)

C++17 / CMake 3.20+ / MSVC, GCC, Clang

Двумерное размещение прямоугольных макроблоков на кристалле с использованием представления Sequence Pair и генетического алгоритма.

[Руководство пользователя](docs/USER_GUIDE.md) | [Интерактивный интерфейс (TUI)](docs/TUI_GUIDE.md)

---

## Сборка и запуск

```powershell
cmake -B build -S . -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build --config Release

# Запуск интерактивного интерфейса (если не передавать аргументы)
.\build\ga_sp_topology.exe

# Либо запуск в пакетном CLI-режиме с параметрами
.\build\ga_sp_topology.exe --input data/sample_team1.json --output output.json --svg placement.svg
```

В Windows для этих команд требуются `g++`, `cmake` и `ninja` в `PATH`. Если каталог `build` был настроен с другим компилятором, добавьте `--fresh` к первой команде (CMake 3.24+).

При запуске без аргументов в интерактивном терминале Windows открывается встроенный TUI-интерфейс (подробнее в [описании TUI](docs/TUI_GUIDE.md)).

---

## Реализованные модули

| Модуль | Реализация | Назначение |
| :--- | :--- | :--- |
| **Декодер** | Sequence Pair -> DAG $O(N^2)$ | Построение размещения без наложений с выравниванием координат по `grid_size`. |
| **Память ядра** | `EvaluationScratchpad` | До начала цикла поколений выделяется отдельный буфер оценки для каждого потока OpenMP. |
| **Генетический алгоритм** | ГА + OpenMP | Параллельная оценка популяции, селекция (турнирная, рулеточная), кроссоверы (OX, PMX), мутации (swap, rotate), элитизм. |
| **Целевая функция** | Взвешенный HPWL + площадь + штраф | Минимизация взвешенной суммы HPWL и площади; барьерный штраф за выход за границы кристалла. |
| **Верификатор** | `PlacementVerifier` $O(N^2)$ | Проверка наложений (AABB), границ кристалла, кратности `grid_size` и пересчет HPWL. |
| **Экспорт** | JSON + SVG | Запись результата и телеметрии в JSON; генерация векторного чертежа в SVG. |

---

## Дополнительные возможности

Помимо базового размещения поддерживаются:
- рулеточная селекция (`"selection_method": "roulette"`) наряду с турнирной;
- начальная популяция сочетает случайные перестановки и парные последовательности, полученные укладкой блоков в ряды; для укладки блоки упорядочиваются по размерам или связям;
- при отборе лучших особей допустимые размещения имеют приоритет; на плато ГА временно повышает вероятность мутаций и снижает вероятность кроссовера;
- вывод ошибок в формате JSON (`--error-format json`);
- параллельная оценка популяции через OpenMP;
- экспорт размещения в SVG (`--svg`).

---

## Параметры CLI

| Параметр | По умолчанию | Описание |
| :--- | :--- | :--- |
| `--input <path>` | `data/sample_team1.json` | Входной JSON-файл. |
| `--output <path>` | `output.json` | Выходной JSON-файл. |
| `--svg <path>` | `placement.svg` | Выходной SVG-файл. |
| `--no-svg` | — | Отключить экспорт SVG. |
| `--seed <int>` | `42` | Зерно генератора случайных чисел. |
| `--threads <int>` | `0` (авто) | Число потоков OpenMP. |
| `--error-format <mode>` | `text` | Формат ошибок в `stderr`: `text` или `json`. |
| `--help` | — | Справка по параметрам. |

Пример запуска на 600 блоках:
```powershell
.\build\ga_sp_topology.exe --input data/test_hard_600.json --output out_hard.json --svg out_hard.svg --seed 1234
```

---

## Тестовые наборы (`data/`)

- `data/sample_team1.json` — 3 блока, 2 цепи.
- `data/test_easy_15.json` — 15 блоков, 8 цепей.
- `data/test_medium_150.json` — 150 блоков, 80 цепей.
- `data/test_hard_600.json` — 600 блоков, 350 цепей.
- `data/test_dense_1000.json` — 1000 блоков, 500 цепей, плотность > 80%.

---

## Тестирование и верификация

В проекте 8 тестовых таргетов CTest:
```powershell
ctest --test-dir build -C Release --output-on-failure
```

Граничные случаи из `tests/fixtures/fuzz` можно запустить из меню **Other (tests)** или из консоли с записью отчёта:

```powershell
python tests/run_fuzz.py --exe build/ga_sp_topology.exe --report build/fuzz-report.md
```

Перед записью выходных файлов запускается `verifier::PlacementVerifier`:
- проверка пересечений блоков ($O(N^2)$);
- проверка выхода за границы кристалла и положительности размеров;
- проверка кратности координат `grid_size`;
- пересчет HPWL.

При провале проверки программа возвращает код `1` (`VERIFIER_TOPOLOGY_INVALID`) и не создает `output.json` и `placement.svg`.

---

## Телеметрия и замер ресурсов

Встроенные метрики выводятся в `stdout` и записываются в секцию `telemetry` выходного JSON:
- `runtime_ms` — время работы ГА (`std::chrono::high_resolution_clock`);
- `memory_mb` — пиковое потребление памяти процесса (Win32 API `GetProcessMemoryInfo`).

Замер через PowerShell:
```powershell
Measure-Command { .\build\ga_sp_topology.exe --input data/test_medium_150.json }
```

---

## Валидация входа и коды ошибок

Входной JSON проверяется в `io::JsonIO::parse_input_string`:
- корневое значение — объект; максимальная глубина вложенности — `256` (`JSON_DEPTH_EXCEEDED`);
- `nets` (если задан) — массив объектов; `ga_params` — объект; `id` — непустая строка или целое число без дубликатов; `rotation_allowed` — `bool`;
- `chip_width`, `chip_height` $\in (0, 10^{100}]$; `grid_size` $\in [10^{-7}, 10^{100}]$; `weight` $\in (0, 10^{100}]$; `population_size >= 4`; `generations >= 1`; `2 <= tournament_size <= population_size`; `0 <= elit_count < population_size`; вероятности $\in [0.0, 1.0]$; `hpwl_weight + area_weight > 0`;
- каждый блок должен помещаться в кристалл (с учетом `rotation_allowed`), сумма площадей блоков не должна превышать площадь кристалла (`VALIDATION_INFEASIBLE_DESIGN`).

При ошибке программа возвращает код `1`, не создает выходные файлы и выводит сообщение в `stderr` (`core::CadError` в [ErrorContract.hpp](include/core/ErrorContract.hpp)):
- `--error-format text`:
  ```text
  [ERROR] [SCHEMA_TYPE_MISMATCH] (stage=schema, field=nets): 'nets' section must be an array
  ```
- `--error-format json`:
  ```json
  {"status":"error","error":{"code":"SCHEMA_TYPE_MISMATCH","stage":"schema","field":"nets","message":"'nets' section must be an array"}}
  ```

Коды `ErrorCode`: `CLI_INVALID_ARGS`, `IO_FILE_OPEN`, `IO_FILE_READ`, `IO_EXPORT_FAILED`, `JSON_SYNTAX_ERROR`, `JSON_DEPTH_EXCEEDED`, `SCHEMA_MISSING_FIELD`, `SCHEMA_TYPE_MISMATCH`, `VALIDATION_INVALID_CHIP`, `VALIDATION_INVALID_BLOCK`, `VALIDATION_INVALID_NET`, `VALIDATION_INVALID_GA_CONFIG`, `VALIDATION_INFEASIBLE_DESIGN`, `VERIFIER_TOPOLOGY_INVALID`, `INTERNAL_ERROR`.

---

## Выходные данные

- `output.json` — размещённые блоки (`blocks`), история лучшего фитнеса (`fitness_history`), метрики (`hpwl`, `area`, `metrics`) и телеметрия (`telemetry`). Поля каждого блока выводятся в порядке `id`, `width`, `height`, `rotated`, `x`, `y`.
- `placement.svg` — векторная схема размещения блоков и связей.

---

## Разработчики

- **Команда 1** (группа ЭН-44)
- Дисциплина: «Топологическое проектирование СБИС»
