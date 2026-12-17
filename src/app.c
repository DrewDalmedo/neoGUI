#include "app.h"

#include "font.h"
#include "input.h"
#include "msg.h"
#include "render.h"
#include "nvrpc.h"
#include "titlebar.h"
#include "transport.h"
#include "ui.h"
#include "util.h"

#include <SDL3/SDL.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef SADL_APP_VERSION
#define SADL_APP_VERSION NEOGUI_VERSION
#endif

/* The oldest Neovim this works with. */
#define MIN_NVIM "nvim-0.10"
#define MIN_NVIM_TEXT "0.10"

typedef struct App {
    const Options *opt;
    SDL_Window *window;
    Render render;
    Ui ui;
    Fonts fonts;
    Rpc *rpc;
    Uint32 wake_event;

    bool running;
    bool attached;
    bool failed;
    int exit_status;

    double user_scale;
    double display_scale;
    int requested_cols, requested_rows;

    bool focused;
    bool suppress_text;
    bool mouse_hidden;
    Uint8 mouse_button;
    int mouse_row, mouse_col;
    float wheel_x, wheel_y;

    bool cursor_on;
    Uint64 blink_deadline; /* ms, 0 when the cursor is not blinking */

    char *preedit;
    int preedit_cursor;

    Uint64 input_ns; /* when the first input since the last frame was sent */
} App;

/* ---- Talking to Neovim ----------------------------------------------------------- */

static void send_input(App *app, const char *keys, size_t len)
{
    if (!app->attached || len == 0) {
        return;
    }
    mpack_writer_t *w = rpc_notify(app->rpc, "nvim_input", 1);
    mpack_write_str(w, keys, (uint32_t)len);
    rpc_send(app->rpc);
    if (app->opt->stats && app->input_ns == 0) {
        app->input_ns = SDL_GetTicksNS();
    }
}

static void echo_error(App *app, const char *text)
{
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", text);
    if (!app->attached) {
        return;
    }
    mpack_writer_t *w = rpc_notify(app->rpc, "nvim_echo", 3);
    mpack_start_array(w, 1);
    mpack_start_array(w, 2);
    mpack_write_cstr(w, text);
    mpack_write_cstr(w, "ErrorMsg");
    mpack_finish_array(w);
    mpack_finish_array(w);
    mpack_write_bool(w, true);
    mpack_start_map(w, 0);
    mpack_finish_map(w);
    rpc_send(app->rpc);
}

static void fatal(App *app, const char *text)
{
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", text);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "neoGUI", text, app->window);
    app->failed = true;
    app->running = false;
}

static void error_text(mpack_node_t error, char *out, size_t len)
{
    /* Neovim's errors are [type, message]. */
    const char *s;
    size_t n;
    if (msg_len(error) >= 2 && msg_str(msg_at(error, 1), &s, &n)) {
        SDL_snprintf(out, len, "%.*s", (int)n, s);
    } else if (msg_str(error, &s, &n)) {
        SDL_snprintf(out, len, "%.*s", (int)n, s);
    } else {
        SDL_snprintf(out, len, "unknown error");
    }
}

static void on_version(void *ctx, mpack_node_t error, mpack_node_t result, void *userdata)
{
    (void)userdata;
    App *app = ctx;
    int64_t has = 0;
    if (!msg_is_nil(error) || !msg_int(result, &has) || has == 0) {
        fatal(app, "neoGUI needs Neovim " MIN_NVIM_TEXT " or newer.");
    }
}

static void on_request_error(void *ctx, mpack_node_t error, mpack_node_t result, void *userdata)
{
    (void)result;
    App *app = ctx;
    if (msg_is_nil(error)) {
        return;
    }
    char text[512];
    error_text(error, text, sizeof(text));
    if (userdata) {
        char msg[700];
        SDL_snprintf(msg, sizeof(msg), "%s: %s", (const char *)userdata, text);
        fatal(app, msg);
    } else {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Neovim: %s", text);
    }
}

/* Runs before startup files are read, with this client's channel id as
   its argument: settings the user sets in vim.g reach the GUI through a
   watcher on g:, from then on and at once. A watcher left by an earlier
   attach (--server) is replaced, not added to. */
static const char setup_lua[] =
    "local chan = ...\n"
    "vim.g.neogui = chan\n"
    "vim.cmd([[\n"
    "function! NeoguiVarChanged(dict, key, change) abort\n"
    "  call rpcnotify(g:neogui, 'neogui_var', a:key, get(a:change, 'new', v:null))\n"
    "endfunction\n"
    "silent! call dictwatcherdel(g:, 'neogui_*', 'NeoguiVarChanged')\n"
    "call dictwatcheradd(g:, 'neogui_*', 'NeoguiVarChanged')\n"
    "]])\n"
    "for _, name in ipairs({'neogui_scale', 'neogui_ligatures'}) do\n"
    "  if vim.g[name] ~= nil then vim.rpcnotify(chan, 'neogui_var', name, vim.g[name]) end\n"
    "end\n";

static void write_version(mpack_writer_t *w)
{
    int major = 0, minor = 0, patch = 0;
    SDL_sscanf(SADL_APP_VERSION, "%d.%d.%d", &major, &minor, &patch);
    mpack_start_map(w, 3);
    mpack_write_cstr(w, "major");
    mpack_write_int(w, major);
    mpack_write_cstr(w, "minor");
    mpack_write_int(w, minor);
    mpack_write_cstr(w, "patch");
    mpack_write_int(w, patch);
    mpack_finish_map(w);
}

static void send_attach(App *app)
{
    mpack_writer_t *w = rpc_request(app->rpc, "nvim_ui_attach", 3, on_request_error,
                                    "could not attach to Neovim");
    mpack_write_int(w, app->ui.cols);
    mpack_write_int(w, app->ui.rows);
    mpack_start_map(w, 2);
    mpack_write_cstr(w, "rgb");
    mpack_write_bool(w, true);
    mpack_write_cstr(w, "ext_linegrid");
    mpack_write_bool(w, true);
    mpack_finish_map(w);
    rpc_send(app->rpc);

    app->attached = true;
    app->requested_cols = app->ui.cols;
    app->requested_rows = app->ui.rows;
}

/* The answer to nvim_get_chan_info(0): this client's channel. Lua run by
   nvim_exec_lua cannot ask for it itself. */
static void on_chan_info(void *ctx, mpack_node_t error, mpack_node_t result, void *userdata)
{
    (void)userdata;
    App *app = ctx;
    if (!app->running) {
        return;
    }
    int64_t chan = 0;
    mpack_node_t id;
    if (!msg_is_nil(error) || !msg_map_get(result, "id", &id) || !msg_int(id, &chan)) {
        fatal(app, "Neovim did not say which channel neoGUI is on.");
        return;
    }
    mpack_writer_t *w = rpc_request(app->rpc, "nvim_exec_lua", 2, on_request_error, NULL);
    mpack_write_cstr(w, setup_lua);
    mpack_start_array(w, 1);
    mpack_write_int(w, chan);
    mpack_finish_array(w);
    rpc_send(app->rpc);

    send_attach(app);
}

static void start_session(App *app)
{
    Rpc *rpc = app->rpc;
    mpack_writer_t *w = rpc_request(rpc, "nvim_call_function", 2, on_version, NULL);
    mpack_write_cstr(w, "has");
    mpack_start_array(w, 1);
    mpack_write_cstr(w, MIN_NVIM);
    mpack_finish_array(w);
    rpc_send(rpc);

    w = rpc_notify(rpc, "nvim_set_client_info", 5);
    mpack_write_cstr(w, "neogui");
    write_version(w);
    mpack_write_cstr(w, "ui");
    mpack_start_map(w, 0);
    mpack_finish_map(w);
    mpack_start_map(w, 1);
    mpack_write_cstr(w, "website");
    mpack_write_cstr(w, "https://github.com/DrewDalmedo/neoGUI");
    mpack_finish_map(w);
    rpc_send(rpc);

    /* Attaching waits for the channel id; Neovim answers in order, so the
       version check is settled first. */
    w = rpc_request(rpc, "nvim_get_chan_info", 1, on_chan_info, NULL);
    mpack_write_int(w, 0);
    rpc_send(rpc);
}

/* ---- Size and fonts ---------------------------------------------------------------- */

static double pixels_per_point(const App *app)
{
#ifdef __APPLE__
    const double base_dpi = 72.0; /* a point is a logical pixel on a Mac */
#else
    const double base_dpi = 96.0;
#endif
    return base_dpi / 72.0 * app->display_scale * app->user_scale;
}

static void grid_size_for_window(const App *app, int *cols, int *rows)
{
    *cols = MAX(app->render.width / MAX(app->fonts.cell_w, 1), 1);
    *rows = MAX(app->render.height / MAX(app->fonts.cell_h, 1), 1);
}

/* Asks Neovim for the grid that fits the window. Neovim answers with
   grid_resize and a redraw. */
static void fit_grid(App *app)
{
    int cols, rows;
    grid_size_for_window(app, &cols, &rows);
    if (!app->attached) {
        ui_resize(&app->ui, cols, rows);
        return;
    }
    if (cols == app->requested_cols && rows == app->requested_rows) {
        return;
    }
    app->requested_cols = cols;
    app->requested_rows = rows;
    mpack_writer_t *w = rpc_notify(app->rpc, "nvim_ui_try_resize", 2);
    mpack_write_int(w, cols);
    mpack_write_int(w, rows);
    rpc_send(app->rpc);
}

static void update_text_input_area(App *app)
{
    float density = SDL_GetWindowPixelDensity(app->window);
    if (density <= 0) {
        density = 1;
    }
    SDL_Rect rect = {(int)(app->ui.cursor_col * app->fonts.cell_w / density),
                     (int)(app->ui.cursor_row * app->fonts.cell_h / density),
                     (int)(app->fonts.cell_w / density), (int)(app->fonts.cell_h / density)};
    SDL_SetTextInputArea(app->window, &rect, 0);
}

static bool load_fonts(App *app)
{
    char err[512];
    if (!fonts_configure(&app->fonts, app->ui.guifont, pixels_per_point(app), app->ui.linespace, err,
                         sizeof(err))) {
        echo_error(app, err);
        return false;
    }
    if (app->fonts.missing[0]) {
        char msg[400];
        SDL_snprintf(msg, sizeof(msg), "neoGUI: no font in guifont was found (%s), using %s",
                     app->fonts.missing, app->fonts.families[0].name);
        echo_error(app, msg);
    }
    render_fonts_changed(&app->render);
    ui_mark_all_dirty(&app->ui);
    fit_grid(app);
    update_text_input_area(app);
    return true;
}

static void update_display_scale(App *app)
{
    float s = SDL_GetWindowDisplayScale(app->window);
    app->display_scale = s > 0 ? s : 1.0;
}

/* ---- Cursor blink -------------------------------------------------------------------- */

static void blink_restart(App *app)
{
    const ModeInfo *m = ui_mode(&app->ui);
    app->cursor_on = true;
    app->blink_deadline = 0;
    if (app->focused && m->blinkwait > 0 && m->blinkon > 0 && m->blinkoff > 0) {
        app->blink_deadline = SDL_GetTicks() + (Uint64)m->blinkwait;
    }
}

static void present(App *app)
{
    CursorDraw cursor = {app->cursor_on, app->focused};
    Preedit preedit = {app->preedit, app->preedit_cursor};
    render_present(&app->render, &app->ui, &app->fonts, cursor, preedit);
}

/* After a flush: draw what changed and show it. */
static void draw_frame(App *app)
{
    Uint64 start = SDL_GetTicksNS();
    render_rows(&app->render, &app->ui, &app->fonts);
    present(app);
    if (app->opt->stats) {
        Uint64 end = SDL_GetTicksNS();
        if (app->input_ns) {
            SDL_Log("frame %.2f ms, input to present %.2f ms", (end - start) / 1e6,
                    (end - app->input_ns) / 1e6);
            app->input_ns = 0;
        } else {
            SDL_Log("frame %.2f ms", (end - start) / 1e6);
        }
    }
}

/* ---- Messages from Neovim ----------------------------------------------------------- */

static void on_var(App *app, mpack_node_t params)
{
    if (msg_len(params) < 2) {
        return;
    }
    mpack_node_t name = msg_at(params, 0);
    mpack_node_t value = msg_at(params, 1);
    if (msg_str_eq(name, "neogui_scale")) {
        double v = 1.0;
        if (!msg_is_nil(value) && !msg_number(value, &v)) {
            return;
        }
        v = CLAMP(v, 0.25, 8.0);
        if (v != app->user_scale) {
            app->user_scale = v;
            load_fonts(app);
        }
    } else if (msg_str_eq(name, "neogui_ligatures")) {
        bool on = true;
        if (!msg_is_nil(value) && !msg_bool(value, &on)) {
            return;
        }
        if (on != app->fonts.ligatures) {
            fonts_set_ligatures(&app->fonts, on);
            ui_mark_all_dirty(&app->ui);
            draw_frame(app);
        }
    }
}

static void log_redraw(mpack_node_t list)
{
    for (size_t i = 0; i < msg_len(list); ++i) {
        mpack_node_t ev = msg_at(list, i);
        const char *name;
        size_t len;
        if (msg_len(ev) >= 1 && msg_str(msg_at(ev, 0), &name, &len)) {
            SDL_Log("redraw %.*s x%" SDL_PRIu64, (int)len, name, (Uint64)(msg_len(ev) - 1));
        }
    }
}

static void handle_message(App *app, const char *data, size_t size)
{
    mpack_tree_t tree;
    mpack_tree_init_data(&tree, data, size);
    mpack_tree_parse(&tree);
    if (mpack_tree_error(&tree) != mpack_ok) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "could not decode a message from Neovim: %s",
                    mpack_error_to_string(mpack_tree_error(&tree)));
        mpack_tree_destroy(&tree);
        return;
    }
    mpack_node_t root = mpack_tree_root(&tree);
    int64_t type = -1;
    if (msg_len(root) >= 3 && msg_int(msg_at(root, 0), &type)) {
        if (type == 1) {
            rpc_dispatch_response(app->rpc, app, root);
        } else if (type == 2) {
            mpack_node_t method = msg_at(root, 1);
            mpack_node_t params = msg_at(root, 2);
            if (msg_str_eq(method, "redraw")) {
                if (app->opt->log_events) {
                    log_redraw(params);
                }
                ui_apply_redraw(&app->ui, params);
            } else if (msg_str_eq(method, "neogui_var")) {
                on_var(app, params);
            }
        } else if (type == 0 && msg_len(root) >= 4) {
            int64_t msgid;
            if (msg_int(msg_at(root, 1), &msgid) && msgid >= 0) {
                rpc_response(app->rpc, (uint32_t)msgid, "neoGUI does not handle this request");
                rpc_send(app->rpc);
            }
        }
    }
    mpack_tree_destroy(&tree);
}

static void after_messages(App *app)
{
    Ui *ui = &app->ui;
    if (ui->title_changed) {
        SDL_SetWindowTitle(app->window, ui->title && ui->title[0] ? ui->title : "neoGUI");
        ui->title_changed = false;
    }
    if (ui->bell) {
        ui->bell = false;
    }
    if (!ui->flushed) {
        return;
    }
    /* Neovim says the screen is complete: apply what changed in one go. */
    ui->flushed = false;
    if (ui->guifont_changed || ui->linespace_changed) {
        ui->guifont_changed = false;
        ui->linespace_changed = false;
        load_fonts(app);
    }
    if (ui->resized) {
        ui->resized = false;
        app->requested_cols = ui->cols;
        app->requested_rows = ui->rows;
        /* Neovim may have chosen a size other than the one asked for, or
           the window may have changed since; ask again if it differs. */
        fit_grid(app);
    }
    if (ui->cursor_moved) {
        ui->cursor_moved = false;
        update_text_input_area(app);
    }
    blink_restart(app);
    if (app->mouse_hidden && !ui->mousehide) {
        SDL_ShowCursor();
        app->mouse_hidden = false;
    }
    draw_frame(app);
}

static void take_messages(App *app)
{
    RpcMessage *m = rpc_take(app->rpc);
    while (m) {
        RpcMessage *next = m->next;
        if (app->running) {
            handle_message(app, m->data, m->size);
        }
        free(m);
        m = next;
    }
    after_messages(app);
}

/* ---- Input ------------------------------------------------------------------------- */

static void hide_mouse(App *app)
{
    if (app->ui.mousehide && !app->mouse_hidden) {
        SDL_HideCursor();
        app->mouse_hidden = true;
    }
}

static void show_mouse(App *app)
{
    if (app->mouse_hidden) {
        SDL_ShowCursor();
        app->mouse_hidden = false;
    }
}

static void cell_at(App *app, float x, float y, int *row, int *col)
{
    *col = CLAMP((int)(x / MAX(app->fonts.cell_w, 1)), 0, app->ui.cols - 1);
    *row = CLAMP((int)(y / MAX(app->fonts.cell_h, 1)), 0, app->ui.rows - 1);
}

static void send_mouse(App *app, const char *button, const char *action, int row, int col)
{
    if (!app->attached || !app->ui.mouse_enabled) {
        return;
    }
    char mods[16];
    input_mouse_modifiers(SDL_GetModState(), mods);
    mpack_writer_t *w = rpc_notify(app->rpc, "nvim_input_mouse", 6);
    mpack_write_cstr(w, button);
    mpack_write_cstr(w, action);
    mpack_write_cstr(w, mods);
    mpack_write_int(w, 0);
    mpack_write_int(w, row);
    mpack_write_int(w, col);
    rpc_send(app->rpc);
    if (app->opt->stats && app->input_ns == 0) {
        app->input_ns = SDL_GetTicksNS();
    }
}

static void on_key_down(App *app, const SDL_KeyboardEvent *e)
{
    Buf keys = {0};
    if (input_key(e->key, e->mod, &keys)) {
        send_input(app, keys.data, keys.len);
        app->suppress_text = true;
    } else {
        app->suppress_text = false;
    }
    buf_free(&keys);
    hide_mouse(app);
}

static void on_text(App *app, const char *text)
{
    if (app->suppress_text) {
        /* The system's text for a key already sent with its modifiers. */
        app->suppress_text = false;
        return;
    }
    Buf keys = {0};
    input_text(text, &keys);
    send_input(app, keys.data, keys.len);
    buf_free(&keys);
    hide_mouse(app);
}

static void on_editing(App *app, const SDL_TextEditingEvent *e)
{
    free(app->preedit);
    app->preedit = e->text && e->text[0] ? xstrdup(e->text) : NULL;
    app->preedit_cursor = e->start;
    present(app);
}

static void on_wheel(App *app, SDL_MouseWheelEvent *e)
{
    float dir = e->direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
    app->wheel_y += e->y * dir;
    app->wheel_x += e->x * dir;
    int row, col;
    cell_at(app, e->mouse_x, e->mouse_y, &row, &col);
    while (app->wheel_y >= 1.0f) {
        send_mouse(app, "wheel", "up", row, col);
        app->wheel_y -= 1.0f;
    }
    while (app->wheel_y <= -1.0f) {
        send_mouse(app, "wheel", "down", row, col);
        app->wheel_y += 1.0f;
    }
    while (app->wheel_x >= 1.0f) {
        send_mouse(app, "wheel", "right", row, col);
        app->wheel_x -= 1.0f;
    }
    while (app->wheel_x <= -1.0f) {
        send_mouse(app, "wheel", "left", row, col);
        app->wheel_x += 1.0f;
    }
}

static void on_drop(App *app, const char *path)
{
    if (!app->attached || !path) {
        return;
    }
    mpack_writer_t *w = rpc_notify(app->rpc, "nvim_exec_lua", 2);
    mpack_write_cstr(w, "vim.cmd('drop ' .. vim.fn.fnameescape(...))");
    mpack_start_array(w, 1);
    mpack_write_cstr(w, path);
    mpack_finish_array(w);
    rpc_send(app->rpc);
}

static void request_close(App *app)
{
    if (!app->attached || app->opt->server) {
        app->running = false;
        return;
    }
    /* Neovim decides: it asks about unsaved changes and exits when done,
       which ends this program too. */
    mpack_writer_t *w = rpc_notify(app->rpc, "nvim_command", 1);
    mpack_write_cstr(w, "confirm qa");
    rpc_send(app->rpc);
}

static void handle_event(App *app, SDL_Event *ev)
{
    if (ev->type == app->wake_event) {
        take_messages(app);
        if (ev->user.code == RPC_WAKE_ENDED || rpc_ended(app->rpc)) {
            take_messages(app);
            const char *why = rpc_end_reason(app->rpc);
            if (why) {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", why);
            }
            app->running = false;
        }
        return;
    }
    switch (ev->type) {
    case SDL_EVENT_QUIT:
        app->running = false;
        break;
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        request_close(app);
        break;
    case SDL_EVENT_KEY_DOWN:
        on_key_down(app, &ev->key);
        break;
    case SDL_EVENT_KEY_UP:
        app->suppress_text = false;
        break;
    case SDL_EVENT_TEXT_INPUT:
        on_text(app, ev->text.text);
        break;
    case SDL_EVENT_TEXT_EDITING:
        on_editing(app, &ev->edit);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        show_mouse(app);
        SDL_ConvertEventToRenderCoordinates(app->render.renderer, ev);
        const char *button = input_mouse_button(ev->button.button);
        if (!button) {
            break;
        }
        int row, col;
        cell_at(app, ev->button.x, ev->button.y, &row, &col);
        bool down = ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        send_mouse(app, button, down ? "press" : "release", row, col);
        app->mouse_button = down ? ev->button.button : 0;
        app->mouse_row = row;
        app->mouse_col = col;
        break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
        show_mouse(app);
        if (!app->mouse_button) {
            break;
        }
        SDL_ConvertEventToRenderCoordinates(app->render.renderer, ev);
        int row, col;
        cell_at(app, ev->motion.x, ev->motion.y, &row, &col);
        if (row != app->mouse_row || col != app->mouse_col) {
            const char *button = input_mouse_button(app->mouse_button);
            if (button) {
                send_mouse(app, button, "drag", row, col);
            }
            app->mouse_row = row;
            app->mouse_col = col;
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        show_mouse(app);
        SDL_ConvertEventToRenderCoordinates(app->render.renderer, ev);
        on_wheel(app, &ev->wheel);
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        app->focused = ev->type == SDL_EVENT_WINDOW_FOCUS_GAINED;
        if (app->attached) {
            mpack_writer_t *w = rpc_notify(app->rpc, "nvim_ui_set_focus", 1);
            mpack_write_bool(w, app->focused);
            rpc_send(app->rpc);
        }
        blink_restart(app);
        present(app);
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        if (render_resize(&app->render)) {
            ui_mark_all_dirty(&app->ui);
            fit_grid(app);
            draw_frame(app);
        }
        break;
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
        double before = app->display_scale;
        update_display_scale(app);
        if (app->display_scale != before) {
            render_resize(&app->render);
            load_fonts(app);
            draw_frame(app);
        }
        break;
    }
    case SDL_EVENT_WINDOW_EXPOSED:
        present(app);
        break;
    case SDL_EVENT_SYSTEM_THEME_CHANGED:
        titlebar_follow_system_theme(app->window);
        break;
    case SDL_EVENT_RENDER_TARGETS_RESET:
        ui_mark_all_dirty(&app->ui);
        draw_frame(app);
        break;
    case SDL_EVENT_RENDER_DEVICE_RESET:
        render_reset(&app->render);
        ui_mark_all_dirty(&app->ui);
        draw_frame(app);
        break;
    case SDL_EVENT_DROP_FILE:
        on_drop(app, ev->drop.data);
        break;
    default:
        break;
    }
}

/* ---- Start and run ------------------------------------------------------------------- */

static Transport *open_nvim(const Options *opt, char *err, size_t errlen)
{
    if (opt->server) {
        return transport_connect(opt->server, err, errlen);
    }
    const char *program = opt->nvim;
    if (!program) {
        program = SDL_getenv("NEOGUI_NVIM");
    }
    if (!program || !program[0]) {
        program = "nvim";
    }
    size_t n = (size_t)opt->nvim_argc + 3;
    const char **argv = xcalloc(n, sizeof(char *));
    size_t i = 0;
    argv[i++] = program;
    argv[i++] = "--embed";
    for (int a = 0; a < opt->nvim_argc; ++a) {
        argv[i++] = opt->nvim_args[a];
    }
    argv[i] = NULL;
    Transport *t = transport_spawn(argv, err, errlen);
    free(argv);
    return t;
}

int app_run(const Options *opt)
{
    App app_storage;
    App *app = &app_storage;
    memset(app, 0, sizeof(*app));
    app->opt = opt;
    app->user_scale = 1.0;
    app->display_scale = 1.0;
    app->running = true;
    app->focused = true;
    app->cursor_on = true;
    ui_init(&app->ui);

    app->wake_event = SDL_RegisterEvents(1);
    if (app->wake_event == 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "could not register an event: %s", SDL_GetError());
        return 1;
    }
    if (!fonts_init(&app->fonts)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "could not start FreeType");
        return 1;
    }

    titlebar_follow_system_theme(NULL);
    app->window = SDL_CreateWindow("neoGUI", 800, 600,
                                   SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN);
    if (!app->window) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "could not create a window: %s", SDL_GetError());
        fonts_free(&app->fonts);
        return 1;
    }
    if (!render_init(&app->render, app->window, opt->vsync)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "could not create a renderer: %s", SDL_GetError());
        SDL_DestroyWindow(app->window);
        fonts_free(&app->fonts);
        return 1;
    }
    update_display_scale(app);

    char err[512] = "";
    if (!fonts_configure(&app->fonts, NULL, pixels_per_point(app), 0, err, sizeof(err))) {
        fatal(app, err);
    } else {
        /* The first window size, in cells. */
        float density = SDL_GetWindowPixelDensity(app->window);
        if (density <= 0) {
            density = 1;
        }
        int w = (int)ceilf((float)(opt->cols * app->fonts.cell_w) / density);
        int h = (int)ceilf((float)(opt->rows * app->fonts.cell_h) / density);
        SDL_SetWindowSize(app->window, w, h);
        SDL_SyncWindow(app->window);
        render_resize(&app->render);
        fit_grid(app);

        Transport *t = open_nvim(opt, err, sizeof(err));
        if (!t) {
            fatal(app, err);
        } else {
            app->rpc = rpc_start(t, app->wake_event);
            start_session(app);
        }
    }

    if (app->running) {
        SDL_ShowWindow(app->window);
        SDL_StartTextInput(app->window);
        update_text_input_area(app);
        present(app);
    }

    while (app->running) {
        Sint32 timeout = -1;
        if (app->blink_deadline) {
            Uint64 now = SDL_GetTicks();
            timeout = app->blink_deadline > now ? (Sint32)MIN(app->blink_deadline - now, 100000) : 0;
        }
        SDL_Event ev;
        bool got = timeout < 0 ? SDL_WaitEvent(&ev) : SDL_WaitEventTimeout(&ev, timeout);
        if (got) {
            handle_event(app, &ev);
            while (app->running && SDL_PollEvent(&ev)) {
                handle_event(app, &ev);
            }
        }
        if (app->running && app->blink_deadline && SDL_GetTicks() >= app->blink_deadline) {
            const ModeInfo *m = ui_mode(&app->ui);
            app->cursor_on = !app->cursor_on;
            app->blink_deadline = SDL_GetTicks() + (Uint64)(app->cursor_on ? m->blinkon : m->blinkoff);
            present(app);
        }
    }

    SDL_StopTextInput(app->window);
    int status = app->rpc ? rpc_stop(app->rpc) : 0;
    free(app->preedit);
    render_free(&app->render);
    SDL_DestroyWindow(app->window);
    fonts_free(&app->fonts);
    ui_free(&app->ui);
    if (app->failed) {
        return 1;
    }
    return status < 0 ? 1 : status;
}
