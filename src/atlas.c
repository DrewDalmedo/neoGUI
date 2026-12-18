#include "atlas.h"

#include "util.h"

#include <stdlib.h>
#include <string.h>

enum { PAGE_SIZE = ATLAS_PAGE_SIZE, PAD = 1 };

void atlas_init(Atlas *a, SDL_Renderer *renderer)
{
    memset(a, 0, sizeof(*a));
    a->renderer = renderer;
    a->nslots = 1024;
    a->slots = xcalloc(a->nslots, sizeof(AtlasEntry));
}

void atlas_clear(Atlas *a)
{
    for (size_t i = 0; i < a->npages; ++i) {
        SDL_DestroyTexture(a->pages[i].texture);
    }
    free(a->pages);
    a->pages = NULL;
    a->npages = 0;
    memset(a->slots, 0, a->nslots * sizeof(AtlasEntry));
    a->used = 0;
}

void atlas_free(Atlas *a)
{
    atlas_clear(a);
    free(a->slots);
    a->slots = NULL;
    a->nslots = 0;
}

static size_t slot_of(const Atlas *a, uint32_t face, uint32_t glyph)
{
    uint32_t h = (glyph * 2654435761u) ^ (face * 40503u);
    size_t at = h & (a->nslots - 1);
    while (a->slots[at].used && (a->slots[at].face != face || a->slots[at].glyph != glyph)) {
        at = (at + 1) & (a->nslots - 1);
    }
    return at;
}

static void grow(Atlas *a)
{
    AtlasEntry *old = a->slots;
    size_t nold = a->nslots;
    a->nslots *= 2;
    a->slots = xcalloc(a->nslots, sizeof(AtlasEntry));
    for (size_t i = 0; i < nold; ++i) {
        if (old[i].used) {
            a->slots[slot_of(a, old[i].face, old[i].glyph)] = old[i];
        }
    }
    free(old);
}

static int new_page(Atlas *a, bool color)
{
    SDL_Texture *t = SDL_CreateTexture(a->renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                       PAGE_SIZE, PAGE_SIZE);
    if (!t) {
        SDL_LogError(SDL_LOG_CATEGORY_RENDER, "could not create a glyph texture: %s", SDL_GetError());
        return -1;
    }
    /* Text is coverage in white, tinted by the vertex colour; colour glyphs
       come premultiplied and are drawn as they are, scaled smoothly. */
    SDL_SetTextureBlendMode(t, color ? SDL_BLENDMODE_BLEND_PREMULTIPLIED : SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, color ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
    void *zero = xcalloc((size_t)PAGE_SIZE * PAGE_SIZE, 4);
    SDL_UpdateTexture(t, NULL, zero, PAGE_SIZE * 4);
    free(zero);
    a->pages = xrealloc(a->pages, (a->npages + 1) * sizeof(AtlasPage));
    a->pages[a->npages] = (AtlasPage){t, color, 0, 0, 0};
    return (int)a->npages++;
}

/* Finds room for w by h on a page of the right kind, shelf by shelf. */
static int place(Atlas *a, bool color, int w, int h, int *x, int *y)
{
    int pw = w + PAD, ph = h + PAD;
    if (pw > PAGE_SIZE || ph > PAGE_SIZE) {
        return -1;
    }
    for (size_t i = a->npages; i-- > 0;) {
        AtlasPage *p = &a->pages[i];
        if (p->color != color) {
            continue;
        }
        if (p->cursor_x + pw <= PAGE_SIZE && ph <= p->shelf_h) {
            *x = p->cursor_x;
            *y = p->shelf_y;
            p->cursor_x += pw;
            return (int)i;
        }
        int next_y = p->shelf_y + p->shelf_h;
        if (next_y + ph <= PAGE_SIZE) {
            p->shelf_y = next_y;
            p->shelf_h = ph;
            p->cursor_x = pw;
            *x = 0;
            *y = next_y;
            return (int)i;
        }
        break; /* the newest page of this kind is full */
    }
    int page = new_page(a, color);
    if (page < 0) {
        return -1;
    }
    AtlasPage *p = &a->pages[page];
    p->shelf_y = 0;
    p->shelf_h = ph;
    p->cursor_x = pw;
    *x = 0;
    *y = 0;
    return page;
}

const AtlasEntry *atlas_get(Atlas *a, Fonts *fonts, uint32_t face, uint32_t glyph)
{
    size_t at = slot_of(a, face, glyph);
    if (a->slots[at].used) {
        return &a->slots[at];
    }
    Raster r;
    AtlasEntry e;
    memset(&e, 0, sizeof(e));
    e.face = face;
    e.glyph = glyph;
    e.used = true;
    e.page = -1;
    e.scale = 1.0f;
    if (fonts_rasterize(fonts, face, glyph, &r) && r.w > 0 && r.h > 0) {
        int x, y;
        int page = place(a, r.color, r.w, r.h, &x, &y);
        if (page >= 0) {
            SDL_Rect rect = {x, y, r.w, r.h};
            SDL_UpdateTexture(a->pages[page].texture, &rect, r.pixels, r.w * 4);
            e.page = page;
            e.x = x;
            e.y = y;
            e.w = r.w;
            e.h = r.h;
            e.left = r.left;
            e.top = r.top;
            e.scale = r.scale;
        }
    }
    if ((a->used + 1) * 2 > a->nslots) {
        grow(a);
        at = slot_of(a, face, glyph);
    }
    a->slots[at] = e;
    ++a->used;
    return &a->slots[at];
}
