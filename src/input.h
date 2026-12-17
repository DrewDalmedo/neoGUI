/* From SDL's keyboard and mouse events to what nvim_input and
   nvim_input_mouse take.

   Characters arrive as text input, which already has the keyboard layout,
   dead keys, AltGr and the input method applied. A key press is sent on its
   own only when it is not a character (Esc, arrows, F keys) or when Ctrl,
   Alt or the Command key is held with it; the text the system may also
   send for that press is then dropped. */
#ifndef NEOGUI_INPUT_H
#define NEOGUI_INPUT_H

#include "util.h"

#include <SDL3/SDL.h>

#include <stdbool.h>
#include <stddef.h>

/* Appends the key in Neovim's notation, such as "<C-a>" or "<S-Tab>", and
   returns true; returns false when the press is text and will come as a
   text input event. */
bool input_key(SDL_Keycode key, SDL_Keymod mod, Buf *out);

/* Appends text with "<" written as "<lt>", as nvim_input needs it. */
void input_text(const char *text, Buf *out);

/* The modifier prefix nvim_input_mouse takes, such as "C-S-". */
void input_mouse_modifiers(SDL_Keymod mod, char out[16]);

/* "left", "right", "middle", "x1" or "x2", or NULL. */
const char *input_mouse_button(Uint8 button);

#endif
