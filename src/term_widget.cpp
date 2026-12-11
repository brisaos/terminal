#include "term_widget.hpp"

#include "app.hpp"
#include "font_manager.hpp"
#include "text_edit.hpp"
#include "theme.hpp"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace term {

namespace {

int xterm_mod_param(uint32_t mods) {
    int m = 1;
    if (mods & ui::MOD_SHIFT) m += 1;
    if (mods & ui::MOD_ALT) m += 2;
    if (mods & ui::MOD_CTRL) m += 4;
    return m;
}

void append_csi_key(ui::String *out, char final_ch, uint32_t mods, bool app_cursor) {
    int m = xterm_mod_param(mods);
    if (m == 1) {
        char seq[4] = {'\x1b', static_cast<char>(app_cursor ? 'O' : '['), final_ch, '\0'};
        out->append(seq, 3);
    } else {
        char seq[16];
        int n = snprintf(seq, sizeof(seq), "\x1b[1;%d%c", m, final_ch);
        if (n > 0) out->append(seq, static_cast<size_t>(n));
    }
}

void append_tilde_key(ui::String *out, int code, uint32_t mods) {
    int m = xterm_mod_param(mods);
    char seq[24];
    int n = (m == 1) ? snprintf(seq, sizeof(seq), "\x1b[%d~", code)
                     : snprintf(seq, sizeof(seq), "\x1b[%d;%d~", code, m);
    if (n > 0) out->append(seq, static_cast<size_t>(n));
}

void append_fn_ss3(ui::String *out, char letter, uint32_t mods) {
    int m = xterm_mod_param(mods);
    if (m == 1) {
        char seq[4] = {'\x1b', 'O', letter, '\0'};
        out->append(seq, 3);
    } else {
        char seq[16];
        int n = snprintf(seq, sizeof(seq), "\x1b[1;%d%c", m, letter);
        if (n > 0) out->append(seq, static_cast<size_t>(n));
    }
}

gfx::Color blend_toward(gfx::Color a, gfx::Color b, uint8_t alpha_b) {
    uint32_t inv = 255u - alpha_b;
    return gfx::Color::rgb(static_cast<uint8_t>((a.r * inv + b.r * alpha_b) / 255u),
                           static_cast<uint8_t>((a.g * inv + b.g * alpha_b) / 255u),
                           static_cast<uint8_t>((a.b * inv + b.b * alpha_b) / 255u));
}

bool rect_has_pt(gfx::Rect r, int32_t x, int32_t y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

} // namespace

TerminalPalette palette_for_theme(ui::ThemeMode mode) {
    TerminalPalette p{};
    if (mode == ui::ThemeMode::HighContrast) {
        p.bg = gfx::Color::rgb(0, 0, 0);
        p.fg = gfx::Color::rgb(255, 255, 255);
        p.cursor = gfx::Color::rgb(26, 235, 255);
        p.cursor_text = gfx::Color::rgb(0, 0, 0);
        p.selection = gfx::Color::rgba(26, 235, 255, 96);
        p.border = gfx::Color::rgb(255, 255, 255);
        p.ansi[0] = gfx::Color::rgb(0, 0, 0);
        p.ansi[1] = gfx::Color::rgb(255, 90, 90);
        p.ansi[2] = gfx::Color::rgb(80, 255, 120);
        p.ansi[3] = gfx::Color::rgb(255, 255, 80);
        p.ansi[4] = gfx::Color::rgb(90, 180, 255);
        p.ansi[5] = gfx::Color::rgb(255, 110, 255);
        p.ansi[6] = gfx::Color::rgb(80, 255, 255);
        p.ansi[7] = gfx::Color::rgb(220, 220, 220);
        p.ansi[8] = gfx::Color::rgb(130, 130, 130);
        p.ansi[9] = gfx::Color::rgb(255, 130, 130);
        p.ansi[10] = gfx::Color::rgb(130, 255, 160);
        p.ansi[11] = gfx::Color::rgb(255, 255, 140);
        p.ansi[12] = gfx::Color::rgb(140, 210, 255);
        p.ansi[13] = gfx::Color::rgb(255, 150, 255);
        p.ansi[14] = gfx::Color::rgb(140, 255, 255);
        p.ansi[15] = gfx::Color::rgb(255, 255, 255);
        return p;
    }
    if (mode == ui::ThemeMode::Dark) {
        p.bg = gfx::Color::rgb(20, 24, 32);
        p.fg = gfx::Color::rgb(232, 237, 245);
        p.cursor = gfx::Color::rgb(96, 205, 255);
        p.cursor_text = gfx::Color::rgb(16, 20, 26);
        p.selection = gfx::Color::rgba(96, 205, 255, 84);
        p.border = gfx::Color::rgb(54, 62, 76);
        p.ansi[0] = gfx::Color::rgb(24, 28, 36);
        p.ansi[1] = gfx::Color::rgb(231, 72, 86);
        p.ansi[2] = gfx::Color::rgb(22, 198, 12);
        p.ansi[3] = gfx::Color::rgb(249, 241, 165);
        p.ansi[4] = gfx::Color::rgb(59, 120, 255);
        p.ansi[5] = gfx::Color::rgb(180, 0, 158);
        p.ansi[6] = gfx::Color::rgb(97, 214, 214);
        p.ansi[7] = gfx::Color::rgb(204, 204, 204);
        p.ansi[8] = gfx::Color::rgb(118, 124, 138);
        p.ansi[9] = gfx::Color::rgb(249, 107, 118);
        p.ansi[10] = gfx::Color::rgb(98, 224, 114);
        p.ansi[11] = gfx::Color::rgb(255, 244, 178);
        p.ansi[12] = gfx::Color::rgb(118, 172, 255);
        p.ansi[13] = gfx::Color::rgb(225, 118, 216);
        p.ansi[14] = gfx::Color::rgb(138, 232, 232);
        p.ansi[15] = gfx::Color::rgb(245, 247, 250);
        return p;
    }

    /* Light mode (Windows Terminal Campbell Light-inspired, crisp high-contrast text). */
    p.bg = gfx::Color::rgb(251, 252, 254);
    p.fg = gfx::Color::rgb(30, 34, 42);
    p.cursor = gfx::Color::rgb(0, 103, 192);
    p.cursor_text = gfx::Color::rgb(255, 255, 255);
    p.selection = gfx::Color::rgba(0, 103, 192, 56);
    p.border = gfx::Color::rgb(214, 220, 230);
    p.ansi[0] = gfx::Color::rgb(28, 32, 38);
    p.ansi[1] = gfx::Color::rgb(197, 15, 31);
    p.ansi[2] = gfx::Color::rgb(19, 138, 14);
    p.ansi[3] = gfx::Color::rgb(176, 118, 0);
    p.ansi[4] = gfx::Color::rgb(0, 82, 184);
    p.ansi[5] = gfx::Color::rgb(136, 23, 152);
    p.ansi[6] = gfx::Color::rgb(16, 132, 148);
    p.ansi[7] = gfx::Color::rgb(118, 124, 134);
    p.ansi[8] = gfx::Color::rgb(96, 102, 112);
    p.ansi[9] = gfx::Color::rgb(216, 40, 56);
    p.ansi[10] = gfx::Color::rgb(24, 162, 48);
    p.ansi[11] = gfx::Color::rgb(198, 136, 0);
    p.ansi[12] = gfx::Color::rgb(22, 110, 214);
    p.ansi[13] = gfx::Color::rgb(168, 46, 184);
    p.ansi[14] = gfx::Color::rgb(22, 156, 174);
    p.ansi[15] = gfx::Color::rgb(16, 20, 28);
    return p;
}

gfx::Color resolve_term_color(const TermColor &c, const TerminalPalette &pal, bool is_fg,
                              bool bold) {
    if (c.kind == ColorKind::DefaultFg) return is_fg ? pal.fg : pal.bg;
    if (c.kind == ColorKind::DefaultBg) return is_fg ? pal.fg : pal.bg;
    if (c.kind == ColorKind::Rgb) return gfx::Color::rgb(c.r, c.g, c.b);

    uint8_t idx = c.index;
    if (idx < 16) {
        if (is_fg && bold && idx < 8) {
            idx = static_cast<uint8_t>(idx + 8);
        }
        return pal.ansi[idx];
    }
    if (idx < 232) {
        static constexpr uint8_t LEVELS[6] = {0, 95, 135, 175, 215, 255};
        uint8_t ci = static_cast<uint8_t>(idx - 16);
        uint8_t r = LEVELS[ci / 36];
        uint8_t g = LEVELS[(ci / 6) % 6];
        uint8_t b = LEVELS[ci % 6];
        return gfx::Color::rgb(r, g, b);
    }
    uint8_t gray = static_cast<uint8_t>(8 + (idx - 232) * 10);
    return gfx::Color::rgb(gray, gray, gray);
}

bool encode_key_event(const ui::KeyEvent &ev, bool app_cursor_keys, ui::String *out) {
    if (!out || ev.kind != ui::KeyEventKind::Down) {
        return false;
    }
    out->clear();

    uint32_t mods = ev.modifiers & (ui::MOD_SHIFT | ui::MOD_CTRL | ui::MOD_ALT);
    uint32_t sym = ev.keysym;

    switch (sym) {
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
        if (mods & ui::MOD_ALT) out->push_back('\x1b');
        out->push_back('\r');
        return true;
    case XKB_KEY_BackSpace:
        if (mods & ui::MOD_ALT) out->push_back('\x1b');
        out->push_back((mods & ui::MOD_CTRL) ? '\x08' : '\x7f');
        return true;
    case XKB_KEY_Tab:
        if (mods & ui::MOD_SHIFT) {
            out->append("\x1b[Z", 3);
        } else {
            out->push_back('\t');
        }
        return true;
    case XKB_KEY_ISO_Left_Tab:
        out->append("\x1b[Z", 3);
        return true;
    case XKB_KEY_Escape:
        out->push_back('\x1b');
        return true;
    case XKB_KEY_Up:
        append_csi_key(out, 'A', mods, app_cursor_keys);
        return true;
    case XKB_KEY_Down:
        append_csi_key(out, 'B', mods, app_cursor_keys);
        return true;
    case XKB_KEY_Right:
        append_csi_key(out, 'C', mods, app_cursor_keys);
        return true;
    case XKB_KEY_Left:
        append_csi_key(out, 'D', mods, app_cursor_keys);
        return true;
    case XKB_KEY_Home:
        append_csi_key(out, 'H', mods, app_cursor_keys);
        return true;
    case XKB_KEY_End:
        append_csi_key(out, 'F', mods, app_cursor_keys);
        return true;
    case XKB_KEY_Insert:
        append_tilde_key(out, 2, mods);
        return true;
    case XKB_KEY_Delete:
        append_tilde_key(out, 3, mods);
        return true;
    case XKB_KEY_Page_Up:
        append_tilde_key(out, 5, mods);
        return true;
    case XKB_KEY_Page_Down:
        append_tilde_key(out, 6, mods);
        return true;
    case XKB_KEY_F1:
        append_fn_ss3(out, 'P', mods);
        return true;
    case XKB_KEY_F2:
        append_fn_ss3(out, 'Q', mods);
        return true;
    case XKB_KEY_F3:
        append_fn_ss3(out, 'R', mods);
        return true;
    case XKB_KEY_F4:
        append_fn_ss3(out, 'S', mods);
        return true;
    case XKB_KEY_F5:
        append_tilde_key(out, 15, mods);
        return true;
    case XKB_KEY_F6:
        append_tilde_key(out, 17, mods);
        return true;
    case XKB_KEY_F7:
        append_tilde_key(out, 18, mods);
        return true;
    case XKB_KEY_F8:
        append_tilde_key(out, 19, mods);
        return true;
    case XKB_KEY_F9:
        append_tilde_key(out, 20, mods);
        return true;
    case XKB_KEY_F10:
        append_tilde_key(out, 21, mods);
        return true;
    case XKB_KEY_F11:
        append_tilde_key(out, 23, mods);
        return true;
    case XKB_KEY_F12:
        append_tilde_key(out, 24, mods);
        return true;
    default:
        break;
    }

    if (mods & ui::MOD_CTRL) {
        char ctrl_ch = 0;
        if (sym >= 'a' && sym <= 'z') {
            ctrl_ch = static_cast<char>(sym - 'a' + 1);
        } else if (sym >= 'A' && sym <= 'Z') {
            ctrl_ch = static_cast<char>(sym - 'A' + 1);
        } else if (sym == ' ' || sym == '@') {
            ctrl_ch = '\0';
            if (mods & ui::MOD_ALT) out->push_back('\x1b');
            out->push_back(ctrl_ch);
            return true;
        } else if (sym == '[') {
            ctrl_ch = '\x1b';
        } else if (sym == '\\') {
            ctrl_ch = '\x1c';
        } else if (sym == ']') {
            ctrl_ch = '\x1d';
        } else if (sym == '^' || sym == '6') {
            ctrl_ch = '\x1e';
        } else if (sym == '_' || sym == '/') {
            ctrl_ch = '\x1f';
        }
        if (ctrl_ch != 0) {
            if (mods & ui::MOD_ALT) out->push_back('\x1b');
            out->push_back(ctrl_ch);
            return true;
        }
    }

    if (ev.utf8_len > 0) {
        if (mods & ui::MOD_ALT) {
            out->push_back('\x1b');
        }
        out->append(ev.utf8, ev.utf8_len);
        return true;
    }

    if ((mods & ui::MOD_ALT) && sym >= 0x20 && sym <= 0x7e) {
        out->push_back('\x1b');
        out->push_back(static_cast<char>(sym));
        return true;
    }
    return false;
}

TerminalPane::TerminalPane(ui::EventLoop *loop, uint32_t font_size)
    : loop_(loop),
      screen_(80, 24),
      pty_watch_id_(0),
      font_size_(ui::clamp(font_size, 10u, 26u)),
      cell_w_(8),
      cell_h_(18),
      scroll_offset_(0),
      sel_dragging_(false),
      sel_has_(false),
      sel_r0_(0),
      sel_c0_(0),
      sel_r1_(0),
      sel_c1_(0),
      scrollbar_(new ui::ScrollBar(ui::Orientation::Vertical)),
      syncing_scrollbar_(false),
      tab_title_("BrisaOS Shell"),
      exit_notified_(false) {
    focusable_ = true;
    add_child(scrollbar_);

    scrollbar_->on_scroll = [this](int32_t pos) {
        if (syncing_scrollbar_) return;
        int32_t max_sb = static_cast<int32_t>(screen_.scrollback_size());
        scroll_offset_ = ui::clamp(max_sb - pos, 0, max_sb);
        invalidate();
    };

    screen_.on_reply = [this](const char *data, size_t len) { pty_.write_all(data, len); };
    screen_.on_title = [this](const char *title) {
        if (title && title[0]) {
            tab_title_ = title;
        } else {
            tab_title_ = "BrisaOS Shell";
        }
        if (on_title_changed) {
            on_title_changed(tab_title_.c_str());
        }
    };
}

TerminalPane::~TerminalPane() {
    if (loop_ && pty_watch_id_ != 0) {
        loop_->remove_fd(pty_watch_id_);
        pty_watch_id_ = 0;
    }
    pty_.terminate();
}

bool TerminalPane::start_shell(const char *const argv[]) {
    update_grid_for_bounds();
    int32_t px_w = ui::max(1, bounds_.w - PAD_X * 2 - SCROLLBAR_W);
    int32_t px_h = ui::max(1, bounds_.h - PAD_Y * 2);
    if (!pty_.spawn(argv, screen_.cols(), screen_.rows(), px_w, px_h)) {
        return false;
    }
    exit_notified_ = false;
    if (loop_ && pty_.master_fd() >= 0) {
        pty_watch_id_ = loop_->add_fd(pty_.master_fd(), POLLIN, [this](short revents) {
            if (revents & (POLLIN | POLLHUP | POLLERR)) {
                handle_pty_readable();
            }
        });
    }
    return true;
}

void TerminalPane::set_font_size(uint32_t px) {
    uint32_t clamped = ui::clamp(px, 10u, 26u);
    if (clamped == font_size_) return;
    font_size_ = clamped;
    update_grid_for_bounds();
    invalidate();
}

void TerminalPane::compute_cell_metrics(uint32_t scale_120, int32_t *out_cw,
                                        int32_t *out_ch) const {
    const gfx::Font *f = ui::fonts().get(ui::FontRole::Mono, font_size_, scale_120);
    int32_t cw = 8;
    int32_t ch = 18;
    if (f && f->valid()) {
        gfx::TextMetrics m = f->measure_text("M", 1);
        cw = ui::max(6, ui::phys_to_logical(m.width, scale_120));
        ch = ui::max(12, ui::phys_to_logical(f->line_height(), scale_120));
    }
    if (out_cw) *out_cw = cw;
    if (out_ch) *out_ch = ch;
}

void TerminalPane::update_grid_for_bounds() {
    uint32_t sc = 120u;
    if (host_ && host_->window()) {
        sc = host_->window()->scale_120();
    }
    compute_cell_metrics(sc, &cell_w_, &cell_h_);

    int32_t inner_w = bounds_.w - PAD_X * 2 - SCROLLBAR_W - 2;
    int32_t inner_h = bounds_.h - PAD_Y * 2;
    if (inner_w <= cell_w_ || inner_h <= cell_h_) {
        return;
    }
    int32_t cols = ui::clamp(inner_w / cell_w_, 10, 400);
    int32_t rows = ui::clamp(inner_h / cell_h_, 4, 200);
    if (cols != screen_.cols() || rows != screen_.rows()) {
        screen_.resize(cols, rows);
        pty_.set_window_size(cols, rows, inner_w, inner_h);
        sel_has_ = false;
        clamp_scroll();
        sync_scrollbar();
    }
}

void TerminalPane::clamp_scroll() {
    int32_t max_sb = static_cast<int32_t>(screen_.scrollback_size());
    scroll_offset_ = ui::clamp(scroll_offset_, 0, max_sb);
}

void TerminalPane::sync_scrollbar() {
    if (!scrollbar_) return;
    int32_t sb = static_cast<int32_t>(screen_.scrollback_size());
    int32_t total = sb + screen_.rows();
    int32_t pos = ui::clamp(sb - scroll_offset_, 0, sb);
    syncing_scrollbar_ = true;
    scrollbar_->set_metrics(total, screen_.rows(), pos);
    syncing_scrollbar_ = false;
}

void TerminalPane::handle_pty_readable() {
    char buf[4096];
    bool got_data = false;
    bool eof = false;
    for (int iter = 0; iter < 16; iter++) {
        ssize_t n = pty_.read_chunk(buf, sizeof(buf));
        if (n > 0) {
            screen_.feed(buf, static_cast<size_t>(n));
            got_data = true;
        } else if (n == 0) {
            eof = true;
            break;
        } else {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            eof = true;
            break;
        }
    }
    if (got_data) {
        clamp_scroll();
        sync_scrollbar();
        invalidate();
    }
    if (eof) {
        handle_pty_exit();
    }
}

void TerminalPane::poll_child_exit() {
    if (pty_.poll_exit()) {
        handle_pty_exit();
    }
}

void TerminalPane::handle_pty_exit() {
    if (loop_ && pty_watch_id_ != 0) {
        loop_->remove_fd(pty_watch_id_);
        pty_watch_id_ = 0;
    }
    pty_.poll_exit();
    pty_.close_master();
    if (!exit_notified_) {
        exit_notified_ = true;
        char msg[96];
        int n = snprintf(msg, sizeof(msg), "\r\n\x1b[2m[Process exited with code %d]\x1b[0m\r\n",
                         pty_.exit_code());
        if (n > 0) {
            screen_.feed(msg, static_cast<size_t>(n));
            clamp_scroll();
            sync_scrollbar();
            invalidate();
        }
        if (on_process_exited) {
            on_process_exited(pty_.exit_code());
        }
    }
}

bool TerminalPane::copy_selection() {
    if (!sel_has_) return false;
    ui::String txt = screen_.extract_text(sel_r0_, sel_c0_, sel_r1_, sel_c1_);
    if (txt.empty()) return false;
    ui::clipboard().set_text(txt);
    return true;
}

void TerminalPane::paste_clipboard() {
    ui::String txt = ui::clipboard().text();
    if (txt.empty()) return;
    scroll_offset_ = 0;
    sync_scrollbar();
    if (screen_.bracketed_paste()) {
        pty_.write_all("\x1b[200~", 6);
        ui::String clean;
        clean.reserve(txt.size());
        for (size_t i = 0; i < txt.size(); i++) {
            if (txt[i] != '\x1b') clean.push_back(txt[i]);
        }
        if (!clean.empty()) pty_.write_all(clean.c_str(), clean.size());
        pty_.write_all("\x1b[201~", 6);
    } else {
        pty_.write_all(txt.c_str(), txt.size());
    }
    invalidate();
}

void TerminalPane::clear_scrollback() {
    screen_.clear_scrollback();
    scroll_offset_ = 0;
    sel_has_ = false;
    sync_scrollbar();
    invalidate();
}

void TerminalPane::send_input(const char *data, size_t len) {
    if (!data || len == 0) return;
    scroll_offset_ = 0;
    sync_scrollbar();
    pty_.write_all(data, len);
}

ui::Size TerminalPane::measure(ui::Size available) {
    return apply_constraints(ui::Size{ui::max(320, available.w), ui::max(180, available.h)});
}

void TerminalPane::arrange(gfx::Rect bounds) {
    Widget::arrange(bounds);
    if (scrollbar_) {
        scrollbar_->arrange(gfx::Rect{bounds.x + bounds.w - SCROLLBAR_W - 2, bounds.y + 4,
                                      SCROLLBAR_W, ui::max(0, bounds.h - 8)});
    }
    update_grid_for_bounds();
}

bool TerminalPane::point_to_cell(int32_t x, int32_t y, size_t *out_global_row,
                                 int32_t *out_col) const {
    if (cell_w_ <= 0 || cell_h_ <= 0) return false;
    int32_t gx = bounds_.x + PAD_X;
    int32_t gy = bounds_.y + PAD_Y;
    int32_t col = ui::clamp((x - gx) / cell_w_, 0, screen_.cols() - 1);
    int32_t vis_row = ui::clamp((y - gy) / cell_h_, 0, screen_.rows() - 1);

    size_t sb = screen_.scrollback_size();
    size_t view_top = (sb >= static_cast<size_t>(scroll_offset_))
                          ? (sb - static_cast<size_t>(scroll_offset_))
                          : 0;
    size_t gr = view_top + static_cast<size_t>(vis_row);
    if (gr >= screen_.total_lines()) gr = screen_.total_lines() - 1;
    if (out_global_row) *out_global_row = gr;
    if (out_col) *out_col = col;
    return true;
}

bool TerminalPane::is_cell_selected(size_t global_row, int32_t col) const {
    if (!sel_has_) return false;
    size_t r0 = sel_r0_, r1 = sel_r1_;
    int32_t c0 = sel_c0_, c1 = sel_c1_;
    if (r0 > r1 || (r0 == r1 && c0 > c1)) {
        ui::swap(r0, r1);
        ui::swap(c0, c1);
    }
    if (global_row < r0 || global_row > r1) return false;
    if (global_row == r0 && col < c0) return false;
    if (global_row == r1 && col > c1) return false;
    return true;
}

void TerminalPane::paint(ui::PaintContext &ctx) {
    const ui::ThemeTokens &th = ui::active_theme();
    TerminalPalette pal = palette_for_theme(th.mode);

    ctx.fill_rounded_rect(bounds_, th.radius_card, pal.bg);
    ctx.stroke_rounded_rect(bounds_, th.radius_card, th.border_width, pal.border);

    int32_t cw = cell_w_;
    int32_t ch = cell_h_;
    compute_cell_metrics(ctx.scale_120(), &cw, &ch);
    cell_w_ = cw;
    cell_h_ = ch;

    const gfx::Font *f = ui::fonts().get(ui::FontRole::Mono, font_size_, ctx.scale_120());
    gfx::Rect text_area{bounds_.x + PAD_X, bounds_.y + PAD_Y,
                        ui::max(0, bounds_.w - PAD_X * 2 - SCROLLBAR_W - 2),
                        ui::max(0, bounds_.h - PAD_Y * 2)};

    if (ctx.push_clip(text_area)) {
        size_t sb = screen_.scrollback_size();
        size_t view_top = (sb >= static_cast<size_t>(scroll_offset_))
                              ? (sb - static_cast<size_t>(scroll_offset_))
                              : 0;
        int32_t cols = screen_.cols();
        int32_t rows = screen_.rows();

        char utf[4];
        ui::String ascii_run;
        ascii_run.reserve(static_cast<size_t>(cols));

        for (int32_t r = 0; r < rows; r++) {
            size_t gr = view_top + static_cast<size_t>(r);
            if (gr >= screen_.total_lines()) break;
            const TermLine &line = screen_.line_at(gr);
            int32_t py = text_area.y + r * ch;

            /* Pass 1: cell backgrounds & selection highlight. */
            for (int32_t c = 0; c < cols && c < static_cast<int32_t>(line.cells.size()); c++) {
                const TermCell &cell = line.cells[static_cast<size_t>(c)];
                bool rev = (cell.attr & ATTR_REVERSE) != 0;
                bool bold = (cell.attr & ATTR_BOLD) != 0;
                gfx::Color fg = resolve_term_color(cell.fg, pal, true, bold);
                gfx::Color bg = resolve_term_color(cell.bg, pal, false, false);
                if (rev) ui::swap(fg, bg);

                int32_t px = text_area.x + c * cw;
                if (bg.to_argb() != pal.bg.to_argb()) {
                    ctx.fill_rect(gfx::Rect{px, py, cw, ch}, bg);
                }
                if (is_cell_selected(gr, c)) {
                    ctx.fill_rect(gfx::Rect{px, py, cw, ch}, pal.selection);
                }
            }

            /* Pass 2: glyphs (batch ASCII runs with identical style; render non-ASCII per-cell). */
            if (f && f->valid()) {
                int32_t c = 0;
                while (c < cols && c < static_cast<int32_t>(line.cells.size())) {
                    const TermCell &cell = line.cells[static_cast<size_t>(c)];
                    bool cursor_here = (scroll_offset_ == 0 && screen_.cursor_visible() &&
                                        r == screen_.cursor_row() && c == screen_.cursor_col());
                    if (cell.cp == ' ' || cell.cp == 0 || (cell.attr & ATTR_HIDDEN)) {
                        if (cursor_here) {
                            int32_t px = text_area.x + c * cw;
                            if (focused_) {
                                ctx.fill_rect(gfx::Rect{px, py, cw, ch}, pal.cursor);
                            } else {
                                ctx.stroke_rect(gfx::Rect{px, py, cw, ch}, 1, pal.cursor);
                            }
                        }
                        c++;
                        continue;
                    }

                    bool rev = (cell.attr & ATTR_REVERSE) != 0;
                    bool bold = (cell.attr & ATTR_BOLD) != 0;
                    gfx::Color fg = resolve_term_color(cell.fg, pal, true, bold);
                    gfx::Color bg = resolve_term_color(cell.bg, pal, false, false);
                    if (rev) ui::swap(fg, bg);
                    if (cell.attr & ATTR_DIM) {
                        fg = blend_toward(fg, bg, 96);
                    }

                    if (cursor_here) {
                        int32_t px = text_area.x + c * cw;
                        if (focused_) {
                            ctx.fill_rect(gfx::Rect{px, py, cw, ch}, pal.cursor);
                            fg = pal.cursor_text;
                        } else {
                            ctx.stroke_rect(gfx::Rect{px, py, cw, ch}, 1, pal.cursor);
                        }
                        size_t n = encode_utf8(cell.cp, utf);
                        ctx.draw_text_len(*f, px, py, utf, n, fg);
                        c++;
                        continue;
                    }

                    if (cell.cp >= 0x21u && cell.cp <= 0x7eu) {
                        ascii_run.clear();
                        int32_t start_c = c;
                        TermColor run_fg_raw = cell.fg;
                        TermColor run_bg_raw = cell.bg;
                        uint16_t run_attr = cell.attr;
                        while (c < cols && c < static_cast<int32_t>(line.cells.size())) {
                            const TermCell &nc = line.cells[static_cast<size_t>(c)];
                            bool n_cur = (scroll_offset_ == 0 && screen_.cursor_visible() &&
                                          r == screen_.cursor_row() && c == screen_.cursor_col());
                            if (n_cur || nc.cp < 0x21u || nc.cp > 0x7eu ||
                                nc.fg != run_fg_raw || nc.bg != run_bg_raw ||
                                nc.attr != run_attr) {
                                break;
                            }
                            ascii_run.push_back(static_cast<char>(nc.cp));
                            c++;
                        }
                        int32_t rx = text_area.x + start_c * cw;
                        ctx.draw_text_len(*f, rx, py, ascii_run.c_str(), ascii_run.size(), fg);
                        if (run_attr & ATTR_UNDERLINE) {
                            ctx.fill_rect(gfx::Rect{rx, py + ch - 2,
                                                    static_cast<int32_t>(ascii_run.size()) * cw, 1},
                                          fg);
                        }
                        if (run_attr & ATTR_STRIKE) {
                            ctx.fill_rect(gfx::Rect{rx, py + ch / 2,
                                                    static_cast<int32_t>(ascii_run.size()) * cw, 1},
                                          fg);
                        }
                    } else {
                        int32_t px = text_area.x + c * cw;
                        size_t n = encode_utf8(cell.cp, utf);
                        ctx.draw_text_len(*f, px, py, utf, n, fg);
                        if (cell.attr & ATTR_UNDERLINE) {
                            ctx.fill_rect(gfx::Rect{px, py + ch - 2, cw, 1}, fg);
                        }
                        if (cell.attr & ATTR_STRIKE) {
                            ctx.fill_rect(gfx::Rect{px, py + ch / 2, cw, 1}, fg);
                        }
                        c++;
                    }
                }
            }
        }
        ctx.pop_clip();
    }

    paint_children(ctx);
}

ui::Widget *TerminalPane::hit_test(int32_t x, int32_t y) {
    if (!visible_ || !rect_has_pt(bounds_, x, y)) {
        return nullptr;
    }
    if (scrollbar_ && scrollbar_->visible()) {
        if (ui::Widget *hit = scrollbar_->hit_test(x, y)) {
            return hit;
        }
    }
    return this;
}

bool TerminalPane::on_pointer(const ui::PointerEvent &ev) {
    if (ev.kind == ui::PointerEventKind::Down && ev.button == ui::MouseButton::Right) {
        if (host_) host_->set_focus(this, false);
        if (on_context_menu) {
            on_context_menu(ev.x, ev.y);
            return true;
        }
        return false;
    }

    if (ev.kind == ui::PointerEventKind::Down && ev.button == ui::MouseButton::Left) {
        if (host_) host_->set_focus(this, false);
        size_t gr = 0;
        int32_t col = 0;
        if (point_to_cell(ev.x, ev.y, &gr, &col)) {
            if (ev.click_count == 2) {
                int32_t c0 = 0, c1 = 0;
                screen_.word_bounds_at(gr, col, &c0, &c1);
                sel_r0_ = sel_r1_ = gr;
                sel_c0_ = c0;
                sel_c1_ = c1;
                sel_has_ = true;
                sel_dragging_ = false;
            } else if (ev.click_count >= 3) {
                sel_r0_ = sel_r1_ = gr;
                sel_c0_ = 0;
                sel_c1_ = screen_.cols() - 1;
                sel_has_ = true;
                sel_dragging_ = false;
            } else {
                sel_r0_ = sel_r1_ = gr;
                sel_c0_ = sel_c1_ = col;
                sel_has_ = false;
                sel_dragging_ = true;
            }
            invalidate();
        }
        return true;
    }

    if (ev.kind == ui::PointerEventKind::Motion && sel_dragging_) {
        size_t gr = 0;
        int32_t col = 0;
        if (point_to_cell(ev.x, ev.y, &gr, &col)) {
            sel_r1_ = gr;
            sel_c1_ = col;
            sel_has_ = (sel_r0_ != sel_r1_ || sel_c0_ != sel_c1_);
            invalidate();
        }
        return true;
    }

    if (ev.kind == ui::PointerEventKind::Up && ev.button == ui::MouseButton::Left) {
        if (sel_dragging_) {
            sel_dragging_ = false;
            invalidate();
        }
        return true;
    }

    return false;
}

bool TerminalPane::on_wheel(const ui::WheelEvent &ev) {
    if (ev.dy == 0) return false;
    int32_t step = (ev.dy < 0) ? 3 : -3;
    int32_t max_sb = static_cast<int32_t>(screen_.scrollback_size());
    int32_t next = ui::clamp(scroll_offset_ + step, 0, max_sb);
    if (next != scroll_offset_) {
        scroll_offset_ = next;
        sync_scrollbar();
        invalidate();
    }
    return true;
}

bool TerminalPane::on_key(const ui::KeyEvent &ev) {
    if (ev.kind != ui::KeyEventKind::Down) {
        return false;
    }

    uint32_t mods = ev.modifiers & (ui::MOD_SHIFT | ui::MOD_CTRL | ui::MOD_ALT);

    /* Scrollback shortcuts: Shift+PageUp/PageDown/Home/End. */
    if (mods == ui::MOD_SHIFT) {
        int32_t max_sb = static_cast<int32_t>(screen_.scrollback_size());
        int32_t page = ui::max(1, screen_.rows() - 1);
        if (ev.keysym == XKB_KEY_Page_Up) {
            scroll_offset_ = ui::clamp(scroll_offset_ + page, 0, max_sb);
            sync_scrollbar();
            invalidate();
            return true;
        }
        if (ev.keysym == XKB_KEY_Page_Down) {
            scroll_offset_ = ui::clamp(scroll_offset_ - page, 0, max_sb);
            sync_scrollbar();
            invalidate();
            return true;
        }
        if (ev.keysym == XKB_KEY_Home) {
            scroll_offset_ = max_sb;
            sync_scrollbar();
            invalidate();
            return true;
        }
        if (ev.keysym == XKB_KEY_End) {
            scroll_offset_ = 0;
            sync_scrollbar();
            invalidate();
            return true;
        }
    }

    /* Copy / Paste: Ctrl+Shift+C / Ctrl+Shift+V. */
    if ((mods & (ui::MOD_CTRL | ui::MOD_SHIFT)) == (ui::MOD_CTRL | ui::MOD_SHIFT)) {
        if (ev.keysym == XKB_KEY_C || ev.keysym == XKB_KEY_c) {
            copy_selection();
            return true;
        }
        if (ev.keysym == XKB_KEY_V || ev.keysym == XKB_KEY_v) {
            paste_clipboard();
            return true;
        }
    }

    ui::String bytes;
    if (encode_key_event(ev, screen_.app_cursor_keys(), &bytes) && !bytes.empty()) {
        sel_has_ = false;
        send_input(bytes.c_str(), bytes.size());
        invalidate();
        return true;
    }
    return false;
}

} // namespace term
