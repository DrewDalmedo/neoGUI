#ifndef NEOGUI_TITLEBAR_H
#define NEOGUI_TITLEBAR_H

#include <SDL3/SDL.h>

/* Has the window's title bar follow the system's light or dark style where
   SDL does not do it itself. Call it after SDL_Init() and before the window
   is made, with no window, and again with the window on
   SDL_EVENT_SYSTEM_THEME_CHANGED. */
void titlebar_follow_system_theme(SDL_Window *window);

#endif
