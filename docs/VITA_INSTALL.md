# Установка на Виту

Нужно: HENkaku/Enso, VitaShell, плагины не обязательны. Сборка: `TARGET=vita sh tools/link.sh` → `build/vita/vtmb.vpk`.

1. Поставить `vtmb.vpk` через VitaShell.
2. Скопировать на карту (FTP VitaShell или USB):
   - `ux0:vtmb/` ← содержимое `game/` (включая `Bin/`, `Vampire/`, `Unofficial_Patch/` и файлы Miles в корне). Для русской версии также нужна `Unofficial_Patch_RU/`;
   - `ux0:data/vtmb/fonts/` ← `third_party/fonts/*.ttf`.
   При переносе через `tools/ftp_push.py` задайте `VITA_ROOT=/ux0:/vtmb` для обработки длинных путей. Папку `game` из результата `tools/stage_vita_data.sh` переносите как `ux0:vtmb`.
3. Запуск. Лог пишется в `ux0:data/vtmb/log.txt` — его и присылать при падении.

`ux0:data/vtmb/config.txt` (необязательно), строки `KEY=VALUE`:
- `BL_HEAP_MB=224` — ручной лимит основной части гостевой кучи в МиБ. Для автоматического подбора удалите эту строку;
- `BL_TEX_MAX=512` — максимальный размер текстуры (верхние мипы выше не грузятся), 256 для экономии;
- `BL_CMDLINE=-game Unofficial_Patch -heapsize 24576` — пример замены командной строки. Без этой строки папку мода определяет установленная версия;
- `BL_TEX_KEEP=1`, `BL_BUF_KEEP=1` — держать копии текстур/буферов в RAM (если увидишь мусор вместо текстур);
- `BL_AUDIO=0` — без звука;
- `BL_GL_TRACE=1`, `BL_FRAME_STATS=1` — трассировка GL / число draw в лог.

Управление: левый стик — WASD, правый — мышь, R — ЛКМ, L — ПКМ, крест — E, треугольник — пробел,
круг — Ctrl, квадрат — R, Start — Esc, Select — Tab, крестовина ←/→ — 1/2, ↑/↓ — колесо,
тач — курсор + клик.

## PSP2-GameOS

[GameOS](https://github.com/shoui520/PSP2-GameOS) — экспериментальная среда для разработчиков под Enso 3.60/3.65 с SD2Vita в качестве `ux0:`. Устанавливается отдельно по инструкции автора. В сборку игры не входят загрузчик и ядро. Сборка использует [SDK](https://github.com/shoui520/PSP2-GameOS/tree/b64566ac2ccc62e7fa6e801b0fbd1fea09a23b0e/sdk) под GPL-3.0-or-later.

Для сборки нужны CMake, VitaSDK и уже перекомпилированные модули игры с актуальными заменами. Один раз получите исходники SDK, если их ещё нет.

```sh
git clone https://github.com/shoui520/PSP2-GameOS.git reference/PSP2-GameOS
git -C reference/PSP2-GameOS checkout b64566ac2ccc62e7fa6e801b0fbd1fea09a23b0e
```

Для другого расположения укажите `GAMEOS_SDK_DIR` с путём к каталогу `sdk` в исходниках. Для модулей из `tools/x87/build_x87.sh` используйте тот же `X87_OUT`, что и при их сборке.

```sh
GAMEOS=1 sh tools/build_runtime.sh
GAMEOS=1 X87=1 sh tools/link.sh
```

В `build/vita-gameos/` появятся `vtmb.vpk` и `vtmb_ru.vpk`. У них те же идентификаторы, что у обычных версий. Установка заменит соответствующую версию. Файлы в `build/vita/` останутся прежними. Собранные пакеты содержат код игры и предназначены только для личного использования.

При запуске из LiveArea игра предложит профиль Default, если загрузчик и профиль готовы. После подтверждения консоль перезапустит игру в GameOS. При отказе или отсутствии GameOS игра запустится как обычно. `BL_GAMEOS=0` в конфигурации отключает вопрос. При запуске через меню GameOS повторного запроса нет.

Проверяйте `[gameos] active`, `[mem]` и `[heap]` в логе. Приложение измеряет свободную память, оставляет 40 МиБ основной памяти для графики и потоков и передаёт выбор выравнивания GameOS. Частотами управляет GameOS. Для выхода используйте меню PS → Exit GameOS.

Тест логики запуска на ПК с заголовком SDK и подменой вызовов загрузчика

```sh
cc -DBL_GAMEOS -Iruntime/plat -Ireference/PSP2-GameOS/sdk/include \
    tests/gameos_start_test.c runtime/plat/gameos_start.c -o build/gameos_start_test
build/gameos_start_test
```
