#include "vt.hpp"

#include <stdio.h>
#include <string.h>

namespace term {

namespace {

uint32_t map_dec_line_drawing(uint32_t cp) {
    switch (cp) {
    case 'a':
        return 0x2592u; /* ▒ */
    case 'f':
        return 0x00b0u; /* ° */
    case 'g':
        return 0x00b1u; /* ± */
    case 'j':
        return 0x2518u; /* ┘ */
    case 'k':
        return 0x2510u; /* ┐ */
    case 'l':
        return 0x250cu; /* ┌ */
    case 'm':
        return 0x2514u; /* └ */
    case 'n':
        return 0x253cu; /* ┼ */
    case 'q':
        return 0x2500u; /* ─ */
    case 't':
        return 0x251cu; /* ├ */
    case 'u':
        return 0x2524u; /* ┤ */
    case 'v':
        return 0x2534u; /* ┴ */
    case 'w':
        return 0x252cu; /* ┬ */
    case 'x':
        return 0x2502u; /* │ */
    default:
        return cp;
    }
}

bool is_word_cp(uint32_t cp) {
    if (cp <= ' ') return false;
    if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
        cp == '_' || cp == '-' || cp == '.' || cp == '/' || cp == ':' || cp == '~' ||
        cp >= 0x80u) {
        return true;
    }
    return false;
}

} // namespace

size_t encode_utf8(uint32_t cp, char out[4]) {
    if (cp <= 0x7fu) {
        out[0] = static_cast<char>(cp);
        return 1;
    }
    if (cp <= 0x7ffu) {
        out[0] = static_cast<char>(0xc0u | (cp >> 6));
        out[1] = static_cast<char>(0x80u | (cp & 0x3fu));
        return 2;
    }
    if (cp <= 0xffffu) {
        out[0] = static_cast<char>(0xe0u | (cp >> 12));
        out[1] = static_cast<char>(0x80u | ((cp >> 6) & 0x3fu));
        out[2] = static_cast<char>(0x80u | (cp & 0x3fu));
        return 3;
    }
    if (cp <= 0x10ffffu) {
        out[0] = static_cast<char>(0xf0u | (cp >> 18));
        out[1] = static_cast<char>(0x80u | ((cp >> 12) & 0x3fu));
        out[2] = static_cast<char>(0x80u | ((cp >> 6) & 0x3fu));
        out[3] = static_cast<char>(0x80u | (cp & 0x3fu));
        return 4;
    }
    out[0] = '?';
    return 1;
}

VtScreen::VtScreen(int32_t cols, int32_t rows)
    : cols_(cols > 0 ? cols : 80),
      rows_(rows > 0 ? rows : 24),
      cursor_col_(0),
      cursor_row_(0),
      pending_wrap_(false),
      scroll_top_(0),
      scroll_bottom_(rows_ - 1),
      cur_fg_(TermColor::default_fg()),
      cur_bg_(TermColor::default_bg()),
      cur_attr_(0),
      cursor_visible_(true),
      auto_wrap_(true),
      origin_mode_(false),
      app_cursor_keys_(false),
      bracketed_paste_(false),
      g0_line_drawing_(false),
      using_alt_(false),
      dirty_(true),
      utf8_cp_(0),
      utf8_rem_(0),
      utf8_min_(0),
      state_(ParseState::Ground),
      csi_private_(false),
      csi_has_num_(false),
      csi_params_{},
      csi_subparams_{},
      csi_count_(0),
      csi_cur_(0),
      csi_inter_(0),
      esc_charset_slot_(0) {
    init_grid(main_grid_, cols_, rows_);
    init_grid(alt_grid_, cols_, rows_);
    empty_line_.cells.reserve(static_cast<size_t>(cols_));
    for (int32_t c = 0; c < cols_; c++) {
        empty_line_.cells.push_back(TermCell{});
    }
}

void VtScreen::init_grid(ui::Vec<TermLine> &grid, int32_t cols, int32_t rows) {
    grid.clear();
    grid.reserve(static_cast<size_t>(rows));
    for (int32_t r = 0; r < rows; r++) {
        TermLine line;
        line.cells.reserve(static_cast<size_t>(cols));
        for (int32_t c = 0; c < cols; c++) {
            line.cells.push_back(TermCell{});
        }
        grid.push_back(ui::move(line));
    }
}

TermCell VtScreen::blank_cell() const {
    TermCell cell;
    cell.cp = ' ';
    cell.fg = cur_fg_;
    cell.bg = cur_bg_;
    cell.attr = 0;
    return cell;
}

void VtScreen::clear_line_range(TermLine &line, int32_t c0, int32_t c1) {
    if (c0 < 0) c0 = 0;
    if (c1 > static_cast<int32_t>(line.cells.size())) c1 = static_cast<int32_t>(line.cells.size());
    TermCell b = blank_cell();
    for (int32_t c = c0; c < c1; c++) {
        line.cells[static_cast<size_t>(c)] = b;
    }
}

void VtScreen::reset(bool full) {
    cursor_col_ = 0;
    cursor_row_ = 0;
    pending_wrap_ = false;
    scroll_top_ = 0;
    scroll_bottom_ = rows_ - 1;
    cur_fg_ = TermColor::default_fg();
    cur_bg_ = TermColor::default_bg();
    cur_attr_ = 0;
    cursor_visible_ = true;
    auto_wrap_ = true;
    origin_mode_ = false;
    app_cursor_keys_ = false;
    bracketed_paste_ = false;
    g0_line_drawing_ = false;
    using_alt_ = false;
    utf8_cp_ = 0;
    utf8_rem_ = 0;
    state_ = ParseState::Ground;
    if (full) {
        init_grid(main_grid_, cols_, rows_);
        init_grid(alt_grid_, cols_, rows_);
        scrollback_.clear();
        title_.clear();
    }
    dirty_ = true;
}

void VtScreen::clear_scrollback() {
    scrollback_.clear();
    dirty_ = true;
}

void VtScreen::resize(int32_t new_cols, int32_t new_rows) {
    if (new_cols < 2) new_cols = 2;
    if (new_rows < 2) new_rows = 2;
    if (new_cols == cols_ && new_rows == rows_) {
        return;
    }

    auto resize_grid = [this, new_cols, new_rows](ui::Vec<TermLine> &grid, bool push_sb) {
        while (static_cast<int32_t>(grid.size()) > new_rows) {
            if (push_sb) {
                if (scrollback_.size() >= MAX_SCROLLBACK) {
                    scrollback_.erase(0);
                }
                scrollback_.push_back(ui::move(grid[0]));
            }
            grid.erase(0);
        }
        while (static_cast<int32_t>(grid.size()) < new_rows) {
            TermLine line;
            line.cells.reserve(static_cast<size_t>(new_cols));
            for (int32_t c = 0; c < new_cols; c++) {
                line.cells.push_back(TermCell{});
            }
            grid.push_back(ui::move(line));
        }
        for (size_t r = 0; r < grid.size(); r++) {
            TermLine &ln = grid[r];
            while (static_cast<int32_t>(ln.cells.size()) < new_cols) {
                ln.cells.push_back(TermCell{});
            }
            while (static_cast<int32_t>(ln.cells.size()) > new_cols) {
                ln.cells.pop_back();
            }
        }
    };

    resize_grid(main_grid_, !using_alt_);
    resize_grid(alt_grid_, false);

    empty_line_.cells.clear();
    for (int32_t c = 0; c < new_cols; c++) {
        empty_line_.cells.push_back(TermCell{});
    }

    cols_ = new_cols;
    rows_ = new_rows;
    scroll_top_ = 0;
    scroll_bottom_ = rows_ - 1;
    clamp_cursor();
    pending_wrap_ = false;
    dirty_ = true;
}

void VtScreen::clamp_cursor() {
    if (cursor_col_ < 0) cursor_col_ = 0;
    if (cursor_col_ >= cols_) cursor_col_ = cols_ - 1;
    int32_t min_r = origin_mode_ ? scroll_top_ : 0;
    int32_t max_r = origin_mode_ ? scroll_bottom_ : (rows_ - 1);
    if (cursor_row_ < min_r) cursor_row_ = min_r;
    if (cursor_row_ > max_r) cursor_row_ = max_r;
}

const TermLine &VtScreen::line_at(size_t global_row) const {
    size_t sb = scrollback_size();
    if (global_row < sb) {
        return scrollback_[global_row];
    }
    size_t sr = global_row - sb;
    const ui::Vec<TermLine> &g = active_grid();
    if (sr < g.size()) {
        return g[sr];
    }
    return empty_line_;
}

ui::String VtScreen::extract_text(size_t r0, int32_t c0, size_t r1, int32_t c1) const {
    size_t total = total_lines();
    if (total == 0) return ui::String();
    if (r0 > r1 || (r0 == r1 && c0 > c1)) {
        ui::swap(r0, r1);
        ui::swap(c0, c1);
    }
    if (r0 >= total) return ui::String();
    if (r1 >= total) r1 = total - 1;

    ui::String out;
    char utf[4];
    for (size_t r = r0; r <= r1; r++) {
        const TermLine &line = line_at(r);
        int32_t line_cols = static_cast<int32_t>(line.cells.size());
        int32_t sc = (r == r0) ? ui::max(0, c0) : 0;
        int32_t ec = (r == r1) ? ui::min(line_cols - 1, c1) : (line_cols - 1);
        if (sc <= ec && ec >= 0 && sc < line_cols) {
            int32_t last_non_space = sc - 1;
            for (int32_t c = sc; c <= ec; c++) {
                uint32_t cp = line.cells[static_cast<size_t>(c)].cp;
                if (cp != ' ' && cp != 0) {
                    last_non_space = c;
                }
            }
            if (r < r1 && line.wrapped) {
                last_non_space = ec;
            }
            for (int32_t c = sc; c <= last_non_space; c++) {
                uint32_t cp = line.cells[static_cast<size_t>(c)].cp;
                if (cp == 0) cp = ' ';
                size_t n = encode_utf8(cp, utf);
                out.append(utf, n);
            }
        }
        if (r < r1 && !line.wrapped) {
            out.push_back('\n');
        }
    }
    return out;
}

void VtScreen::word_bounds_at(size_t global_row, int32_t col, int32_t *out_c0,
                              int32_t *out_c1) const {
    const TermLine &line = line_at(global_row);
    int32_t line_cols = static_cast<int32_t>(line.cells.size());
    if (line_cols <= 0) {
        if (out_c0) *out_c0 = 0;
        if (out_c1) *out_c1 = 0;
        return;
    }
    col = ui::clamp(col, 0, line_cols - 1);
    bool target_word = is_word_cp(line.cells[static_cast<size_t>(col)].cp);
    int32_t c0 = col;
    int32_t c1 = col;
    while (c0 > 0 && is_word_cp(line.cells[static_cast<size_t>(c0 - 1)].cp) == target_word) {
        c0--;
    }
    while (c1 + 1 < line_cols &&
           is_word_cp(line.cells[static_cast<size_t>(c1 + 1)].cp) == target_word) {
        c1++;
    }
    if (out_c0) *out_c0 = c0;
    if (out_c1) *out_c1 = c1;
}

void VtScreen::scroll_up(int32_t top, int32_t bottom, int32_t count) {
    if (top < 0) top = 0;
    if (bottom >= rows_) bottom = rows_ - 1;
    if (top > bottom || count <= 0) return;
    if (count > bottom - top + 1) count = bottom - top + 1;

    ui::Vec<TermLine> &g = active_grid();
    bool record_sb = (!using_alt_ && top == 0 && bottom == rows_ - 1);

    for (int32_t i = 0; i < count; i++) {
        if (record_sb) {
            if (scrollback_.size() >= MAX_SCROLLBACK) {
                scrollback_.erase(0);
            }
            scrollback_.push_back(ui::move(g[static_cast<size_t>(top)]));
        }
        g.erase(static_cast<size_t>(top));
        TermLine blank;
        blank.cells.reserve(static_cast<size_t>(cols_));
        TermCell b = blank_cell();
        for (int32_t c = 0; c < cols_; c++) {
            blank.cells.push_back(b);
        }
        g.insert(static_cast<size_t>(bottom), ui::move(blank));
    }
    dirty_ = true;
}

void VtScreen::scroll_down(int32_t top, int32_t bottom, int32_t count) {
    if (top < 0) top = 0;
    if (bottom >= rows_) bottom = rows_ - 1;
    if (top > bottom || count <= 0) return;
    if (count > bottom - top + 1) count = bottom - top + 1;

    ui::Vec<TermLine> &g = active_grid();
    for (int32_t i = 0; i < count; i++) {
        g.erase(static_cast<size_t>(bottom));
        TermLine blank;
        blank.cells.reserve(static_cast<size_t>(cols_));
        TermCell b = blank_cell();
        for (int32_t c = 0; c < cols_; c++) {
            blank.cells.push_back(b);
        }
        g.insert(static_cast<size_t>(top), ui::move(blank));
    }
    dirty_ = true;
}

void VtScreen::newline_or_scroll() {
    pending_wrap_ = false;
    if (cursor_row_ == scroll_bottom_) {
        scroll_up(scroll_top_, scroll_bottom_, 1);
    } else if (cursor_row_ + 1 < rows_) {
        cursor_row_++;
    }
    dirty_ = true;
}

void VtScreen::reverse_index() {
    pending_wrap_ = false;
    if (cursor_row_ == scroll_top_) {
        scroll_down(scroll_top_, scroll_bottom_, 1);
    } else if (cursor_row_ > 0) {
        cursor_row_--;
    }
    dirty_ = true;
}

void VtScreen::put_codepoint(uint32_t cp) {
    if (g0_line_drawing_) {
        cp = map_dec_line_drawing(cp);
    }
    ui::Vec<TermLine> &g = active_grid();
    if (pending_wrap_) {
        if (auto_wrap_) {
            g[static_cast<size_t>(cursor_row_)].wrapped = true;
            cursor_col_ = 0;
            newline_or_scroll();
        } else {
            cursor_col_ = cols_ - 1;
        }
        pending_wrap_ = false;
    }

    TermCell &dst = g[static_cast<size_t>(cursor_row_)].cells[static_cast<size_t>(cursor_col_)];
    dst.cp = cp;
    dst.fg = cur_fg_;
    dst.bg = cur_bg_;
    dst.attr = cur_attr_;

    if (cursor_col_ + 1 >= cols_) {
        if (auto_wrap_) {
            pending_wrap_ = true;
        }
    } else {
        cursor_col_++;
    }
    dirty_ = true;
}

void VtScreen::save_cursor(SavedCursor &dst) const {
    dst.col = cursor_col_;
    dst.row = cursor_row_;
    dst.fg = cur_fg_;
    dst.bg = cur_bg_;
    dst.attr = cur_attr_;
    dst.origin_mode = origin_mode_;
    dst.auto_wrap = auto_wrap_;
    dst.g0_line_drawing = g0_line_drawing_;
}

void VtScreen::restore_cursor(const SavedCursor &src) {
    cursor_col_ = src.col;
    cursor_row_ = src.row;
    cur_fg_ = src.fg;
    cur_bg_ = src.bg;
    cur_attr_ = src.attr;
    origin_mode_ = src.origin_mode;
    auto_wrap_ = src.auto_wrap;
    g0_line_drawing_ = src.g0_line_drawing;
    pending_wrap_ = false;
    clamp_cursor();
    dirty_ = true;
}

void VtScreen::switch_alt_screen(bool enable) {
    if (enable == using_alt_) {
        return;
    }
    if (enable) {
        save_cursor(saved_main_);
        using_alt_ = true;
        init_grid(alt_grid_, cols_, rows_);
        cursor_col_ = 0;
        cursor_row_ = 0;
        pending_wrap_ = false;
    } else {
        using_alt_ = false;
        restore_cursor(saved_main_);
    }
    scroll_top_ = 0;
    scroll_bottom_ = rows_ - 1;
    dirty_ = true;
}

void VtScreen::handle_control(uint8_t b) {
    switch (b) {
    case 0x07: /* BEL */
        if (on_bell) on_bell();
        break;
    case 0x08: /* BS */
        pending_wrap_ = false;
        if (cursor_col_ > 0) {
            cursor_col_--;
            dirty_ = true;
        }
        break;
    case 0x09: { /* HT */
        pending_wrap_ = false;
        int32_t next_tab = ((cursor_col_ / 8) + 1) * 8;
        cursor_col_ = ui::min(cols_ - 1, next_tab);
        dirty_ = true;
        break;
    }
    case 0x0a: /* LF */
    case 0x0b: /* VT */
    case 0x0c: /* FF */
        active_grid()[static_cast<size_t>(cursor_row_)].wrapped = false;
        newline_or_scroll();
        break;
    case 0x0d: /* CR */
        pending_wrap_ = false;
        cursor_col_ = 0;
        dirty_ = true;
        break;
    case 0x0e: /* SO */
        g0_line_drawing_ = true;
        break;
    case 0x0f: /* SI */
        g0_line_drawing_ = false;
        break;
    default:
        break;
    }
}

void VtScreen::handle_escape(uint8_t b) {
    switch (b) {
    case '[':
        state_ = ParseState::CsiEntry;
        csi_private_ = false;
        csi_has_num_ = false;
        csi_count_ = 0;
        csi_cur_ = 0;
        csi_inter_ = 0;
        for (int32_t i = 0; i < MAX_CSI_PARAMS; i++) {
            csi_params_[i] = -1;
            csi_subparams_[i] = 0;
        }
        return;
    case ']':
        state_ = ParseState::OscString;
        osc_buf_.clear();
        return;
    case 'P': /* DCS */
    case '^': /* PM */
    case '_': /* APC */
        state_ = ParseState::IgnoreUntilSt;
        return;
    case '(':
    case ')':
    case '*':
    case '+':
        esc_charset_slot_ = b;
        state_ = ParseState::EscapeCharset;
        return;
    case '7':
        save_cursor(using_alt_ ? saved_alt_ : saved_main_);
        break;
    case '8':
        restore_cursor(using_alt_ ? saved_alt_ : saved_main_);
        break;
    case 'D': /* IND */
        newline_or_scroll();
        break;
    case 'E': /* NEL */
        cursor_col_ = 0;
        newline_or_scroll();
        break;
    case 'M': /* RI */
        reverse_index();
        break;
    case 'c': /* RIS */
        reset(true);
        break;
    default:
        break;
    }
    state_ = ParseState::Ground;
}

void VtScreen::handle_sgr() {
    if (csi_count_ == 0) {
        cur_fg_ = TermColor::default_fg();
        cur_bg_ = TermColor::default_bg();
        cur_attr_ = 0;
        return;
    }
    for (int32_t i = 0; i < csi_count_; i++) {
        int32_t p = csi_params_[i] < 0 ? 0 : csi_params_[i];
        if (p == 0) {
            cur_fg_ = TermColor::default_fg();
            cur_bg_ = TermColor::default_bg();
            cur_attr_ = 0;
        } else if (p == 1) {
            cur_attr_ |= ATTR_BOLD;
        } else if (p == 2) {
            cur_attr_ |= ATTR_DIM;
        } else if (p == 3) {
            cur_attr_ |= ATTR_ITALIC;
        } else if (p == 4) {
            cur_attr_ |= ATTR_UNDERLINE;
        } else if (p == 7) {
            cur_attr_ |= ATTR_REVERSE;
        } else if (p == 8) {
            cur_attr_ |= ATTR_HIDDEN;
        } else if (p == 9) {
            cur_attr_ |= ATTR_STRIKE;
        } else if (p == 22) {
            cur_attr_ &= static_cast<uint16_t>(~(ATTR_BOLD | ATTR_DIM));
        } else if (p == 23) {
            cur_attr_ &= static_cast<uint16_t>(~ATTR_ITALIC);
        } else if (p == 24) {
            cur_attr_ &= static_cast<uint16_t>(~ATTR_UNDERLINE);
        } else if (p == 27) {
            cur_attr_ &= static_cast<uint16_t>(~ATTR_REVERSE);
        } else if (p == 28) {
            cur_attr_ &= static_cast<uint16_t>(~ATTR_HIDDEN);
        } else if (p == 29) {
            cur_attr_ &= static_cast<uint16_t>(~ATTR_STRIKE);
        } else if (p >= 30 && p <= 37) {
            cur_fg_ = TermColor::indexed(static_cast<uint8_t>(p - 30));
        } else if (p == 39) {
            cur_fg_ = TermColor::default_fg();
        } else if (p >= 40 && p <= 47) {
            cur_bg_ = TermColor::indexed(static_cast<uint8_t>(p - 40));
        } else if (p == 49) {
            cur_bg_ = TermColor::default_bg();
        } else if (p >= 90 && p <= 97) {
            cur_fg_ = TermColor::indexed(static_cast<uint8_t>(8 + (p - 90)));
        } else if (p >= 100 && p <= 107) {
            cur_bg_ = TermColor::indexed(static_cast<uint8_t>(8 + (p - 100)));
        } else if ((p == 38 || p == 48) && i + 1 < csi_count_) {
            bool is_fg = (p == 38);
            int32_t mode = csi_params_[i + 1];
            if (mode == 5 && i + 2 < csi_count_) {
                int32_t idx = ui::clamp(csi_params_[i + 2], 0, 255);
                TermColor col = TermColor::indexed(static_cast<uint8_t>(idx));
                if (is_fg) cur_fg_ = col;
                else cur_bg_ = col;
                i += 2;
            } else if (mode == 2 && i + 4 < csi_count_) {
                uint8_t r = static_cast<uint8_t>(ui::clamp(csi_params_[i + 2], 0, 255));
                uint8_t g = static_cast<uint8_t>(ui::clamp(csi_params_[i + 3], 0, 255));
                uint8_t b = static_cast<uint8_t>(ui::clamp(csi_params_[i + 4], 0, 255));
                TermColor col = TermColor::rgb(r, g, b);
                if (is_fg) cur_fg_ = col;
                else cur_bg_ = col;
                i += 4;
            }
        }
    }
}

void VtScreen::handle_dec_mode(int32_t mode, bool set) {
    switch (mode) {
    case 1:
        app_cursor_keys_ = set;
        break;
    case 6:
        origin_mode_ = set;
        cursor_col_ = 0;
        cursor_row_ = origin_mode_ ? scroll_top_ : 0;
        pending_wrap_ = false;
        break;
    case 7:
        auto_wrap_ = set;
        break;
    case 25:
        cursor_visible_ = set;
        dirty_ = true;
        break;
    case 47:
    case 1047:
    case 1049:
        switch_alt_screen(set);
        break;
    case 2004:
        bracketed_paste_ = set;
        break;
    default:
        break;
    }
}

void VtScreen::handle_csi(uint8_t final_byte) {
    if (csi_has_num_ && csi_count_ < MAX_CSI_PARAMS) {
        csi_params_[csi_count_++] = csi_cur_;
    }

    auto param = [this](int32_t idx, int32_t def) -> int32_t {
        if (idx >= 0 && idx < csi_count_ && csi_params_[idx] > 0) {
            return csi_params_[idx];
        }
        return def;
    };
    auto param_zero = [this](int32_t idx, int32_t def) -> int32_t {
        if (idx >= 0 && idx < csi_count_ && csi_params_[idx] >= 0) {
            return csi_params_[idx];
        }
        return def;
    };

    if (csi_private_) {
        if (final_byte == 'h' || final_byte == 'l') {
            bool set = (final_byte == 'h');
            for (int32_t i = 0; i < csi_count_; i++) {
                if (csi_params_[i] >= 0) {
                    handle_dec_mode(csi_params_[i], set);
                }
            }
        }
        return;
    }

    ui::Vec<TermLine> &g = active_grid();
    switch (final_byte) {
    case 'A': /* CUU */
        pending_wrap_ = false;
        cursor_row_ -= param(0, 1);
        clamp_cursor();
        dirty_ = true;
        break;
    case 'B': /* CUD */
        pending_wrap_ = false;
        cursor_row_ += param(0, 1);
        clamp_cursor();
        dirty_ = true;
        break;
    case 'C': /* CUF */
        pending_wrap_ = false;
        cursor_col_ += param(0, 1);
        clamp_cursor();
        dirty_ = true;
        break;
    case 'D': /* CUB */
        pending_wrap_ = false;
        cursor_col_ -= param(0, 1);
        clamp_cursor();
        dirty_ = true;
        break;
    case 'E': /* CNL */
        pending_wrap_ = false;
        cursor_row_ += param(0, 1);
        cursor_col_ = 0;
        clamp_cursor();
        dirty_ = true;
        break;
    case 'F': /* CPL */
        pending_wrap_ = false;
        cursor_row_ -= param(0, 1);
        cursor_col_ = 0;
        clamp_cursor();
        dirty_ = true;
        break;
    case 'G': /* CHA */
        pending_wrap_ = false;
        cursor_col_ = param(0, 1) - 1;
        clamp_cursor();
        dirty_ = true;
        break;
    case 'd': /* VPA */
        pending_wrap_ = false;
        cursor_row_ = (origin_mode_ ? scroll_top_ : 0) + (param(0, 1) - 1);
        clamp_cursor();
        dirty_ = true;
        break;
    case 'H': /* CUP */
    case 'f': /* HVP */
        pending_wrap_ = false;
        cursor_row_ = (origin_mode_ ? scroll_top_ : 0) + (param(0, 1) - 1);
        cursor_col_ = param(1, 1) - 1;
        clamp_cursor();
        dirty_ = true;
        break;
    case 'J': { /* ED */
        int32_t mode = param_zero(0, 0);
        if (mode == 0) {
            clear_line_range(g[static_cast<size_t>(cursor_row_)], cursor_col_, cols_);
            for (int32_t r = cursor_row_ + 1; r < rows_; r++) {
                g[static_cast<size_t>(r)].wrapped = false;
                clear_line_range(g[static_cast<size_t>(r)], 0, cols_);
            }
        } else if (mode == 1) {
            for (int32_t r = 0; r < cursor_row_; r++) {
                g[static_cast<size_t>(r)].wrapped = false;
                clear_line_range(g[static_cast<size_t>(r)], 0, cols_);
            }
            clear_line_range(g[static_cast<size_t>(cursor_row_)], 0, cursor_col_ + 1);
        } else if (mode == 2 || mode == 3) {
            for (int32_t r = 0; r < rows_; r++) {
                g[static_cast<size_t>(r)].wrapped = false;
                clear_line_range(g[static_cast<size_t>(r)], 0, cols_);
            }
            if (mode == 3 && !using_alt_) {
                scrollback_.clear();
            }
        }
        dirty_ = true;
        break;
    }
    case 'K': { /* EL */
        int32_t mode = param_zero(0, 0);
        TermLine &ln = g[static_cast<size_t>(cursor_row_)];
        if (mode == 0) {
            clear_line_range(ln, cursor_col_, cols_);
        } else if (mode == 1) {
            clear_line_range(ln, 0, cursor_col_ + 1);
        } else if (mode == 2) {
            clear_line_range(ln, 0, cols_);
        }
        dirty_ = true;
        break;
    }
    case 'X': { /* ECH */
        int32_t n = param(0, 1);
        clear_line_range(g[static_cast<size_t>(cursor_row_)], cursor_col_,
                         ui::min(cols_, cursor_col_ + n));
        dirty_ = true;
        break;
    }
    case '@': { /* ICH */
        int32_t n = ui::min(param(0, 1), cols_ - cursor_col_);
        TermLine &ln = g[static_cast<size_t>(cursor_row_)];
        for (int32_t c = cols_ - 1; c >= cursor_col_ + n; c--) {
            ln.cells[static_cast<size_t>(c)] = ln.cells[static_cast<size_t>(c - n)];
        }
        clear_line_range(ln, cursor_col_, cursor_col_ + n);
        dirty_ = true;
        break;
    }
    case 'P': { /* DCH */
        int32_t n = ui::min(param(0, 1), cols_ - cursor_col_);
        TermLine &ln = g[static_cast<size_t>(cursor_row_)];
        for (int32_t c = cursor_col_; c < cols_ - n; c++) {
            ln.cells[static_cast<size_t>(c)] = ln.cells[static_cast<size_t>(c + n)];
        }
        clear_line_range(ln, cols_ - n, cols_);
        dirty_ = true;
        break;
    }
    case 'L': /* IL */
        if (cursor_row_ >= scroll_top_ && cursor_row_ <= scroll_bottom_) {
            scroll_down(cursor_row_, scroll_bottom_, param(0, 1));
        }
        break;
    case 'M': /* DL */
        if (cursor_row_ >= scroll_top_ && cursor_row_ <= scroll_bottom_) {
            scroll_up(cursor_row_, scroll_bottom_, param(0, 1));
        }
        break;
    case 'S': /* SU */
        scroll_up(scroll_top_, scroll_bottom_, param(0, 1));
        break;
    case 'T': /* SD */
        scroll_down(scroll_top_, scroll_bottom_, param(0, 1));
        break;
    case 'r': { /* DECSTBM */
        int32_t top = param(0, 1) - 1;
        int32_t bot = param(1, rows_) - 1;
        top = ui::clamp(top, 0, rows_ - 1);
        bot = ui::clamp(bot, 0, rows_ - 1);
        if (top < bot) {
            scroll_top_ = top;
            scroll_bottom_ = bot;
            cursor_col_ = 0;
            cursor_row_ = origin_mode_ ? scroll_top_ : 0;
            pending_wrap_ = false;
        }
        break;
    }
    case 's':
        save_cursor(using_alt_ ? saved_alt_ : saved_main_);
        break;
    case 'u':
        restore_cursor(using_alt_ ? saved_alt_ : saved_main_);
        break;
    case 'm':
        handle_sgr();
        dirty_ = true;
        break;
    case 'n': { /* DSR */
        int32_t code = param_zero(0, 0);
        if (code == 5 && on_reply) {
            on_reply("\x1b[0n", 4);
        } else if (code == 6 && on_reply) {
            char buf[32];
            int32_t r = (origin_mode_ ? (cursor_row_ - scroll_top_) : cursor_row_) + 1;
            int32_t c = cursor_col_ + 1;
            int n = snprintf(buf, sizeof(buf), "\x1b[%d;%dR", r, c);
            if (n > 0) on_reply(buf, static_cast<size_t>(n));
        }
        break;
    }
    case 'c': /* DA1 */
        if (csi_inter_ == 0 && on_reply) {
            on_reply("\x1b[?62;c", 7);
        }
        break;
    default:
        break;
    }
}

void VtScreen::handle_osc() {
    /* OSC 0;title or OSC 2;title updates tab title. */
    const char *s = osc_buf_.c_str();
    const char *semi = strchr(s, ';');
    if (!semi) return;
    int code = 0;
    for (const char *p = s; p < semi; p++) {
        if (*p < '0' || *p > '9') return;
        code = code * 10 + (*p - '0');
    }
    if (code == 0 || code == 2) {
        title_ = semi + 1;
        if (on_title) {
            on_title(title_.c_str());
        }
    }
}

void VtScreen::feed(const char *data, size_t len) {
    if (!data || len == 0) return;

    for (size_t i = 0; i < len; i++) {
        uint8_t b = static_cast<uint8_t>(data[i]);

        if (state_ == ParseState::OscString) {
            if (b == 0x07) {
                handle_osc();
                state_ = ParseState::Ground;
            } else if (b == 0x1b) {
                state_ = ParseState::OscEsc;
            } else if (b >= 0x20 || b >= 0x80) {
                if (osc_buf_.size() < 512) {
                    osc_buf_.push_back(static_cast<char>(b));
                }
            }
            continue;
        }
        if (state_ == ParseState::OscEsc) {
            if (b == '\\') {
                handle_osc();
                state_ = ParseState::Ground;
            } else {
                state_ = ParseState::Ground;
            }
            continue;
        }
        if (state_ == ParseState::IgnoreUntilSt) {
            if (b == 0x1b) {
                state_ = ParseState::IgnoreEsc;
            } else if (b == 0x07) {
                state_ = ParseState::Ground;
            }
            continue;
        }
        if (state_ == ParseState::IgnoreEsc) {
            state_ = (b == '\\') ? ParseState::Ground : ParseState::IgnoreUntilSt;
            continue;
        }

        /* C0 controls can interrupt escape/CSI sequences except CAN/SUB/ESC. */
        if (b == 0x1b) {
            utf8_rem_ = 0;
            state_ = ParseState::Escape;
            continue;
        }
        if (b == 0x18 || b == 0x1a) { /* CAN / SUB */
            utf8_rem_ = 0;
            state_ = ParseState::Ground;
            continue;
        }
        if (b < 0x20) {
            handle_control(b);
            continue;
        }
        if (b == 0x7f) {
            continue;
        }

        if (state_ == ParseState::Escape) {
            handle_escape(b);
            continue;
        }
        if (state_ == ParseState::EscapeCharset) {
            if (esc_charset_slot_ == '(') {
                g0_line_drawing_ = (b == '0');
            }
            state_ = ParseState::Ground;
            continue;
        }
        if (state_ == ParseState::CsiEntry || state_ == ParseState::CsiParam) {
            if (state_ == ParseState::CsiEntry && (b == '?' || b == '>' || b == '=' || b == '<')) {
                csi_private_ = (b == '?');
                state_ = ParseState::CsiParam;
                continue;
            }
            if (b >= '0' && b <= '9') {
                state_ = ParseState::CsiParam;
                if (!csi_has_num_) {
                    csi_has_num_ = true;
                    csi_cur_ = 0;
                }
                if (csi_cur_ < 100000) {
                    csi_cur_ = csi_cur_ * 10 + (b - '0');
                }
                continue;
            }
            if (b == ';' || b == ':') {
                state_ = ParseState::CsiParam;
                if (csi_count_ < MAX_CSI_PARAMS) {
                    csi_params_[csi_count_++] = csi_has_num_ ? csi_cur_ : -1;
                }
                csi_has_num_ = false;
                csi_cur_ = 0;
                continue;
            }
            if (b >= 0x20 && b <= 0x2f) {
                state_ = ParseState::CsiParam;
                csi_inter_ = b;
                continue;
            }
            if (b >= 0x40 && b <= 0x7e) {
                handle_csi(b);
                state_ = ParseState::Ground;
                continue;
            }
            state_ = ParseState::Ground;
            continue;
        }

        /* Ground state: UTF-8 decoding + glyph placement. */
        if (b < 0x80u) {
            utf8_rem_ = 0;
            put_codepoint(b);
        } else if (utf8_rem_ > 0 && (b & 0xc0u) == 0x80u) {
            utf8_cp_ = (utf8_cp_ << 6) | (b & 0x3fu);
            utf8_rem_--;
            if (utf8_rem_ == 0) {
                uint32_t cp = utf8_cp_;
                if (cp < utf8_min_ || (cp >= 0xd800u && cp <= 0xdfffu) || cp > 0x10ffffu) {
                    cp = 0xfffdu;
                }
                put_codepoint(cp);
            }
        } else {
            utf8_rem_ = 0;
            if ((b & 0xe0u) == 0xc0u) {
                utf8_cp_ = b & 0x1fu;
                utf8_rem_ = 1;
                utf8_min_ = 0x80u;
            } else if ((b & 0xf0u) == 0xe0u) {
                utf8_cp_ = b & 0x0fu;
                utf8_rem_ = 2;
                utf8_min_ = 0x800u;
            } else if ((b & 0xf8u) == 0xf0u) {
                utf8_cp_ = b & 0x07u;
                utf8_rem_ = 3;
                utf8_min_ = 0x10000u;
            } else {
                put_codepoint(0xfffdu);
            }
        }
    }
}

} // namespace term
