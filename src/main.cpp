#include "a11y.hpp"
#include "animation.hpp"
#include "app.hpp"
#include "font_manager.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "layout.hpp"
#include "term_widget.hpp"
#include "theme.hpp"
#include "widgets.hpp"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/signalfd.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {

struct Options {
    bool has_theme = false;
    ui::ThemeMode theme = ui::ThemeMode::Light;
    bool has_accent = false;
    gfx::Color accent = ui::DEFAULT_ACCENT_LIGHT;
    const char *lang = nullptr;
    float text_scale = 1.0f;
    uint32_t font_size = 14;
    int32_t width = 760;
    int32_t height = 520;
    bool maximized = false;
    bool no_anim = false;
    bool verbose = false;
    const char *const *cmd_argv = nullptr;
};

bool read_trimmed_line(const char *path, char *buf, size_t sz) {
    if (!path || !buf || sz == 0) return false;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool ok = (fgets(buf, static_cast<int>(sz), f) != nullptr);
    fclose(f);
    if (!ok) {
        buf[0] = '\0';
        return false;
    }
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ')) {
        buf[--len] = '\0';
    }
    return len > 0;
}

bool parse_hex_color(const char *s, gfx::Color *out) {
    if (!s || !out) return false;
    if (s[0] == '#') s++;
    if (strlen(s) != 6) return false;
    char *end = nullptr;
    unsigned long v = strtoul(s, &end, 16);
    if (!end || *end != '\0') return false;
    *out = gfx::Color::rgb(static_cast<uint8_t>((v >> 16) & 0xffu),
                           static_cast<uint8_t>((v >> 8) & 0xffu),
                           static_cast<uint8_t>(v & 0xffu));
    return true;
}

bool parse_theme_mode(const char *s, ui::ThemeMode *out) {
    if (!s || !out) return false;
    if (strcmp(s, "light") == 0) {
        *out = ui::ThemeMode::Light;
        return true;
    }
    if (strcmp(s, "dark") == 0) {
        *out = ui::ThemeMode::Dark;
        return true;
    }
    if (strcmp(s, "hc") == 0 || strcmp(s, "high-contrast") == 0) {
        *out = ui::ThemeMode::HighContrast;
        return true;
    }
    return false;
}

const char *theme_mode_name(ui::ThemeMode m) {
    switch (m) {
    case ui::ThemeMode::Dark:
        return "dark";
    case ui::ThemeMode::HighContrast:
        return "hc";
    default:
        return "light";
    }
}

void usage() {
    printf("Usage: terminal [--theme light|dark|hc] [--lang en|es] [--accent RRGGBB]\n"
           "                [--font-size N] [--text-scale F] [--width W] [--height H]\n"
           "                [--maximized] [--no-anim] [-v] [-e CMD...]\n");
}

bool is_spanish() {
    return strcmp(ui::i18n().current_locale(), "es") == 0;
}

const char *t_str(const char *en, const char *es) {
    return is_spanish() ? es : en;
}

/* Mica window backdrop container. */
class MicaRoot : public ui::Column {
  public:
    MicaRoot() { set_cross_align(ui::Align::Stretch); }

    void paint(ui::PaintContext &ctx) override {
        const ui::ThemeTokens &th = ui::active_theme();
        gfx::Rect phys = ctx.to_phys_rect(bounds());
        ui::draw_mica_backdrop(ctx.canvas(), phys, th);
        paint_children(ctx);
    }
};

struct TabEntry {
    term::TerminalPane *pane = nullptr;
    ui::String title;
    gfx::Rect tab_rect;
    gfx::Rect close_rect;
};

class TerminalWindowController;

/* Windows Terminal-inspired Fluent tab bar widget. */
class TabStripBar : public ui::Widget {
  public:
    static constexpr int32_t HEIGHT = 38;

    TabStripBar()
        : hovered_tab_(-1),
          hovered_close_(-1),
          hovered_add_(false),
          hovered_theme_(false),
          hovered_menu_(false) {
        set_fixed_height(HEIGHT);
    }

    void sync_tabs(const ui::Vec<term::TerminalPane *> &panes, int32_t active_idx) {
        tabs_.clear();
        for (size_t i = 0; i < panes.size(); i++) {
            TabEntry e;
            e.pane = panes[i];
            e.title = panes[i]->tab_title();
            tabs_.push_back(ui::move(e));
        }
        active_idx_ = active_idx;
        layout_rects();
        invalidate();
    }

    ui::Size measure(ui::Size available) override {
        return apply_constraints(ui::Size{ui::max(280, available.w), HEIGHT});
    }

    void arrange(gfx::Rect bounds) override {
        Widget::arrange(bounds);
        layout_rects();
    }

    void paint(ui::PaintContext &ctx) override {
        const ui::ThemeTokens &th = ui::active_theme();
        int32_t right_reserved = 68;
        int32_t add_w = 30;
        (void)right_reserved;
        (void)add_w;

        /* Draw tabs. */
        const gfx::Font *f = ui::fonts().get_style(ui::TextStyle::Caption, ctx.scale_120());
        int32_t lh = f ? ui::phys_to_logical(f->line_height(), ctx.scale_120()) : 14;

        for (size_t i = 0; i < tabs_.size(); i++) {
            int32_t idx = static_cast<int32_t>(i);
            bool active = (idx == active_idx_);
            bool hov = (idx == hovered_tab_);
            const gfx::Rect &tr = tabs_[i].tab_rect;
            if (tr.w <= 0) continue;

            gfx::Color bg = active ? th.card_bg
                                   : (hov ? th.ctrl_hover : gfx::Color::rgba(0, 0, 0, 0));
            if (bg.a > 0) {
                ctx.fill_rounded_rect(tr, th.radius_control, bg);
            }
            if (active) {
                ctx.stroke_rounded_rect(tr, th.radius_control, th.border_width, th.ctrl_border);
                ctx.fill_rect(gfx::Rect{tr.x + 8, tr.y + tr.h - 2, ui::max(0, tr.w - 16), 2},
                              th.accent);
            }

            ui::icons().draw(ctx, "terminal", tr.x + 8, tr.y + (tr.h - 14) / 2, 14,
                             active ? th.accent : th.text_secondary);

            if (f && f->valid()) {
                int32_t tx = tr.x + 26;
                int32_t tw = ui::max(0, tabs_[i].close_rect.x - tx - 4);
                if (tw > 4 && ctx.push_clip(gfx::Rect{tx, tr.y, tw, tr.h})) {
                    ctx.draw_text(*f, tx, tr.y + (tr.h - lh) / 2, tabs_[i].title.c_str(),
                                  active ? th.text_primary : th.text_secondary);
                    ctx.pop_clip();
                }
            }

            const gfx::Rect &cr = tabs_[i].close_rect;
            if (hovered_close_ == idx) {
                ctx.fill_rounded_rect(cr, 4, th.ctrl_pressed);
            }
            ui::icons().draw(ctx, "close", cr.x + (cr.w - 10) / 2, cr.y + (cr.h - 10) / 2, 10,
                             (active || hovered_close_ == idx) ? th.text_primary
                                                               : th.text_secondary);
        }

        /* '+' New tab button. */
        if (hovered_add_) {
            ctx.fill_rounded_rect(add_rect_, th.radius_control, th.ctrl_hover);
        }
        ui::icons().draw(ctx, "plus", add_rect_.x + (add_rect_.w - 14) / 2,
                         add_rect_.y + (add_rect_.h - 14) / 2, 14, th.text_primary);

        /* Right-side Theme toggle + Menu buttons. */
        if (hovered_theme_) {
            ctx.fill_rounded_rect(theme_rect_, th.radius_control, th.ctrl_hover);
        }
        const char *theme_ico = (th.mode == ui::ThemeMode::Dark) ? "sun" : "moon";
        ui::icons().draw(ctx, theme_ico, theme_rect_.x + (theme_rect_.w - 14) / 2,
                         theme_rect_.y + (theme_rect_.h - 14) / 2, 14, th.text_primary);

        if (hovered_menu_) {
            ctx.fill_rounded_rect(menu_rect_, th.radius_control, th.ctrl_hover);
        }
        ui::icons().draw(ctx, "menu", menu_rect_.x + (menu_rect_.w - 14) / 2,
                         menu_rect_.y + (menu_rect_.h - 14) / 2, 14, th.text_primary);
    }

    bool on_pointer(const ui::PointerEvent &ev) override {
        if (ev.kind == ui::PointerEventKind::Leave) {
            if (hovered_tab_ != -1 || hovered_close_ != -1 || hovered_add_ || hovered_theme_ ||
                hovered_menu_) {
                hovered_tab_ = -1;
                hovered_close_ = -1;
                hovered_add_ = false;
                hovered_theme_ = false;
                hovered_menu_ = false;
                invalidate();
            }
            return false;
        }

        if (ev.kind == ui::PointerEventKind::Motion) {
            int32_t nt = -1;
            int32_t nc = -1;
            for (size_t i = 0; i < tabs_.size(); i++) {
                if (rect_has(tabs_[i].close_rect, ev.x, ev.y)) {
                    nc = static_cast<int32_t>(i);
                    nt = static_cast<int32_t>(i);
                    break;
                }
                if (rect_has(tabs_[i].tab_rect, ev.x, ev.y)) {
                    nt = static_cast<int32_t>(i);
                    break;
                }
            }
            bool na = rect_has(add_rect_, ev.x, ev.y);
            bool nth = rect_has(theme_rect_, ev.x, ev.y);
            bool nm = rect_has(menu_rect_, ev.x, ev.y);
            if (nt != hovered_tab_ || nc != hovered_close_ || na != hovered_add_ ||
                nth != hovered_theme_ || nm != hovered_menu_) {
                hovered_tab_ = nt;
                hovered_close_ = nc;
                hovered_add_ = na;
                hovered_theme_ = nth;
                hovered_menu_ = nm;
                invalidate();
            }
            return true;
        }

        if (ev.kind == ui::PointerEventKind::Down && ev.button == ui::MouseButton::Left) {
            for (size_t i = 0; i < tabs_.size(); i++) {
                if (rect_has(tabs_[i].close_rect, ev.x, ev.y)) {
                    if (on_close_tab) on_close_tab(static_cast<int32_t>(i));
                    return true;
                }
                if (rect_has(tabs_[i].tab_rect, ev.x, ev.y)) {
                    if (on_select_tab) on_select_tab(static_cast<int32_t>(i));
                    return true;
                }
            }
            if (rect_has(add_rect_, ev.x, ev.y)) {
                if (on_new_tab) on_new_tab();
                return true;
            }
            if (rect_has(theme_rect_, ev.x, ev.y)) {
                if (on_toggle_theme) on_toggle_theme();
                return true;
            }
            if (rect_has(menu_rect_, ev.x, ev.y)) {
                if (on_open_menu) on_open_menu(menu_rect_.x, menu_rect_.y + menu_rect_.h + 2);
                return true;
            }
        }
        return false;
    }

    ui::Callback<void(int32_t idx)> on_select_tab;
    ui::Callback<void(int32_t idx)> on_close_tab;
    ui::Callback<void()> on_new_tab;
    ui::Callback<void()> on_toggle_theme;
    ui::Callback<void(int32_t x, int32_t y)> on_open_menu;

  private:
    static bool rect_has(gfx::Rect r, int32_t x, int32_t y) {
        return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
    }

    void layout_rects() {
        int32_t x = bounds_.x + 8;
        int32_t y = bounds_.y + 4;
        int32_t h = bounds_.h - 8;

        menu_rect_ = gfx::Rect{bounds_.x + bounds_.w - 34, y, 28, h};
        theme_rect_ = gfx::Rect{menu_rect_.x - 32, y, 28, h};

        int32_t avail_for_tabs = theme_rect_.x - x - 36;
        int32_t n = static_cast<int32_t>(tabs_.size());
        int32_t tw = (n > 0) ? ui::clamp(avail_for_tabs / n - 4, 72, 184) : 140;

        for (int32_t i = 0; i < n; i++) {
            gfx::Rect tr{x, y, tw, h};
            tabs_[static_cast<size_t>(i)].tab_rect = tr;
            tabs_[static_cast<size_t>(i)].close_rect =
                gfx::Rect{tr.x + tr.w - 22, tr.y + (tr.h - 18) / 2, 18, 18};
            x += tw + 4;
        }
        add_rect_ = gfx::Rect{x + 2, y, 28, h};
    }

    ui::Vec<TabEntry> tabs_;
    int32_t active_idx_ = 0;
    gfx::Rect add_rect_{};
    gfx::Rect theme_rect_{};
    gfx::Rect menu_rect_{};
    int32_t hovered_tab_;
    int32_t hovered_close_;
    bool hovered_add_;
    bool hovered_theme_;
    bool hovered_menu_;
};

class TerminalAppState {
  public:
    ui::App app;
    ui::Window *win = nullptr;
    ui::WidgetHost host;
    Options opts;

    MicaRoot *root = nullptr;
    TabStripBar *tab_bar = nullptr;
    ui::Box *pane_slot = nullptr;
    ui::ContextMenu *ctx_menu = nullptr;

    ui::Vec<term::TerminalPane *> panes;
    int32_t active_idx = -1;
    bool ready_printed = false;

    ~TerminalAppState() {
        delete ctx_menu;
        ctx_menu = nullptr;
        /* pane_slot only holds the active pane as a child; delete all panes cleanly. */
        if (pane_slot && active_idx >= 0 && static_cast<size_t>(active_idx) < panes.size()) {
            pane_slot->remove_child(panes[static_cast<size_t>(active_idx)]);
        }
        for (size_t i = 0; i < panes.size(); i++) {
            delete panes[i];
        }
        panes.clear();
    }

    term::TerminalPane *active_pane() const {
        if (active_idx < 0 || static_cast<size_t>(active_idx) >= panes.size()) {
            return nullptr;
        }
        return panes[static_cast<size_t>(active_idx)];
    }

    void apply_theme(ui::ThemeMode mode) {
        if (mode == ui::ThemeMode::HighContrast) {
            ui::a11y().set_high_contrast(true);
        } else {
            if (ui::a11y().high_contrast()) {
                ui::a11y().set_high_contrast(false);
            }
            if (opts.has_accent) {
                ui::set_theme(mode, opts.accent);
            } else {
                ui::set_theme(mode);
            }
        }
        host.invalidate_all();
    }

    void toggle_light_dark() {
        ui::ThemeMode cur = ui::active_theme_mode();
        apply_theme(cur == ui::ThemeMode::Dark ? ui::ThemeMode::Light : ui::ThemeMode::Dark);
    }

    void select_tab(int32_t idx) {
        if (idx < 0 || static_cast<size_t>(idx) >= panes.size() || idx == active_idx) {
            return;
        }
        if (pane_slot) {
            if (term::TerminalPane *old = active_pane()) {
                pane_slot->remove_child(old);
            }
            active_idx = idx;
            term::TerminalPane *next = active_pane();
            next->set_flex(1.0f);
            pane_slot->add_child(next);
            host.set_focus(next, false);
            host.mark_layout_dirty();
            host.invalidate_all();
        }
        if (tab_bar) {
            tab_bar->sync_tabs(panes, active_idx);
        }
        if (win && active_pane()) {
            win->set_title(active_pane()->tab_title().c_str());
        }
    }

    void new_tab(const char *const argv[] = nullptr) {
        auto *pane = new term::TerminalPane(&app.loop(), opts.font_size);
        pane->set_flex(1.0f);
        pane->on_title_changed = [this, pane](const char *title) {
            if (tab_bar) tab_bar->sync_tabs(panes, active_idx);
            if (win && pane == active_pane() && title && title[0]) {
                win->set_title(title);
            }
        };
        pane->on_process_exited = [this, pane](int exit_code) {
            if (exit_code == 0) {
                app.loop().post_idle([this, pane]() {
                    for (size_t i = 0; i < panes.size(); i++) {
                        if (panes[i] == pane) {
                            close_tab(static_cast<int32_t>(i));
                            break;
                        }
                    }
                });
            }
        };
        pane->on_context_menu = [this](int32_t x, int32_t y) { open_context_menu(x, y); };

        panes.push_back(pane);
        int32_t new_idx = static_cast<int32_t>(panes.size() - 1);
        select_tab(new_idx);
        if (host.window()) {
            host.layout(host.window()->width(), host.window()->height());
        }
        pane->start_shell(argv);
    }

    void close_tab(int32_t idx) {
        if (idx < 0 || static_cast<size_t>(idx) >= panes.size()) {
            return;
        }
        if (panes.size() == 1) {
            app.quit(0);
            return;
        }
        term::TerminalPane *victim = panes[static_cast<size_t>(idx)];
        if (idx == active_idx && pane_slot) {
            pane_slot->remove_child(victim);
        }
        panes.erase(static_cast<size_t>(idx));
        delete victim;

        if (active_idx >= static_cast<int32_t>(panes.size())) {
            active_idx = static_cast<int32_t>(panes.size()) - 1;
        } else if (idx < active_idx) {
            active_idx--;
        }
        int32_t target = active_idx;
        active_idx = -1;
        select_tab(target);
    }

    void zoom_all(int32_t delta) {
        uint32_t base = active_pane() ? active_pane()->font_size() : opts.font_size;
        uint32_t next = (delta == 0) ? 14u
                                     : static_cast<uint32_t>(
                                           ui::clamp(static_cast<int32_t>(base) + delta, 10, 26));
        opts.font_size = next;
        for (size_t i = 0; i < panes.size(); i++) {
            panes[i]->set_font_size(next);
        }
    }

    void rebuild_context_menu() {
        delete ctx_menu;
        ctx_menu = new ui::ContextMenu();

        bool can_copy = active_pane() && active_pane()->has_selection();
        ctx_menu->add_item(ui::MenuItem::action(
            ui::tr("edit.copy"),
            [this]() {
                if (active_pane()) active_pane()->copy_selection();
            },
            "Ctrl+Shift+C", can_copy));
        ctx_menu->add_item(ui::MenuItem::action(
            ui::tr("edit.paste"),
            [this]() {
                if (active_pane()) active_pane()->paste_clipboard();
            },
            "Ctrl+Shift+V"));
        ctx_menu->add_item(ui::MenuItem::sep());
        ctx_menu->add_item(ui::MenuItem::action(
            t_str("New Tab", "Nueva pestaña"), [this]() { new_tab(); }, "Ctrl+Shift+T"));
        ctx_menu->add_item(ui::MenuItem::action(
            t_str("Close Tab", "Cerrar pestaña"), [this]() { close_tab(active_idx); },
            "Ctrl+Shift+W"));
        ctx_menu->add_item(ui::MenuItem::action(t_str("Clear Scrollback", "Limpiar historial"),
                                                [this]() {
                                                    if (active_pane()) {
                                                        active_pane()->clear_scrollback();
                                                    }
                                                }));
        ctx_menu->add_item(ui::MenuItem::sep());
        ctx_menu->add_item(ui::MenuItem::action(
            t_str("Zoom In", "Acercar"), [this]() { zoom_all(2); }, "Ctrl+="));
        ctx_menu->add_item(ui::MenuItem::action(
            t_str("Zoom Out", "Alejar"), [this]() { zoom_all(-2); }, "Ctrl+-"));
        ctx_menu->add_item(ui::MenuItem::action(
            t_str("Reset Zoom", "Restablecer zoom"), [this]() { zoom_all(0); }, "Ctrl+0"));
        ctx_menu->add_item(ui::MenuItem::sep());
        ctx_menu->add_item(ui::MenuItem::action(
            ui::tr("theme.light"), [this]() { apply_theme(ui::ThemeMode::Light); }));
        ctx_menu->add_item(ui::MenuItem::action(
            ui::tr("theme.dark"), [this]() { apply_theme(ui::ThemeMode::Dark); }));
        ctx_menu->add_item(ui::MenuItem::action(
            ui::tr("theme.high_contrast"), [this]() { apply_theme(ui::ThemeMode::HighContrast); }));
    }

    void open_context_menu(int32_t x, int32_t y) {
        rebuild_context_menu();
        if (ctx_menu) {
            ctx_menu->show_at(&host, x, y);
        }
    }

    bool handle_global_shortcut(const ui::KeyEvent &ev) {
        if (ev.kind != ui::KeyEventKind::Down) return false;
        uint32_t mods = ev.modifiers & (ui::MOD_CTRL | ui::MOD_SHIFT | ui::MOD_ALT);

        if ((mods & (ui::MOD_CTRL | ui::MOD_SHIFT)) == (ui::MOD_CTRL | ui::MOD_SHIFT)) {
            if (ev.keysym == XKB_KEY_T || ev.keysym == XKB_KEY_t) {
                new_tab();
                return true;
            }
            if (ev.keysym == XKB_KEY_W || ev.keysym == XKB_KEY_w) {
                close_tab(active_idx);
                return true;
            }
        }
        if ((mods & ui::MOD_CTRL) && !(mods & ui::MOD_ALT)) {
            if (ev.keysym == XKB_KEY_Tab || ev.keysym == XKB_KEY_ISO_Left_Tab) {
                if (panes.size() > 1) {
                    int32_t n = static_cast<int32_t>(panes.size());
                    int32_t delta = (mods & ui::MOD_SHIFT) ? -1 : 1;
                    select_tab((active_idx + delta + n) % n);
                }
                return true;
            }
            if (ev.keysym == XKB_KEY_equal || ev.keysym == XKB_KEY_plus ||
                ev.keysym == XKB_KEY_KP_Add) {
                zoom_all(2);
                return true;
            }
            if (ev.keysym == XKB_KEY_minus || ev.keysym == XKB_KEY_KP_Subtract) {
                zoom_all(-2);
                return true;
            }
            if (ev.keysym == XKB_KEY_0 || ev.keysym == XKB_KEY_KP_0) {
                zoom_all(0);
                return true;
            }
        }
        if (mods == ui::MOD_ALT && ev.keysym >= XKB_KEY_1 && ev.keysym <= XKB_KEY_9) {
            int32_t idx = static_cast<int32_t>(ev.keysym - XKB_KEY_1);
            if (idx < static_cast<int32_t>(panes.size())) {
                select_tab(idx);
            }
            return true;
        }
        return false;
    }

    void poll_all_children() {
        for (size_t i = 0; i < panes.size(); i++) {
            panes[i]->poll_child_exit();
        }
    }
};

} // namespace

int main(int argc, char **argv) {
    Options opts;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        } else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
            if (!parse_theme_mode(argv[++i], &opts.theme)) {
                printf("[ERR] terminal: invalid theme '%s'\n", argv[i]);
                return 1;
            }
            opts.has_theme = true;
        } else if (strcmp(argv[i], "--accent") == 0 && i + 1 < argc) {
            if (!parse_hex_color(argv[++i], &opts.accent)) {
                printf("[ERR] terminal: invalid accent '%s'\n", argv[i]);
                return 1;
            }
            opts.has_accent = true;
        } else if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc) {
            opts.lang = argv[++i];
        } else if (strcmp(argv[i], "--font-size") == 0 && i + 1 < argc) {
            opts.font_size = static_cast<uint32_t>(ui::clamp(atoi(argv[++i]), 10, 26));
        } else if (strcmp(argv[i], "--text-scale") == 0 && i + 1 < argc) {
            opts.text_scale = static_cast<float>(atof(argv[++i]));
        } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            int32_t w = atoi(argv[++i]);
            if (w >= 280 && w <= 4096) opts.width = w;
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            int32_t h = atoi(argv[++i]);
            if (h >= 200 && h <= 4096) opts.height = h;
        } else if (strcmp(argv[i], "--maximized") == 0) {
            opts.maximized = true;
        } else if (strcmp(argv[i], "--no-anim") == 0) {
            opts.no_anim = true;
        } else if (strcmp(argv[i], "-v") == 0) {
            opts.verbose = true;
        } else if (strcmp(argv[i], "-e") == 0 || strcmp(argv[i], "--") == 0) {
            if (i + 1 < argc) {
                opts.cmd_argv = &argv[i + 1];
            }
            break;
        } else if (argv[i][0] != '-') {
            opts.cmd_argv = &argv[i];
            break;
        } else {
            usage();
            return 1;
        }
    }

    const char *rt = getenv("XDG_RUNTIME_DIR");
    const char *state_dir = (rt && rt[0]) ? rt : "/tmp";
    if (!opts.has_theme) {
        char buf[64] = {};
        ui::String p = ui::String::format("%s/theme.conf", state_dir);
        if (read_trimmed_line(p.c_str(), buf, sizeof(buf))) {
            parse_theme_mode(buf, &opts.theme);
        }
    }
    if (!opts.has_accent) {
        char buf[64] = {};
        ui::String p = ui::String::format("%s/accent.conf", state_dir);
        if (read_trimmed_line(p.c_str(), buf, sizeof(buf)) && parse_hex_color(buf, &opts.accent)) {
            opts.has_accent = true;
        }
    }

    if (opts.theme == ui::ThemeMode::HighContrast) {
        ui::a11y().set_high_contrast(true);
    } else if (opts.has_accent) {
        ui::set_theme(opts.theme, opts.accent);
    } else {
        ui::set_theme(opts.theme);
    }
    if (opts.text_scale > 0.0f) {
        ui::a11y().set_text_scale(opts.text_scale);
    }
    if (opts.no_anim) {
        ui::a11y().set_reduced_motion(true);
    }
    if (opts.lang && opts.lang[0]) {
        ui::i18n().set_locale(opts.lang);
    }

    TerminalAppState state;
    state.opts = opts;

    if (!state.app.connect()) {
        printf("[ERR] terminal: failed to connect to Wayland compositor\n");
        return 1;
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGCHLD);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    int sig_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    uint64_t sig_watch = 0;
    if (sig_fd >= 0) {
        sig_watch = state.app.loop().add_fd(sig_fd, POLLIN, [sig_fd, &state](short) {
            struct signalfd_siginfo si;
            while (read(sig_fd, &si, sizeof(si)) == static_cast<ssize_t>(sizeof(si))) {
                if (si.ssi_signo == SIGINT || si.ssi_signo == SIGTERM) {
                    state.app.quit(0);
                } else if (si.ssi_signo == SIGCHLD) {
                    state.poll_all_children();
                }
            }
        });
    }

    ui::WindowOptions wopts;
    wopts.title = "Terminal";
    wopts.app_id = "org.brisa.terminal";
    wopts.width = opts.width;
    wopts.height = opts.height;
    wopts.min_width = 320;
    wopts.min_height = 220;
    state.win = state.app.create_window(wopts);
    if (!state.win) {
        if (sig_fd >= 0) close(sig_fd);
        return 1;
    }
    if (opts.maximized) {
        state.win->set_maximized(true);
    }

    state.host.attach_window(state.win);
    state.root = new MicaRoot();
    state.root->set_gap(0);

    state.tab_bar = new TabStripBar();
    state.tab_bar->on_select_tab = [&state](int32_t idx) { state.select_tab(idx); };
    state.tab_bar->on_close_tab = [&state](int32_t idx) { state.close_tab(idx); };
    state.tab_bar->on_new_tab = [&state]() { state.new_tab(); };
    state.tab_bar->on_toggle_theme = [&state]() { state.toggle_light_dark(); };
    state.tab_bar->on_open_menu = [&state](int32_t x, int32_t y) { state.open_context_menu(x, y); };

    state.pane_slot = new ui::Box();
    state.pane_slot->set_flex(1.0f);
    state.pane_slot->set_padding(ui::Insets{2, 8, 8, 8});
    state.pane_slot->set_content_align(ui::Align::Stretch, ui::Align::Stretch);

    state.root->add_child(state.tab_bar);
    state.root->add_child(state.pane_slot);
    state.host.set_root(state.root, true);

    state.win->on_key = [&state](const ui::KeyEvent &ev) {
        if (state.handle_global_shortcut(ev)) {
            return;
        }
        state.host.dispatch_key(ev);
    };
    state.win->on_close = [&state]() { state.app.quit(0); };
    state.win->on_frame = [&state]() {
        if (!state.ready_printed && state.win->configured()) {
            state.ready_printed = true;
            uint32_t sc = (state.win->scale_120() * 100u + 60u) / 120u;
            printf("[READY] terminal theme=%s lang=%s size=%dx%d phys=%dx%d scale=%u%% tabs=%zu\n",
                   theme_mode_name(ui::active_theme_mode()), ui::i18n().current_locale(),
                   state.win->width(), state.win->height(), state.win->phys_width(),
                   state.win->phys_height(), static_cast<unsigned>(sc), state.panes.size());
            fflush(stdout);
        }
    };

    state.new_tab(opts.cmd_argv);

    if (opts.verbose) {
        printf("[OK] terminal: started (pid=%d)\n", static_cast<int>(getpid()));
        fflush(stdout);
    }

    int rc = state.app.run();

    if (sig_watch != 0) {
        state.app.loop().remove_fd(sig_watch);
    }
    if (sig_fd >= 0) {
        close(sig_fd);
    }
    state.host.attach_window(nullptr);
    state.app.destroy_window(state.win);
    state.win = nullptr;

    if (opts.verbose) {
        printf("[OK] terminal: exiting (rc=%d)\n", rc);
        fflush(stdout);
    }
    return rc;
}
