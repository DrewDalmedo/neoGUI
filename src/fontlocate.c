#include "fontlocate.h"

#include "util.h"

#include <SDL3/SDL.h>

#include <stdlib.h>
#include <string.h>

void fontlocation_free(FontLocation *loc)
{
    free(loc->path);
    loc->path = NULL;
    loc->index = 0;
}

bool fontlocate_family_eq(const char *a, const char *b)
{
    for (;;) {
        while (*a == ' ' || *a == '-' || *a == '_') {
            ++a;
        }
        while (*b == ' ' || *b == '-' || *b == '_') {
            ++b;
        }
        if (*a == '\0' || *b == '\0') {
            return *a == *b;
        }
        if (SDL_tolower((unsigned char)*a) != SDL_tolower((unsigned char)*b)) {
            return false;
        }
        ++a;
        ++b;
    }
}

/* NEOGUI_FONT_LOCATOR=scan skips the system's lookup, to try the folder
   scan where the system has one. */
static bool use_os(void)
{
    const char *v = SDL_getenv("NEOGUI_FONT_LOCATOR");
    return !(v && strcmp(v, "scan") == 0);
}

bool fontlocate_find(FT_Library lib, const char *family, bool bold, bool italic, FontLocation *out)
{
    if (use_os() && fontlocate_os_find(family, bold, italic, out)) {
        return true;
    }
    return fontlocate_scan_find(lib, family, bold, italic, out);
}

bool fontlocate_fallback(FT_Library lib, uint32_t cp, bool bold, bool italic, bool color,
                         FontLocation *out)
{
    if (use_os() && fontlocate_os_fallback(cp, bold, italic, color, out)) {
        return true;
    }
    return fontlocate_scan_fallback(lib, cp, color, out);
}

const char *fontlocate_default_family(void)
{
#if defined(_WIN32)
    return "Consolas";
#elif defined(__APPLE__)
    return "Menlo";
#else
    return "monospace";
#endif
}

void fontlocate_shutdown(void)
{
    fontlocate_os_shutdown();
    fontlocate_scan_shutdown();
}
