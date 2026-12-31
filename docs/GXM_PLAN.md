# Рендер на sceGxm вместо vitaGL

Цель: убрать vitaGL на консоли. Память и отрисовка под нашим контролем, вершины и
индексы GPU читает прямо из кучи гостя (без копий), никаких скрытых временных копий.

## Граница

Рендер общается с остальным runtime через `d3d_render_*` / `d3d_image_changed` /
`d3d_buffer_changed` / `d3d_render_free` (d3d9_state.h). Новый бэкенд —
`runtime/d3d9/d3d9_render_gxm.c` с тем же интерфейсом. На время разработки на Vita
собраны оба бэкенда, выбор в `ux0:data/vtmb/config.txt`: `BL_GXM=1` — GXM, иначе vitaGL.
Стенд linux32 остаётся на GLES2 (GXM на ПК не запустить).

## Фазы (каждая проверяется на железе)

0. **Ядро GXM**: sceGxmInitialize, контекст, ring-буферы, 2 буфера дисплея + depth,
   display queue, свои аллокаторы (CDRAM для текстур/RT, mapped RAM для uniform/scratch),
   `sceGxmMapMemory` на все блоки кучи гостя. Тест: заливка цветом + present.
1. **Шейдеры**: генератор (d3d9_glsl.c) получает режим Cg; компиляция через vitashark
   (`shark_compile_shader_extended`), кэш GXP на карте (`shader_cache_gxm/<hash>.gxp`),
   sceGxmShaderPatcher для вершинных/фрагментных программ с blend-состоянием.
   Тест: `BL_GXM_SELFTEST=1` компилирует все трансляции игры и пишет ошибки в лог.
2. **Отрисовка**: вершинные потоки из D3D-деклараций прямо из гостевой памяти
   (VB/IB без копий), uniform-буферы по умолчанию (c[256], pc[224]...), текстуры
   (DXT/16-бит/RGBA, свизл через sceGxmTransfer), сэмплеры, depth/stencil/cull/blend,
   viewport/scissor, клиринг. Тест: меню.
3. **Рендер-таргеты**: color/depth surfaces, StretchRect, ColorFill, read-back, тени
   (shadow atlas), Bink-кадры (present_pixels). Тест: создание персонажа, sp_theatre.
4. **Память и скорость**: текстуры как кэш (вытеснение давно не используемых),
   вернуть разрешение текстур, где влезает. Профиль по `BL_FRAME_STATS`.

## Статус
- 16.11: план, фаза 0 в работе.

## State on 2026-12-28

The renderer is written (`runtime/d3d9/d3d9_render_gxm.c`, `BL_GXM=1`), not only phase 0. In the 09:13 run on the Vita
(`build/vita/prof_gxm/run_0913_full.log`) it drew sp_theatre for about 2300 frames at 76-100 ms (vitaGL: 84 ms), then the
process crashed (`crash_0921.psp2dmp`). Picture: `shot_map_0921.png`, floor, body and HUD are there.

Found in that log:
- The shader compiler ran out of memory (`got no memory for 111568 bytes`, 4.1 MB in use); every later vertex shader that
  needed compiling failed too, so those draws were missing and the frame time is not a fair comparison.
- The GPU pools were full (64.5 + 18.4 MB): thousands of failed 512-1024 KiB allocations.

Changed since, built, NOT run on the Vita: a 6 MB reserve for the compiler; new textures get smaller as the pool fills
(64 px above 18 MB, 32 px above 26 MB) and drop a level when there is no room; the three earlier fixes (depth bias range,
32-bit index source, vertex/index bounds). The cause of the crash itself is not established.

### Later on 2026-12-28

- The crash dump of the 09:13 run: a memcpy of shader text ("#define GL_ES 1...") to address 0 in the render thread, i.e. malloc
  returned NULL. Same cause as the failed shaders: the 16 MB C heap was full (vitaGL alone uses 14). It is 22 MB now, and a
  failed allocation there stops with a message.
- Vertex and index buffers really take 37 MB in sp_theatre (static geometry that only the GPU copy holds).
- Waits of the game thread for the render thread: the picture written each frame goes along with its command (2 waits a frame
  -> 0 on the PC), textures that could not be sent whole are retried every 120 frames instead of at each draw. The Vita showed
  20-21 waits a frame; the `[mt] waits per frame` line (BL_FRAME_STATS=1) names the reasons. Not measured on the Vita.

### Evening run on the Vita

All 141 draws and 32 shaders of sp_theatre work, 5100 frames without a crash (most of them in the pause menu); the render thread
needs 6.0 ms a frame, vitaGL 11.5. Lightmap pages got no memory (white walls, `shot_1926.png`): mipped textures now leave the
last 8 MB of the pools alone and the compiler's reserve is 2 MB.

### 20:10: the picture is right

`build/vita/prod_gxm/eboot.good_2010.bin` with BL_GXM=1: sp_theatre complete with lightmaps (`shot_p4.png`), no failed allocation,
render thread 5.2 ms (vitaGL 11.5), whole frame 80-84 ms, the same as vitaGL (80-83): the frame waits for the game thread, so
the renderer alone gives no fps here. What had filled the memory: 10 MB of 32-bit interface pictures (now 4444 from 256x256 up),
textures of a single level.
Next: the game thread. In the profile of the GXM run its own part of queueing draws is 7% and the end of the frame 4%.
