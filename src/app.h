/* The program: one window on one Neovim. */
#ifndef NEOGUI_APP_H
#define NEOGUI_APP_H

#include <stdbool.h>

typedef struct Options {
    const char *nvim;   /* the program to start; "nvim" when NULL */
    const char *server; /* attach to this address instead of starting one */
    const char **nvim_args;
    int nvim_argc;
    int cols, rows; /* the window's first size, in cells */
    bool stats;
    bool log_events;
    bool vsync;
} Options;

/* Runs until Neovim exits or the window is closed. Returns the exit status
   for the process: Neovim's own when it was started here. */
int app_run(const Options *options);

#endif
