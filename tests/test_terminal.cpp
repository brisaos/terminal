#include "pty.hpp"
#include "term_widget.hpp"
#include "vt.hpp"

#include "canvas.hpp"
#include "loop.hpp"
#include "theme.hpp"

#include <assert.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {

ui::String row_text(const term::VtScreen &vt, size_t global_row) {
    return vt.extract_text(global_row, 0, global_row, vt.cols() - 1);
}

void feed_cstr(term::VtScreen &vt, const char *s) {
    vt.feed(s, strlen(s));
}

void test_vt_cursor_erase_and_scroll_region() {
    term::VtScreen vt(20, 6);
    feed_cstr(vt, "Hello\r\nWorld");
    assert(row_text(vt, 0) == "Hello");
    assert(row_text(vt, 1) == "World");
    assert(vt.cursor_row() == 1 && vt.cursor_col() == 5);

    /* CSI cursor positioning & EL (erase to end of line). */
    feed_cstr(vt, "\x1b[1;3H\x1b[K");
    assert(row_text(vt, 0) == "He");

    /* CSI ICH / DCH. */
    feed_cstr(vt, "\x1b[2;1H\x1b[2@AB");
    assert(row_text(vt, 1) == "ABWorld");
    feed_cstr(vt, "\x1b[2;1H\x1b[2P");
    assert(row_text(vt, 1) == "World");

    /* DECSTBM scroll region rows 2..5 (1-based). */
    feed_cstr(vt, "\x1b[2J\x1b[1;1HTOP\x1b[6;1HBOT\x1b[2;5r");
    feed_cstr(vt, "\x1b[2;1HL1\r\nL2\r\nL3\r\nL4\r\nL5");
    assert(row_text(vt, 0) == "TOP");
    assert(row_text(vt, 1) == "L2");
    assert(row_text(vt, 2) == "L3");
    assert(row_text(vt, 3) == "L4");
    assert(row_text(vt, 4) == "L5");
    assert(row_text(vt, 5) == "BOT");
}

void test_vt_utf8_and_dec_line_drawing() {
    term::VtScreen vt(20, 4);
    /* Split UTF-8 'ñ' (0xC3 0xB1) and '€' (0xE2 0x82 0xAC) across feed() calls. */
    feed_cstr(vt, "Espa\xc3");
    feed_cstr(vt, "\xb1" "a \xe2\x82");
    feed_cstr(vt, "\xac!");
    assert(row_text(vt, 0) == "Espa\xc3\xb1" "a \xe2\x82\xac!");

    /* DEC Special Graphics box drawing: ESC ( 0 l q k ESC ( B */
    feed_cstr(vt, "\r\n\x1b(0lqk\x1b(B");
    assert(vt.line_at(1).cells[0].cp == 0x250cu); /* ┌ */
    assert(vt.line_at(1).cells[1].cp == 0x2500u); /* ─ */
    assert(vt.line_at(1).cells[2].cp == 0x2510u); /* ┐ */
}

void test_vt_sgr_alt_screen_osc_and_dsr() {
    term::VtScreen vt(30, 5);
    ui::String last_title;
    ui::String last_reply;
    vt.on_title = [&](const char *t) { last_title = t; };
    vt.on_reply = [&](const char *d, size_t n) { last_reply.assign(d, n); };

    feed_cstr(vt, "\x1b]0;Brisa Shell\x07");
    assert(last_title == "Brisa Shell");

    /* 256-color and TrueColor SGR. */
    feed_cstr(vt, "\x1b[1;38;5;196;48;2;10;20;30mX\x1b[0m");
    const term::TermCell &c = vt.line_at(0).cells[0];
    assert(c.cp == 'X');
    assert((c.attr & term::ATTR_BOLD) != 0);
    assert(c.fg.kind == term::ColorKind::Indexed && c.fg.index == 196);
    assert(c.bg.kind == term::ColorKind::Rgb && c.bg.r == 10 && c.bg.g == 20 && c.bg.b == 30);

    term::TerminalPalette dark = term::palette_for_theme(ui::ThemeMode::Dark);
    term::TerminalPalette light = term::palette_for_theme(ui::ThemeMode::Light);
    assert(dark.bg.r < 40 && light.bg.r > 230);
    assert(term::resolve_term_color(c.bg, dark, false, false).g == 20);

    /* Alternate screen (?1049h / ?1049l) preserves main screen + cursor. */
    feed_cstr(vt, "\x1b[2;4HMAIN");
    feed_cstr(vt, "\x1b[?1049hALT\x1b[?1049l");
    assert(!vt.alt_screen_active());
    assert(row_text(vt, 1) == "   MAIN");
    assert(vt.cursor_row() == 1 && vt.cursor_col() == 7);

    /* DSR cursor position report & DECCKM & bracketed paste. */
    feed_cstr(vt, "\x1b[6n\x1b[?1h\x1b[?2004h");
    assert(last_reply == "\x1b[2;8R");
    assert(vt.app_cursor_keys());
    assert(vt.bracketed_paste());
}

void test_vt_scrollback_and_selection() {
    term::VtScreen vt(20, 3);
    for (int i = 1; i <= 6; i++) {
        char line[32];
        int n = snprintf(line, sizeof(line), "line_%d%s", i, (i < 6) ? "\r\n" : "");
        vt.feed(line, static_cast<size_t>(n));
    }
    assert(vt.scrollback_size() == 3);
    assert(vt.total_lines() == 6);
    assert(row_text(vt, 0) == "line_1");
    assert(row_text(vt, 5) == "line_6");

    ui::String multi = vt.extract_text(1, 0, 3, 5);
    assert(multi == "line_2\nline_3\nline_4");

    int32_t c0 = 0, c1 = 0;
    vt.word_bounds_at(0, 2, &c0, &c1);
    assert(c0 == 0 && c1 == 5);

    vt.clear_scrollback();
    assert(vt.scrollback_size() == 0);
}

void test_key_encoding() {
    ui::String out;
    ui::KeyEvent ev;
    ev.kind = ui::KeyEventKind::Down;

    ev.keysym = XKB_KEY_Up;
    assert(term::encode_key_event(ev, false, &out) && out == "\x1b[A");
    assert(term::encode_key_event(ev, true, &out) && out == "\x1bOA");

    ev.modifiers = ui::MOD_CTRL;
    ev.keysym = XKB_KEY_Right;
    assert(term::encode_key_event(ev, false, &out) && out == "\x1b[1;5C");

    ev.keysym = XKB_KEY_c;
    assert(term::encode_key_event(ev, false, &out) && out.size() == 1 && out[0] == '\x03');

    ev.modifiers = ui::MOD_NONE;
    ev.keysym = XKB_KEY_Return;
    assert(term::encode_key_event(ev, false, &out) && out == "\r");

    ev.keysym = XKB_KEY_F1;
    assert(term::encode_key_event(ev, false, &out) && out == "\x1bOP");

    ev.keysym = XKB_KEY_ntilde;
    memcpy(ev.utf8, "\xc3\xb1", 3);
    ev.utf8_len = 2;
    assert(term::encode_key_event(ev, false, &out) && out == "\xc3\xb1");
}

void test_pty_roundtrip_and_pane_render() {
    term::PtyProcess pty;
    const char *argv[] = {"/bin/sh", "-c", "printf 'pty_ok\\n'", nullptr};
    assert(pty.spawn(argv, 80, 24, 640, 400));

    term::VtScreen vt(80, 24);
    ui::String collected;
    char buf[512];
    for (int iter = 0; iter < 50; iter++) {
        struct pollfd pfd = {pty.master_fd(), POLLIN, 0};
        if (pty.master_fd() < 0) break;
        int pr = poll(&pfd, 1, 100);
        if (pr > 0) {
            ssize_t n = pty.read_chunk(buf, sizeof(buf));
            if (n > 0) {
                vt.feed(buf, static_cast<size_t>(n));
                collected.append(buf, static_cast<size_t>(n));
            } else if (n == 0) {
                break;
            }
        }
        if (pty.poll_exit() && pr <= 0) break;
    }
    assert(collected.find("pty_ok") != ui::String::NPOS);

    /* Render TerminalPane in both Light and Dark themes onto a Canvas. */
    ui::EventLoop loop;
    term::TerminalPane pane(&loop, 14);
    pane.screen().feed("brisa> echo hi\r\nhi", 18);
    pane.arrange(gfx::Rect{0, 0, 480, 240});

    uint32_t pixels[480 * 240];
    gfx::Canvas canvas(pixels, 480, 240);

    ui::set_theme(ui::ThemeMode::Light);
    ui::PaintContext ctx_light(canvas, 120u, canvas.bounds());
    pane.paint(ctx_light);
    uint32_t light_bg = canvas.get_pixel(400, 200);
    assert(light_bg == term::palette_for_theme(ui::ThemeMode::Light).bg.to_argb());

    ui::set_theme(ui::ThemeMode::Dark);
    ui::PaintContext ctx_dark(canvas, 120u, canvas.bounds());
    pane.paint(ctx_dark);
    uint32_t dark_bg = canvas.get_pixel(400, 200);
    assert(dark_bg == term::palette_for_theme(ui::ThemeMode::Dark).bg.to_argb());
    assert(light_bg != dark_bg);
}

} // namespace

int main() {
    test_vt_cursor_erase_and_scroll_region();
    test_vt_utf8_and_dec_line_drawing();
    test_vt_sgr_alt_screen_osc_and_dsr();
    test_vt_scrollback_and_selection();
    test_key_encoding();
    test_pty_roundtrip_and_pane_render();
    printf("[PASS] test_terminal\n");
    return 0;
}
