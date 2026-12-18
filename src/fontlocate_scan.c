/* The folder scan: every font file under the usual font folders, read once
   with FreeType for its family and style when it is first needed. */
#include "fontlocate.h"

#include "util.h"

#include <SDL3/SDL.h>

#include <stdlib.h>
#include <string.h>

typedef struct Entry {
    char *path;
    long index;
    char *family;
    bool bold, italic;
    bool color;
} Entry;

static Entry *entries;
static size_t nentries, cap_entries;
static bool scanned;
static FT_Library scan_lib;

static bool is_font_file(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) {
        return false;
    }
    return str_ieq(dot, ".ttf") || str_ieq(dot, ".otf") || str_ieq(dot, ".ttc") ||
           str_ieq(dot, ".otc");
}

static void add_file(const char *path)
{
    FT_Face face;
    if (font_open_face(scan_lib, path, -1, &face) != 0) {
        return;
    }
    long count = face->num_faces;
    FT_Done_Face(face);
    for (long i = 0; i < count && i < 256; ++i) {
        if (font_open_face(scan_lib, path, i, &face) != 0) {
            continue;
        }
        if (face->family_name && (FT_IS_SCALABLE(face) || FT_HAS_COLOR(face))) {
            if (nentries == cap_entries) {
                cap_entries = cap_entries ? cap_entries * 2 : 256;
                entries = xrealloc(entries, cap_entries * sizeof(Entry));
            }
            entries[nentries++] = (Entry){xstrdup(path), i, xstrdup(face->family_name),
                                          (face->style_flags & FT_STYLE_FLAG_BOLD) != 0,
                                          (face->style_flags & FT_STYLE_FLAG_ITALIC) != 0,
                                          FT_HAS_COLOR(face) != 0};
        }
        FT_Done_Face(face);
    }
}

static void scan_dir(const char *dir, int depth);

static SDL_EnumerationResult SDLCALL visit(void *userdata, const char *dirname, const char *fname)
{
    int depth = *(int *)userdata;
    Buf path = {0};
    buf_append_str(&path, dirname);
    if (path.len && path.data[path.len - 1] != '/' && path.data[path.len - 1] != '\\') {
        buf_append_char(&path, '/');
    }
    buf_append_str(&path, fname);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(buf_cstr(&path), &info)) {
        if (info.type == SDL_PATHTYPE_DIRECTORY && depth < 6 && fname[0] != '.') {
            scan_dir(path.data, depth + 1);
        } else if (info.type == SDL_PATHTYPE_FILE && is_font_file(fname)) {
            add_file(path.data);
        }
    }
    buf_free(&path);
    return SDL_ENUM_CONTINUE;
}

static void scan_dir(const char *dir, int depth)
{
    SDL_EnumerateDirectory(dir, visit, &depth);
}

#ifndef _WIN32
static void scan_home(const char *rel)
{
    const char *home = SDL_getenv("HOME");
    if (!home) {
        return;
    }
    Buf p = {0};
    buf_append_str(&p, home);
    buf_append_str(&p, rel);
    scan_dir(buf_cstr(&p), 0);
    buf_free(&p);
}
#endif

static void scan_all(FT_Library lib)
{
    if (scanned) {
        return;
    }
    scanned = true;
    scan_lib = lib;
    Uint64 start = SDL_GetTicks();
#if defined(_WIN32)
    const char *windir = SDL_getenv("WINDIR");
    Buf p = {0};
    buf_append_str(&p, windir ? windir : "C:\\Windows");
    buf_append_str(&p, "\\Fonts");
    scan_dir(buf_cstr(&p), 0);
    buf_clear(&p);
    const char *local = SDL_getenv("LOCALAPPDATA");
    if (local) {
        buf_append_str(&p, local);
        buf_append_str(&p, "\\Microsoft\\Windows\\Fonts");
        scan_dir(buf_cstr(&p), 0);
    }
    buf_free(&p);
#elif defined(__APPLE__)
    scan_home("/Library/Fonts");
    scan_dir("/Library/Fonts", 0);
    scan_dir("/System/Library/Fonts", 0);
    scan_dir("/Network/Library/Fonts", 0);
#else
    const char *data = SDL_getenv("XDG_DATA_HOME");
    if (data) {
        Buf p = {0};
        buf_append_str(&p, data);
        buf_append_str(&p, "/fonts");
        scan_dir(buf_cstr(&p), 0);
        buf_free(&p);
    } else {
        scan_home("/.local/share/fonts");
    }
    scan_home("/.fonts");
    scan_dir("/usr/local/share/fonts", 0);
    scan_dir("/usr/share/fonts", 0);
#endif
    SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "font scan: %" SDL_PRIu64 " faces in %" SDL_PRIu64 " ms",
                 (Uint64)nentries, SDL_GetTicks() - start);
}

static const char *const generic_mono[] = {
    "Cascadia Mono", "Consolas",        "Menlo",       "SF Mono",
    "DejaVu Sans Mono", "Liberation Mono", "Noto Sans Mono", "Ubuntu Mono",
    "Courier New",
};

static bool is_generic(const char *family)
{
    return str_ieq(family, "monospace") || str_ieq(family, "mono") || str_ieq(family, "sans-serif") ||
           str_ieq(family, "sans") || str_ieq(family, "serif");
}

static bool find_family(const char *family, bool bold, bool italic, FontLocation *out)
{
    const Entry *regular = NULL;
    const Entry *best = NULL;
    for (size_t i = 0; i < nentries; ++i) {
        const Entry *e = &entries[i];
        if (!fontlocate_family_eq(e->family, family)) {
            continue;
        }
        if (e->bold == bold && e->italic == italic) {
            best = e;
            break;
        }
        if (!e->bold && !e->italic && !regular) {
            regular = e;
        }
    }
    if (!best) {
        best = regular;
    }
    if (!best) {
        return false;
    }
    out->path = xstrdup(best->path);
    out->index = best->index;
    return true;
}

bool fontlocate_scan_find(FT_Library lib, const char *family, bool bold, bool italic, FontLocation *out)
{
    scan_all(lib);
    if (is_generic(family)) {
        for (size_t i = 0; i < ARRAY_LEN(generic_mono); ++i) {
            if (find_family(generic_mono[i], bold, italic, out)) {
                return true;
            }
        }
        return false;
    }
    return find_family(family, bold, italic, out);
}

static const char *const fallback_first[] = {
    "Apple Color Emoji", "Segoe UI Emoji", "Noto Color Emoji", "Apple Symbols",
    "Segoe UI Symbol",   "Noto Sans Symbols", "Noto Sans Symbols 2", "DejaVu Sans",
    "PingFang SC",       "Hiragino Sans", "Microsoft YaHei", "Noto Sans CJK SC",
    "Arial Unicode MS",
};

static bool has_char(const Entry *e, uint32_t cp)
{
    FT_Face face;
    if (font_open_face(scan_lib, e->path, e->index, &face) != 0) {
        return false;
    }
    bool has = FT_Get_Char_Index(face, cp) != 0;
    FT_Done_Face(face);
    return has;
}

/* A colour font when color is set, otherwise one with plain glyphs. */
bool fontlocate_scan_fallback(FT_Library lib, uint32_t cp, bool color, FontLocation *out)
{
    scan_all(lib);
    for (size_t f = 0; f < ARRAY_LEN(fallback_first); ++f) {
        for (size_t i = 0; i < nentries; ++i) {
            const Entry *e = &entries[i];
            if (!e->bold && !e->italic && e->color == color &&
                fontlocate_family_eq(e->family, fallback_first[f]) && has_char(e, cp)) {
                out->path = xstrdup(e->path);
                out->index = e->index;
                return true;
            }
        }
    }
    for (size_t i = 0; i < nentries; ++i) {
        const Entry *e = &entries[i];
        if (!e->bold && !e->italic && e->color == color && has_char(e, cp)) {
            out->path = xstrdup(e->path);
            out->index = e->index;
            return true;
        }
    }
    return false;
}

void fontlocate_scan_shutdown(void)
{
    for (size_t i = 0; i < nentries; ++i) {
        free(entries[i].path);
        free(entries[i].family);
    }
    free(entries);
    entries = NULL;
    nentries = cap_entries = 0;
    scanned = false;
}
