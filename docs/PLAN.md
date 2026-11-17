# Plan

Approach: static recompilation (option 2). The game is 32-bit x86, the Vita is 32-bit
ARMv7 little-endian, so guest addresses are host addresses: no pointer offset, no
4 GiB window, cheaper memory ops than the macOS arm64 port.

## Stage 0 — done without game files

- [x] Reference cloned and digested (`docs/reference-digest.md`).
- [x] SRW + llasm built on Linux (`tools/build_tools.sh`, LDC 1.43 / LLVM 22).
- [x] Pipeline retargeted to ARMv7 (`tools/recompile_module.sh`): no `-m64 -ptrofs`,
      `armv7a-none-eabihf`, cortex-a9 + NEON, ARM mode (no Thumb bit in code pointers).
- [x] PoC: a MinGW x86 DLL (jump table, x87 doubles, int64 div, stdcall callbacks via
      a pointer table, an import, DllMain) recompiled to ARM; run under qemu-arm its output
      matches the native x86 build byte for byte (`tests/poc/run.sh`).
- [x] Same PoC linked with vitasdk into a VPK (`build/poc/vtmb_poc.vpk`). Not yet run on hardware.

## Stage 0 — needs the game (GOG + Unofficial Patch 11.1 DLLs / 12.0 content)

1. Verify hashes against `modules/hashes.txt`; recompile all 27 modules, smallest first
   (zlib1, tier0, vstdlib), then the big four one at a time (host RAM).
2. Measure ARM `.text`/`.data` per module and total → is one eboot feasible, load time
   of ~150k–236k data relocations.
3. Port the bring-up ladder from the reference: zlib pilot → fs_smoke → boot to
   `Direct3DCreate9` (headless, no renderer) on Vita3K and on the console.

## Stage 1 — main menu

- Runtime: take the portable C files (kernel32/user32/msvcrt/loader/seh/thread/registry/
  filesystem/zlib/format/codepage, d3d9 front end) and rewrite `bl_vm.c` (memblocks, no
  mprotect guards), threads (SceThread or pthread, small host stacks), TLS check.
- Renderer: D3D9 → vitaGL. Shader bytecode → GLSL/Cg, offline precompile of all combos
  (runtime compile of ~900+ shaders on Vita is too slow).
- Input: SceCtrl/SceTouch → window messages (menus) + DirectInput (play).
- Audio: DirectSound mixer → sceAudioOut S16. Bink intros: skip first.

## Stage 2 — Santa Monica playable; Stage 3 — memory diet, performance, saves, RU text

## Risks (ordered)

1. **RAM.** The macOS port uses ~700–850 MiB of guest heap on map load; Vita gives a
   homebrew ~365 MB main + 128 MB CDRAM (more with kubridge/extended memory). Needs
   real accounting: texture copies kept in guest memory *and* on the GPU, allocator waste,
   lower texture LOD. This decides whether the port is possible at all.
2. **CPU.** M4 Pro: 5–6 ms/frame idle, 16–50 ms busy; Cortex-A9 at 444 MHz is roughly an
   order of magnitude slower. x87 helpers are 15–40% of game time — inline them.
3. **Licence.** `Bloodlines-MacOS-Metal` has no licence file: its runtime/tools are used
   here as local reference only. Before publishing, ask the author (Alyx-ML) for a licence
   or write our own code. SR (Roman Pauer) is MIT.
4. Executable size / relocation count, shader count, startup hang seen on Mac, 4:3 UI on
   960×544.

## Статус (14.11, ночь)
- 27/27 модулей ARMv7 собраны; `tools/link.sh` линкует VPK без неразрешённых символов
  (код 63 МБ на -O2, данные 35 МБ — BSS PE как нули, у engine 18.8 МБ).
- Рендер: `d3d9_render_gl.c` (GLES2/vitaGL) + `d3d9_glsl.c`; 1995 трансляций шейдеров игры
  проходят glslangValidator.
- Vita: `plat_vita.c` — куча через sceKernelAllocMemBlock по остатку RAM, vitaGL после неё,
  ввод стики/кнопки/тач, SceAudio, лог `ux0:data/vtmb/log.txt`, `config.txt`.
- Диета текстур: `BL_TEX_MAX` (Vita 512) — верхние мипы не грузятся; DXT идут в GPU как есть.
- Дальше: стенд linux32 до меню → правки по логам → -Os для Виты → тест на железе.

## Статус (14.11, день)
- Стенд linux32: меню и карта sp_theatre рисуются (854x480 → 960x544), HUD, персонажи.
- Память карты: 511 → 244 МБ (пик 250): патч CUtlRBTree 95 МБ в vampire/client (tools/patch_pe.py),
  dlmalloc вместо size-class кучи, копии статичных текстур и VB/IB уходят в GPU и дропаются.
- Hunk: занято ~14.5 МБ из 128, но с 96 МБ движок падает в engine loc_2000CDA5 (кэш) — не разобрано.
- Vita: образ 96.6 МБ, куча ~210–220 МБ из RAM — впритык/мало для 250. Если в логе
  "[heap] full asking" — следующий шаг: разобрать падение при меньшем hunk.

## Статус (14.11, после обеда)
- Свет починен: `-inline-float` в llasm чистил C0-C3 x87 на fst/fld/арифметике (тот же баг, что
  sr-x87-flags.patch в хелперах) → таблица лайтмап MaterialSystem вся 1.0. Флаг убран, все 27
  модулей пересобраны через FROM_LLASM=1 (tools/codegen_all.sh). Минус: x87 через хелперы медленнее —
  вернуть inline можно, только исправив llasm.d (store "0" в st_sw_cond на не-сравнениях).
- Картинка: sp_theatre ночь с фонарями, sm_hub_1 диалог с NPC (лицо/одежда освещены), sm_pawnshop_1 ок.
- Лайтмапы (частичный LockRect) держат копию в RAM (keep_mem), остальные статичные текстуры — нет.
- Память (стенд): sp_theatre 224 МБ пик, sm_hub_1 243 МБ пик при -heapsize 104448 (меньше — падение
  в кэше моделей engine loc_2000CFD5). Крупное: hunk 102, дерево vampire 28 (76 элементов × 382 КБ),
  MaterialSystem 2×9.7. На Vita: основная куча по остатку RAM + арена из phycont (~22 МБ).
- Диагностика: BL_HEAP_BIG=<bytes> (крупные аллокации с цепочкой вызовов на кадре 3000),
  BL_DRAW_DUMP=<frame>, BL_DRAW_SKIP=a-b, BL_PEEK=<addr,...>.

## Статус (16.11, ночь)
- Вылет на железе (14.11, меню, ~120 кадров): Data abort в sceClibMemcpy (SceLibKernel+0x38), R0=0. vitaGL
  копирует каждый DXT-уровень во временную память кадра (circular pool ~10 МБ на буфер, дальше
  gpu_alloc_mapped_for_cpu) и освобождает её только через 4 свопа; пачка загрузок без свопа → NULL → memcpy.
- Фикс: `plat_gl_upload_guard` (plat_vita.c) считает временные байты с последнего свопа, после 6 МБ или при
  нехватке пулов делает 4 vglSwapBuffers; если памяти нет и после — уровень пропускается и остаётся dirty
  (лог `[gl] upload flush` / `out of GPU memory`). Статистика памяти каждые 120 кадров.
- BL_TEX_MAX на Vita по умолчанию 256 (было 512). Стенд: меню EN/RU ок.
- Залито: eboot.bin в VTMB00001/VTMB00002 (35748794). elf этой сборки: dumps/vtmb-eboot-*.elf.
- Прогон 16.11 (RU): вылета нет, меню 12 fps. Но VRAM vitaGL 0 из 56 МБ уже в меню: дефолтный circular pool
  32 МБ не влез в RAM-пул vitaGL (9 МБ) и сел в CDRAM. После New Game текстуры не грузятся, 0.2 fps (флаш на каждый draw).
- Фикс: vglSetCircularPoolSize(12 МБ), newlib 32→16 МБ (на железе занято 6), RESERVE_MB 24→40 (RAM-пул vitaGL ~25 МБ,
  куча гостя −16 МБ), при нехватке памяти — один флаш за кадр, дальше пропуск без флаша. Залито 16.11 05:00.
- Прогон 16.11 05:13: меню VRAM 32/56 свободно (фикс пула сработал), но New Game грузит ~60 МБ текстур
  → пулы (56 VRAM + 25 RAM) в ноль, newlib растёт, вылет: тот же memcpy в NULL (R2=0x14380, вершинный scratch).
- Фикс: BL_TEX_MAX на Vita 128, запас 6 МБ в пулах под scratch вершин. Залито 16.11 05:17.
- Прогон 16.11 05:27: загрузка дошла до конца (персонаж грузится), вылет на нехватке пулов vitaGL.
- Стенд sp_theatre при TEX_MAX 128: DXT 1085 текстур 21 МБ, несжатые RGBA 92 текстуры 22 МБ (лайтмапы 512x256,
  1024x512, 256x256 — одноуровневые, кап мипов их не касался), RT 1.6 МБ. Статистика: `[tex] live` каждые 120 кадров,
  список RGBA: BL_TEX_LIST=1.
- Фикс: несжатые цветные текстуры на Vita ужимаются box-фильтром до BL_TEX_UNC_MAX (256), непрозрачные → RGB565,
  с альфой — до 512 и 8 бит (шрифты/UI). RGBA 22.3 → 8.9 МБ, картинка стенда без отличий (яркость 29.8/29.7).
  Залито 16.11 05:48.
- Прогон 16.11 06:10: наши текстуры ~29 МБ, но пулы vitaGL (81) в ноль. Стенд: статические VB/IB в GL-буферах
  37 МБ (2448 шт., `[buf] live`). Гостю нужно ≥245 МБ на sp_theatre (при 245 падает), отнимать у него нельзя.
- Фикс: BL_TEX_MAX 64, BL_TEX_UNC_MAX 128 (альфа-текстуры до 512), 2 буфера дисплея, порог RAM vitaGL 8→2 МБ,
  circular pool 8 МБ. Стенд: DXT 15.6 + RGBA 6.8 + RT 1.6 + буферы 37 МБ; картинка ок (dumps/2026-11-16d/stand_tex64.png).
  Залито 16.11 06:24. Следующий рычаг, если мало: вершинные буферы (37 МБ).
- Прогон 16.11 06:40: создание персонажа работает (~8 fps), вылет на загрузке sp_theatre: текстуры 23 МБ + буферы 37,
  пулы vitaGL (VRAM 56 + RAM 31) в ноль; не хватило ~10 МБ. Дамп не записался (4 КБ .tmp).
- Фикс: vglSetParamBufferSize 16→8 МБ (буфер параметров GXM в CDRAM до пула vitaGL). Залито 16.11 06:44.
- 16.11 07:04: param buffer 8 МБ; BL_TEX_MAX 32, UNC 64, circular pool 4 МБ, запас 3 МБ; новое — одноуровневые DXT
  (скины моделей до 1024x1024, ~230 шт., кап мипов их не трогал) декодируются, ужимаются до BL_TEX_DXT1L_MAX (64)
  и идут RGB565/RGBA4444. Стенд sp_theatre: DXT 13.9 → 2.2 МБ, всего текстур ~10 МБ (было 45), буферы 37 МБ.
  Картинка ок: dumps/2026-11-16e/stand_dxt1l64.png. picmip движка (+mat_picmip 1/2) ломает кучу — не использовать.
- Дальше по памяти: вершинные буферы 34 МБ — нужен прямой GXM (кучу гостя мапить sceGxmMapMemory, VB без копии).
