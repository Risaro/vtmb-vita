# Установка на Виту

Нужно: HENkaku/Enso, VitaShell, плагины не обязательны. Сборка: `TARGET=vita sh tools/link.sh` → `build/vita/vtmb.vpk`.

1. Поставить `vtmb.vpk` через VitaShell.
2. Скопировать на карту (FTP VitaShell или USB):
   - `ux0:data/vtmb/game/` ← содержимое `game/` (нужны `Bin/`, `Vampire/`, `Unofficial_Patch/`, `dlls` в корне не обязательны), ~4 ГБ;
   - `ux0:data/vtmb/fonts/` ← `third_party/fonts/*.ttf`.
   `tools/stage_vita_data.sh` собирает это в `build/ux0/data/vtmb/`.
3. Запуск. Лог пишется в `ux0:data/vtmb/log.txt` — его и присылать при падении.

`ux0:data/vtmb/config.txt` (необязательно), строки `KEY=VALUE`:
- `BL_HEAP_MB=224` — гостевая куча, МБ;
- `BL_TEX_MAX=512` — максимальный размер текстуры (верхние мипы выше не грузятся), 256 для экономии;
- `BL_CMDLINE=-game Unofficial_Patch -heapsize 131072` — командная строка движка (по умолчанию так);
- `BL_TEX_KEEP=1`, `BL_BUF_KEEP=1` — держать копии текстур/буферов в RAM (если увидишь мусор вместо текстур);
- `BL_AUDIO=0` — без звука;
- `BL_GL_TRACE=1`, `BL_FRAME_STATS=1` — трассировка GL / число draw в лог.

Управление: левый стик — WASD, правый — мышь, R — ЛКМ, L — ПКМ, крест — E, треугольник — пробел,
круг — Ctrl, квадрат — R, Start — Esc, Select — Tab, крестовина ←/→ — 1/2, ↑/↓ — колесо,
тач — курсор + клик.
