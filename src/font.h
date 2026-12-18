/* Fonts: guifont's family list, the faces for each style, the fallback
   for characters none of them has, cell metrics, shaping with HarfBuzz and
   rasterizing with FreeType. */
#ifndef NEOGUI_FONT_H
#define NEOGUI_FONT_H

#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { STYLE_BOLD = 1, STYLE_ITALIC = 2, STYLE_COUNT = 4 };

#define DEFAULT_FONT_SIZE 12.0

/* guifont as Neovim GUIs read it: "Name One,Name_Two:h12:b:i". Names are
   tried in order; an underscore stands for a space; the options after the
   names apply to all of them. */
typedef struct GuiFont {
    char **names;
    size_t count;
    double size; /* points, 0 when not given */
    bool bold, italic;
} GuiFont;

bool guifont_parse(const char *s, GuiFont *out);
void guifont_free(GuiFont *g);

typedef struct Face {
    FT_Face ft;
    hb_font_t *hb;
    char *path;
    long index;
    int style;
    bool synth_bold, synth_italic;
    bool color;
    signed char color_ok; /* whether its colour glyphs load: -1 not tried yet */
    float scale;          /* for fonts that are pictures at fixed sizes */
    bool fallback;
} Face;

typedef struct Glyph {
    uint32_t face;
    uint32_t id;
    int cell;   /* the cell the glyph's cluster starts in */
    float x, y; /* pixels from the cell's left edge and from the baseline, up */
} Glyph;

typedef struct Family {
    char *name;
    int faces[STYLE_COUNT]; /* face id, -1 not looked up yet, -2 none */
} Family;

typedef struct FaceCacheSlot {
    uint32_t key; /* code point << 2 | style, plus 1; 0 when empty */
    int32_t face;
} FaceCacheSlot;

typedef struct Fonts {
    FT_Library lib;
    double size_pt;
    double px; /* pixels to the em */
    bool force_bold, force_italic;

    int cell_w, cell_h;
    int baseline;    /* from the top of the cell */
    int underline_y; /* below the baseline */
    int underline_h;
    int strike_y; /* above the baseline */
    int strike_h;

    Family *families;
    size_t nfamilies;
    Face **faces;
    size_t nfaces;
    int primary[STYLE_COUNT];

    FaceCacheSlot *cache;
    size_t ncache, cache_used;

    hb_buffer_t *buf;
    bool ligatures;
    Glyph *glyphs;
    size_t cap_glyphs;
    int32_t *run_faces;
    size_t cap_run_faces;

    unsigned char *raster;
    size_t cap_raster;

    /* Names in guifont that were not found, for a message. */
    char missing[256];
} Fonts;

bool fonts_init(Fonts *f);
void fonts_free(Fonts *f);

/* Loads guifont (the default family and size where it says nothing) at
   the given pixel density: pixels to the point is dpi / 72. Returns false,
   with a message, if no font can be found at all; the old fonts are then
   kept. */
bool fonts_configure(Fonts *f, const char *guifont, double pixels_per_point, int linespace,
                     char *err, size_t errlen);

void fonts_set_ligatures(Fonts *f, bool on);

/* Shapes the code points of a run of cells with one style. cells[i] is the
   cell code point i belongs to; they ascend. The result is valid until the
   next call. */
size_t fonts_shape(Fonts *f, int style, const uint32_t *cps, const int *cells, size_t n,
                   const Glyph **out);

typedef struct Raster {
    const unsigned char *pixels; /* RGBA, premultiplied for colour */
    int w, h;
    int left, top; /* from the pen position to the bitmap's top left, top up */
    bool color;
    float scale;
} Raster;

/* Renders one glyph. The pixels are valid until the next call. */
bool fonts_rasterize(Fonts *f, uint32_t face, uint32_t glyph, Raster *out);

#endif
