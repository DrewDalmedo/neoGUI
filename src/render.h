/* Drawing with SDL_Renderer. The grid is kept in a texture the size of the
   window: after a flush only the rows that changed are drawn into it. The
   cursor and the input method's text are drawn over it when it is shown,
   so a cursor blink costs one texture copy. */
#ifndef NEOGUI_RENDER_H
#define NEOGUI_RENDER_H

#include "atlas.h"
#include "font.h"
#include "ui.h"

#include <SDL3/SDL.h>

#include <stdbool.h>

typedef struct Batch {
    SDL_Vertex *verts;
    int *indices;
    int nverts, nindices;
    int cap_verts, cap_indices;
} Batch;

typedef struct Render {
    SDL_Renderer *renderer;
    SDL_Window *window;
    SDL_Texture *grid;
    int width, height; /* pixels */
    Atlas atlas;
    Batch *batches; /* one per atlas page */
    size_t nbatches;
    uint32_t *cps;
    int *cells;
    size_t cap_run;
} Render;

typedef struct CursorDraw {
    bool visible;
    bool focused;
} CursorDraw;

typedef struct Preedit {
    const char *text; /* NULL or empty when there is none */
    int cursor;       /* in code points */
} Preedit;

bool render_init(Render *r, SDL_Window *window, bool vsync);
void render_free(Render *r);

/* Makes the grid texture match the window's size in pixels. Returns true
   when it changed, and the whole grid then needs drawing. */
bool render_resize(Render *r);

/* Fonts changed: glyphs already in the atlas are no longer right. */
void render_fonts_changed(Render *r);

/* After the device or its textures were lost. */
void render_reset(Render *r);

/* Draws the rows Neovim changed into the grid texture. */
void render_rows(Render *r, Ui *ui, Fonts *fonts);

/* Shows the grid, with the cursor and input method text over it. */
void render_present(Render *r, Ui *ui, Fonts *fonts, CursorDraw cursor, Preedit preedit);

#endif
