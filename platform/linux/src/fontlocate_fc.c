/* Font lookup through fontconfig, which every Linux desktop has. It is
   loaded while the program runs, as SDL loads X11 and Wayland, so the
   program does not need it to start and is built without its headers. */
#include "fontlocate.h"

#include "util.h"

#include <SDL3/SDL.h>

#include <string.h>

typedef struct FcPattern FcPattern;
typedef struct FcCharSet FcCharSet;
typedef struct FcConfig FcConfig;
typedef struct FcFontSet {
    int nfont;
    int sfont;
    FcPattern **fonts;
} FcFontSet;
typedef unsigned char FcChar8;
typedef int FcBool;
typedef enum { FcResultMatch, FcResultNoMatch, FcResultTypeMismatch, FcResultNoId, FcResultOutOfMemory } FcResult;
typedef enum { FcMatchPattern, FcMatchFont, FcMatchScan } FcMatchKind;

#define FC_WEIGHT_REGULAR 80
#define FC_WEIGHT_BOLD 200
#define FC_SLANT_ROMAN 0
#define FC_SLANT_ITALIC 100

static struct {
    SDL_SharedObject *lib;
    bool tried;
    FcBool (*Init)(void);
    FcPattern *(*PatternCreate)(void);
    void (*PatternDestroy)(FcPattern *);
    FcBool (*PatternAddString)(FcPattern *, const char *, const FcChar8 *);
    FcBool (*PatternAddInteger)(FcPattern *, const char *, int);
    FcBool (*PatternAddBool)(FcPattern *, const char *, FcBool);
    FcBool (*PatternAddCharSet)(FcPattern *, const char *, const FcCharSet *);
    FcResult (*PatternGetString)(const FcPattern *, const char *, int, FcChar8 **);
    FcResult (*PatternGetInteger)(const FcPattern *, const char *, int, int *);
    FcResult (*PatternGetCharSet)(const FcPattern *, const char *, int, FcCharSet **);
    FcResult (*PatternGetBool)(const FcPattern *, const char *, int, FcBool *);
    FcBool (*ConfigSubstitute)(FcConfig *, FcPattern *, FcMatchKind);
    void (*DefaultSubstitute)(FcPattern *);
    FcPattern *(*FontMatch)(FcConfig *, FcPattern *, FcResult *);
    FcFontSet *(*FontSort)(FcConfig *, FcPattern *, FcBool, FcCharSet **, FcResult *);
    void (*FontSetDestroy)(FcFontSet *);
    FcCharSet *(*CharSetCreate)(void);
    FcBool (*CharSetAddChar)(FcCharSet *, unsigned int);
    FcBool (*CharSetHasChar)(const FcCharSet *, unsigned int);
    void (*CharSetDestroy)(FcCharSet *);
} fc;

static bool load(void)
{
    if (fc.tried) {
        return fc.lib != NULL;
    }
    fc.tried = true;
    fc.lib = SDL_LoadObject("libfontconfig.so.1");
    if (!fc.lib) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "fontconfig is not available: %s", SDL_GetError());
        return false;
    }
    /* A function pointer converts to another through memcpy; a cast of
       the field's address would break strict aliasing. */
#define LOAD(field, name)                                                        \
    do {                                                                         \
        SDL_FunctionPointer fn_ = SDL_LoadFunction(fc.lib, name);                \
        if (!fn_) {                                                              \
            goto fail;                                                           \
        }                                                                        \
        SDL_memcpy(&fc.field, &fn_, sizeof(fn_));                                \
    } while (0)
    LOAD(Init, "FcInit");
    LOAD(PatternCreate, "FcPatternCreate");
    LOAD(PatternDestroy, "FcPatternDestroy");
    LOAD(PatternAddString, "FcPatternAddString");
    LOAD(PatternAddInteger, "FcPatternAddInteger");
    LOAD(PatternAddBool, "FcPatternAddBool");
    LOAD(PatternAddCharSet, "FcPatternAddCharSet");
    LOAD(PatternGetString, "FcPatternGetString");
    LOAD(PatternGetInteger, "FcPatternGetInteger");
    LOAD(PatternGetCharSet, "FcPatternGetCharSet");
    LOAD(PatternGetBool, "FcPatternGetBool");
    LOAD(ConfigSubstitute, "FcConfigSubstitute");
    LOAD(DefaultSubstitute, "FcDefaultSubstitute");
    LOAD(FontMatch, "FcFontMatch");
    LOAD(FontSort, "FcFontSort");
    LOAD(FontSetDestroy, "FcFontSetDestroy");
    LOAD(CharSetCreate, "FcCharSetCreate");
    LOAD(CharSetAddChar, "FcCharSetAddChar");
    LOAD(CharSetHasChar, "FcCharSetHasChar");
    LOAD(CharSetDestroy, "FcCharSetDestroy");
#undef LOAD
    if (!fc.Init()) {
        goto fail;
    }
    return true;
fail:
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "fontconfig could not be used");
    SDL_UnloadObject(fc.lib);
    fc.lib = NULL;
    return false;
}

static bool is_generic(const char *family)
{
    static const char *const names[] = {"monospace", "mono", "sans-serif", "sans", "serif",
                                        "emoji", "system-ui"};
    for (size_t i = 0; i < ARRAY_LEN(names); ++i) {
        if (str_ieq(family, names[i])) {
            return true;
        }
    }
    return false;
}

static void add_style(FcPattern *p, bool bold, bool italic)
{
    fc.PatternAddInteger(p, "weight", bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
    fc.PatternAddInteger(p, "slant", italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
}

static bool take_location(FcPattern *match, FontLocation *out)
{
    FcChar8 *file = NULL;
    int index = 0;
    if (fc.PatternGetString(match, "file", 0, &file) != FcResultMatch || !file) {
        return false;
    }
    fc.PatternGetInteger(match, "index", 0, &index);
    out->path = xstrdup((const char *)file);
    out->index = index;
    return true;
}

bool fontlocate_os_find(const char *family, bool bold, bool italic, FontLocation *out)
{
    if (!load()) {
        return false;
    }
    FcPattern *p = fc.PatternCreate();
    fc.PatternAddString(p, "family", (const FcChar8 *)family);
    add_style(p, bold, italic);
    fc.ConfigSubstitute(NULL, p, FcMatchPattern);
    fc.DefaultSubstitute(p);
    FcResult result = FcResultNoMatch;
    FcPattern *match = fc.FontMatch(NULL, p, &result);
    fc.PatternDestroy(p);
    if (!match) {
        return false;
    }
    /* fontconfig always answers with something. Unless the name was a
       generic one, only a font of that family will do. */
    bool ok = is_generic(family);
    for (int i = 0; !ok; ++i) {
        FcChar8 *name = NULL;
        if (fc.PatternGetString(match, "family", i, &name) != FcResultMatch) {
            break;
        }
        ok = fontlocate_family_eq((const char *)name, family);
    }
    ok = ok && take_location(match, out);
    fc.PatternDestroy(match);
    return ok;
}

/* The fonts fontconfig ranks for the character, and the first that has it
   and is of the kind asked for: a colour font for color (family "emoji"
   asks for the emoji font the system prefers), otherwise a scalable one
   with plain glyphs, monospaced where it can. */
bool fontlocate_os_fallback(uint32_t cp, bool bold, bool italic, bool color, FontLocation *out)
{
    if (!load()) {
        return false;
    }
    FcPattern *p = fc.PatternCreate();
    FcCharSet *cs = fc.CharSetCreate();
    fc.CharSetAddChar(cs, cp);
    fc.PatternAddCharSet(p, "charset", cs);
    fc.PatternAddString(p, "family", (const FcChar8 *)(color ? "emoji" : "monospace"));
    fc.PatternAddBool(p, "color", color);
    if (!color) {
        fc.PatternAddBool(p, "scalable", 1);
    }
    add_style(p, bold, italic);
    fc.ConfigSubstitute(NULL, p, FcMatchPattern);
    fc.DefaultSubstitute(p);
    FcResult result = FcResultNoMatch;
    /* Not trimmed: a font that adds nothing to the ones before it may
       still be the first of the kind asked for. */
    FcFontSet *set = fc.FontSort(NULL, p, 0, NULL, &result);
    fc.PatternDestroy(p);
    fc.CharSetDestroy(cs);
    if (!set) {
        return false;
    }
    bool ok = false;
    for (int i = 0; i < set->nfont && !ok; ++i) {
        FcPattern *font = set->fonts[i];
        FcBool is_color = 0, scalable = 0;
        fc.PatternGetBool(font, "color", 0, &is_color);
        fc.PatternGetBool(font, "scalable", 0, &scalable);
        if ((is_color != 0) != color || (!color && !scalable)) {
            continue;
        }
        FcCharSet *has = NULL;
        if (fc.PatternGetCharSet(font, "charset", 0, &has) == FcResultMatch && has &&
            fc.CharSetHasChar(has, cp)) {
            ok = take_location(font, out);
        }
    }
    fc.FontSetDestroy(set);
    return ok;
}

void fontlocate_os_shutdown(void)
{
    /* fontconfig stays loaded: FcFini at exit is known to crash with some
       configurations, and the system frees everything anyway. */
}
