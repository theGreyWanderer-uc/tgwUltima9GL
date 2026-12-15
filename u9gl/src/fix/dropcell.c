#include <windows.h>
#include <stdint.h>
#include "../common/patchmgr.h"
#include "../common/symbols.h"
#include "../injection/config.h"
#include "fixmem.h"
#include "dropcell.h"
#include "freeplace.h"

void u9log_line(const char *fmt, ...);

#define WIN_GRID_A   0x98u
#define WIN_GRID_B   0x9Cu
#define WIN_CELLS    0xB8u
#define MAX_CELLS    8192
#define MAX_LINES    200u

typedef struct {
    int32_t l, t, r, b;
    int32_t col, row;
    uint8_t used, pad[3];
} Cell;
typedef char cell_is_28_bytes[sizeof(Cell) == 0x1C ? 1 : -1];

typedef Cell *(U9CALL *CellAtFn)(void *win, int x, int y, int byIndex);

static CellAtFn o_cellAt;
static unsigned g_drops, g_gap, g_taken, g_lines;

static int outside(int v, int lo, int hi) { return v < lo ? lo - v : v >= hi ? v - hi + 1 : 0; }

static Cell *U9CALL h_cellAt(void *win, int x, int y, int byIndex)
{
    Cell *hit = o_cellAt(win, x, y, byIndex), *cells, *best = NULL, *first = NULL;
    int   i, n, bestD = 0;

    if ((byIndex & 0xFF) || (x < 0 && y < 0) || u9freeplace_owns(win)) return hit;
    g_drops++;
    if (hit && !hit->used) return hit;

    n = (int)(rd32((uintptr_t)win + WIN_GRID_A) * rd32((uintptr_t)win + WIN_GRID_B));
    cells = (Cell *)rd32((uintptr_t)win + WIN_CELLS);
    if (!cells || n < 1 || n > MAX_CELLS) return hit;
    for (i = 0; i < n; i++) {
        Cell *c = &cells[i];
        int dx, dy, d;
        if (c->used) continue;
        if (!first) first = c;
        if (!u9freeplace_shown(win, c->l, c->t)) continue;
        dx = outside(x, c->l, c->r);
        dy = outside(y, c->t, c->b);
        d = dx * dx + dy * dy;
        if (!best || d < bestD) { best = c; bestD = d; }
    }
    if (!best) return hit;
    if (hit) g_taken++; else g_gap++;
    if (g_lines < MAX_LINES) {
        g_lines++;
        u9log_line("DROPCELL dropped at %d,%d of the window, %s: put in column %d, row %d"
                   " (the original: column %d, row %d)", x, y,
                   hit ? "on a taken cell" : "between or beside the cells",
                   (int)best->col, (int)best->row, (int)first->col, (int)first->row);
    }
    return best;
}

void u9dropcell_install(void)
{
    static const uint8_t expect[5] = { 0xE8, 0xE4, 0xEF, 0xFF, 0xFF };
    static const U9PatchSpec spec = {
        "DROP_CELL", U9PATCH_CALLSITE, U9SYM_PLACE_ITEM_CELLAT_CALL, 5, expect, 5, U9PF_EXCLUSIVE
    };
    if (!u9cfg_int("fix_drop_cell", 1)) {
        u9log_line("Drop cell disabled by config - an item dropped off the cells goes to the first empty one");
        return;
    }
    o_cellAt = (CellAtFn)u9patch_install(&spec, (void *)h_cellAt);
    u9log_line(o_cellAt ? "Drop cell on: a dropped item goes to the empty cell nearest the pointer (fix_drop_cell)"
                        : "Drop cell NOT installed (see the manifest): the first empty cell, as stock");
}

void u9dropcell_report(void)
{
    if (o_cellAt)
        u9log_line("Drop cell: %u items dropped into a window, %u between or beside the cells and %u on a"
                   " taken cell put in the nearest empty one", g_drops, g_gap, g_taken);
}
