# VTMB CPU46 • GameOS

## Русская версия

1. Установите две тестовые сборки своего языка. Базовая CPU46 использует VTMB00462 для RU и VTMB00461 для EN. Эксперимент Iterator использует VTMB00464 и VTMB00463. Обычная игра остаётся на месте. Нужны установленные игровые данные в `ux0:vtmb`, соответствующий мод, шрифты и GameOS. Внутри VPK есть штатный установщик GameOS с подтверждением. Не меняйте прошивку или настройки питания ради замера.
2. Создайте `ux0:data/vtmb/arch46`. Скопируйте туда один файл `config.txt` из папки BEACH или CITY. При повторном тесте сохраните предыдущие настройки и журналы. Тестовые сборки используют общий каталог `arch46/data` для своих сохранений. Не копируйте туда личные сохранения. Запуск без файла настроек открывает обычное меню.
3. Подключите питание. Запустите CPU46, дождитесь загрузки и оставьте камеру неподвижной. Сравнивайте только одинаковые позиции, состояние диалогов и набор объектов. CITY на оригинальной карте может открыть диалог. Для проверки конкретной точки используйте одно тестовое сохранение и одинаковое окно после загрузки. Карты на устройстве не изменяются.
4. После как минимум 600 кадров скопируйте `log.txt` и `stderr.txt` из `ux0:data/vtmb/arch46`. Каждый запуск перезаписывает эти журналы. Повторите с Iterator, затем в обратном порядке. Нужно минимум три прогретых прогона каждой сборки на каждой карте. Отдельно проверьте переходы, анимации, столкновения, NPC, задания и загрузку тестового сохранения.
5. Сохраняйте журналы вместе с конфигурацией, версией GameOS, частотами, состоянием батареи и снимком камеры. При смене частоты, отключении питания или расхождении сцены исключите прогон из сравнения.

## English

Install both test titles for the selected language. CPU46 uses VTMB00461 (EN) or VTMB00462 (RU). Iterator uses VTMB00463 (EN) or VTMB00464 (RU). The existing retail bubbles are separate. The VPKs include the standard GameOS installer with its approval flow. Use the existing GameOS setup, game at `ux0:vtmb`, matching patch and fonts. No game assets are bundled.

Create `ux0:data/vtmb/arch46` and copy ONE scenario's config.txt there. Without a config the game opens its menu. Both tests share their own `arch46/data` profile. Keep personal saves out of it. Back up previous test data before switching languages. Connect external power. Use identical camera, clock, dialogue and NPC conditions. The unmodified CITY spawn can start a conversation. Use a matched test save and a later frame window when necessary.

After at least 600 presents archive `log.txt` and `stderr.txt` under `ux0:data/vtmb/arch46` before the next launch overwrites them. Record the config, camera screenshot, GameOS version, battery and clocks. Alternate CPU46 and Iterator in both orders. Collect three warm runs of each per map and separate cold loads. Inspect scene transitions, animation, collision, NPCs, missions and test save/load. Reject unlike workloads, clock changes and power loss.

## Offline report

Run from the checkout with Python 3.11 or newer. Change the scene, filenames and output stem for every capture. Select later windows with `--start` and `--end` in multiples of 60. The first example covers presents 361–600. The phase clocks end one frame earlier because Present happens inside screen processing.

```sh
python3 tools/vita_benchmark/architecture.py build/device/CPU46-BEACH-1/log.txt BEACH --environment hardware --out build/device/CPU46-BEACH-1/report
python3 tools/vita_benchmark/architecture.py build/device/Iterator-CITY-1/log.txt CITY --environment hardware --out build/device/Iterator-CITY-1/report
```

Archive `symbols.sha256` with the results. Matching ELF files are kept locally in `build/bench/device46` and `build/bench/iterator46`. The counters include scheduler observations and phase elapsed time. Model time is sampled within screen processing. GPU execution time is unavailable. These builds are for measurement only.
