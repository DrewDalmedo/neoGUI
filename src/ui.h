/* What Neovim has said about the screen: the global grid, the highlight
   table, the cursor and its modes, and the options a GUI follows. Redraw
   events are applied as they arrive; the screen is only drawn after a
   flush. */
#ifndef NEOGUI_UI_H
#define NEOGUI_UI_H

#include "neogui_mpack.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    HL_BOLD = 1 << 0,
    HL_ITALIC = 1 << 1,
    HL_UNDERLINE = 1 << 2,
    HL_UNDERCURL = 1 << 3,
    HL_UNDERDOUBLE = 1 << 4,
    HL_UNDERDOTTED = 1 << 5,
    HL_UNDERDASHED = 1 << 6,
    HL_STRIKETHROUGH = 1 << 7,
    HL_REVERSE = 1 << 8,
};
#define HL_ANY_UNDER (HL_UNDERLINE | HL_UNDERCURL | HL_UNDERDOUBLE | HL_UNDERDOTTED | HL_UNDERDASHED)

typedef struct HlAttr {
    int32_t fg, bg, sp; /* 0xRRGGBB, or -1 for the default */
    uint32_t flags;
} HlAttr;

/* A cell's text is one code point, 0 for the right half of a wide
   character, or (from UI_TEXT_POOLED up) a longer cluster kept in the
   text pool. */
#define UI_TEXT_POOLED 0x110000u

typedef struct Cell {
    uint32_t text;
    uint32_t hl;
} Cell;

typedef enum { CURSOR_BLOCK, CURSOR_HORIZONTAL, CURSOR_VERTICAL } CursorShape;

typedef struct ModeInfo {
    CursorShape shape;
    int percentage; /* of the cell, for the bar shapes */
    int attr_id;
    int blinkwait, blinkon, blinkoff; /* milliseconds; 0 means no blinking */
} ModeInfo;

typedef struct TextPool {
    char **strings;
    uint32_t *lengths;
    size_t count, cap;
    uint32_t *slots; /* hash table of index + 1, 0 when empty */
    size_t nslots;
} TextPool;

typedef struct Ui {
    int cols, rows;
    Cell *cells;
    bool *dirty_rows;
    bool all_dirty;

    HlAttr *hl;
    size_t nhl;
    uint32_t default_fg, default_bg, default_sp;

    ModeInfo *modes;
    size_t nmodes;
    size_t mode;
    bool cursor_style_enabled;
    int cursor_row, cursor_col;
    bool cursor_moved;

    bool busy;
    bool mouse_enabled;
    bool mousehide;

    /* Set when a value changes, for the app to act on and clear. */
    char *title;
    bool title_changed;
    char *guifont;
    bool guifont_changed;
    int linespace;
    bool linespace_changed;
    bool resized;
    bool bell;
    bool flushed;

    TextPool pool;
} Ui;

void ui_init(Ui *ui);
void ui_free(Ui *ui);

/* Applies the events of one redraw notification: its params array. */
void ui_apply_redraw(Ui *ui, mpack_node_t events);

/* Sizes the grid, keeping what fits. Neovim does this with grid_resize;
   the app does it first so that there is something to draw. */
void ui_resize(Ui *ui, int cols, int rows);

/* The text of a cell as UTF-8. Returns the byte count (0 for the right
   half of a wide character); short text goes into buf, a pooled cluster
   is returned through *out without copying. */
size_t ui_cell_text(const Ui *ui, uint32_t text, char buf[4], const char **out);

/* The colours a cell is drawn with, with reverse applied. */
void ui_colors(const Ui *ui, uint32_t hl, uint32_t *fg, uint32_t *bg, uint32_t *sp);
const HlAttr *ui_attr(const Ui *ui, uint32_t hl);

static inline Cell *ui_cell(Ui *ui, int row, int col)
{
    return &ui->cells[(size_t)row * (size_t)ui->cols + (size_t)col];
}

static inline const ModeInfo *ui_mode(const Ui *ui)
{
    static const ModeInfo fallback = {CURSOR_BLOCK, 100, 0, 0, 0, 0};
    return ui->mode < ui->nmodes ? &ui->modes[ui->mode] : &fallback;
}

void ui_mark_all_dirty(Ui *ui);

/* Text from a grid cell as Neovim sends it, encoded as a cell's text. */
uint32_t ui_encode_text(Ui *ui, const char *s, size_t len);

#endif
