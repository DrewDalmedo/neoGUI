/* Rasterized glyphs, packed into textures. Each glyph is rasterized once
   and drawn from its texture from then on; the whole atlas is dropped
   when the font or its size changes. */
#ifndef NEOGUI_ATLAS_H
#define NEOGUI_ATLAS_H

#include "font.h"

#include <SDL3/SDL.h>

#include <stdbool.h>
#include <stdint.h>

#define ATLAS_PAGE_SIZE 1024

typedef struct AtlasEntry {
    uint32_t face, glyph; /* the key */
    bool used;
    int page; /* -1 for a glyph with no pixels, such as a space */
    int x, y, w, h;
    int left, top;
    float scale;
} AtlasEntry;

typedef struct AtlasPage {
    SDL_Texture *texture;
    bool color;
    int shelf_y, shelf_h, cursor_x;
} AtlasPage;

typedef struct Atlas {
    SDL_Renderer *renderer;
    AtlasPage *pages;
    size_t npages;
    AtlasEntry *slots;
    size_t nslots, used;
} Atlas;

void atlas_init(Atlas *a, SDL_Renderer *renderer);
void atlas_clear(Atlas *a);
void atlas_free(Atlas *a);

/* The glyph's place in the atlas, rasterizing it the first time. NULL if
   it cannot be drawn. */
const AtlasEntry *atlas_get(Atlas *a, Fonts *fonts, uint32_t face, uint32_t glyph);

#endif
