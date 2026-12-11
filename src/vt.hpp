#ifndef BRISA_TERMINAL_VT_HPP
#define BRISA_TERMINAL_VT_HPP

#include "base.hpp"

#include <stddef.h>
#include <stdint.h>

namespace term {

enum class ColorKind : uint8_t {
    DefaultFg = 0,
    DefaultBg = 1,
    Indexed = 2,
    Rgb = 3,
};

struct TermColor {
    ColorKind kind = ColorKind::DefaultFg;
    uint8_t index = 0;
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;

    static constexpr TermColor default_fg() { return TermColor{ColorKind::DefaultFg, 0, 0, 0, 0}; }
    static constexpr TermColor default_bg() { return TermColor{ColorKind::DefaultBg, 0, 0, 0, 0}; }
    static constexpr TermColor indexed(uint8_t idx) { return TermColor{ColorKind::Indexed, idx, 0, 0, 0}; }
    static constexpr TermColor rgb(uint8_t red, uint8_t green, uint8_t blue) {
        return TermColor{ColorKind::Rgb, 0, red, green, blue};
    }

    bool operator==(const TermColor &o) const {
        if (kind != o.kind) return false;
        if (kind == ColorKind::Indexed) return index == o.index;
        if (kind == ColorKind::Rgb) return r == o.r && g == o.g && b == o.b;
        return true;
    }
    bool operator!=(const TermColor &o) const { return !(*this == o); }
};

constexpr uint16_t ATTR_BOLD = 1u << 0;
constexpr uint16_t ATTR_DIM = 1u << 1;
constexpr uint16_t ATTR_ITALIC = 1u << 2;
constexpr uint16_t ATTR_UNDERLINE = 1u << 3;
constexpr uint16_t ATTR_REVERSE = 1u << 4;
constexpr uint16_t ATTR_HIDDEN = 1u << 5;
constexpr uint16_t ATTR_STRIKE = 1u << 6;

struct TermCell {
    uint32_t cp = ' ';
    TermColor fg = TermColor::default_fg();
    TermColor bg = TermColor::default_bg();
    uint16_t attr = 0;
};

struct TermLine {
    ui::Vec<TermCell> cells;
    bool wrapped = false;
};

/* VT100/xterm terminal emulator state machine, screen buffer, alt screen, and scrollback. */
class VtScreen {
  public:
    static constexpr size_t MAX_SCROLLBACK = 2000;

    VtScreen(int32_t cols = 80, int32_t rows = 24);

    void reset(bool full);
    void resize(int32_t cols, int32_t rows);

    int32_t cols() const { return cols_; }
    int32_t rows() const { return rows_; }
    int32_t cursor_col() const { return cursor_col_; }
    int32_t cursor_row() const { return cursor_row_; }
    bool cursor_visible() const { return cursor_visible_; }
    bool app_cursor_keys() const { return app_cursor_keys_; }
    bool bracketed_paste() const { return bracketed_paste_; }
    bool alt_screen_active() const { return using_alt_; }
    const ui::String &title() const { return title_; }

    /* Feeds raw PTY output bytes (UTF-8 + VT100/xterm escape sequences). */
    void feed(const char *data, size_t len);

    /* Scrollback access (0 = oldest scrollback line, total_lines()-1 = bottom screen row). */
    size_t scrollback_size() const { return using_alt_ ? 0 : scrollback_.size(); }
    size_t total_lines() const { return scrollback_size() + static_cast<size_t>(rows_); }
    const TermLine &line_at(size_t global_row) const;
    void clear_scrollback();

    /* Extracts UTF-8 plain text across inclusive global coordinates (r0,c0)..(r1,c1). */
    ui::String extract_text(size_t r0, int32_t c0, size_t r1, int32_t c1) const;

    /* Extracts word boundaries at (global_row, col) for double-click selection. */
    void word_bounds_at(size_t global_row, int32_t col, int32_t *out_c0, int32_t *out_c1) const;

    bool dirty() const { return dirty_; }
    void clear_dirty() { dirty_ = false; }

    ui::Callback<void(const char *data, size_t len)> on_reply;
    ui::Callback<void(const char *title)> on_title;
    ui::Callback<void()> on_bell;

  private:
    enum class ParseState : uint8_t {
        Ground = 0,
        Escape = 1,
        EscapeCharset = 2,
        CsiEntry = 3,
        CsiParam = 4,
        OscString = 5,
        OscEsc = 6,
        IgnoreUntilSt = 7,
        IgnoreEsc = 8,
    };

    struct SavedCursor {
        int32_t col = 0;
        int32_t row = 0;
        TermColor fg = TermColor::default_fg();
        TermColor bg = TermColor::default_bg();
        uint16_t attr = 0;
        bool origin_mode = false;
        bool auto_wrap = true;
        bool g0_line_drawing = false;
    };

    static constexpr int32_t MAX_CSI_PARAMS = 16;

    ui::Vec<TermLine> &active_grid() { return using_alt_ ? alt_grid_ : main_grid_; }
    const ui::Vec<TermLine> &active_grid() const { return using_alt_ ? alt_grid_ : main_grid_; }

    void init_grid(ui::Vec<TermLine> &grid, int32_t cols, int32_t rows);
    void clear_line_range(TermLine &line, int32_t c0, int32_t c1);
    TermCell blank_cell() const;

    void put_codepoint(uint32_t cp);
    void newline_or_scroll();
    void reverse_index();
    void scroll_up(int32_t top, int32_t bottom, int32_t count);
    void scroll_down(int32_t top, int32_t bottom, int32_t count);

    void handle_control(uint8_t b);
    void handle_escape(uint8_t b);
    void handle_csi(uint8_t final_byte);
    void handle_sgr();
    void handle_dec_mode(int32_t mode, bool set);
    void handle_osc();
    void save_cursor(SavedCursor &dst) const;
    void restore_cursor(const SavedCursor &src);
    void switch_alt_screen(bool enable);
    void clamp_cursor();

    int32_t cols_;
    int32_t rows_;
    int32_t cursor_col_;
    int32_t cursor_row_;
    bool pending_wrap_;
    int32_t scroll_top_;
    int32_t scroll_bottom_;

    TermColor cur_fg_;
    TermColor cur_bg_;
    uint16_t cur_attr_;

    bool cursor_visible_;
    bool auto_wrap_;
    bool origin_mode_;
    bool app_cursor_keys_;
    bool bracketed_paste_;
    bool g0_line_drawing_;
    bool using_alt_;
    bool dirty_;

    ui::Vec<TermLine> main_grid_;
    ui::Vec<TermLine> alt_grid_;
    ui::Vec<TermLine> scrollback_;
    TermLine empty_line_;

    SavedCursor saved_main_;
    SavedCursor saved_alt_;

    /* Streaming UTF-8 decoder state. */
    uint32_t utf8_cp_;
    uint8_t utf8_rem_;
    uint32_t utf8_min_;

    /* Escape / CSI / OSC parser state. */
    ParseState state_;
    bool csi_private_;
    bool csi_has_num_;
    int32_t csi_params_[MAX_CSI_PARAMS];
    int32_t csi_subparams_[MAX_CSI_PARAMS]; /* for colon or semicolon edge tracking */
    int32_t csi_count_;
    int32_t csi_cur_;
    uint8_t csi_inter_;
    uint8_t esc_charset_slot_;
    ui::String osc_buf_;
    ui::String title_;
};

/* Encodes a Unicode codepoint as UTF-8 into out[4] and returns byte length. */
size_t encode_utf8(uint32_t cp, char out[4]);

} // namespace term

#endif
