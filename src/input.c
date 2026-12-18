#include "input.h"

#include <string.h>

static const struct {
    SDL_Keycode key;
    const char *name;
} special_keys[] = {
    {SDLK_ESCAPE, "Esc"},
    {SDLK_RETURN, "CR"},
    {SDLK_RETURN2, "CR"},
    {SDLK_TAB, "Tab"},
    {SDLK_BACKSPACE, "BS"},
    {SDLK_DELETE, "Del"},
    {SDLK_INSERT, "Insert"},
    {SDLK_HOME, "Home"},
    {SDLK_END, "End"},
    {SDLK_PAGEUP, "PageUp"},
    {SDLK_PAGEDOWN, "PageDown"},
    {SDLK_UP, "Up"},
    {SDLK_DOWN, "Down"},
    {SDLK_LEFT, "Left"},
    {SDLK_RIGHT, "Right"},
    {SDLK_F1, "F1"},
    {SDLK_F2, "F2"},
    {SDLK_F3, "F3"},
    {SDLK_F4, "F4"},
    {SDLK_F5, "F5"},
    {SDLK_F6, "F6"},
    {SDLK_F7, "F7"},
    {SDLK_F8, "F8"},
    {SDLK_F9, "F9"},
    {SDLK_F10, "F10"},
    {SDLK_F11, "F11"},
    {SDLK_F12, "F12"},
    {SDLK_F13, "F13"},
    {SDLK_F14, "F14"},
    {SDLK_F15, "F15"},
    {SDLK_F16, "F16"},
    {SDLK_F17, "F17"},
    {SDLK_F18, "F18"},
    {SDLK_F19, "F19"},
    {SDLK_F20, "F20"},
    {SDLK_F21, "F21"},
    {SDLK_F22, "F22"},
    {SDLK_F23, "F23"},
    {SDLK_F24, "F24"},
    {SDLK_KP_ENTER, "kEnter"},
    {SDLK_HELP, "Help"},
    {SDLK_UNDO, "Undo"},
};

/* Keypad keys: text when typed alone, by their own names with a modifier. */
static const struct {
    SDL_Keycode key;
    const char *name;
} keypad_keys[] = {
    {SDLK_KP_0, "k0"},        {SDLK_KP_1, "k1"},       {SDLK_KP_2, "k2"},      {SDLK_KP_3, "k3"},
    {SDLK_KP_4, "k4"},        {SDLK_KP_5, "k5"},       {SDLK_KP_6, "k6"},      {SDLK_KP_7, "k7"},
    {SDLK_KP_8, "k8"},        {SDLK_KP_9, "k9"},       {SDLK_KP_PLUS, "kPlus"}, {SDLK_KP_MINUS, "kMinus"},
    {SDLK_KP_MULTIPLY, "kMultiply"}, {SDLK_KP_DIVIDE, "kDivide"}, {SDLK_KP_PERIOD, "kPoint"},
    {SDLK_KP_EQUALS, "kEqual"},
};

static void append_mods(SDL_Keymod mod, bool shift, Buf *out)
{
    if (mod & SDL_KMOD_CTRL) {
        buf_append_str(out, "C-");
    }
    if (mod & SDL_KMOD_ALT) {
        buf_append_str(out, "M-");
    }
    if (mod & SDL_KMOD_GUI) {
        buf_append_str(out, "D-");
    }
    if (shift && (mod & SDL_KMOD_SHIFT)) {
        buf_append_str(out, "S-");
    }
}

/* AltGr types characters. Windows reports it as left Ctrl with right Alt;
   other systems report it as the mode key. */
static bool is_altgr(SDL_Keymod mod)
{
    if (mod & SDL_KMOD_MODE) {
        return true;
    }
#ifdef _WIN32
    return (mod & SDL_KMOD_RALT) && (mod & SDL_KMOD_LCTRL);
#else
    return false;
#endif
}

static const char *char_name(SDL_Keycode key)
{
    switch (key) {
    case '<':
        return "lt";
    case '\\':
        return "Bslash";
    case '|':
        return "Bar";
    case ' ':
        return "Space";
    default:
        return NULL;
    }
}

bool input_key(SDL_Keycode key, SDL_Keymod mod, Buf *out)
{
    for (size_t i = 0; i < ARRAY_LEN(special_keys); ++i) {
        if (special_keys[i].key == key) {
            buf_append_char(out, '<');
            append_mods(mod, true, out);
            buf_append_str(out, special_keys[i].name);
            buf_append_char(out, '>');
            return true;
        }
    }

    SDL_Keymod held = mod;
    if (is_altgr(mod)) {
        held &= ~(SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_MODE);
    }
#ifdef __APPLE__
    /* Option types characters on a Mac, as in every other app there. */
    held &= ~SDL_KMOD_ALT;
#endif
    bool chord = (held & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) != 0;

    for (size_t i = 0; i < ARRAY_LEN(keypad_keys); ++i) {
        if (keypad_keys[i].key == key) {
            if (!chord) {
                return false;
            }
            buf_append_char(out, '<');
            append_mods(held, true, out);
            buf_append_str(out, keypad_keys[i].name);
            buf_append_char(out, '>');
            return true;
        }
    }

    if (!chord || key == SDLK_UNKNOWN || (key & SDLK_SCANCODE_MASK)) {
        return false; /* text, or a key with nothing to send */
    }
    /* SDL's keycode is the character of the key without Shift, in the
       current layout. */
    if (key < 0x20 || key == 0x7f || key > 0x10FFFF) {
        return false;
    }
    buf_append_char(out, '<');
    append_mods(held, true, out);
    const char *name = char_name(key);
    if (name) {
        buf_append_str(out, name);
    } else {
        char utf8[4];
        buf_append(out, utf8, utf8_encode(key, utf8));
    }
    buf_append_char(out, '>');
    return true;
}

void input_text(const char *text, Buf *out)
{
    for (const char *p = text; *p; ++p) {
        if (*p == '<') {
            buf_append_str(out, "<lt>");
        } else {
            buf_append_char(out, *p);
        }
    }
}

void input_mouse_modifiers(SDL_Keymod mod, char out[16])
{
    out[0] = '\0';
    if (mod & SDL_KMOD_CTRL) {
        strcat(out, "C-");
    }
    if (mod & SDL_KMOD_ALT) {
        strcat(out, "A-");
    }
    if (mod & SDL_KMOD_GUI) {
        strcat(out, "D-");
    }
    if (mod & SDL_KMOD_SHIFT) {
        strcat(out, "S-");
    }
}

const char *input_mouse_button(Uint8 button)
{
    switch (button) {
    case SDL_BUTTON_LEFT:
        return "left";
    case SDL_BUTTON_RIGHT:
        return "right";
    case SDL_BUTTON_MIDDLE:
        return "middle";
    case SDL_BUTTON_X1:
        return "x1";
    case SDL_BUTTON_X2:
        return "x2";
    default:
        return NULL;
    }
}
