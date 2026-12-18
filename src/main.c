/* neoGUI: a Neovim GUI. */
#include "app.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef SADL_APP_VERSION
#define SADL_APP_VERSION NEOGUI_VERSION
#endif
#ifndef SADL_APP_ID
#define SADL_APP_ID NEOGUI_APP_ID
#endif

static const char usage[] =
    "Usage: neogui [options] [--] [nvim arguments]\n"
    "\n"
    "Options:\n"
    "  --nvim PATH         the Neovim to start (also $NEOGUI_NVIM; default: nvim)\n"
    "  --server ADDRESS    attach to a running Neovim (a socket path, a named pipe\n"
    "                      or host:port) instead of starting one\n"
    "  --geometry COLSxROWS\n"
    "                      the window's first size in cells (default 100x30)\n"
    "  --vsync             wait for the display when showing a frame\n"
    "  --stats             log how long frames take\n"
    "  --log-events        log the redraw events Neovim sends\n"
    "  -h, --help          show this and exit\n"
    "  -v, --version       show the version and exit\n"
    "\n"
    "Every other argument, and everything after --, goes to Neovim.\n"
    "\n"
    "In Neovim:\n"
    "  set guifont=Name:h12        the font, with fallbacks: Name One,Name Two:h12\n"
    "  let g:neogui_scale = 1.25   scale on top of the display's\n"
    "  let g:neogui_ligatures = v:false\n";

static void print_out(const char *s)
{
    /* SDL_Log goes to stderr; usage and version belong on stdout. */
    fputs(s, stdout);
    fflush(stdout);
}

static bool parse_geometry(const char *s, int *cols, int *rows)
{
    int c = 0, r = 0;
    char extra;
    if (SDL_sscanf(s, "%dx%d%c", &c, &r, &extra) != 2 || c < 1 || r < 1 || c > 1000 || r > 1000) {
        return false;
    }
    *cols = c;
    *rows = r;
    return true;
}

int main(int argc, char *argv[])
{
    Options opt;
    SDL_zero(opt);
    opt.cols = 100;
    opt.rows = 30;
    opt.nvim_args = SDL_calloc((size_t)argc + 1, sizeof(char *));
    if (!opt.nvim_args) {
        return 1;
    }

    bool rest = false;
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (rest) {
            opt.nvim_args[opt.nvim_argc++] = a;
            continue;
        }
        bool has_value = i + 1 < argc;
        if (strcmp(a, "--") == 0) {
            rest = true;
        } else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            print_out(usage);
            SDL_free(opt.nvim_args);
            return 0;
        } else if (strcmp(a, "-v") == 0 || strcmp(a, "--version") == 0) {
            print_out("neoGUI " SADL_APP_VERSION "\n");
            SDL_free(opt.nvim_args);
            return 0;
        } else if (strcmp(a, "--nvim") == 0 && has_value) {
            opt.nvim = argv[++i];
        } else if (strcmp(a, "--server") == 0 && has_value) {
            opt.server = argv[++i];
        } else if (strcmp(a, "--geometry") == 0 && has_value) {
            if (!parse_geometry(argv[++i], &opt.cols, &opt.rows)) {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "--geometry takes COLSxROWS, such as 120x40");
                SDL_free(opt.nvim_args);
                return 2;
            }
        } else if (strcmp(a, "--stats") == 0) {
            opt.stats = true;
        } else if (strcmp(a, "--log-events") == 0) {
            opt.log_events = true;
        } else if (strcmp(a, "--vsync") == 0) {
            opt.vsync = true;
        } else if (strcmp(a, "--nvim") == 0 || strcmp(a, "--server") == 0 ||
                   strcmp(a, "--geometry") == 0) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s needs a value", a);
            SDL_free(opt.nvim_args);
            return 2;
        } else {
            opt.nvim_args[opt.nvim_argc++] = a;
        }
    }
    if (opt.server && opt.nvim_argc > 0) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "with --server, Neovim arguments are ignored");
    }

    SDL_SetAppMetadata("neoGUI", SADL_APP_VERSION, SADL_APP_ID);
    /* Closing the window asks Neovim to quit, which may ask about unsaved
       changes; the program ends when Neovim does. */
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "could not start SDL: %s", SDL_GetError());
        SDL_free(opt.nvim_args);
        return 1;
    }
    int status = app_run(&opt);
    SDL_Quit();
    SDL_free(opt.nvim_args);
    return status;
}
