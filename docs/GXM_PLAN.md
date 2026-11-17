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
