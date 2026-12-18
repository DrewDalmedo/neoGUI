/* Unit tests for the parts of neoGUI that need no window: message framing,
   guifont, key notation, UTF-8 and the grid that redraw events build.
   Run by ctest; prints each failed check and exits non-zero if any did. */
#include "font.h"
#include "input.h"
#include "msg.h"
#include "nvrpc.h"
#include "ui.h"
#include "util.h"

#include <SDL3/SDL.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++checks;                                                                      \
        if (!(cond)) {                                                                 \
            ++failures;                                                                \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                              \
    } while (0)

#define CHECK_STR(got, want)                                                           \
    do {                                                                               \
        ++checks;                                                                      \
        const char *g_ = (got), *w_ = (want);                                          \
        if (!g_ || strcmp(g_, w_) != 0) {                                              \
            ++failures;                                                                \
            fprintf(stderr, "%s:%d: got \"%s\", want \"%s\"\n", __FILE__, __LINE__,      \
                    g_ ? g_ : "(null)", w_);                                           \
        }                                                                              \
    } while (0)

/* ---- msgpack_value_size --------------------------------------------------------- */

static size_t value_size(const char *bytes, size_t len)
{
    return msgpack_value_size((const unsigned char *)bytes, len);
}

static void test_msgpack_value_size(void)
{
    CHECK(value_size("\x01", 1) == 1);                  /* positive fixint */
    CHECK(value_size("\xff", 1) == 1);                  /* negative fixint */
    CHECK(value_size("\xc0\xc3", 2) == 1);              /* nil, then more */
    CHECK(value_size("\x92\x01\x02", 3) == 3);          /* [1, 2] */
    CHECK(value_size("\x92\x01", 2) == 0);              /* [1, ... not yet */
    CHECK(value_size("", 0) == 0);
    CHECK(value_size("\xa3" "abc", 4) == 4);            /* fixstr */
    CHECK(value_size("\xa3" "ab", 3) == 0);
    CHECK(value_size("\xd9\x03" "abc", 5) == 5);        /* str 8 */
    CHECK(value_size("\xd9", 1) == 0);
    CHECK(value_size("\xcd\x01\x00", 3) == 3);          /* uint 16 */
    CHECK(value_size("\xcb\0\0\0\0\0\0\0\0", 9) == 9);  /* float 64 */
    CHECK(value_size("\x81\xa1k\x91\x05", 5) == 5);     /* {"k": [5]} */
    CHECK(value_size("\xd4\x01\x02", 3) == 3);          /* fixext 1: a handle */
    CHECK(value_size("\xc7\x02\x01\xaa\xbb", 5) == 5);  /* ext 8 */
    CHECK(value_size("\xc1", 1) == SIZE_MAX);           /* never used */
    CHECK(value_size("\xdc\x00\x02\x01\x02", 5) == 5);  /* array 16 */
    /* A whole notification, as Neovim sends one: [2, "redraw", [["flush"]]] */
    const char note[] = "\x93\x02\xa6redraw\x91\x91\xa5" "flush";
    CHECK(value_size(note, sizeof(note) - 1) == sizeof(note) - 1);
    for (size_t cut = 0; cut < sizeof(note) - 1; ++cut) {
        CHECK(value_size(note, cut) == 0);
    }
    /* An array claiming 4 billion items is not complete, nor an error. */
    CHECK(value_size("\xdd\xff\xff\xff\xff\x01", 6) == 0);
}

/* ---- guifont ------------------------------------------------------------------- */

static void test_guifont(void)
{
    GuiFont g;
    CHECK(guifont_parse("Fira Code,DejaVu_Sans_Mono:h13.5:b", &g));
    CHECK(g.count == 2);
    if (g.count == 2) {
        CHECK_STR(g.names[0], "Fira Code");
        CHECK_STR(g.names[1], "DejaVu Sans Mono");
    }
    CHECK(g.size > 13.49 && g.size < 13.51);
    CHECK(g.bold && !g.italic);
    guifont_free(&g);

    CHECK(guifont_parse("Iosevka:h11:i", &g));
    CHECK(g.count == 1 && g.italic && !g.bold);
    guifont_free(&g);

    /* Escaped separators belong to the name. */
    CHECK(guifont_parse("Odd\\,Name\\:X:h10", &g));
    CHECK(g.count == 1);
    if (g.count == 1) {
        CHECK_STR(g.names[0], "Odd,Name:X");
    }
    CHECK(g.size > 9.99 && g.size < 10.01);
    guifont_free(&g);

    /* "*" means no name; spaces around names do not count. */
    CHECK(guifont_parse(" * , Hack :h12", &g));
    CHECK(g.count == 1);
    if (g.count == 1) {
        CHECK_STR(g.names[0], "Hack");
    }
    guifont_free(&g);

    /* Only a size. */
    CHECK(guifont_parse(":h20", &g));
    CHECK(g.count == 0 && g.size > 19.9);
    guifont_free(&g);

    /* Nothing usable. */
    CHECK(!guifont_parse("", &g));
    guifont_free(&g);
    CHECK(!guifont_parse(NULL, &g));
    guifont_free(&g);
    CHECK(guifont_parse("Mono:hxyz:q", &g)); /* bad options are skipped */
    CHECK(g.count == 1 && g.size == 0 && !g.bold && !g.italic);
    guifont_free(&g);
}

/* ---- Keys ----------------------------------------------------------------------- */

static void check_key(SDL_Keycode key, SDL_Keymod mod, const char *want, int line)
{
    Buf b = {0};
    bool sent = input_key(key, mod, &b);
    ++checks;
    if (want == NULL) {
        if (sent) {
            ++failures;
            fprintf(stderr, "%s:%d: key sent \"%s\", want text\n", __FILE__, line, buf_cstr(&b));
        }
    } else if (!sent || strcmp(buf_cstr(&b), want) != 0) {
        ++failures;
        fprintf(stderr, "%s:%d: key gave \"%s\", want \"%s\"\n", __FILE__, line,
                sent ? buf_cstr(&b) : "(text)", want);
    }
    buf_free(&b);
}

#define KEY(key, mod, want) check_key(key, mod, want, __LINE__)

static void test_keys(void)
{
    KEY(SDLK_ESCAPE, SDL_KMOD_NONE, "<Esc>");
    KEY(SDLK_RETURN, SDL_KMOD_NONE, "<CR>");
    KEY(SDLK_TAB, SDL_KMOD_LSHIFT, "<S-Tab>");
    KEY(SDLK_F5, SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT, "<C-S-F5>");
    KEY(SDLK_LEFT, SDL_KMOD_LALT, "<M-Left>");
    KEY(SDLK_A, SDL_KMOD_NONE, NULL);
    KEY(SDLK_A, SDL_KMOD_LSHIFT, NULL);
    KEY(SDLK_A, SDL_KMOD_LCTRL, "<C-a>");
    KEY(SDLK_A, SDL_KMOD_RCTRL | SDL_KMOD_LSHIFT, "<C-S-a>");
    KEY(SDLK_LESS, SDL_KMOD_LCTRL, "<C-lt>");
    KEY(SDLK_BACKSLASH, SDL_KMOD_LCTRL, "<C-Bslash>");
    KEY(SDLK_SPACE, SDL_KMOD_NONE, NULL);
    KEY(SDLK_SPACE, SDL_KMOD_LCTRL, "<C-Space>");
    KEY(SDLK_KP_5, SDL_KMOD_NONE, NULL);
    KEY(SDLK_KP_5, SDL_KMOD_LCTRL, "<C-k5>");
    KEY(SDLK_KP_ENTER, SDL_KMOD_NONE, "<kEnter>");
    KEY(SDLK_LSHIFT, SDL_KMOD_LSHIFT, NULL);
    KEY(SDLK_LCTRL, SDL_KMOD_LCTRL, NULL);
    /* AltGr types characters; reported as the mode key outside Windows. */
    KEY(SDLK_Q, SDL_KMOD_MODE, NULL);
#ifdef __APPLE__
    KEY(SDLK_A, SDL_KMOD_LALT, NULL);
    KEY(SDLK_A, SDL_KMOD_LGUI, "<D-a>");
#else
    KEY(SDLK_A, SDL_KMOD_LALT, "<M-a>");
#endif

    Buf b = {0};
    input_text("a<b>c", &b);
    CHECK_STR(buf_cstr(&b), "a<lt>b>c");
    buf_free(&b);

    char mods[16];
    input_mouse_modifiers(SDL_KMOD_LCTRL | SDL_KMOD_RSHIFT, mods);
    CHECK_STR(mods, "C-S-");
    input_mouse_modifiers(SDL_KMOD_NONE, mods);
    CHECK_STR(mods, "");
    CHECK_STR(input_mouse_button(SDL_BUTTON_LEFT), "left");
    CHECK_STR(input_mouse_button(SDL_BUTTON_MIDDLE), "middle");
}

/* ---- UTF-8 ----------------------------------------------------------------------- */

static void test_utf8(void)
{
    uint32_t cp;
    CHECK(utf8_decode("A", 1, &cp) == 1 && cp == 'A');
    CHECK(utf8_decode("\xc3\xa9", 2, &cp) == 2 && cp == 0xE9);
    CHECK(utf8_decode("\xe6\xbc\xa2", 3, &cp) == 3 && cp == 0x6F22);
    CHECK(utf8_decode("\xf0\x9f\x8e\x89", 4, &cp) == 4 && cp == 0x1F389);
    CHECK(utf8_decode("\xe6\xbc", 2, &cp) >= 1 && cp == 0xFFFD); /* cut short */
    CHECK(utf8_decode("\xc0\xaf", 2, &cp) >= 1 && cp == 0xFFFD); /* overlong */
    CHECK(utf8_decode("\xed\xa0\x80", 3, &cp) >= 1 && cp == 0xFFFD); /* surrogate */
    char out[4];
    CHECK(utf8_encode(0x1F389, out) == 4 && memcmp(out, "\xf0\x9f\x8e\x89", 4) == 0);
    CHECK(utf8_encode(0xE9, out) == 2 && memcmp(out, "\xc3\xa9", 2) == 0);
}

/* ---- Redraw events --------------------------------------------------------------- */

/* Builds a redraw notification's params with MPack's writer, then applies
   it to the grid. */
typedef struct Redraw {
    mpack_writer_t w;
    char *data;
    size_t size;
} Redraw;

static mpack_writer_t *redraw_begin(Redraw *r, uint32_t nevents)
{
    mpack_writer_init_growable(&r->w, &r->data, &r->size);
    mpack_start_array(&r->w, nevents);
    return &r->w;
}

static void redraw_apply(Redraw *r, Ui *ui)
{
    mpack_finish_array(&r->w);
    CHECK(mpack_writer_destroy(&r->w) == mpack_ok);
    mpack_tree_t tree;
    mpack_tree_init_data(&tree, r->data, r->size);
    mpack_tree_parse(&tree);
    CHECK(mpack_tree_error(&tree) == mpack_ok);
    if (mpack_tree_error(&tree) == mpack_ok) {
        ui_apply_redraw(ui, mpack_tree_root(&tree));
    }
    mpack_tree_destroy(&tree);
    MPACK_FREE(r->data);
}

static void put_cell(mpack_writer_t *w, const char *text, int hl, int repeat)
{
    int n = 1 + (hl >= 0) + (repeat > 0);
    mpack_start_array(w, (uint32_t)n);
    mpack_write_cstr(w, text);
    if (hl >= 0) {
        mpack_write_int(w, hl);
    }
    if (repeat > 0) {
        mpack_write_int(w, repeat);
    }
    mpack_finish_array(w);
}

static const char *cell_text(Ui *ui, int row, int col, char buf[8])
{
    char small[4];
    const char *text = small;
    size_t n = ui_cell_text(ui, ui_cell(ui, row, col)->text, small, &text);
    memcpy(buf, text, n < 7 ? n : 7);
    buf[n < 7 ? n : 7] = '\0';
    return buf;
}

static void test_redraw(void)
{
    Ui ui;
    ui_init(&ui);
    Redraw r;
    char buf[8];

    mpack_writer_t *w = redraw_begin(&r, 4);
    /* ["grid_resize", [1, 10, 3, "an extra item"]]: longer than expected */
    mpack_start_array(w, 2);
    mpack_write_cstr(w, "grid_resize");
    mpack_start_array(w, 4);
    mpack_write_int(w, 1);
    mpack_write_int(w, 10);
    mpack_write_int(w, 3);
    mpack_write_cstr(w, "an extra item");
    mpack_finish_array(w);
    mpack_finish_array(w);
    /* ["hl_attr_define", [1, {foreground, bold}, {}, []]] */
    mpack_start_array(w, 2);
    mpack_write_cstr(w, "hl_attr_define");
    mpack_start_array(w, 4);
    mpack_write_int(w, 1);
    mpack_start_map(w, 3);
    mpack_write_cstr(w, "foreground");
    mpack_write_int(w, 0xff0000);
    mpack_write_cstr(w, "bold");
    mpack_write_bool(w, true);
    mpack_write_cstr(w, "a_key_from_the_future");
    mpack_write_int(w, 7);
    mpack_finish_map(w);
    mpack_start_map(w, 0);
    mpack_finish_map(w);
    mpack_start_array(w, 0);
    mpack_finish_array(w);
    mpack_finish_array(w);
    mpack_finish_array(w);
    /* ["grid_line", [1, 0, 0, [["a", 1], ["b"], ["c", 0, 3], ["漢"], [""]], false],
                     [1, 1, 2, [["x", 1, 2]], false]] */
    mpack_start_array(w, 3);
    mpack_write_cstr(w, "grid_line");
    mpack_start_array(w, 5);
    mpack_write_int(w, 1);
    mpack_write_int(w, 0);
    mpack_write_int(w, 0);
    mpack_start_array(w, 5);
    put_cell(w, "a", 1, 0);
    put_cell(w, "b", -1, 0);
    put_cell(w, "c", 0, 3);
    put_cell(w, "\xe6\xbc\xa2", -1, 0);
    put_cell(w, "", -1, 0);
    mpack_finish_array(w);
    mpack_write_bool(w, false);
    mpack_finish_array(w);
    mpack_start_array(w, 5);
    mpack_write_int(w, 1);
    mpack_write_int(w, 1);
    mpack_write_int(w, 2);
    mpack_start_array(w, 1);
    put_cell(w, "x", 1, 2);
    mpack_finish_array(w);
    mpack_write_bool(w, false);
    mpack_finish_array(w);
    mpack_finish_array(w);
    /* ["flush", []] */
    mpack_start_array(w, 2);
    mpack_write_cstr(w, "flush");
    mpack_start_array(w, 0);
    mpack_finish_array(w);
    mpack_finish_array(w);
    redraw_apply(&r, &ui);

    CHECK(ui.cols == 10 && ui.rows == 3);
    CHECK(ui.flushed);
    CHECK_STR(cell_text(&ui, 0, 0, buf), "a");
    CHECK(ui_cell(&ui, 0, 0)->hl == 1);
    CHECK_STR(cell_text(&ui, 0, 1, buf), "b");
    CHECK(ui_cell(&ui, 0, 1)->hl == 1); /* no hl: the one before */
    for (int c = 2; c < 5; ++c) {
        CHECK_STR(cell_text(&ui, 0, c, buf), "c");
        CHECK(ui_cell(&ui, 0, c)->hl == 0);
    }
    CHECK_STR(cell_text(&ui, 0, 5, buf), "\xe6\xbc\xa2");
    CHECK(ui_cell(&ui, 0, 6)->text == 0); /* the wide character's right half */
    CHECK_STR(cell_text(&ui, 1, 2, buf), "x");
    CHECK_STR(cell_text(&ui, 1, 3, buf), "x");
    CHECK(ui_cell(&ui, 1, 3)->hl == 1);
    CHECK(ui.dirty_rows[0] && ui.dirty_rows[1]);
    const HlAttr *a = ui_attr(&ui, 1);
    CHECK(a->fg == 0xff0000 && (a->flags & HL_BOLD));

    /* Unknown events are skipped; scrolling moves rows up. */
    ui.flushed = false;
    w = redraw_begin(&r, 3);
    mpack_start_array(w, 2);
    mpack_write_cstr(w, "an_event_from_the_future");
    mpack_start_array(w, 1);
    mpack_write_int(w, 1);
    mpack_finish_array(w);
    mpack_finish_array(w);
    /* ["grid_scroll", [1, top 0, bot 3, left 0, right 10, rows 1, cols 0]] */
    mpack_start_array(w, 2);
    mpack_write_cstr(w, "grid_scroll");
    mpack_start_array(w, 7);
    mpack_write_int(w, 1);
    mpack_write_int(w, 0);
    mpack_write_int(w, 3);
    mpack_write_int(w, 0);
    mpack_write_int(w, 10);
    mpack_write_int(w, 1);
    mpack_write_int(w, 0);
    mpack_finish_array(w);
    mpack_finish_array(w);
    mpack_start_array(w, 2);
    mpack_write_cstr(w, "flush");
    mpack_start_array(w, 0);
    mpack_finish_array(w);
    mpack_finish_array(w);
    redraw_apply(&r, &ui);
    CHECK(ui.flushed);
    CHECK_STR(cell_text(&ui, 0, 2, buf), "x");
    CHECK_STR(cell_text(&ui, 0, 0, buf), " ");

    /* A cluster longer than one code point goes through the pool. */
    uint32_t t = ui_encode_text(&ui, "e\xcc\x81", 3);
    CHECK(t >= UI_TEXT_POOLED);
    CHECK(ui_encode_text(&ui, "e\xcc\x81", 3) == t);
    const char *text = NULL;
    char small[4];
    CHECK(ui_cell_text(&ui, t, small, &text) == 3 && memcmp(text, "e\xcc\x81", 3) == 0);

    ui_free(&ui);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    test_msgpack_value_size();
    test_guifont();
    test_keys();
    test_utf8();
    test_redraw();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
