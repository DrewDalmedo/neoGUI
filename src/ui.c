#include "ui.h"

#include "msg.h"
#include "util.h"

#include <SDL3/SDL.h>

#include <stdlib.h>
#include <string.h>

/* ---- Text pool ----------------------------------------------------------- */

static uint32_t hash_bytes(const char *s, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h = (h ^ (unsigned char)s[i]) * 16777619u;
    }
    return h;
}

static void pool_rehash(TextPool *p, size_t nslots)
{
    free(p->slots);
    p->slots = xcalloc(nslots, sizeof(uint32_t));
    p->nslots = nslots;
    for (size_t i = 0; i < p->count; ++i) {
        size_t at = hash_bytes(p->strings[i], p->lengths[i]) & (nslots - 1);
        while (p->slots[at]) {
            at = (at + 1) & (nslots - 1);
        }
        p->slots[at] = (uint32_t)i + 1;
    }
}

static uint32_t pool_intern(TextPool *p, const char *s, size_t len)
{
    if (p->nslots == 0) {
        pool_rehash(p, 256);
    }
    size_t at = hash_bytes(s, len) & (p->nslots - 1);
    while (p->slots[at]) {
        uint32_t i = p->slots[at] - 1;
        if (p->lengths[i] == len && memcmp(p->strings[i], s, len) == 0) {
            return i;
        }
        at = (at + 1) & (p->nslots - 1);
    }
    if (p->count == p->cap) {
        p->cap = p->cap ? p->cap * 2 : 64;
        p->strings = xrealloc(p->strings, p->cap * sizeof(char *));
        p->lengths = xrealloc(p->lengths, p->cap * sizeof(uint32_t));
    }
    uint32_t i = (uint32_t)p->count++;
    p->strings[i] = xstrndup(s, len);
    p->lengths[i] = (uint32_t)len;
    p->slots[at] = i + 1;
    if (p->count * 2 > p->nslots) {
        pool_rehash(p, p->nslots * 2);
    }
    return i;
}

static void pool_free(TextPool *p)
{
    for (size_t i = 0; i < p->count; ++i) {
        free(p->strings[i]);
    }
    free(p->strings);
    free(p->lengths);
    free(p->slots);
    memset(p, 0, sizeof(*p));
}

uint32_t ui_encode_text(Ui *ui, const char *s, size_t len)
{
    if (len == 0) {
        return 0;
    }
    uint32_t cp;
    size_t used = utf8_decode(s, len, &cp);
    if (used == len) {
        return cp;
    }
    return UI_TEXT_POOLED + pool_intern(&ui->pool, s, len);
}

size_t ui_cell_text(const Ui *ui, uint32_t text, char buf[4], const char **out)
{
    if (text == 0) {
        *out = buf;
        return 0;
    }
    if (text < UI_TEXT_POOLED) {
        *out = buf;
        return utf8_encode(text, buf);
    }
    uint32_t i = text - UI_TEXT_POOLED;
    if (i >= ui->pool.count) {
        buf[0] = ' ';
        *out = buf;
        return 1;
    }
    *out = ui->pool.strings[i];
    return ui->pool.lengths[i];
}

/* ---- State --------------------------------------------------------------- */

void ui_init(Ui *ui)
{
    memset(ui, 0, sizeof(*ui));
    ui->default_fg = 0xffffff;
    ui->default_bg = 0x000000;
    ui->default_sp = 0xff0000;
    ui->mousehide = true;
    ui->all_dirty = true;
}

void ui_free(Ui *ui)
{
    free(ui->cells);
    free(ui->dirty_rows);
    free(ui->hl);
    free(ui->modes);
    free(ui->title);
    free(ui->guifont);
    pool_free(&ui->pool);
    memset(ui, 0, sizeof(*ui));
}

void ui_mark_all_dirty(Ui *ui)
{
    ui->all_dirty = true;
}

static void mark_row(Ui *ui, int row)
{
    if (row >= 0 && row < ui->rows) {
        ui->dirty_rows[row] = true;
    }
}

void ui_resize(Ui *ui, int cols, int rows)
{
    cols = MAX(cols, 1);
    rows = MAX(rows, 1);
    if (cols == ui->cols && rows == ui->rows && ui->cells) {
        return;
    }
    Cell *cells = xmalloc((size_t)cols * (size_t)rows * sizeof(Cell));
    for (size_t i = 0; i < (size_t)cols * (size_t)rows; ++i) {
        cells[i] = (Cell){' ', 0};
    }
    for (int r = 0; r < MIN(rows, ui->rows); ++r) {
        memcpy(&cells[(size_t)r * (size_t)cols], &ui->cells[(size_t)r * (size_t)ui->cols],
               (size_t)MIN(cols, ui->cols) * sizeof(Cell));
    }
    free(ui->cells);
    free(ui->dirty_rows);
    ui->cells = cells;
    ui->dirty_rows = xcalloc((size_t)rows, sizeof(bool));
    ui->cols = cols;
    ui->rows = rows;
    ui->cursor_row = MIN(ui->cursor_row, rows - 1);
    ui->cursor_col = MIN(ui->cursor_col, cols - 1);
    ui->all_dirty = true;
    ui->resized = true;
}

const HlAttr *ui_attr(const Ui *ui, uint32_t hl)
{
    static const HlAttr none = {-1, -1, -1, 0};
    return hl < ui->nhl ? &ui->hl[hl] : &none;
}

void ui_colors(const Ui *ui, uint32_t hl, uint32_t *fg, uint32_t *bg, uint32_t *sp)
{
    const HlAttr *a = ui_attr(ui, hl);
    uint32_t f = a->fg >= 0 ? (uint32_t)a->fg : ui->default_fg;
    uint32_t b = a->bg >= 0 ? (uint32_t)a->bg : ui->default_bg;
    if (a->flags & HL_REVERSE) {
        uint32_t t = f;
        f = b;
        b = t;
    }
    *fg = f;
    *bg = b;
    if (sp) {
        /* Without a colour of its own a line is drawn in the text's colour,
           as Neovim's terminal UI draws it, not in default_sp. */
        *sp = a->sp >= 0 ? (uint32_t)a->sp : f;
    }
}

/* ---- Events ---------------------------------------------------------------- */

static int arg_int(mpack_node_t args, size_t i, int fallback)
{
    int64_t v;
    if (i < msg_len(args) && msg_int(msg_at(args, i), &v)) {
        return (int)CLAMP(v, -1000000000, 1000000000);
    }
    return fallback;
}

static void ev_grid_resize(Ui *ui, mpack_node_t args)
{
    int cols = arg_int(args, 1, ui->cols);
    int rows = arg_int(args, 2, ui->rows);
    if (cols > 0 && rows > 0 && cols < 100000 && rows < 100000) {
        ui_resize(ui, cols, rows);
    }
}

static void ev_grid_clear(Ui *ui, mpack_node_t args)
{
    (void)args;
    for (size_t i = 0; i < (size_t)ui->cols * (size_t)ui->rows; ++i) {
        ui->cells[i] = (Cell){' ', 0};
    }
    ui->all_dirty = true;
}

static void ev_grid_cursor_goto(Ui *ui, mpack_node_t args)
{
    int row = arg_int(args, 1, ui->cursor_row);
    int col = arg_int(args, 2, ui->cursor_col);
    ui->cursor_row = CLAMP(row, 0, ui->rows - 1);
    ui->cursor_col = CLAMP(col, 0, ui->cols - 1);
    ui->cursor_moved = true;
}

static void ev_grid_line(Ui *ui, mpack_node_t args)
{
    if (msg_len(args) < 4) {
        return;
    }
    int row = arg_int(args, 1, -1);
    int col = arg_int(args, 2, -1);
    mpack_node_t cells = msg_at(args, 3);
    if (row < 0 || row >= ui->rows || col < 0 || !msg_is_array(cells)) {
        return;
    }
    uint32_t hl = 0;
    size_t n = msg_len(cells);
    for (size_t i = 0; i < n && col < ui->cols; ++i) {
        mpack_node_t c = msg_at(cells, i);
        size_t clen = msg_len(c);
        const char *s;
        size_t len;
        if (clen < 1 || !msg_str(msg_at(c, 0), &s, &len)) {
            continue;
        }
        int64_t v;
        if (clen >= 2 && msg_int(msg_at(c, 1), &v) && v >= 0) {
            hl = (uint32_t)v;
        }
        int64_t repeat = 1;
        if (clen >= 3 && msg_int(msg_at(c, 2), &v)) {
            repeat = v;
        }
        uint32_t text = ui_encode_text(ui, s, len);
        for (int64_t r = 0; r < repeat && col < ui->cols; ++r) {
            *ui_cell(ui, row, col++) = (Cell){text, hl};
        }
    }
    mark_row(ui, row);
}

static void ev_grid_scroll(Ui *ui, mpack_node_t args)
{
    int top = arg_int(args, 1, 0);
    int bot = arg_int(args, 2, 0);
    int left = arg_int(args, 3, 0);
    int right = arg_int(args, 4, 0);
    int rows = arg_int(args, 5, 0);
    top = CLAMP(top, 0, ui->rows);
    bot = CLAMP(bot, 0, ui->rows);
    left = CLAMP(left, 0, ui->cols);
    right = CLAMP(right, 0, ui->cols);
    if (rows == 0 || top >= bot || left >= right) {
        return;
    }
    size_t width = (size_t)(right - left) * sizeof(Cell);
    if (rows > 0) {
        for (int r = top; r + rows < bot; ++r) {
            memcpy(ui_cell(ui, r, left), ui_cell(ui, r + rows, left), width);
        }
    } else {
        for (int r = bot - 1; r + rows >= top; --r) {
            memcpy(ui_cell(ui, r, left), ui_cell(ui, r + rows, left), width);
        }
    }
    for (int r = top; r < bot; ++r) {
        mark_row(ui, r);
    }
}

static int32_t color_value(mpack_node_t map, const char *key)
{
    mpack_node_t v;
    int64_t c;
    if (msg_map_get(map, key, &v) && msg_int(v, &c) && c >= 0) {
        return (int32_t)(c & 0xffffff);
    }
    return -1;
}

static bool flag_value(mpack_node_t map, const char *key)
{
    mpack_node_t v;
    bool b;
    return msg_map_get(map, key, &v) && msg_bool(v, &b) && b;
}

static void ev_hl_attr_define(Ui *ui, mpack_node_t args)
{
    int64_t id;
    if (msg_len(args) < 2 || !msg_int(msg_at(args, 0), &id) || id < 0 || id > 10000000) {
        return;
    }
    mpack_node_t rgb = msg_at(args, 1);
    HlAttr a = {color_value(rgb, "foreground"), color_value(rgb, "background"),
                color_value(rgb, "special"), 0};
    static const struct {
        const char *key;
        uint32_t flag;
    } flags[] = {
        {"bold", HL_BOLD},
        {"italic", HL_ITALIC},
        {"underline", HL_UNDERLINE},
        {"undercurl", HL_UNDERCURL},
        {"underdouble", HL_UNDERDOUBLE},
        {"underdotted", HL_UNDERDOTTED},
        {"underdashed", HL_UNDERDASHED},
        {"strikethrough", HL_STRIKETHROUGH},
        {"reverse", HL_REVERSE},
    };
    for (size_t i = 0; i < ARRAY_LEN(flags); ++i) {
        if (flag_value(rgb, flags[i].key)) {
            a.flags |= flags[i].flag;
        }
    }
    size_t at = (size_t)id;
    if (at >= ui->nhl) {
        size_t n = MAX(at + 1, ui->nhl * 2);
        ui->hl = xrealloc(ui->hl, n * sizeof(HlAttr));
        for (size_t i = ui->nhl; i < n; ++i) {
            ui->hl[i] = (HlAttr){-1, -1, -1, 0};
        }
        ui->nhl = n;
    } else if (memcmp(&ui->hl[at], &a, sizeof(a)) != 0) {
        /* A changed definition: cells already drawn with it are stale. */
        ui->all_dirty = true;
    }
    ui->hl[at] = a;
}

static void ev_default_colors_set(Ui *ui, mpack_node_t args)
{
    int64_t v;
    if (msg_len(args) >= 1 && msg_int(msg_at(args, 0), &v) && v >= 0) {
        ui->default_fg = (uint32_t)v & 0xffffff;
    }
    if (msg_len(args) >= 2 && msg_int(msg_at(args, 1), &v) && v >= 0) {
        ui->default_bg = (uint32_t)v & 0xffffff;
    }
    if (msg_len(args) >= 3 && msg_int(msg_at(args, 2), &v) && v >= 0) {
        ui->default_sp = (uint32_t)v & 0xffffff;
    }
    ui->all_dirty = true;
}

static void ev_mode_info_set(Ui *ui, mpack_node_t args)
{
    bool enabled;
    if (msg_len(args) >= 1 && msg_bool(msg_at(args, 0), &enabled)) {
        ui->cursor_style_enabled = enabled;
    }
    if (msg_len(args) < 2 || !msg_is_array(msg_at(args, 1))) {
        return;
    }
    mpack_node_t list = msg_at(args, 1);
    size_t n = msg_len(list);
    free(ui->modes);
    ui->modes = xcalloc(n ? n : 1, sizeof(ModeInfo));
    ui->nmodes = n;
    for (size_t i = 0; i < n; ++i) {
        mpack_node_t m = msg_at(list, i);
        ModeInfo *mi = &ui->modes[i];
        mi->shape = CURSOR_BLOCK;
        mi->percentage = 100;
        mpack_node_t v;
        if (msg_map_get(m, "cursor_shape", &v)) {
            if (msg_str_eq(v, "horizontal")) {
                mi->shape = CURSOR_HORIZONTAL;
            } else if (msg_str_eq(v, "vertical")) {
                mi->shape = CURSOR_VERTICAL;
            }
        }
        int64_t x;
        if (msg_map_get(m, "cell_percentage", &v) && msg_int(v, &x)) {
            mi->percentage = (int)CLAMP(x, 1, 100);
        }
        if (msg_map_get(m, "attr_id", &v) && msg_int(v, &x) && x >= 0) {
            mi->attr_id = (int)MIN(x, 10000000);
        }
        if (msg_map_get(m, "blinkwait", &v) && msg_int(v, &x)) {
            mi->blinkwait = (int)CLAMP(x, 0, 100000);
        }
        if (msg_map_get(m, "blinkon", &v) && msg_int(v, &x)) {
            mi->blinkon = (int)CLAMP(x, 0, 100000);
        }
        if (msg_map_get(m, "blinkoff", &v) && msg_int(v, &x)) {
            mi->blinkoff = (int)CLAMP(x, 0, 100000);
        }
    }
    ui->cursor_moved = true;
}

static void ev_mode_change(Ui *ui, mpack_node_t args)
{
    int64_t idx;
    if (msg_len(args) >= 2 && msg_int(msg_at(args, 1), &idx) && idx >= 0) {
        ui->mode = (size_t)idx;
        ui->cursor_moved = true;
    }
}

static char *dup_str(mpack_node_t n)
{
    const char *s;
    size_t len;
    return msg_str(n, &s, &len) ? xstrndup(s, len) : NULL;
}

static void ev_option_set(Ui *ui, mpack_node_t args)
{
    if (msg_len(args) < 2) {
        return;
    }
    mpack_node_t name = msg_at(args, 0);
    mpack_node_t value = msg_at(args, 1);
    if (msg_str_eq(name, "guifont")) {
        char *s = dup_str(value);
        if (s && (!ui->guifont || strcmp(s, ui->guifont) != 0)) {
            free(ui->guifont);
            ui->guifont = s;
            ui->guifont_changed = true;
        } else {
            free(s);
        }
    } else if (msg_str_eq(name, "linespace")) {
        int64_t v;
        if (msg_int(value, &v) && v != ui->linespace) {
            ui->linespace = (int)CLAMP(v, -100, 100);
            ui->linespace_changed = true;
        }
    } else if (msg_str_eq(name, "mousehide")) {
        bool b;
        if (msg_bool(value, &b)) {
            ui->mousehide = b;
        }
    }
}

static void ev_set_title(Ui *ui, mpack_node_t args)
{
    char *s = msg_len(args) >= 1 ? dup_str(msg_at(args, 0)) : NULL;
    if (s) {
        free(ui->title);
        ui->title = s;
        ui->title_changed = true;
    }
}

static void ev_busy_start(Ui *ui, mpack_node_t args)
{
    (void)args;
    ui->busy = true;
    ui->cursor_moved = true;
}

static void ev_busy_stop(Ui *ui, mpack_node_t args)
{
    (void)args;
    ui->busy = false;
    ui->cursor_moved = true;
}

static void ev_mouse_on(Ui *ui, mpack_node_t args)
{
    (void)args;
    ui->mouse_enabled = true;
}

static void ev_mouse_off(Ui *ui, mpack_node_t args)
{
    (void)args;
    ui->mouse_enabled = false;
}

static void ev_bell(Ui *ui, mpack_node_t args)
{
    (void)args;
    ui->bell = true;
}

static void ev_flush(Ui *ui, mpack_node_t args)
{
    (void)args;
    ui->flushed = true;
}

typedef void (*EventFn)(Ui *ui, mpack_node_t args);

static const struct {
    const char *name;
    EventFn fn;
} events[] = {
    {"grid_line", ev_grid_line},
    {"grid_cursor_goto", ev_grid_cursor_goto},
    {"grid_scroll", ev_grid_scroll},
    {"grid_clear", ev_grid_clear},
    {"grid_resize", ev_grid_resize},
    {"flush", ev_flush},
    {"hl_attr_define", ev_hl_attr_define},
    {"default_colors_set", ev_default_colors_set},
    {"mode_info_set", ev_mode_info_set},
    {"mode_change", ev_mode_change},
    {"option_set", ev_option_set},
    {"set_title", ev_set_title},
    {"busy_start", ev_busy_start},
    {"busy_stop", ev_busy_stop},
    {"mouse_on", ev_mouse_on},
    {"mouse_off", ev_mouse_off},
    {"bell", ev_bell},
    {"visual_bell", ev_bell},
};

void ui_apply_redraw(Ui *ui, mpack_node_t list)
{
    size_t nevents = msg_len(list);
    for (size_t e = 0; e < nevents; ++e) {
        mpack_node_t ev = msg_at(list, e);
        size_t n = msg_len(ev);
        const char *name;
        size_t namelen;
        if (n < 1 || !msg_str(msg_at(ev, 0), &name, &namelen)) {
            continue;
        }
        EventFn fn = NULL;
        for (size_t i = 0; i < ARRAY_LEN(events); ++i) {
            if (strlen(events[i].name) == namelen && memcmp(events[i].name, name, namelen) == 0) {
                fn = events[i].fn;
                break;
            }
        }
        if (!fn) {
            continue; /* not one this UI uses */
        }
        if (n == 1) {
            /* Events without arguments may come as [name] alone. */
            fn(ui, msg_at(ev, 0));
            continue;
        }
        for (size_t i = 1; i < n; ++i) {
            mpack_node_t args = msg_at(ev, i);
            if (msg_is_array(args)) {
                fn(ui, args);
            }
        }
    }
}
