/* Finding font files: a family name and style, or a font that has a given
   character. Each operating system's own lookup is tried first (fontconfig
   on Linux, DirectWrite on Windows); a scan of the usual font folders backs
   it up and is all there is on macOS for now. */
#ifndef NEOGUI_FONTLOCATE_H
#define NEOGUI_FONTLOCATE_H

#include <ft2build.h>
#include FT_FREETYPE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct FontLocation {
    char *path;
    long index; /* face index in a collection, as FT_Open_Face takes it */
} FontLocation;

void fontlocation_free(FontLocation *loc);

/* A font of the family, in the style asked for if there is one. Generic
   names such as "monospace" match whatever the system maps them to. */
bool fontlocate_find(FT_Library lib, const char *family, bool bold, bool italic, FontLocation *out);

/* A font that has a glyph for cp, as close to the style as there is. The
   caller checks the glyph is really there. */
bool fontlocate_fallback(FT_Library lib, uint32_t cp, bool bold, bool italic, bool color,
                         FontLocation *out);

/* The family to use when guifont names none that can be found. */
const char *fontlocate_default_family(void);

void fontlocate_shutdown(void);

/* ---- Implemented once per operating system ---- */
bool fontlocate_os_find(const char *family, bool bold, bool italic, FontLocation *out);
bool fontlocate_os_fallback(uint32_t cp, bool bold, bool italic, bool color, FontLocation *out);
void fontlocate_os_shutdown(void);

/* ---- The folder scan ---- */
bool fontlocate_scan_find(FT_Library lib, const char *family, bool bold, bool italic, FontLocation *out);
bool fontlocate_scan_fallback(FT_Library lib, uint32_t cp, bool color, FontLocation *out);
void fontlocate_scan_shutdown(void);

/* Opens a face from a UTF-8 path on every system. Defined in font.c. */
FT_Error font_open_face(FT_Library lib, const char *path, long index, FT_Face *out);

/* Whether two family names are the same, ignoring case, spaces, - and _. */
bool fontlocate_family_eq(const char *a, const char *b);

#endif
