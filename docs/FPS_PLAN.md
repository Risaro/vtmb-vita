# 7 → 30 fps

Железо (16.11): меню 12 fps, создание персонажа ~8 fps, sp_theatre не доходил (память пулов
vitaGL). Цель — 30 fps = 33 мс/кадр; сейчас ~140 мс. От M4 Pro (референс): игровой поток
5.4–6.1 мс/кадр в покое, 16–50 мс в busy; Cortex-A9 примерно на порядок медленнее — один
переведённый код может съесть весь бюджет. Опыт VCS на той же вите: код ≈30× медленнее
десктопа на ядро, 50–70 мкс на draw. Вывод: резать нужно и код, и рендер, и память одновременно.

## 0. Измерить прежде всего (полдня, без виты ничего не поймёшь)

- `BL_FRAME_STATS=1` на консоли: `[gl] frame N: X ms/frame, N draws; draw …, swap …, uploads …`
  каждые 60 кадров + `[mem]`/`[tex]`/`[buf]` каждые 120. Это разделит «код» / «draw» / «swwap» /
  «upload» — сейчас все догадки, дальше цифры.
- Профиль кода: в ELF сохранены `loc_<VA>`-имена (recompile_module.sh:93), `arm-vita-eabi-addr2line`
  по адресам из краш-треаса/таймера покажет горячие x86-функции игры → кандидаты на нативные хуки.
- Стенд linux32 (TARGET=linux32) гоняется на ПК: тот же IR, i686 — удобно искать регрессии до виты.

## 1. Дёшевыи рычаги (один вечер)

- **Частота.** `scePowerSetArmClockFrequency(444)` уже стоит (plat_vita.c:381). Попробовать
  480/500 — NFS на этой же вите давал +25–30% с плагином на 500 МГц. Ядро может урезать — проверить
  логом фактической частоты.
- **Пиннинг потоков** (VCS): игровой поток → core 0, звук/Miles → core 1, FS-воркер → core 2.
  `pthread_setaffinity_np` в vitasdk есть; сейчас пиннинга нет вообще. Миграции на A9 дорогие.
- **fps_max 30** (`BL_CMDLINE=... +fps_max 30`): движок крутится в spin при fps_max 63; cap 30
  превращает spin в сон/vsync. Физика Source работает по dt — проверить скорость мира.
- **Хост-версия стенда**: собрать linux32 и прогнать sp_theatre/sm_hub на ПК — если там быстрее
  в N раз, значит узкое место именно A9/витаGL, а не код.

## 2. INLINE_FLOAT — инлайновый x87 (готово, ждать только DLL игры)

- x87-хелперы = 15–40% игрового времени (mac-порт; на A9 доля выше — вызов дороже).
- `llasm -inline-float` встраивает x87 прямо в код. На arm64 вышло на 6% медленнее (вызовы
  дешёвые), на A9 расклад другой: минус call/ret, минус косвенность через `_cpu`, минус
  spill/fill вокруг каждого хелпера. Мера на железе, не на вере.
- Баг C0–C3 починен: `tools/llasm-inline-x87-flags.diff` → `build/tools/llasm-ix`
  (build_tools.sh теперь собирает его сам), `INLINE_FLOAT=1 tools/recompile_module.sh …`.
- Риск: код толстеет → I-cache A9 32 КБ. Смотреть `arm-vita-eabi-size` до/после и fps на
  одинаковых сценах; если толстеет — только для горячих модулей (engine/client/vampire).
- `-inline-float2` (интринсики) — та же проверка отдельно.

## 3. GXM вместо vitaGL (GXM_PLAN.md — главный рычаг и память, и draw)

- vitaGL на каждый draw: state-cache, маска на scissor, пересборка vertex-формата, копии VB/IB
  (37 МБ буферов!), пулы текстур со своим циклом. Прямой GXM: вершины/индексы GPU читает из
  кучи гостя без копий, свои ring-буферы, свои аллокаторы, свой state.
- Ожидаемо: draw 50–70 мкс → существенно меньше; +37 МБ памяти → вернуть BL_TEX_MAX 64/128
  (картинка лучше) и запас для гостевой кучи (пик 244 МБ при ~210–220 доступных — впритык).
- Фазы 0–4 уже расписаны в GXM_PLAN.md; оба бэкенда живут рядом, выбор `BL_GXM=1`.

## 4. «Свой движок» — нативные хуки горячего кода

- Образ уже показывает, где время: `loc_<VA>` + addr2line → топ-20 горячих x86-функций.
- Паттерн готов (bl_client.c, bl_vampire.c, bl_vgui.c, bl_console.c, bl_subtitle.c,
  bl_filesystem.c, bl_zlib.c): замена процедуры через `external_procedures.sci` + хелпер на C.
- Кандидаты (гипотезы, подтвердит профиль): MMX-микшер движка (bl_mmx — интерпретатор!),
  физика vphysics, загрузка/кэш — смотреть по цифрам, не угадывать.

### Сделано 28.12: client и vampire из декомпиляции

Вместо ручных хуков взят код [vampire-decomp](https://github.com/otonomy/vampire-decomp) (CC0, лежит в
`reference/vampire-decomp`): нативны 7870 из 11923 функций client и 11980 из 16586 vampire, остальные —
рекомпилированные, как раньше. engine, StudioRender, shaderapidx9, vphysics исходников не имеют.

- Сборка: `tools/native/build_native.sh <client|vampire> [vita|linux64]`, потом `NATIVE=1 tools/link.sh`.
  Блоки и таблицы перед этим: `split.py` → `cc.sh` → `tables.py`; мост — `build.sh` (`bridge.cpp`).
- ПК, до → после: sp_theatre 10,6 → 9,5 мс, sm_pawnshop_1 17,7 → 15,9 мс; вызовов x87 на кадр
  ~890 → ~580 тыс. и ~1210 → ~860 тыс. **На Vita не замерено и не запускалось.**
- Побайтовое совпадение не значит правильный смысл. `bridge` отбраковывает опасные виды (неявные регистры и
  аргументы, `f(g(x))` против `f(g(), x)`, `static` у глобалов игры, …). Плохую функцию — в `deny.txt`.
- Отладка на стенде: `BRIDGE_CHECK=1 BRIDGE_NODIRECT=1` + `stand_check.c` ловит вызовы с неверным стеком,
  `stand_play.c` (`PLAY=<файл>`) играет сценарий консольных команд.
- Падает или не догружается и на исходном коде (не от замены): la_hospital_1 и la_skyline_1 (бой, загрузка), `kill` после загрузки
  на hw_metalhead_1, la_parkinggarage_1 и sm_hub_2; простой запуск sm_hub_1, sm_medical_1, la_malkavian_1,
  ch_fishmarket_1, ch_temple_4, hw_609_1, la_chantry_1, sm_basement_1, sm_pier_1, sp_taxiride.

### Сделано 28.12: x87 и склейка блоков (`tools/x87`), вместо INLINE_FLOAT из пункта 2

`x87opt` — проход LLVM над IR модулей: (1) блоки, которые llasm делает отдельными функциями, снова становятся
одной функцией, циклы — циклами; (2) стек x87 живёт в регистрах, в `_cpu` пишется только перед вызовами и
выходами; `fcom/fnstsw/test ah` — одно сравнение; (3) LLVM знает, что `_cpu` не виден через указатели игры.
Хелперами остались редкие fsin/fcos/fyl2x/fistp/fnsave.

- Сборка: `KEEP_H=1 tools/native/build_native.sh client|vampire <цель>`, `tools/x87/build_x87.sh <цель>`,
  `X87=1 tools/link.sh`. Проверка прохода: `tools/x87/fuzz.py <seed> <программ> <папка>`.
- ПК, исходный → нативный → с x87opt: sp_theatre 11,6 → 10,5 → 6,8 мс; sm_pawnshop_1 18,6 → 16,4 → 11,3 мс.
- ARM: вызовов x87 в коде StudioRender 32781 → 391, engine 31799 → 295; .text engine 7,1 → 5,5 МБ.
  **На Vita не замерено.**
- Шаг «calls»: вызов игры (push адреса + прыжок) стал обычным вызовом, `ret` — обычным возвратом. Адрес возврата —
  только блок сразу после вызова: `push offset f; jmp` — это аргумент (на этом падал ch_fishmarket_1).
  Объекты с этим шагом: `X87_OUT=x87d` для `build_x87.sh` и `link.sh`.

### Сделано 28.12: сеть и текстуры

- `runtime/bl_sendtable.c`: сервер каждый кадр кодировал все объекты в пакеты и сравнивал побитно (12–17% кадра).
  Теперь сравниваются значения, без изменений берётся прошлый пакет (~95% объектов). `BL_SV_PACK=0` — выключить,
  `=2` — сверять с движком, `BL_SV_STATS=1` — счётчики.
- `d3d9_render_gl.c`: страница карты освещения заливалась в GPU после каждого куска мигающего света, теперь один раз
  перед отрисовкой. ПК: sm_pier_1 221 → 46 мс, sm_beachhouse_1 130 → 37, sp_soc_2 97 → 17,5, ch_temple_3 27 → 10.
- `bl_kernel32.c`: Miles ищет `*.asi` в корне игры; если их там нет, берутся из `Bin`. Без `mssmp3.asi` первый MP3
  ронял игру: от этого падали sm_hub_1, ch_fishmarket_1, ch_temple_4, sm_basement_1, sm_pier_1, sp_taxiride.
- Остаётся и на исходном коде: сохранить и загрузить на la_hub_1 (`Cache_Alloc: already allocated`), `kill` на
  hw_metalhead_1 и la_parkinggarage_1, «not precached» на hw_609_1 и la_chantry_1.
- **На Vita ничего из этого не замерено.**

## Порядок работ

1. Вита заряжена → `tools/ftp_pull.py` (новый) тянет `ux0:vtmb` → `game/`, лог → пересборка
   всех 27 модулей (на этой машине ~30–60 мин) → baseline `BL_FRAME_STATS` на консоли.
2. Пункт 1 (частота/пиннинг/fps_max) — один заход на консоль.
3. Пункт 2 (INLINE_FLOAT) — пересборка + сравнение на тех же сценах.
4. Пункт 3 (GXM 0–2: ядро → шейдеры → отрисовка) — основная работа следующей фазы.
5. Пункт 4 — по итогам профиля, постоянно.

## 5. Рекомендации из PSPBench (замеры на настоящей PSP-3008)

Пользователь: github.com/SandstoneDev/PSPBench — бенчмарки PSP; PSP ≈ сестра Vita по A9/SGX543,
выводы переносимые.

- **Вершины в RAM рисуются на 44% быстрее, чем из VRAM.** Подтверждает GXM_PLAN: вершины/индексы
  должны читаться GPU прямо из кучи гостя, без копий VB/IB (у vitaGL как раз 37 МБ копий).
- **Формат текстур важнее размера кеша:** 16/32-битные и DXT отнимают до 92% скорости; нужны
  палитры 4/8 бит, swizzle и mip-уровни. → Проверить формат текстур Bloodlines (модели — DXT1?),
  мипмапы (у Source обычно есть), и что vitaGL/GXM не гоняет RGBA8 там, где хватит DXT/палитры.
  Кандидат: конвертация в палитру/4-бит для UI и мелких текстур, BL_TEX_* уже есть для замеров.
- **Каждое открытие файла на карте — 15–18 мс → паковать в один архив.** У нас VPK уже один
  архив; проверить, что random-seek внутри VPK не порождает открытых дескрипторов на каждый
  файл (кеш каталога/заголовков) и что FS-воркер не синхронный.
- **Разгон ×1,37 ускоряет и графический чип** (ARK «443»). → PSVshell не только CPU 444→480/500,
  но и GPU-частоту; мерить связку (CPU+GPU OC) на sp_theatre.
- **Кадру уровня GTA (30 тыс. треугольников) нужно 3,7 мс видеочипа** → сам шейдерный/треугольный
  поток не узкое место; узкие места — draw-call'ы (220/кадр), свопы, uploads и код CPU. Сходится
  с планом: GXM (меньше draw) + профиль loc_<VA>.
- **Мерить на железе, не на эмуляторе** — у нас и так реальная вита; linux32-стенд только для
  регрессий кода.

## Риски

- INLINE_FLOAT: раздутие кода может перебить выигрыш (I-cache) — мера на железе.
- GXM: новый бэкенд = новые баги; depth через свои RT (VCS: depth сбрасывается в 1.0 при
  смене таргетов, invert Z), 49152 вершин на draw, свои лимиты GXM.
- 500 МГц: стабильность/нагрев на длинных сессиях.
- Память: если GXM не освободит копии, гостевая куча упрётся в 244 МБ пик и дальше упирается
  в текстуры — тогда вернуться к диете (BL_TEX_MAX ниже).
## Замеры на самой Vita, 28.12.2026 (`sp_theatre`, 444 МГц, vitaGL)

| Билд | мс/кадр | что поменялось |
|---|---|---|
| before_native (старый) | 277–675 | |
| x87opt + calls + sendtable | 174, потом 620–640 | |
| + `FindNextFile` без `stat` на каждый файл | 174 | игра листает папки прямо в кадре; загрузка тоже быстрее |
| + кэш `vglMemFree`, NEON-микшер, NEON-синтез MP3, куча с выравниванием 1 МБ | **107–111** | менялось вместе, по отдельности не мерено |
| декабрьский GXM-билд (`hubtree-tested`, исходники потеряны) | 184 | отправка отрисовки ~12 мс, как и у vitaGL |

- Отрисовка (vitaGL) 12–13 мс на 141 draw, остальное — код игры, профиль плоский.
- Профайлер на консоли: модули с `X87_PROF=1` (`X87_OUT=x87p`), `BL_PROF=1`, `BL_PROF_SECS=20` в config.txt. `BL_PMU=1` на прошивке
  этой консоли убивает процесс.
- `BL_GROW_MB=0` нельзя: без блока в CDRAM куча переполняется при загрузке карты.
- `OUT_DIR=<папка> tools/link.sh` собирает рядом, не трогая последний билд.

### Продолжение, 28.12.2026, утро (sp_theatre на Vita, сборка с профилировщиком)

| Что | мс на кадр | Проверка |
|---|---|---|
| до этого | ~108 | |
| горячие функции вместе в `.text.hot` (`tools/x87/hot.txt`) | ~105 | один запуск; первый запуск этой сборки умер на загрузке, причина не найдена |
| MP3 декодируется на втором ядре (`runtime/bl_mp3.c`, `BL_MP3_THREAD=0` выключает) | ~97 | один запуск; PCM на ПК совпал (`BL_MP3_SUM=1`), кроме точек обрыва реплик |

- Утечка оригинальной игры: `vaudio_miles` 10001BC0 удалял поток MP3 без `ASI_stream_close`, 76 КБ на каждую реплику.
  Исправлено вставкой `bl_vaudio_CloseStream`.
- `bl_mssmp3_Synth` сверен с оригиналом: 59 000 вызовов, отклонений больше 1 нет.
- Профиль плоский: 100 самых частых функций дают 59% времени. Точечных замен до 30 fps не хватит: делить кадр между
  ядрами и удешевлять весь сгенерированный код.
- VitaCompanion умеет `press`: кнопки можно нажимать по сети.

### Продолжение, 28.12.2026: поток отрисовки, HUD, GXM

| Что | мс на кадр (Vita, sp_theatre) | Проверка |
|---|---|---|
| отрисовка на отдельном ядре (`d3d9_render_mt.c`, `BL_RENDER_THREAD=0` выключает) | ~84 | один запуск, ровно с кадра 480; на ПК картинка та же, 22 сценария |
| HUD рисуется через кадр, между ними повторяются его команды (`bl_hud.c`, `BL_HUD_SKIP=0` выключает) | на Vita не мерено | на ПК картинка та же |

- Потоку отрисовки передаётся только изменившееся состояние и копия вершин из памяти гостя. Загрузки текстур и буферов,
  чтение назад и удаление объектов ждут, пока очередь опустеет.
- Полупрозрачная полоса HUD при 200+ fps на ПК — поведение самой игры, не повтора.
- Редкое падение: `sp_giovanni_3`, `load` после `save`. 2 раза примерно из 20, в том числе до потока отрисовки. Под gdb
  не повторилось (9 раз).

**GXM (`d3d9_render_gxm.c`, `BL_GXM=1`)**: написаны память, шейдеры, отрисовка, рендер-таргеты, вывод. На Vita проверен
только экран загрузки (картинка верная). До карты не дошёл: в последнем запуске консоль пропала из сети, причина неизвестна.
- `shark_compile_shader_extended` читает длину исходника из `*size`: с 0 даёт «fatal internal error».
- Память на `sp_theatre`: статические буферы 36 МБ (2276 штук), текстуры ~22 МБ при `BL_GXM_TEX_MAX=128`. Поэтому второй
  пул в обычной памяти.
- `BL_GXM_SHOT=<n>` пишет снимок экрана в `shot.raw`, `BL_GXM_TRACE=<n>` — первые n отрисовок в `trace.txt`.
- `sceGxmSetFrontDepthBias` принимает только −16..15.

### Настройки движка: что сколько стоит (ПК, время игрового потока, 28.12.2026)

Мерено сценарием `cpu <метка>` (`tools/native/stand_play.c`), разброс 3–5%.

| Выключено | театр | ломбард | пирс | хаб LA |
|---|---|---|---|---|
| `r_drawentities` (все сущности) | −28% | −36% | −63% | |
| `r_drawworld` | −10% | −14% | −15% | |
| глаза + мимика + зубы | −7% | | −19% | −13% |
| `r_dynamic` | 0 | 0 | −14% | |
| всё дешёвое вместе (с `r_3dsky 0`: пропадают дома на фоне) | −17% | | −33% | −25% |

- Сделано: `bl_studio.c`, вставка в `StudioRender` 2C004F00. Дальше `BL_FACE_DIST` единиц (300) у моделей нет мимики, глаз и
  зубов; 0 выключает. Пирс −13%, хаб −13%, театр и ломбард без изменений (по два запуска). На Vita не проверено.
- Кандидат: динамический свет на пирсе (`r_dynamic`), например обновлять мигающие карты освещения через кадр.
- `stop_at_exit` теперь регистрируется после инициализации GL. Падение `la_parkinggarage_1` на выходе повторить не удалось
  (0 из 6 на старой и на новой сборке), так что связь не доказана.

### 28.12.2026, после полного прогона

- Падение `sp_giovanni_3` при `load`: в сохранение попадало мусорное имя модели (в дампе это `item_w_zombie_fists`), на загрузке
  движок вызывал `Host_Error("Bad string")` и падал. MP3-поток ни при чём: упало и с `BL_MP3_THREAD=0`. Защита
  `bl_precache.c` (движок 20108B50): такое имя становится пустым. Испорченное нарочно имя: без защиты 3 падения из 3, с ней
  0 из 3.
- Не помогло и убрано: пересобирать мигающие карты освещения через кадр (движок 2006F970). Пирс +3%, пляж и театр 0.
- **Причина найдена и исправлена**: `UTIL_SetModel` (vampire 101CF4A0) запоминал чужой указатель на имя модели, а буфер с
  описаниями предметов потом освобождается. Отсюда и мусор в сохранениях, и `la_chantry_1` («Model ne151_col_e.lip not
  precached»): теперь карта грузится (2 из 2). Имя берётся из таблицы строк игры. Правка в исходнике
  `reference/vampire-decomp/src/dlls/util.cpp`, копия в `tools/native/fixes.diff`: после нового клона её надо наложить.
- Прогон карт: `rc=124` без строки `ms/frame` значит «не успела загрузиться», а не «прошла». Таких было 4, 12 и 13 карт в
  прогонах hud, face и name.

### 2026-12-28, midday

- PC: all 60 idle entries draw frames (12 slow ones rerun one at a time), 22/22 gameplay runs pass.
- Vita: after the console's restart no build gets past the `[dsound] output` line, not even `prof_mt`, which gave 84.3 ms in the
  morning; the menu configuration stops there too, and the profiler thread goes silent with it. So it is not the new code.
  The cause is unknown; a suspended application is a guess. New builds are therefore still unmeasured on the Vita.

Evening: the stop is not in the game. `build/vita/tick/` (BL_TICK=1, BL_START_DELAY=30) only sleeps and writes a line each
second; its log ends at second 14 in both runs. The console freezes the whole process, with no-sleep and "screen on" sent too.
What the console shows then (lock screen, a system message) has to be looked at on its screen.

Found: it was the lock screen; a process started behind it is frozen after ~14 s. `tools/vita_unlock.py <ip>` opens it.

| sp_theatre on the Vita, 19:20-19:30 | ms/frame | render thread draw |
|---|---|---|
| vitaGL, production build | 80-83 | 11.5 |
| GXM, build with the profiler (not comparable in total) | 88-98 | 6.0 |

The "19 waits a frame" are the loading of the map inside the first 600-frame average, not steady play.

## GameOS performance profile

Check the GL renderer in each run’s startup log. Measure the main thread with `CLOCK_THREAD_CPUTIME_ID`
after loading the map. GPU timings and wall-clock FPS from this setup do not predict Vita FPS.

| Map | Original lighting | `r_dynamic 0` | Restored |
|---|---:|---:|---:|
| `sm_pier_1` | 31.05 ms | 22.16 ms | 30.58 ms |
| `sp_theatre` | 4.96 ms | 5.24 ms | 5.42 ms |

These are individual runs of the previous runtime. On the pier, upload traffic fell from
620224 KiB to 960 KiB over 60 frames. The theatre showed no corresponding benefit.
The GameOS defaults keep visible geometry and face animation settings intact and disable
dynamic lighting. Use `BL_DYNAMIC_LIGHTS=1` for the original lighting.

To repeat the lighting comparison with the updated runtime, build the Linux stand with
the current modules and the frame wrapper. Use the same `X87_OUT` as for the modules.

```sh
TARGET=linux64 sh tools/build_runtime.sh
clang -O2 -Iruntime -c tools/native/stand_play.c -o build/play.o
TARGET=linux64 X87=1 EXTRA_LDFLAGS="$PWD/build/play.o -Wl,--wrap=pin_frame" sh tools/link.sh
BL_SKIP_INTRO=1 BL_AUDIO=0 BL_FRAME_STATS=1 BL_RENDER_BATCH=16 BL_DYNAMIC_LIGHTS=0 \
    PLAY="$PWD/tests/pier_lights.play" build/linux64/vtmb game \
    "-game Unofficial_Patch -heapsize 24576 +map sm_pier_1"
```

Compare the `[cpu]` lines for `fast`, `full` and `fastagain`. The first 401 frames are warmup.
With the updated runtime on `sm_pier_1`, these measured 24.59, 33.09 and 24.74 ms
per frame respectively. Batching stayed at 16 in all three intervals. This isolates
the cost of lighting within the run. The Vita build still needs a hardware measurement.
On the Vita, compare the same camera and map with `BL_GAMEOS_FAST=0` and `1` after loading.

### GameOS render queue and model cache

The Linux stand ran the same x87d modules with a simulated GameOS CPU mask of 15, a
320 MiB guest heap, the GL backend, audio disabled, dynamic lights disabled and a render
wake batch of 16. The map was `sp_theatre` with `+fps_max 1000`. The middle run disabled
`BL_HUD_WORKER`, `BL_MIP_BATCH`, `BL_BUFFER_BATCH` and `BL_CACHE_FRAME` together.
The queue change that retires up to eight commands at a time was common to all runs.

| Run | Image calls/frame | Buffer calls/frame | All synchronous calls/frame | Game thread ms/frame after warmup |
|---|---:|---:|---:|---:|
| Enabled | 2.6 | 0.4 | 3.3 | 4.45 |
| Disabled | 14.4 | 4.4 | 19.0 | 4.09 |
| Enabled again | 2.6 | 0.4 | 3.3 | 4.11 |

The call counts cover the first 600 frames including loading. The time column covers
242 frames after frame 401. The change removed about 83% of synchronous calls during
the mixed interval. Steady play showed no consistent CPU time improvement on the host.
The first enabled run skipped 1,411,687 repeated LRU updates in 1,599,984 sampled
checks. Large GXM uploads run on the console only. Use `sh tests/gameos_perf.sh` for
a host byte comparison against the serial conversion, command replay and cache eviction
tests. Measure FPS separately on Vita after loading and with the same camera.

A separate experiment reduced `BL_FACE_DIST` from 300 to 120 and restored 300.
At 152 measured frames per run the game thread took 15.75 / 15.67 / 16.12 ms on
`sm_pier_1` and 4.27 / 3.87 / 4.06 ms on `sp_theatre`. The smaller radius disables
facial animation sooner. The default stays at 300 pending measurements on the console.

### GXM state reuse and queue publication

The render thread remembers depth, stencil, culling, bias, viewport and clip state
within each GXM scene. Starting a scene or drawing a clear or blit invalidates the
snapshot. Texture uploads invalidate the cached sampler descriptor. Each draw still
binds its textures and updates their lifetime. With `BL_FRAME_STATS` absent, the
renderer skips the two timer reads around each draw.

On Linux, `tools/native/stand_gxm_state.c` counts the state setters that the same
draw sequence would need on GXM. It invalidates on target changes, clears, fills,
stretches and presents. A real GXM run can have extra scene restarts or skipped
draws. The counts exclude texture, shader, stream and uniform calls.

With the Linux modules and runtime already built, link the probe and frame wrapper
using the same `X87_OUT` as the modules. Run once per map.

```sh
clang -O2 -Iruntime -Iruntime/d3d9 -c tools/native/stand_gxm_state.c -o build/state.o
clang -O2 -Iruntime -c tools/native/stand_play.c -o build/play.o
wrap="-Wl,--wrap=pin_frame"
for op in draw draw_up clear color_fill stretch present; do
    wrap="$wrap -Wl,--wrap=be_$op"
done
TARGET=linux64 X87_OUT=x87d X87=1 EXTRA_LDFLAGS="$PWD/build/state.o $PWD/build/play.o $wrap" sh tools/link.sh
printf 'cpu warm\nwait 240\ncpu scene\n' > build/state.play
BL_SKIP_INTRO=1 BL_AUDIO=0 BL_DYNAMIC_LIGHTS=0 BL_RENDER_BATCH=16 BL_FRAME_STATS=1 \
    PLAY="$PWD/build/state.play" build/linux64/vtmb game \
    "-game Unofficial_Patch -heapsize 24576 +fps_max 1000 +map sm_pier_1"
```

The GameOS simulation described above produced these counts over 240 frames after
401 warmup frames. The first 600 frames, including loading, averaged 95.7 queue
publications per frame on the pier and 15.4 in the theatre. A publication makes a
group of commands visible to the render thread with one atomic store.

| Map | Draws | State setters before | State setters with cache |
|---|---:|---:|---:|
| `sm_pier_1` | 256835 | 1797845 | 77276 |
| `sp_theatre` | 35520 | 248640 | 9600 |

A separate run without the probe or frame stats set `LP_NUM_THREADS=1`. The logged
renderer was NVIDIA GeForce GTX 950M, so that Mesa setting had no effect on it.
The game thread used the following CPU time
in ms/frame over 242 frames after warmup. The baseline was `b2d4b2f` with its wake
batch of 16. The three following columns use the new queue publication limit.

| Map | Baseline | Batch 16 | Batch 1 | Batch 16 again |
|---|---:|---:|---:|---:|
| `sm_pier_1` | 14.95 | 14.93 | 15.17 | 14.88 |
| `sp_theatre` | 4.06 | 4.11 | 4.12 | 3.97 |

The small differences do not establish a game thread speedup. Measuring the effect
of fewer state setters on frame rate requires running the GXM backend on Vita.

### Shadow level, guest memory operations and frame timing

On `sm_pier_1`, changing `cl_v_shadows` from the default 3 to 1 reduced the draw
count near the initial camera from about 1070 to 912. Level 0 gave 905 draws with
similar game thread CPU time, so the GameOS performance profile uses level 1.
Set `BL_SHADOW_LEVEL=3` for the original setting. Geometry detail stays unchanged.

The runtime now copies and fills forward runs of 32-bit words with NEON on ARM.
Backward runs and overlapping copies retain the scalar SR code. The byte comparison
helper skips equal aligned words and preserves the final byte pair for guest flags.
Run `sh tests/gameos_perf.sh` to compare memory, registers and results with SR and
check the frame statistics against known intervals.

In the Linux stand with x87d, the GameOS CPU mask simulation, audio disabled,
dynamic lighting off and `+fps_max 1000`, game thread CPU time in ms/frame over
242 frames after warmup was as follows. The Linux build uses host memcpy for the
bulk copy. These numbers cannot measure the NEON implementation on Vita.

| Map | f0d4120 | New helpers | Helpers and level 1 | f0d4120 again |
|---|---:|---:|---:|---:|
| `sm_pier_1` | 15.34 | 14.87 | 13.33 | 15.61 |
| `sp_theatre` | 4.16 | 4.23 | 4.17 | 4.26 |

For wall-clock timings, use the stand linked with `stand_play.c` and
`-Wl,--wrap=pin_frame`. The stand reads its actual thread-local guest CPU
when sending console commands. This also works with a relocated guest heap.

```sh
BL_SHADOW_LEVEL=1 BL_DYNAMIC_LIGHTS=0 BL_SKIP_INTRO=1 BL_AUDIO=0 BL_RENDER_BATCH=16 \
    PLAY="$PWD/tests/turn.play" build/linux64/vtmb game \
    "-game Unofficial_Patch -heapsize 24576 +fps_max 1000 +map sm_pier_1"
```

The `[budget] stand` windows start after frame 401. Each contains 240 consecutive
intervals. `turn.play` measures idle, turning left and the resulting camera.
`shadows.play` compares level 1, level 3 and level 1 again. On Vita enable
`BL_FRAME_STATS=1` and compare `[budget] gxm` after loading at the same camera.
GXM measures render-thread submissions. The stand measures the game thread's
present cadence. Neither counts physical display refreshes.

The second camera run on the NVIDIA GeForce GTX 950M had the following results.
Averages include late frames. The first run had isolated 90.90 ms and 106.43 ms
intervals during the turns on the pier and in the theatre respectively. Those
stalls did not repeat in the second run. The two runs can end at different views
because the turn lasts for a fixed number of frames.

| Map | Window | FPS | p95 ms | Intervals over 1/60 s |
|---|---|---:|---:|---:|
| `sm_pier_1` | Initial view | 74.3 | 16.14 | 6/240 |
| `sm_pier_1` | Turning | 116.9 | 14.05 | 1/240 |
| `sm_pier_1` | Final view | 112.3 | 10.64 | 0/240 |
| `sp_theatre` | Initial view | 246.6 | 4.82 | 0/240 |
| `sp_theatre` | Turning | 212.7 | 6.60 | 0/240 |
| `sp_theatre` | Final view | 305.6 | 3.93 | 0/240 |

In the separate shadow test on the pier the sequence of late intervals was
16/240, 28/240, 2/240. All three windows in the theatre had zero late intervals.

A follow-up GL trace with a fresh NVIDIA shader cache recorded three
`glLinkProgram` calls at frames 647–648 taking 38.1, 30.6 and 25.2 ms during the
first turn on the pier. A fourth at frame 731 took 43.9 ms. With the same cache
on a second launch, no link took over 1 ms after warmup. This diagnostic ran
alongside a build during the first pass, so avoid comparing its overall frame
times. Vita uses a different compiler and a separate GXM cache.

## GXM shader registers and scene state (CPU34)

The GXM backend packs statically indexed float constants into dense arrays when
translating shaders to Cg. The original D3D register indices stay in each source
program's map. Stages with relative indexing retain their full array. Reflection
results are cached at shader registration. The render thread tracks sampled
texture descriptors and stream addresses within each scene and invalidates them
at scene changes and quad draws. The scratch segment remains 2 MiB.

For a comparison, use the same save and fixed camera with `BL_FRAME_STATS=1`.
Capture `log.txt` before restarting. Inspect `[scratch]` for full buffer flushes,
peak usage, uniform traffic and redundant bindings. Use `BL_GXM_CONSTANTS=0` to
test original register numbering. `BL_GXM_REUSE=0` disables the new binding
cache and the existing program and index reuse. First use of a new shader can
trigger compilation. Measure startup separately from steady play.

Four Vita3K runs loaded a copy of the same `sm_pawnshop_1` save. The profile used
the Vulkan backend, v-sync off, `+fps_max 240`, a 251 MiB user memory setting,
GameOS disabled and one bulk helper. The host process was restricted to CPUs
0–3. The second run compiled new shaders during loading. Each row covers the
nine complete 60-frame intervals from frame 601 through 1140.

| Run | Build | FPS | Frame ms | Draw ms | Draw calls/frame | Scenes/frame |
|---|---|---:|---:|---:|---:|---:|
| 341 | CPU33 | 25.25 | 39.61 | 16.08 | 312.44 | 18 |
| 342 | CPU34 | 27.59 | 36.24 | 4.78 | 312.56 | 17 |
| 343 | CPU34 | 24.15 | 41.40 | 5.22 | 312.78 | 17 |
| 344 | CPU33 | 27.01 | 37.02 | 13.68 | 312.89 | 18 |

Both CPU34 windows peaked at 767 KiB with zero scratch flushes. Both CPU33
logs reported reaching the 2 MiB limit. Draw cost fell consistently, while
the two pairs showed opposite changes in total FPS. The game and renderer
overlap. The game thread spends about 9 ms in the server phase alone, already
above the 5.56 ms frame budget at 180 FPS. Hardware needs its own measurements.

```sh
sh tests/gameos_perf.sh
python3 tests/vita_frame_report_test.py
python3 tools/vita_frame_report.py --start 600 --end 1140 before.log after.log
```

Run 345 started `+map sp_theatre` directly. The captured camera was outside
the building. The same 540-frame window averaged 39.70 FPS (25.19 ms/frame),
143.11 draws/frame, 2.03 ms of draw time and zero scratch flushes. Timing
the court sequence requires starting it through the story.

## Model checks and asset loading (CPU35)

A separate instrumented Vita3K run used six-second sampling intervals on the
game thread. The engine's case-insensitive comparison accounted for 11.5%,
12.7% and 18.9% of three intervals during loading. The model cache check
accounted for about 5% during play. The profiler attributes native calls to
their last guest caller. The client module was built without function markers.
These percentages describe samples and cannot be added to predict FPS.

The module translator now recognizes two more MSVC string comparison variants
by normalized signature. It routes them through the existing C-locale helpers
in the runtime. Rebuild the engine module to use these replacements. Tests
cover unsigned byte order, NUL termination, bounded reads and ASCII folding.

The filesystem caches the existence of asset directories per thread, keyed by
the game root, mod and category. A definite missing directory skips further
card probes for nested assets. A present directory still requires checking the
exact file. Guest mutations invalidate the entries, and transient I/O errors
fall back to the normal path. Model cache visit tracking also runs outside
GameOS in GameOS-enabled builds. Use `BL_CACHE_FRAME=0` to update the LRU
on every check.

To separate map loading from application startup, use the timestamps written
by the guest. The first bulk read of a BSP starts the interval. The first
camera activation ends it. Multiple streams opening the same BSP count once.
A missing camera event produces `n/a`. Camera activation is a timing marker
and does not verify that all input or story events work.

```sh
python3 tools/vita_frame_report.py --loads before.log after.log
```

Three sequential Vita3K runs with a warm shader cache, the same
`sm_pawnshop_1` save and the CPU34 test profile finished 1200 frames each.
No build was running concurrently. FPS covers frames 601 through 1140.

| Run | Build | BSP read to camera (s) | FPS | Frame (ms) | Draws/frame |
|---|---|---:|---:|---:|---:|
| 353 | CPU35 | 21.584 | 28.45 | 35.14 | 312.89 |
| 354 | CPU34 | 23.109 | 28.36 | 35.26 | 312.89 |
| 355 | CPU35 | 21.376 | 28.53 | 35.06 | 312.89 |

Vita3K reported 8 / 2574 / 9 missing entries under `Vampire/materials`.
Both CPU35 runs avoided about 79% of LRU updates. GameOS already enabled
the model visit table on hardware before this change. The two shorter
loads are encouraging, but the differences in FPS are small. In the last
CPU35 sample, the engine reported 8.9 ms server and 24.7 ms screen time.
These phases run concurrently with the renderer and include waits.
