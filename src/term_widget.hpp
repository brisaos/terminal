#ifndef BRISA_TERMINAL_WIDGET_HPP
#define BRISA_TERMINAL_WIDGET_HPP

#include "loop.hpp"
#include "pty.hpp"
#include "theme.hpp"
#include "vt.hpp"
#include "widgets.hpp"

#include <stdint.h>

namespace term {

struct TerminalPalette {
    gfx::Color bg;
    gfx::Color fg;
    gfx::Color cursor;
    gfx::Color cursor_text;
    gfx::Color selection;
    gfx::Color border;
    gfx::Color ansi[16];
};

/* Returns a crisp Windows Terminal-inspired palette for the active theme mode. */
TerminalPalette palette_for_theme(ui::ThemeMode mode);

/* Resolves a TermColor against palette (indexed 0..255 or truecolor). */
gfx::Color resolve_term_color(const TermColor &c, const TerminalPalette &pal, bool is_fg,
                              bool bold);

/* Encodes a UI KeyEvent into VT100/xterm bytes. Returns true if bytes were produced. */
bool encode_key_event(const ui::KeyEvent &ev, bool app_cursor_keys, ui::String *out);

/* Interactive terminal pane widget combining VtScreen, PtyProcess, selection, and scrollbar. */
class TerminalPane : public ui::Widget {
  public:
    TerminalPane(ui::EventLoop *loop, uint32_t font_size = 14);
    ~TerminalPane() override;

    bool start_shell(const char *const argv[] = nullptr);

    VtScreen &screen() { return screen_; }
    const VtScreen &screen() const { return screen_; }
    PtyProcess &pty() { return pty_; }
    const PtyProcess &pty() const { return pty_; }

    const ui::String &tab_title() const { return tab_title_; }
    uint32_t font_size() const { return font_size_; }
    void set_font_size(uint32_t px);

    bool has_selection() const { return sel_has_; }
    bool copy_selection();
    void paste_clipboard();
    void clear_scrollback();
    void send_input(const char *data, size_t len);
    void poll_child_exit();

    /* Widget overrides. */
    ui::Size measure(ui::Size available) override;
    void arrange(gfx::Rect bounds) override;
    void paint(ui::PaintContext &ctx) override;
    ui::Widget *hit_test(int32_t x, int32_t y) override;
    bool on_pointer(const ui::PointerEvent &ev) override;
    bool on_wheel(const ui::WheelEvent &ev) override;
    bool on_key(const ui::KeyEvent &ev) override;

    ui::Callback<void(const char *title)> on_title_changed;
    ui::Callback<void(int exit_code)> on_process_exited;
    ui::Callback<void(int32_t x, int32_t y)> on_context_menu;

  private:
    static constexpr int32_t PAD_X = 10;
    static constexpr int32_t PAD_Y = 8;
    static constexpr int32_t SCROLLBAR_W = 10;

    void compute_cell_metrics(uint32_t scale_120, int32_t *out_cw, int32_t *out_ch) const;
    void update_grid_for_bounds();
    void sync_scrollbar();
    void clamp_scroll();
    bool point_to_cell(int32_t x, int32_t y, size_t *out_global_row, int32_t *out_col) const;
    bool is_cell_selected(size_t global_row, int32_t col) const;
    void handle_pty_readable();
    void handle_pty_exit();

    ui::EventLoop *loop_;
    VtScreen screen_;
    PtyProcess pty_;
    uint64_t pty_watch_id_;
    uint32_t font_size_;

    int32_t cell_w_;
    int32_t cell_h_;
    int32_t scroll_offset_; /* 0 = bottom (live screen), >0 = lines scrolled up into scrollback */

    bool sel_dragging_;
    bool sel_has_;
    size_t sel_r0_;
    int32_t sel_c0_;
    size_t sel_r1_;
    int32_t sel_c1_;

    ui::ScrollBar *scrollbar_;
    bool syncing_scrollbar_;
    ui::String tab_title_;
    bool exit_notified_;
};

} // namespace term

#endif
