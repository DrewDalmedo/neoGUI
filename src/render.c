#include "render.h"

#include "util.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static void set_color(SDL_Renderer *r, uint32_t rgb)
{
    SDL_SetRenderDrawColor(r, (Uint8)(rgb >> 16), (Uint8)(rgb >> 8), (Uint8)rgb, 255);
}

static SDL_FColor fcolor(uint32_t rgb)
{
    return (SDL_FColor){((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f,
                        1.0f};
}

bool render_init(Render *r, SDL_Window *window, bool vsync)
{
    memset(r, 0, sizeof(*r));
    r->window = window;
    r->renderer = SDL_CreateRenderer(window, NULL);
    if (!r->renderer) {
        return false;
    }
    /* Frames are drawn only when Neovim flushes, so waiting for the display
       buys nothing but latency unless asked for. */
    SDL_SetRenderVSync(r->renderer, vsync ? 1 : 0);
    atlas_init(&r->atlas, r->renderer);
    render_resize(r);
    return true;
}

void render_free(Render *r)
{
    atlas_free(&r->atlas);
    for (size_t i = 0; i < r->nbatches; ++i) {
        free(r->batches[i].verts);
        free(r->batches[i].indices);
    }
    free(r->batches);
    free(r->cps);
    free(r->cells);
    if (r->grid) {
        SDL_DestroyTexture(r->grid);
    }
    if (r->renderer) {
        SDL_DestroyRenderer(r->renderer);
    }
    memset(r, 0, sizeof(*r));
}

bool render_resize(Render *r)
{
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(r->window, &w, &h);
    w = MAX(w, 1);
    h = MAX(h, 1);
    if (r->grid && w == r->width && h == r->height) {
        return false;
    }
    if (r->grid) {
        SDL_DestroyTexture(r->grid);
    }
    r->grid = SDL_CreateTexture(r->renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!r->grid) {
        SDL_LogError(SDL_LOG_CATEGORY_RENDER, "could not create the grid texture: %s", SDL_GetError());
    } else {
        SDL_SetTextureBlendMode(r->grid, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(r->grid, SDL_SCALEMODE_NEAREST);
    }
    r->width = w;
    r->height = h;
    return true;
}

void render_fonts_changed(Render *r)
{
    atlas_clear(&r->atlas);
}

void render_reset(Render *r)
{
    atlas_clear(&r->atlas);
    if (r->grid) {
        SDL_DestroyTexture(r->grid);
        r->grid = NULL;
    }
    render_resize(r);
}

/* ---- Glyph batches ------------------------------------------------------------ */

static Batch *batch_for(Render *r, int page)
{
    if ((size_t)page >= r->nbatches) {
        size_t n = (size_t)page + 1;
        r->batches = xrealloc(r->batches, n * sizeof(Batch));
        memset(r->batches + r->nbatches, 0, (n - r->nbatches) * sizeof(Batch));
        r->nbatches = n;
    }
    return &r->batches[page];
}

static void batch_quad(Batch *b, SDL_FRect dst, SDL_FRect uv, SDL_FColor c)
{
    if (b->nverts + 4 > b->cap_verts) {
        b->cap_verts = MAX(b->cap_verts * 2, 256);
        b->verts = xrealloc(b->verts, (size_t)b->cap_verts * sizeof(SDL_Vertex));
    }
    if (b->nindices + 6 > b->cap_indices) {
        b->cap_indices = MAX(b->cap_indices * 2, 384);
        b->indices = xrealloc(b->indices, (size_t)b->cap_indices * sizeof(int));
    }
    SDL_Vertex *v = b->verts + b->nverts;
    v[0] = (SDL_Vertex){{dst.x, dst.y}, c, {uv.x, uv.y}};
    v[1] = (SDL_Vertex){{dst.x + dst.w, dst.y}, c, {uv.x + uv.w, uv.y}};
    v[2] = (SDL_Vertex){{dst.x + dst.w, dst.y + dst.h}, c, {uv.x + uv.w, uv.y + uv.h}};
    v[3] = (SDL_Vertex){{dst.x, dst.y + dst.h}, c, {uv.x, uv.y + uv.h}};
    int *i = b->indices + b->nindices;
    int base = b->nverts;
    i[0] = base;
    i[1] = base + 1;
    i[2] = base + 2;
    i[3] = base;
    i[4] = base + 2;
    i[5] = base + 3;
    b->nverts += 4;
    b->nindices += 6;
}

static void flush_batches(Render *r)
{
    for (size_t i = 0; i < r->nbatches && i < r->atlas.npages; ++i) {
        Batch *b = &r->batches[i];
        if (b->nverts) {
            SDL_RenderGeometry(r->renderer, r->atlas.pages[i].texture, b->verts, b->nverts, b->indices,
                               b->nindices);
            b->nverts = 0;
            b->nindices = 0;
        }
    }
}

/* Queues the glyphs of one shaped run. x0 and baseline are in pixels; each
   glyph is placed at its cell. */
static void queue_glyphs(Render *r, Fonts *f, const Glyph *g, size_t n, float baseline, uint32_t fg)
{
    SDL_FColor tint = fcolor(fg);
    SDL_FColor white = {1, 1, 1, 1};
    const float inv = 1.0f / ATLAS_PAGE_SIZE;
    for (size_t i = 0; i < n; ++i) {
        const AtlasEntry *e = atlas_get(&r->atlas, f, g[i].face, g[i].id);
        if (!e || e->page < 0) {
            continue;
        }
        bool color = r->atlas.pages[e->page].color;
        float x = (float)g[i].cell * (float)f->cell_w + g[i].x + (float)e->left * e->scale;
        float y = baseline - g[i].y - (float)e->top * e->scale;
        SDL_FRect dst = {x, y, (float)e->w * e->scale, (float)e->h * e->scale};
        if (!color) {
            dst.x = floorf(dst.x + 0.5f);
            dst.y = floorf(dst.y + 0.5f);
        } else if (dst.h > f->cell_h) {
            /* A colour picture taller than the line, such as an emoji from a
               font with large pictures: fit it into the cell's height. */
            float k = (float)f->cell_h / dst.h;
            dst.w *= k;
            dst.h *= k;
            dst.y = baseline - (float)f->baseline;
        }
        SDL_FRect uv = {(float)e->x * inv, (float)e->y * inv, (float)e->w * inv, (float)e->h * inv};
        batch_quad(batch_for(r, e->page), dst, uv, color ? white : tint);
    }
}

/* ---- Rows --------------------------------------------------------------------- */

static int style_of(const HlAttr *a)
{
    return ((a->flags & HL_BOLD) ? STYLE_BOLD : 0) | ((a->flags & HL_ITALIC) ? STYLE_ITALIC : 0);
}

static void run_reserve(Render *r, size_t n)
{
    if (n > r->cap_run) {
        r->cap_run = MAX(n, r->cap_run * 2);
        r->cps = xrealloc(r->cps, r->cap_run * sizeof(uint32_t));
        r->cells = xrealloc(r->cells, r->cap_run * sizeof(int));
    }
}

/* Adds a cell's code points to the run being built. */
static size_t run_add_cell(Render *r, const Ui *ui, size_t n, uint32_t text, int col)
{
    char buf[4];
    const char *s;
    size_t len = ui_cell_text(ui, text, buf, &s);
    run_reserve(r, n + len);
    size_t at = 0;
    while (at < len) {
        uint32_t cp;
        at += utf8_decode(s + at, len - at, &cp);
        r->cps[n] = cp;
        r->cells[n] = col;
        ++n;
    }
    return n;
}

static void draw_run(Render *r, Ui *ui, Fonts *f, size_t n, uint32_t hl, float baseline, const uint32_t *fg_override)
{
    if (n == 0) {
        return;
    }
    const HlAttr *a = ui_attr(ui, hl);
    uint32_t fg, bg;
    ui_colors(ui, hl, &fg, &bg, NULL);
    const Glyph *glyphs;
    size_t count = fonts_shape(f, style_of(a), r->cps, r->cells, n, &glyphs);
    queue_glyphs(r, f, glyphs, count, baseline, fg_override ? *fg_override : fg);
}

static void draw_row_backgrounds(Render *r, Ui *ui, Fonts *f, int row)
{
    float y = (float)(row * f->cell_h);
    int start = 0;
    uint32_t run_bg = 0;
    for (int col = 0; col <= ui->cols; ++col) {
        uint32_t bg = 0;
        if (col < ui->cols) {
            uint32_t fg;
            ui_colors(ui, ui_cell(ui, row, col)->hl, &fg, &bg, NULL);
        }
        if (col == ui->cols || (col > start && bg != run_bg)) {
            set_color(r->renderer, run_bg);
            SDL_FRect rect = {(float)(start * f->cell_w), y, (float)((col - start) * f->cell_w),
                              (float)f->cell_h};
            SDL_RenderFillRect(r->renderer, &rect);
            start = col;
        }
        run_bg = bg;
    }
}

static void draw_row_text(Render *r, Ui *ui, Fonts *f, int row)
{
    float baseline = (float)(row * f->cell_h + f->baseline);
    size_t n = 0;
    uint32_t run_hl = 0;
    for (int col = 0; col < ui->cols; ++col) {
        const Cell *c = ui_cell(ui, row, col);
        if (c->text == 0) {
            continue; /* the right half of the character before it */
        }
        if (c->text == ' ' || (n > 0 && c->hl != run_hl)) {
            draw_run(r, ui, f, n, run_hl, baseline, NULL);
            n = 0;
            if (c->text == ' ') {
                continue;
            }
        }
        run_hl = c->hl;
        n = run_add_cell(r, ui, n, c->text, col);
    }
    draw_run(r, ui, f, n, run_hl, baseline, NULL);
    flush_batches(r);
}

static void fill(SDL_Renderer *rr, float x, float y, float w, float h)
{
    SDL_FRect rect = {x, y, w, h};
    SDL_RenderFillRect(rr, &rect);
}

static void draw_undercurl(SDL_Renderer *rr, float x, float w, float base, float amp, float t, float period)
{
    enum { MAX_RECTS = 512 };
    SDL_FRect rects[MAX_RECTS];
    int n = 0;
    for (int px = (int)x; px < (int)(x + w); ++px) {
        float yy = base + amp * sinf(2.0f * (float)SDL_PI_D * (float)px / period);
        rects[n++] = (SDL_FRect){(float)px, floorf(yy - t / 2 + 0.5f), 1, t};
        if (n == MAX_RECTS) {
            SDL_RenderFillRects(rr, rects, n);
            n = 0;
        }
    }
    if (n) {
        SDL_RenderFillRects(rr, rects, n);
    }
}

static void draw_row_decorations(Render *r, Ui *ui, Fonts *f, int row)
{
    SDL_Renderer *rr = r->renderer;
    float top = (float)(row * f->cell_h);
    float base = top + (float)f->baseline;
    float uy = base + (float)f->underline_y;
    float uh = (float)f->underline_h;
    float cw = (float)f->cell_w;
    for (int col = 0; col < ui->cols; ++col) {
        const Cell *c = ui_cell(ui, row, col);
        const HlAttr *a = ui_attr(ui, c->hl);
        if (!(a->flags & (HL_ANY_UNDER | HL_STRIKETHROUGH))) {
            continue;
        }
        uint32_t fg, bg, sp;
        ui_colors(ui, c->hl, &fg, &bg, &sp);
        float x = (float)col * cw;
        if (a->flags & HL_ANY_UNDER) {
            set_color(rr, sp);
            if (a->flags & HL_UNDERCURL) {
                float amp = MAX(1.0f, uh);
                draw_undercurl(rr, x, cw, uy + amp / 2, amp, uh, MAX(4.0f, cw));
            } else if (a->flags & HL_UNDERDOUBLE) {
                fill(rr, x, uy, cw, uh);
                fill(rr, x, uy + 2 * uh, cw, uh);
            } else if (a->flags & HL_UNDERDOTTED) {
                for (float d = x; d < x + cw; d += 2 * uh) {
                    fill(rr, d, uy, MIN(uh, x + cw - d), uh);
                }
            } else if (a->flags & HL_UNDERDASHED) {
                float dash = MAX(2.0f, floorf(cw / 2));
                fill(rr, x, uy, dash, uh);
            } else {
                fill(rr, x, uy, cw, uh);
            }
        }
        if (a->flags & HL_STRIKETHROUGH) {
            set_color(rr, fg);
            fill(rr, x, base - (float)f->strike_y, cw, (float)f->strike_h);
        }
    }
}

void render_rows(Render *r, Ui *ui, Fonts *f)
{
    if (!r->grid || !ui->cells) {
        return;
    }
    SDL_Renderer *rr = r->renderer;
    SDL_SetRenderTarget(rr, r->grid);
    if (ui->all_dirty) {
        set_color(rr, ui->default_bg);
        SDL_RenderClear(rr);
        for (int row = 0; row < ui->rows; ++row) {
            ui->dirty_rows[row] = true;
        }
        ui->all_dirty = false;
    }
    for (int row = 0; row < ui->rows; ++row) {
        if (!ui->dirty_rows[row]) {
            continue;
        }
        ui->dirty_rows[row] = false;
        /* Glyphs that reach past their row must not paint over rows that
           are not being drawn again. */
        SDL_Rect clip = {0, row * f->cell_h, ui->cols * f->cell_w, f->cell_h};
        SDL_SetRenderClipRect(rr, &clip);
        draw_row_backgrounds(r, ui, f, row);
        draw_row_text(r, ui, f, row);
        draw_row_decorations(r, ui, f, row);
    }
    SDL_SetRenderClipRect(rr, NULL);
    SDL_SetRenderTarget(rr, NULL);
}

/* ---- Cursor and input method text ------------------------------------------------ */

static int char_width(uint32_t cp)
{
    if ((cp >= 0x1100 && cp <= 0x115F) || (cp >= 0x2E80 && cp <= 0xA4CF && cp != 0x303F) ||
        (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
        (cp >= 0xFE30 && cp <= 0xFE4F) || (cp >= 0xFF00 && cp <= 0xFF60) ||
        (cp >= 0xFFE0 && cp <= 0xFFE6) || (cp >= 0x1F300 && cp <= 0x1F64F) ||
        (cp >= 0x1F900 && cp <= 0x1F9FF) || (cp >= 0x20000 && cp <= 0x3FFFD)) {
        return 2;
    }
    return 1;
}

static void draw_cursor(Render *r, Ui *ui, Fonts *f, CursorDraw cursor)
{
    if (!cursor.visible || ui->busy || !ui->cells) {
        return;
    }
    SDL_Renderer *rr = r->renderer;
    int row = ui->cursor_row, col = ui->cursor_col;
    const Cell *c = ui_cell(ui, row, col);
    int width = (col + 1 < ui->cols && ui_cell(ui, row, col + 1)->text == 0) ? 2 : 1;
    float x = (float)(col * f->cell_w), y = (float)(row * f->cell_h);
    float w = (float)(width * f->cell_w), h = (float)f->cell_h;

    uint32_t cfg, cbg;
    ui_colors(ui, c->hl, &cfg, &cbg, NULL);
    const ModeInfo *mode = ui_mode(ui);
    uint32_t fill_color = cfg, text_color = cbg;
    if (mode->attr_id > 0) {
        const HlAttr *a = ui_attr(ui, (uint32_t)mode->attr_id);
        int32_t af = a->fg, ab = a->bg;
        if (a->flags & HL_REVERSE) {
            int32_t t = af;
            af = ab;
            ab = t;
        }
        if (ab >= 0) {
            fill_color = (uint32_t)ab;
        }
        if (af >= 0) {
            text_color = (uint32_t)af;
        }
    }
    set_color(rr, fill_color);
    if (!cursor.focused) {
        fill(rr, x, y, w, 1);
        fill(rr, x, y + h - 1, w, 1);
        fill(rr, x, y, 1, h);
        fill(rr, x + w - 1, y, 1, h);
        return;
    }
    if (mode->shape == CURSOR_VERTICAL) {
        fill(rr, x, y, MAX(1.0f, roundf((float)f->cell_w * (float)mode->percentage / 100.0f)), h);
        return;
    }
    if (mode->shape == CURSOR_HORIZONTAL) {
        float bar = MAX(1.0f, roundf(h * (float)mode->percentage / 100.0f));
        fill(rr, x, y + h - bar, w, bar);
        return;
    }
    fill(rr, x, y, w, h);
    if (c->text != 0 && c->text != ' ') {
        SDL_Rect clip = {(int)x, (int)y, (int)w, (int)h};
        SDL_SetRenderClipRect(rr, &clip);
        size_t n = run_add_cell(r, ui, 0, c->text, col);
        draw_run(r, ui, f, n, c->hl, y + (float)f->baseline, &text_color);
        flush_batches(r);
        SDL_SetRenderClipRect(rr, NULL);
    }
}

static void draw_preedit(Render *r, Ui *ui, Fonts *f, Preedit p)
{
    if (!p.text || !p.text[0] || !ui->cells) {
        return;
    }
    SDL_Renderer *rr = r->renderer;
    size_t len = strlen(p.text);
    size_t n = 0;
    int col = 0;
    int caret_col = -1;
    for (size_t at = 0; at < len;) {
        uint32_t cp;
        at += utf8_decode(p.text + at, len - at, &cp);
        if ((int)n == p.cursor) {
            caret_col = col;
        }
        run_reserve(r, n + 1);
        r->cps[n] = cp;
        r->cells[n] = col;
        ++n;
        col += char_width(cp);
    }
    if (caret_col < 0) {
        caret_col = col;
    }
    float x0 = (float)(ui->cursor_col * f->cell_w);
    float y = (float)(ui->cursor_row * f->cell_h);
    set_color(rr, ui->default_bg);
    fill(rr, x0, y, (float)(col * f->cell_w), (float)f->cell_h);
    const Glyph *glyphs;
    size_t count = fonts_shape(f, 0, r->cps, r->cells, n, &glyphs);
    /* The glyphs are placed by cell from the cursor's column. */
    SDL_Rect clip = {0, (int)y, r->width, f->cell_h};
    SDL_SetRenderClipRect(rr, &clip);
    Glyph *moved = xmalloc(count * sizeof(Glyph));
    for (size_t i = 0; i < count; ++i) {
        moved[i] = glyphs[i];
        moved[i].cell += ui->cursor_col;
    }
    queue_glyphs(r, f, moved, count, y + (float)f->baseline, ui->default_fg);
    free(moved);
    flush_batches(r);
    set_color(rr, ui->default_fg);
    fill(rr, x0, y + (float)(f->baseline + f->underline_y), (float)(col * f->cell_w), (float)f->underline_h);
    fill(rr, x0 + (float)(caret_col * f->cell_w), y, MAX(1.0f, roundf((float)f->cell_w / 8)), (float)f->cell_h);
    SDL_SetRenderClipRect(rr, NULL);
}

void render_present(Render *r, Ui *ui, Fonts *f, CursorDraw cursor, Preedit preedit)
{
    SDL_Renderer *rr = r->renderer;
    SDL_SetRenderTarget(rr, NULL);
    set_color(rr, ui->default_bg);
    SDL_RenderClear(rr);
    if (r->grid) {
        SDL_RenderTexture(rr, r->grid, NULL, NULL);
    }
    bool has_preedit = preedit.text && preedit.text[0];
    if (has_preedit) {
        draw_preedit(r, ui, f, preedit);
    } else {
        draw_cursor(r, ui, f, cursor);
    }
    SDL_RenderPresent(rr);
}
