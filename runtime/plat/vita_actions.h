#pragma once
#include <stddef.h>
#include <stdint.h>

// Screen coordinates and key names shared by the input and GXM threads.
// Commands go through the player's usual bindings, including key releases.
enum { VA_COLS = 6, VA_ROWS = 5, VA_COUNT = VA_COLS * VA_ROWS };
enum { VA_PANEL = 2048, VA_RU = 4096, VA_CONFIRM = 8192 };
static const struct vita_action {
    const char *key, *en, *ru;
    int confirm;
} vita_actions[VA_COUNT] = {
    {"l","QUESTS","ЖУРНАЛ",0}, {"c","SHEET","ГЕРОЙ",0}, {"i","ITEMS","ВЕЩИ",0},
    {"z","VIEW","КАМЕРА",0}, {"k","BINDS","СЛОТЫ",0}, {"tab","ALT","РЕЖИМ",0},
    {"f1","MELEE","БЛИЖН.",0}, {"f2","GUNS","СТВОЛЫ",0}, {"f3","ARMOR","БРОНЯ",0},
    {"h","STOW","УБРАТЬ",0}, {"last","LAST","ПРЕД.",0}, {"back","DROP","БРОС.",1},
    {"f8","CANCEL","СБРОС",0}, {"p","GRAB","ВЗЯТЬ",0}, {"b","RISE","ВВЕРХ",0},
    {"v","DIVE","ВНИЗ",0}, {"f9","QSAVE","СОХР.",1}, {"f12","QLOAD","ЗАГР.",1},
    {"1","1","1",0}, {"2","2","2",0}, {"3","3","3",0}, {"4","4","4",0}, {"5","5","5",0},
    {"f10","SHOT","СНИМОК",0},
    {"6","6","6",0}, {"7","7","7",0}, {"8","8","8",0}, {"9","9","9",0}, {"0","0","0",0},
    {NULL,"CLOSE","НАЗАД",0}
};

static inline int va_hit(int x, int y)
{
    if ((unsigned)x >= 960 || y < 304 || y >= 544) return -1;
    return (y - 304) / 48 * VA_COLS + x / 160;
}
static inline int va_move(int i, int dx, int dy)
{
    return ((i / VA_COLS + VA_ROWS + dy) % VA_ROWS) * VA_COLS + (i + VA_COLS + dx) % VA_COLS;
}
