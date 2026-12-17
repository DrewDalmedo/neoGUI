#include "font.h"

#include "fontlocate.h"
#include "util.h"

#include FT_ADVANCES_H
#include FT_OUTLINE_H
#include FT_SYNTHESIS_H
#include FT_TRUETYPE_TABLES_H
#include <hb-ft.h>

#include <SDL3/SDL.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---- guifont ------------------------------------------------------------- */

static char *trim_name(const char *s, size_t len)
{
    while (len > 0 && (*s == ' ' || *s == '\t')) {
        ++s;
        --len;
    }
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) {
        --len;
    }
    char *out = xmalloc(len + 1);
    size_t o = 0;
    for (size_t i = 0; i < len; ++i) {
        char c = s[i];
        if (c == '\\' && i + 1 < len) {
            c = s[++i];
        } else if (c == '_') {
            c = ' ';
        }
        out[o++] = c;
    }
    out[o] = '\0';
    return out;
}

bool guifont_parse(const char *s, GuiFont *out)
{
    memset(out, 0, sizeof(*out));
    if (!s) {
        return false;
    }
    /* The names run to the first ':' that is not escaped. */
    size_t len = strlen(s);
    size_t names_end = len;
    for (size_t i = 0; i < len; ++i) {
        if (s[i] == '\\') {
            ++i;
        } else if (s[i] == ':') {
            names_end = i;
            break;
        }
    }
    size_t start = 0;
    for (size_t i = 0; i <= names_end; ++i) {
        if (i < names_end && s[i] == '\\') {
            ++i;
            continue;
        }
        if (i == names_end || s[i] == ',') {
            char *name = trim_name(s + start, i - start);
            if (name[0] && strcmp(name, "*") != 0) {
                out->names = xrealloc(out->names, (out->count + 1) * sizeof(char *));
                out->names[out->count++] = name;
            } else {
                free(name);
            }
            start = i + 1;
        }
    }
    /* Options, each after a ':'. */
    size_t i = names_end;
    while (i < len) {
        ++i; /* the ':' */
        size_t end = i;
        while (end < len && s[end] != ':') {
            ++end;
        }
        if (end > i) {
            char opt = s[i];
            if (opt == 'h' && end > i + 1) {
                char *num = xstrndup(s + i + 1, end - i - 1);
                double v = SDL_atof(num);
                free(num);
                if (v > 0.5 && v < 500) {
                    out->size = v;
                }
            } else if (opt == 'b' && end == i + 1) {
                out->bold = true;
            } else if (opt == 'i' && end == i + 1) {
                out->italic = true;
            }
        }
        i = end;
    }
    return out->count > 0 || out->size > 0;
}

void guifont_free(GuiFont *g)
{
    for (size_t i = 0; i < g->count; ++i) {
        free(g->names[i]);
    }
    free(g->names);
    memset(g, 0, sizeof(*g));
}

/* ---- Opening faces from UTF-8 paths -------------------------------------------- */

static unsigned long io_read(FT_Stream stream, unsigned long offset, unsigned char *buffer,
                             unsigned long count)
{
    SDL_IOStream *io = stream->descriptor.pointer;
    if (SDL_SeekIO(io, (Sint64)offset, SDL_IO_SEEK_SET) < 0) {
        return count ? 0 : 1;
    }
    if (count == 0) {
        return 0;
    }
    return (unsigned long)SDL_ReadIO(io, buffer, count);
}

static void io_close(FT_Stream stream)
{
    SDL_CloseIO(stream->descriptor.pointer);
    free(stream);
}

FT_Error font_open_face(FT_Library lib, const char *path, long index, FT_Face *out)
{
    SDL_IOStream *io = SDL_IOFromFile(path, "rb");
    if (!io) {
        return FT_Err_Cannot_Open_Resource;
    }
    Sint64 size = SDL_GetIOSize(io);
    if (size <= 0) {
        SDL_CloseIO(io);
        return FT_Err_Cannot_Open_Stream;
    }
    FT_Stream stream = xcalloc(1, sizeof(*stream));
    stream->size = (unsigned long)size;
    stream->descriptor.pointer = io;
    stream->read = io_read;
    stream->close = io_close;
    FT_Open_Args args;
    memset(&args, 0, sizeof(args));
    args.flags = FT_OPEN_STREAM;
    args.stream = stream;
    /* FreeType closes the stream, through io_close, when the face is done
       with or when opening fails. */
    return FT_Open_Face(lib, &args, index, out);
}

/* ---- Faces ------------------------------------------------------------------ */

static void face_free(Face *face)
{
    if (!face) {
        return;
    }
    if (face->hb) {
        hb_font_destroy(face->hb);
    }
    if (face->ft) {
        FT_Done_Face(face->ft);
    }
    free(face->path);
    free(face);
}

static void face_set_size(Face *face, double px)
{
    FT_Face ft = face->ft;
    face->scale = 1.0f;
    if (!FT_IS_SCALABLE(ft) && ft->num_fixed_sizes > 0) {
        /* A font of pictures, such as most colour emoji: take the smallest
           size at least as large as wanted, and scale the pictures. */
        int best = 0;
        for (int i = 1; i < ft->num_fixed_sizes; ++i) {
            double have = ft->available_sizes[i].y_ppem / 64.0;
            double best_have = ft->available_sizes[best].y_ppem / 64.0;
            if ((best_have < px && have > best_have) || (have >= px && have < best_have)) {
                best = i;
            }
        }
        FT_Select_Size(ft, best);
        double have = ft->available_sizes[best].y_ppem / 64.0;
        face->scale = have > 0 ? (float)(px / have) : 1.0f;
    } else {
        FT_Set_Char_Size(ft, 0, (FT_F26Dot6)lround(px * 64.0), 72, 72);
    }
    if (face->hb) {
        hb_ft_font_changed(face->hb);
    }
}

static int face_add(Fonts *f, Face *face)
{
    f->faces = xrealloc(f->faces, (f->nfaces + 1) * sizeof(Face *));
    f->faces[f->nfaces] = face;
    return (int)f->nfaces++;
}

/* The face for a font file in a style, opened once. */
static int face_get(Fonts *f, const FontLocation *loc, int style, bool fallback)
{
    for (size_t i = 0; i < f->nfaces; ++i) {
        Face *face = f->faces[i];
        if (face->index == loc->index && face->style == style && strcmp(face->path, loc->path) == 0) {
            return (int)i;
        }
    }
    FT_Face ft;
    if (font_open_face(f->lib, loc->path, loc->index, &ft) != 0) {
        return -1;
    }
    Face *face = xcalloc(1, sizeof(*face));
    face->ft = ft;
    face->path = xstrdup(loc->path);
    face->index = loc->index;
    face->style = style;
    face->fallback = fallback;
    face->color = FT_HAS_COLOR(ft);
    face->color_ok = -1;
    if (FT_IS_SCALABLE(ft)) {
        face->synth_bold = (style & STYLE_BOLD) && !(ft->style_flags & FT_STYLE_FLAG_BOLD);
        face->synth_italic = (style & STYLE_ITALIC) && !(ft->style_flags & FT_STYLE_FLAG_ITALIC);
    }
    face->hb = hb_ft_font_create_referenced(ft);
    hb_ft_font_set_load_flags(face->hb, FT_LOAD_TARGET_LIGHT);
    face_set_size(face, f->px);
    return face_add(f, face);
}

static int family_face(Fonts *f, size_t fi, int style)
{
    Family *fam = &f->families[fi];
    if (fam->faces[style] != -1) {
        return fam->faces[style];
    }
    FontLocation loc = {0};
    int id = -2;
    if (fontlocate_find(f->lib, fam->name, style & STYLE_BOLD, style & STYLE_ITALIC, &loc)) {
        id = face_get(f, &loc, style, false);
        if (id < 0) {
            id = -2;
        }
        fontlocation_free(&loc);
    }
    fam->faces[style] = id;
    return id;
}

/* ---- Lookup cache: code point and style to face ----------------------------------- */

static void cache_clear(Fonts *f)
{
    free(f->cache);
    f->ncache = 1024;
    f->cache = xcalloc(f->ncache, sizeof(FaceCacheSlot));
    f->cache_used = 0;
}

static FaceCacheSlot *cache_slot(Fonts *f, uint32_t key)
{
    size_t at = (key * 2654435761u) & (f->ncache - 1);
    while (f->cache[at].key && f->cache[at].key != key) {
        at = (at + 1) & (f->ncache - 1);
    }
    return &f->cache[at];
}

static void cache_put(Fonts *f, uint32_t key, int32_t face)
{
    if ((f->cache_used + 1) * 2 > f->ncache) {
        FaceCacheSlot *old = f->cache;
        size_t nold = f->ncache;
        f->ncache *= 2;
        f->cache = xcalloc(f->ncache, sizeof(FaceCacheSlot));
        for (size_t i = 0; i < nold; ++i) {
            if (old[i].key) {
                *cache_slot(f, old[i].key) = old[i];
            }
        }
        free(old);
    }
    FaceCacheSlot *s = cache_slot(f, key);
    if (!s->key) {
        ++f->cache_used;
    }
    s->key = key;
    s->face = face;
}

/* Whether a face can draw cp. Colour fonts made of PNG pictures (Noto
   Color Emoji, Apple Color Emoji) need a FreeType built with PNG support,
   which the one SDL_ttf brings is not; such a face is tried once, then
   passed over. */
static bool can_draw(Fonts *f, int id, uint32_t cp)
{
    if (id < 0) {
        return false;
    }
    Face *face = f->faces[id];
    FT_UInt glyph = FT_Get_Char_Index(face->ft, cp);
    if (glyph == 0) {
        return false;
    }
    if (face->color && face->color_ok < 0) {
        face->color_ok = FT_Load_Glyph(face->ft, glyph, FT_LOAD_COLOR) == 0;
        static bool told;
        if (!face->color_ok && !told) {
            told = true;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "%s: this FreeType cannot draw its colour glyphs", face->path);
        }
    }
    return !face->color || face->color_ok;
}

/* Code points shown as pictures by default. */
static bool is_emoji(uint32_t cp)
{
    return (cp >= 0x1F1E6 && cp <= 0x1F1FF) || (cp >= 0x1F300 && cp <= 0x1F6FF) ||
           (cp >= 0x1F900 && cp <= 0x1FAFF);
}

static int locate_fallback(Fonts *f, uint32_t cp, int style, bool color)
{
    int found = -1;
    FontLocation loc = {0};
    if (fontlocate_fallback(f->lib, cp, style & STYLE_BOLD, style & STYLE_ITALIC, color, &loc)) {
        int id = face_get(f, &loc, style, true);
        if (can_draw(f, id, cp)) {
            found = id;
        }
        fontlocation_free(&loc);
    }
    return found;
}

/* The face that draws cp in a style. Emoji come from a colour font where
   one can be drawn. Then the first family of guifont that has cp, a
   fallback font already in use that has it, a fallback font the system
   names, and last the first family anyway, to draw its missing-glyph box. */
static int face_for(Fonts *f, uint32_t cp, int style)
{
    if (cp < 0x80) {
        return f->primary[style];
    }
    uint32_t key = ((cp << 2) | (uint32_t)style) + 1;
    FaceCacheSlot *s = cache_slot(f, key);
    if (s->key) {
        return s->face;
    }
    int found = -1;
    bool emoji = is_emoji(cp);
    if (emoji) {
        for (size_t i = 0; i < f->nfaces && found < 0; ++i) {
            if (f->faces[i]->color && f->faces[i]->style == style && can_draw(f, (int)i, cp)) {
                found = (int)i;
            }
        }
        if (found < 0) {
            found = locate_fallback(f, cp, style, true);
        }
    }
    for (size_t i = 0; i < f->nfamilies && found < 0; ++i) {
        int id = family_face(f, i, style);
        if (can_draw(f, id, cp)) {
            found = id;
        }
    }
    for (size_t i = 0; i < f->nfaces && found < 0; ++i) {
        if (f->faces[i]->fallback && f->faces[i]->style == style && can_draw(f, (int)i, cp)) {
            found = (int)i;
        }
    }
    if (found < 0) {
        found = locate_fallback(f, cp, style, false);
    }
    if (found < 0 && !emoji) {
        found = locate_fallback(f, cp, style, true);
    }
    if (found < 0) {
        found = f->primary[style];
    }
    cache_put(f, key, found);
    return found;
}

/* ---- Configuration -------------------------------------------------------------- */

bool fonts_init(Fonts *f)
{
    memset(f, 0, sizeof(*f));
    if (FT_Init_FreeType(&f->lib) != 0) {
        return false;
    }
    f->buf = hb_buffer_create();
    f->ligatures = true;
    for (int s = 0; s < STYLE_COUNT; ++s) {
        f->primary[s] = -1;
    }
    cache_clear(f);
    return true;
}

static void drop_faces(Fonts *f)
{
    for (size_t i = 0; i < f->nfaces; ++i) {
        face_free(f->faces[i]);
    }
    free(f->faces);
    f->faces = NULL;
    f->nfaces = 0;
    for (size_t i = 0; i < f->nfamilies; ++i) {
        free(f->families[i].name);
    }
    free(f->families);
    f->families = NULL;
    f->nfamilies = 0;
}

void fonts_free(Fonts *f)
{
    drop_faces(f);
    free(f->cache);
    free(f->glyphs);
    free(f->run_faces);
    free(f->raster);
    if (f->buf) {
        hb_buffer_destroy(f->buf);
    }
    if (f->lib) {
        FT_Done_FreeType(f->lib);
    }
    fontlocate_shutdown();
    memset(f, 0, sizeof(*f));
}

static void add_family(Fonts *f, const char *name)
{
    for (size_t i = 0; i < f->nfamilies; ++i) {
        if (fontlocate_family_eq(f->families[i].name, name)) {
            return;
        }
    }
    f->families = xrealloc(f->families, (f->nfamilies + 1) * sizeof(Family));
    Family *fam = &f->families[f->nfamilies++];
    fam->name = xstrdup(name);
    for (int s = 0; s < STYLE_COUNT; ++s) {
        fam->faces[s] = -1;
    }
}

static int round_px(double v)
{
    return (int)lround(v);
}

static void compute_metrics(Fonts *f, int linespace)
{
    FT_Face ft = f->faces[f->primary[0]]->ft;
    double y_scale = ft->size->metrics.y_scale / 65536.0 / 64.0; /* font units to pixels */
    int asc, desc;
    if (FT_IS_SCALABLE(ft)) {
        asc = (int)ceil(ft->ascender * y_scale - 0.01);
        desc = (int)ceil(-ft->descender * y_scale - 0.01);
    } else {
        asc = (int)ceil(ft->size->metrics.ascender / 64.0);
        desc = (int)ceil(-ft->size->metrics.descender / 64.0);
    }
    asc = MAX(asc, 1);
    desc = MAX(desc, 0);

    FT_Fixed advance = 0;
    FT_UInt m = FT_Get_Char_Index(ft, 'M');
    int w = 0;
    if (m && FT_Get_Advance(ft, m, FT_LOAD_TARGET_LIGHT, &advance) == 0) {
        w = round_px(advance / 65536.0);
    }
    if (w <= 0) {
        w = round_px(ft->size->metrics.max_advance / 64.0);
    }
    f->cell_w = MAX(w, 1);
    f->cell_h = MAX(asc + desc + linespace, 1);
    f->baseline = asc + linespace / 2;

    double thickness = ft->underline_thickness * y_scale;
    double position = -ft->underline_position * y_scale;
    f->underline_h = MAX(round_px(thickness), 1);
    f->underline_y = CLAMP(round_px(position), 1, MAX(f->cell_h - f->baseline - f->underline_h, 1));
    TT_OS2 *os2 = FT_Get_Sfnt_Table(ft, FT_SFNT_OS2);
    if (os2 && os2->version != 0xFFFF && os2->yStrikeoutSize > 0) {
        f->strike_y = round_px(os2->yStrikeoutPosition * y_scale);
        f->strike_h = MAX(round_px(os2->yStrikeoutSize * y_scale), 1);
    } else {
        f->strike_y = round_px(asc * 0.3);
        f->strike_h = f->underline_h;
    }
}

bool fonts_configure(Fonts *f, const char *guifont, double pixels_per_point, int linespace,
                     char *err, size_t errlen)
{
    GuiFont g;
    guifont_parse(guifont, &g);
    double size = g.size > 0 ? g.size : DEFAULT_FONT_SIZE;
    double px = CLAMP(size * pixels_per_point, 2.0, 1000.0);

    /* Build the new set aside, so that a guifont naming nothing usable
       leaves the old one in place. */
    Fonts next = *f;
    next.faces = NULL;
    next.nfaces = 0;
    next.families = NULL;
    next.nfamilies = 0;
    next.cache = NULL;
    next.size_pt = size;
    next.px = px;
    next.force_bold = g.bold;
    next.force_italic = g.italic;
    next.missing[0] = '\0';
    cache_clear(&next);
    for (size_t i = 0; i < g.count; ++i) {
        add_family(&next, g.names[i]);
    }
    for (int s = 0; s < STYLE_COUNT; ++s) {
        next.primary[s] = -1;
    }
    /* The primary family is the first of the list that is found; the list
       is a list of fallbacks, so the ones before it are skipped quietly.
       Only when none is found are they named in a message. */
    size_t first = next.nfamilies;
    for (size_t i = 0; i < next.nfamilies; ++i) {
        if (family_face(&next, i, 0) >= 0) {
            first = i;
            break;
        }
        size_t used = strlen(next.missing);
        SDL_snprintf(next.missing + used, sizeof(next.missing) - used, "%s%s", used ? ", " : "",
                     next.families[i].name);
    }
    if (first < next.nfamilies) {
        next.missing[0] = '\0';
    } else {
        add_family(&next, fontlocate_default_family());
        first = next.nfamilies - 1;
        if (family_face(&next, first, 0) < 0) {
            first = next.nfamilies;
        }
    }
    if (first == next.nfamilies) {
        SDL_snprintf(err, errlen, "no font could be found for guifont=%s", guifont ? guifont : "");
        free(next.cache);
        for (size_t i = 0; i < next.nfaces; ++i) {
            face_free(next.faces[i]);
        }
        free(next.faces);
        for (size_t i = 0; i < next.nfamilies; ++i) {
            free(next.families[i].name);
        }
        free(next.families);
        guifont_free(&g);
        return false;
    }
    /* The first found family leads the list. */
    if (first > 0) {
        Family lead = next.families[first];
        memmove(&next.families[1], &next.families[0], first * sizeof(Family));
        next.families[0] = lead;
    }
    for (int s = 0; s < STYLE_COUNT; ++s) {
        int style = s | (g.bold ? STYLE_BOLD : 0) | (g.italic ? STYLE_ITALIC : 0);
        int id = family_face(&next, 0, style);
        if (id < 0) {
            /* No such style in the files: draw the regular one, made bold or
               slanted. */
            FontLocation loc = {next.faces[next.families[0].faces[0]]->path,
                                next.faces[next.families[0].faces[0]]->index};
            id = face_get(&next, &loc, style, false);
            next.families[0].faces[style] = id;
        }
        next.primary[s] = id >= 0 ? id : next.families[0].faces[0];
    }

    /* Swap in the new set. */
    free(f->cache);
    drop_faces(f);
    *f = next;
    compute_metrics(f, linespace);
    guifont_free(&g);
    return true;
}

void fonts_set_ligatures(Fonts *f, bool on)
{
    f->ligatures = on;
}

/* ---- Shaping ---------------------------------------------------------------------- */

static void push_glyph(Fonts *f, size_t *n, Glyph g)
{
    if (*n == f->cap_glyphs) {
        f->cap_glyphs = f->cap_glyphs ? f->cap_glyphs * 2 : 256;
        f->glyphs = xrealloc(f->glyphs, f->cap_glyphs * sizeof(Glyph));
    }
    f->glyphs[(*n)++] = g;
}

static void shape_part(Fonts *f, int face_id, const uint32_t *cps, const int *cells, size_t n,
                       size_t *count)
{
    Face *face = f->faces[face_id];
    hb_buffer_t *buf = f->buf;
    hb_buffer_clear_contents(buf);
    for (size_t i = 0; i < n; ++i) {
        hb_buffer_add(buf, cps[i], (unsigned)cells[i]);
    }
    hb_buffer_set_content_type(buf, HB_BUFFER_CONTENT_TYPE_UNICODE);
    hb_buffer_set_direction(buf, HB_DIRECTION_LTR);
    hb_buffer_guess_segment_properties(buf);
    static hb_feature_t no_ligatures[3];
    static bool made;
    if (!made) {
        hb_feature_from_string("-liga", -1, &no_ligatures[0]);
        hb_feature_from_string("-calt", -1, &no_ligatures[1]);
        hb_feature_from_string("-dlig", -1, &no_ligatures[2]);
        made = true;
    }
    hb_shape(face->hb, buf, f->ligatures ? NULL : no_ligatures, f->ligatures ? 0 : 3);
    unsigned len = 0;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf, &len);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(buf, &len);
    float scale = face->scale / 64.0f;
    int cluster = -1;
    float pen = 0;
    for (unsigned i = 0; i < len; ++i) {
        int cell = (int)info[i].cluster;
        if (cell != cluster) {
            cluster = cell;
            pen = 0;
        }
        push_glyph(f, count,
                   (Glyph){(uint32_t)face_id, info[i].codepoint, cell, pen + pos[i].x_offset * scale,
                           pos[i].y_offset * scale});
        pen += pos[i].x_advance * scale;
    }
}

size_t fonts_shape(Fonts *f, int style, const uint32_t *cps, const int *cells, size_t n,
                   const Glyph **out)
{
    style &= STYLE_COUNT - 1;
    if (n > f->cap_run_faces) {
        f->cap_run_faces = MAX(n, f->cap_run_faces * 2);
        f->run_faces = xrealloc(f->run_faces, f->cap_run_faces * sizeof(int32_t));
    }
    /* Each cell's face comes from its first code point. */
    for (size_t i = 0; i < n; ++i) {
        if (i > 0 && cells[i] == cells[i - 1]) {
            f->run_faces[i] = f->run_faces[i - 1];
        } else {
            f->run_faces[i] = face_for(f, cps[i], style);
        }
    }
    size_t count = 0;
    size_t start = 0;
    for (size_t i = 1; i <= n; ++i) {
        if (i == n || f->run_faces[i] != f->run_faces[start]) {
            shape_part(f, f->run_faces[start], cps + start, cells + start, i - start, &count);
            start = i;
        }
    }
    *out = f->glyphs;
    return count;
}

/* ---- Rasterizing ------------------------------------------------------------------ */

static unsigned char *raster_buf(Fonts *f, size_t size)
{
    if (size > f->cap_raster) {
        f->cap_raster = MAX(size, f->cap_raster * 2);
        f->raster = xrealloc(f->raster, f->cap_raster);
    }
    return f->raster;
}

bool fonts_rasterize(Fonts *f, uint32_t face_id, uint32_t glyph, Raster *out)
{
    if (face_id >= f->nfaces) {
        return false;
    }
    Face *face = f->faces[face_id];
    FT_Face ft = face->ft;
    FT_Int32 flags = FT_LOAD_TARGET_LIGHT;
    if (face->color) {
        flags |= FT_LOAD_COLOR;
    }
    if (FT_Load_Glyph(ft, glyph, flags) != 0) {
        return false;
    }
    FT_GlyphSlot slot = ft->glyph;
    if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
        if (face->synth_bold) {
            FT_GlyphSlot_Embolden(slot);
        }
        if (face->synth_italic) {
            FT_GlyphSlot_Oblique(slot);
        }
    }
    if (slot->format != FT_GLYPH_FORMAT_BITMAP && FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL) != 0) {
        return false;
    }
    FT_Bitmap *bm = &slot->bitmap;
    int w = (int)bm->width, h = (int)bm->rows;
    unsigned char *px = raster_buf(f, (size_t)MAX(w, 1) * (size_t)MAX(h, 1) * 4);
    bool color = false;
    for (int y = 0; y < h; ++y) {
        const unsigned char *row = bm->buffer + (bm->pitch >= 0 ? y * bm->pitch : (h - 1 - y) * -bm->pitch);
        unsigned char *dst = px + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; ++x) {
            unsigned char a;
            switch (bm->pixel_mode) {
            case FT_PIXEL_MODE_BGRA:
                /* Already premultiplied; just RGBA order. */
                dst[x * 4 + 0] = row[x * 4 + 2];
                dst[x * 4 + 1] = row[x * 4 + 1];
                dst[x * 4 + 2] = row[x * 4 + 0];
                dst[x * 4 + 3] = row[x * 4 + 3];
                color = true;
                continue;
            case FT_PIXEL_MODE_MONO:
                a = (row[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
                break;
            case FT_PIXEL_MODE_GRAY:
                a = bm->num_grays == 256 || bm->num_grays == 0
                        ? row[x]
                        : (unsigned char)(row[x] * 255 / (bm->num_grays - 1));
                break;
            default:
                a = 0;
                break;
            }
            dst[x * 4 + 0] = 255;
            dst[x * 4 + 1] = 255;
            dst[x * 4 + 2] = 255;
            dst[x * 4 + 3] = a;
        }
    }
    out->pixels = px;
    out->w = w;
    out->h = h;
    out->left = slot->bitmap_left;
    out->top = slot->bitmap_top;
    out->color = color;
    out->scale = face->scale;
    return true;
}
