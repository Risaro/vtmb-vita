# VTMB Scene • GameOS

## Русская версия

CPU46 и Scene устанавливаются отдельно. Русские идентификаторы VTMB00462 и VTMB00466, английские VTMB00461 и VTMB00465. Установите оба VPK одного языка на Vita с настроенным GameOS, игровыми файлами в `ux0:vtmb` и соответствующим патчем. Сборки содержат штатный установщик GameOS с подтверждением. Не переносите личные сохранения в тестовые профили.

1. Для CPU46 используйте `ux0:data/vtmb/arch46`. Для Scene используйте `ux0:data/vtmb/scene46`. Скопируйте в каждый каталог свой `config.txt` для одной карты. В комплекте есть режимы observe для измерения, verify для проверки кэша с оригинальными вычислениями и reuse для эксперимента. Начните с observe.
2. Для verify и reuse создайте на ПК индекс именно своих карт. Укажите пути к файлам нужного патча. Скопируйте полученные файлы .vsc в `ux0:data/vtmb/scene46`. Сами карты не изменяются. Если при запуске в строке `[scene-init]` указано `props=0`, кэш матриц отключён. Индекс читается только при старте.
3. Подключите питание. Дождитесь одной и той же сцены и состояния диалога. В CITY исходная точка может открыть диалог. При необходимости используйте одинаковое тестовое сохранение и более позднее окно. Оставьте камеру неподвижной, запишите положение, состояние NPC, частоты и версию GameOS.
4. После 600 кадров или позже скопируйте config.txt, log.txt и stderr.txt из соответствующего каталога, сделайте снимок экрана. Следующий запуск перезапишет журналы. Проверьте verify до использования reuse. Нужны совпадения моделей, проверенные матрицы и ноль расхождений. При сбое вернитесь к CPU46.
5. Чередуйте варианты в обоих порядках. Нужно по три прогретых прогона каждого варианта на каждой карте. Отдельно проверьте перемещение камеры, смену уровня, NPC, освещение, анимацию, столкновения, задания и загрузку тестового сохранения.

## English

Install CPU46 and Scene for the same language. The original game bubble stays separate. The VPKs include the standard GameOS installer with confirmation. Use your own matching game files and fonts under `ux0:vtmb`. Keep personal saves out of the test profiles.

Select one map. Copy the control config to `ux0:data/vtmb/arch46/config.txt` and the Scene config to `ux0:data/vtmb/scene46/config.txt`. Start in observe mode. For verify and reuse generate the optional sidecars from the exact patch maps on the PC. Copy both .vsc files under `ux0:data/vtmb/scene46`. A missing, unsupported or mismatched index keeps original model preparation. Verify must show prop matches, checked poses and zero mismatches before reuse.

Use external power and the same camera, dialogue, NPC state and clocks. CITY can enter dialogue at the stock spawn. Use matched test saves and a later frame window if needed. Save config.txt, log.txt, stderr.txt and a screenshot after at least 600 presents and before each relaunch. Record GameOS version and clocks. Alternate three warm trials per variant and map. Check movement, transitions, lighting, animation, collision, NPCs, missions and test saves separately.

## PC

Use Python 3.11 or newer. Replace the input paths with your own BSP files. Use a fresh output directory.

```sh
python3 scene_cache.py --out-dir local-cache maps/sm_hub_1.bsp maps/sm_pier_1.bsp
```

From the source checkout, use a unique folder for each run. Reports cover presents 361–600 by default. Use --start and --end aligned to multiples of 60.

```sh
python3 tools/vita_benchmark/scene_report.py build/device/scene-beach/log.txt BEACH --environment hardware > build/device/scene-beach/report.json
```
