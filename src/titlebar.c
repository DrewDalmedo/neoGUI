/*
 * The title bar in light or dark, as the system is set.
 *
 * Under GNOME on Wayland, SDL has libdecor draw the title bar, and libdecor
 * draws it with GTK 3 when its GTK plugin is installed. GTK 3 does not follow
 * GNOME's dark style by itself. libdecor 0.2.5 tells it to when it starts,
 * but older ones, such as the 0.2.2 in Debian 13 and Ubuntu 24.04, do not, so
 * there the title bar stays light. This tells GTK, if libdecor loaded it.
 *
 * SDL does this itself on Windows, and macOS draws its own title bars.
 */
#include "titlebar.h"

#ifdef SDL_PLATFORM_LINUX
#include <dlfcn.h>

typedef void *(*GetSettings)(void);
typedef void (*SetProperties)(void *object, const char *first_name, ...);

/* Has libdecor draw the title bar again, in the new style: it does when the
   title changes. Both changes reach the compositor in the same frame. */
static void redraw(SDL_Window *window)
{
    char *title = SDL_strdup(SDL_GetWindowTitle(window));
    if (title) {
        SDL_SetWindowTitle(window, title[0] ? "" : " ");
        SDL_SetWindowTitle(window, title);
        SDL_free(title);
    }
}

void titlebar_follow_system_theme(SDL_Window *window)
{
    /* GNOME's light style is "no preference", which SDL reports as unknown.
       Until the style has been dark, that leaves GTK's own setting alone. */
    static int told = -1;
    const SDL_SystemTheme theme = SDL_GetSystemTheme();
    const int dark = theme == SDL_SYSTEM_THEME_DARK; /* a gboolean */
    if ((theme == SDL_SYSTEM_THEME_UNKNOWN && told < 0) || dark == told) {
        return;
    }

    /* Only a GTK that is loaded already: there is nothing to tell otherwise. */
    void *gtk = dlopen("libgtk-3.so.0", RTLD_LAZY | RTLD_NOLOAD);
    if (!gtk) {
        return;
    }
    void *get_settings_sym = dlsym(gtk, "gtk_settings_get_default");
    void *set_sym = dlsym(gtk, "g_object_set");
    if (get_settings_sym && set_sym) {
        GetSettings get_settings;
        SetProperties set;
        SDL_memcpy(&get_settings, &get_settings_sym, sizeof get_settings);
        SDL_memcpy(&set, &set_sym, sizeof set);
        void *settings = get_settings();
        if (settings) {
            set(settings, "gtk-application-prefer-dark-theme", dark, (const char *)NULL);
            told = dark;
            if (window) {
                redraw(window);
            }
        }
    }
    dlclose(gtk);
}
#else
void titlebar_follow_system_theme(SDL_Window *window)
{
    (void)window;
}
#endif
