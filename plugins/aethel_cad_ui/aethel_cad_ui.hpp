#pragma once

#include "aethel_cad_canvas.hpp"
#include "aethel_dsp_shell.hpp"
#include "aethel_preset_store.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace aethel_ui {

enum KeyCode : uint32_t {
    Key_None      = 0,
    Key_Backspace = 8,
    Key_Tab       = 9,
    Key_Return    = 13,
    Key_Escape    = 27,
    Key_Left      = 0x101,
    Key_Right     = 0x102,
    Key_Up        = 0x103,
    Key_Down      = 0x104,
    Key_Home      = 0x105,
    Key_End       = 0x106,
    Key_Delete    = 0x107
};

struct UiParamEvent {
    enum Type : uint8_t { Begin = 0, Change = 1, End = 2 };
    Type type{Change};
    uint32_t param_id{0};
    double value{0.0};
};

class UiEventQueue {
public:
    static constexpr size_t kCap = 256;

    bool push(const UiParamEvent &ev) noexcept {
        const size_t w = m_write.load(std::memory_order_relaxed);
        const size_t next = (w + 1u) & (kCap - 1u);
        if (next == m_read.load(std::memory_order_acquire)) return false;
        m_buf[w] = ev;
        m_write.store(next, std::memory_order_release);
        return true;
    }

    bool pop(UiParamEvent &ev) noexcept {
        const size_t r = m_read.load(std::memory_order_relaxed);
        if (r == m_write.load(std::memory_order_acquire)) return false;
        ev = m_buf[r];
        m_read.store((r + 1u) & (kCap - 1u), std::memory_order_release);
        return true;
    }

    void clear() noexcept {
        m_read.store(m_write.load(std::memory_order_acquire), std::memory_order_release);
    }

private:
    UiParamEvent m_buf[kCap]{};
    std::atomic<size_t> m_write{0};
    std::atomic<size_t> m_read{0};
};

enum class ControlKind : uint8_t {
    VernierFader  = 0, // Classic horizontal caliper rail
    PrecisionDial = 1, // Braun Atelier / R&S 270-deg machined rotary encoder
    VerticalFader = 2, // Console channel-strip vertical attenuator
    SteppedSwitch = 3  // Discrete detented selector pills
};

struct SliderSpec {
    uint32_t param_id{0};
    const char *label{""};
    double min_val{0.0};
    double max_val{1.0};
    double def_val{0.5};
    bool bipolar{false};
    const char *hint{nullptr};
    ControlKind kind{ControlKind::VernierFader};
    int step_count{0};
};

struct ModeBarSpec {
    bool enabled{false};
    uint32_t param_id{0};
    int count{0};
    const char *labels[6]{};
};

struct XyPadSpec {
    bool enabled{false};
    uint32_t param_x{0};
    uint32_t param_y{1};
    double x_min{0.0}, x_max{1.0}, x_def{0.5};
    double y_min{0.0}, y_max{1.0}, y_def{0.5};
    const char *x_label{""};
    const char *y_label{""};
    float plot_bottom_inset{52.0f};
    float plot_width_ratio{1.0f};
};

struct FactoryPreset {
    std::string name;
    std::vector<double> values; // indexed by param_id 0..param_count-1
};

struct PickerItem {
    std::string category; // e.g. "QUICK", "CORE", "EQ", "DYN", "SPACE", "IMPORT"
    std::string label;    // Primary uppercase title shown in dropdown row
    std::string subtitle; // Compact right-aligned metadata (e.g. "2 VARS", "BUILTIN")
    std::string payload;  // Action key or formula string returned to caller
};

struct MeterSnapshot {
    float in_peak{0.0f};
    float out_peak{0.0f};
};

struct PluginUiCallbacks {
    std::function<double(uint32_t param_id)> get_param;
    std::function<void(UiParamEvent::Type, uint32_t param_id, double value)> send_param;
    std::function<void(uint32_t param_id, double value, char *buf, size_t sz)> format_param;
    std::function<MeterSnapshot()> get_meters;
    std::function<void(CadCanvas &canvas, Rect stage_rect, const Palette &pal, float time_sec)> draw_stage;
    aethel_dsp::ShellParams *shell_params{nullptr};
    std::function<bool(uint32_t new_w, uint32_t new_h)> on_resize_request;
    std::function<void()> on_test_trigger; // Optional synth audition pluck/chord trigger
    std::function<void()> on_panic;        // Optional synth all-notes-off panic
    // Optional interactive stage & formula-editor hooks (zero overhead when unused)
    std::function<bool(float lx, float ly, Rect stage_rect, bool shift, bool right_btn, bool dbl_click)> on_stage_click;
    std::function<void(float lx, float ly, Rect stage_rect, bool shift)> on_stage_drag;
    std::function<void()> on_stage_up;
    std::function<void(float lx, float ly, Rect stage_rect)> on_stage_hover;
    std::function<bool(uint32_t key_code, char ascii_ch, bool ctrl, bool shift)> on_key_down;
    std::function<const char *(uint32_t param_id)> get_param_label;
    std::function<ControlKind(uint32_t param_id)> get_control_kind;
    std::function<bool(uint32_t param_id)> is_param_highlighted;
    std::function<void(int preset_idx)> on_preset_loaded;
    std::function<bool(const std::string &path)> on_file_drop;
};

struct PluginUiSpec {
    const char *brand{"AETHEL"};
    const char *title{"INSTRUMENT"};
    const char *catalog_id{"P01"};
    const char *subtitle{"BERLIN DSP LABORATORY"};
    uint32_t param_count{7};
    Color accent{Color::hex(0xE04A2E)};  // Braun Signal Vermilion
    Color accent2{Color::hex(0x8FA8B8)}; // Oscilloscope Cold Steel
    bool default_light{false};           // True -> Braun Atelier Warm-Anodized Light theme
    bool is_instrument{false};           // True -> Synth Shell mode (POLY/MONO/UNI, TEST, PANIC, L/R meters)
    uint32_t latency_samples{0};         // Reported lookahead latency for footer badge
    int default_width{640};              // Base logical width (e.g. 640 standard, 860 flagship)
    int default_height{464};             // Base logical height (e.g. 464 standard, 560 flagship)
    int preferred_slider_cols{0};        // 0 = responsive auto, 2 or 3 = preferred matrix columns
    const char *col_headers[3]{nullptr, nullptr, nullptr}; // Optional 18px column section strip
    std::vector<SliderSpec> sliders;
    ModeBarSpec mode_bar{};
    XyPadSpec xy_pad{};
    std::vector<FactoryPreset> presets;
};

// ============================================================================
// AethelCadUi — Modular Pro-Instrument Shell & Faceplate System (640 x 464)
//
// Inspired by Tokyo Dawn Labs (TDR), FabFilter & Rohde & Schwarz:
//   - Row 0 (0..36):     CAD Title Block [P0x] + 24-Seg Calibrated dBFS Meter
//   - Row 1 (36..62):    Quiet 26px Pro Utility Bar:
//                          < PRESET > | A B A>B | UNDO REDO | ST/M/S | 1X/2X | DELTA | BYP | ZOOM
//   - Row 2 (62..268):   Calibrated Scientific Viewport + 2D XY Reticle
//   - Row 3 (268..296):  Flush Inverted Mode Matrix
//   - Row 4 (296..442):  Rigid 2x3 Vernier Caliper Attenuator Matrix
//   - Row 5 (442..464):  Spec & Latency Footnote Strip
// ============================================================================
class AethelCadUi {
public:
    static constexpr int kLogicalWidth = 640;
    static constexpr int kLogicalHeight = 464;

    AethelCadUi(PluginUiSpec spec, PluginUiCallbacks cb)
        : m_spec(std::move(spec)), m_cb(std::move(cb)) {
        m_base_w = std::max(kLogicalWidth, m_spec.default_width);
        m_base_h = std::max(kLogicalHeight, m_spec.default_height);
        m_view_w = m_base_w;
        m_view_h = m_base_h;
        m_log_w  = static_cast<float>(m_base_w);
        m_log_h  = static_cast<float>(m_base_h);
        m_light_theme = PresetStore::load_theme_pref(m_spec.catalog_id, m_spec.default_light);
        m_user_presets = PresetStore::load_user_presets(m_spec.catalog_id);
        apply_theme_palette();
        rebuild_canvas_backing();
        compute_layout();
        // Initialize A & B compare slots + Undo baseline from current state
        m_slot_a = capture_state();
        m_slot_b = m_slot_a;
        m_undo_stack.push_back(m_slot_a);
        m_undo_idx = 0;
    }

    [[nodiscard]] int logical_width() const noexcept { return static_cast<int>(std::lround(m_log_w)); }
    [[nodiscard]] int logical_height() const noexcept { return static_cast<int>(std::lround(m_log_h)); }
    // Host viewport size in DIP pixels (fluid edge-to-edge layout — ZERO bars, ZERO clipping!)
    [[nodiscard]] int width() const noexcept { return m_view_w; }
    [[nodiscard]] int height() const noexcept { return m_view_h; }
    // Full edge-to-edge fit rectangle matching host viewport
    [[nodiscard]] int fit_width() const noexcept { return m_view_w; }
    [[nodiscard]] int fit_height() const noexcept { return m_view_h; }
    [[nodiscard]] int fit_off_x() const noexcept { return 0; }
    [[nodiscard]] int fit_off_y() const noexcept { return 0; }
    [[nodiscard]] float scale() const noexcept { return m_scale; }
    [[nodiscard]] float backing_scale() const noexcept { return m_backing_scale; }
    [[nodiscard]] bool is_resizing() const noexcept { return m_drag_kind == DragKind::ResizeCorner; }
    [[nodiscard]] int slider_columns() const noexcept { return m_slider_cols; }
    [[nodiscard]] const CadCanvas &canvas() const noexcept { return m_canvas; }
    [[nodiscard]] CadCanvas &canvas() noexcept { return m_canvas; }
    [[nodiscard]] const Palette &palette() const noexcept { return m_pal; }
    void set_palette(const Palette &p) noexcept { m_pal = p; }
    void set_light_theme(bool light, bool persist = false) {
        m_light_theme = light;
        apply_theme_palette();
        if (persist) PresetStore::save_theme_pref(m_spec.catalog_id, m_light_theme);
    }
    [[nodiscard]] bool preset_menu_open() const noexcept { return m_preset_menu_open; }
    void set_preset_menu_open(bool open) noexcept {
        m_preset_menu_open = open;
        if (open) {
            m_picker_open = false;
            m_preset_search.clear();
            m_preset_hl = -1;
        }
    }
    [[nodiscard]] const std::string &preset_search_query() const noexcept { return m_preset_search; }
    [[nodiscard]] const std::string &picker_search_query() const noexcept { return m_picker_search; }
    [[nodiscard]] bool picker_menu_open() const noexcept { return m_picker_open; }
    void close_picker_menu() noexcept { m_picker_open = false; }
    void open_picker_menu(std::string header,
                          std::vector<PickerItem> items,
                          std::string initial_cat,
                          std::function<void(int, const PickerItem &)> on_pick,
                          Rect anchor = {}) {
        m_preset_menu_open = false;
        m_picker_header = std::move(header);
        m_picker_items = std::move(items);
        m_picker_on_pick = std::move(on_pick);
        m_picker_anchor = anchor;
        m_picker_scroll = 0;
        m_picker_search.clear();
        m_picker_hl = -1;
        m_picker_cat = std::move(initial_cat);
        // Validate initial category exists; fall back to ALL if empty/missing
        if (!m_picker_cat.empty() && m_picker_cat != "ALL") {
            bool found = false;
            for (const auto &it : m_picker_items) {
                if (it.category == m_picker_cat) { found = true; break; }
            }
            if (!found) m_picker_cat.clear();
        }
        m_picker_open = !m_picker_items.empty();
    }
    void set_factory_presets(std::vector<FactoryPreset> presets) {
        m_spec.presets = std::move(presets);
        if (m_preset_idx >= total_preset_count()) m_preset_idx = std::max(0, total_preset_count() - 1);
        m_preset_scroll = std::clamp(m_preset_scroll, 0, std::max(0, static_cast<int>(filtered_preset_indices().size()) - preset_menu_max_visible()));
    }
    [[nodiscard]] size_t user_preset_count() const noexcept { return m_user_presets.size(); }
    [[nodiscard]] Rect stage_rect() const noexcept { return m_stage_rect; }
    [[nodiscard]] int hovered_or_dragged_param_id() const noexcept {
        if (m_drag_kind == DragKind::Slider && m_drag_slider_idx >= 0 &&
            m_drag_slider_idx < static_cast<int>(m_spec.sliders.size())) {
            return static_cast<int>(m_spec.sliders[static_cast<size_t>(m_drag_slider_idx)].param_id);
        }
        for (size_t i = 0; i < m_slider_rects.size() && i < m_spec.sliders.size(); ++i) {
            if (m_slider_rects[i].contains(m_hover_x, m_hover_y)) {
                return static_cast<int>(m_spec.sliders[i].param_id);
            }
        }
        return -1;
    }

    bool on_key_down(uint32_t key_code, char ascii_ch, bool ctrl, bool shift) {
        if (m_picker_open) {
            if (key_code == Key_Escape) {
                if (!m_picker_search.empty()) {
                    m_picker_search.clear();
                    m_picker_scroll = 0;
                    m_picker_hl = -1;
                } else {
                    m_picker_open = false;
                }
                return true;
            }
            if (has_picker_search()) {
                if (key_code == Key_Backspace) {
                    if (ctrl) m_picker_search.clear();
                    else if (!m_picker_search.empty()) m_picker_search.pop_back();
                    m_picker_scroll = 0;
                    m_picker_hl = m_picker_search.empty() ? -1 : 0;
                    return true;
                }
                if (ctrl && (ascii_ch == 'u' || ascii_ch == 'l')) {
                    m_picker_search.clear();
                    m_picker_scroll = 0;
                    m_picker_hl = -1;
                    return true;
                }
                if (!ctrl && ascii_ch >= 32 && ascii_ch <= 126) {
                    if (m_picker_search.size() < 32u) {
                        m_picker_search.push_back(ascii_ch);
                        if (!m_picker_cat.empty() && filtered_picker_indices().empty()) {
                            m_picker_cat.clear();
                        }
                        m_picker_scroll = 0;
                        m_picker_hl = 0;
                    }
                    return true;
                }
            }
            const auto filtered = filtered_picker_indices();
            const int total = static_cast<int>(filtered.size());
            if (key_code == Key_Down && total > 0) {
                m_picker_hl = (m_picker_hl < 0) ? 0 : std::min(total - 1, m_picker_hl + 1);
                const int max_vis = std::max(1, picker_menu_max_visible());
                if (m_picker_hl >= m_picker_scroll + max_vis) m_picker_scroll = m_picker_hl - max_vis + 1;
                return true;
            }
            if (key_code == Key_Up && total > 0) {
                m_picker_hl = (m_picker_hl <= 0) ? 0 : (m_picker_hl - 1);
                if (m_picker_hl < m_picker_scroll) m_picker_scroll = m_picker_hl;
                return true;
            }
            if (key_code == Key_Return && total > 0) {
                const int pick_fidx = (m_picker_hl >= 0 && m_picker_hl < total) ? m_picker_hl : 0;
                const int orig_idx = filtered[static_cast<size_t>(pick_fidx)];
                const PickerItem picked = m_picker_items[static_cast<size_t>(orig_idx)];
                auto cb = m_picker_on_pick;
                m_picker_open = false;
                if (cb) cb(orig_idx, picked);
                return true;
            }
            return true;
        }
        if (m_preset_menu_open) {
            if (key_code == Key_Escape) {
                if (!m_preset_search.empty()) {
                    m_preset_search.clear();
                    m_preset_scroll = 0;
                    m_preset_hl = -1;
                } else {
                    m_preset_menu_open = false;
                }
                return true;
            }
            if (has_preset_search()) {
                if (key_code == Key_Backspace) {
                    if (ctrl) m_preset_search.clear();
                    else if (!m_preset_search.empty()) m_preset_search.pop_back();
                    m_preset_scroll = 0;
                    m_preset_hl = m_preset_search.empty() ? -1 : 0;
                    return true;
                }
                if (ctrl && (ascii_ch == 'u' || ascii_ch == 'l')) {
                    m_preset_search.clear();
                    m_preset_scroll = 0;
                    m_preset_hl = -1;
                    return true;
                }
                if (!ctrl && ascii_ch >= 32 && ascii_ch <= 126) {
                    if (m_preset_search.size() < 32u) {
                        m_preset_search.push_back(ascii_ch);
                        if (!m_preset_cat_filter.empty() && filtered_preset_indices().empty()) {
                            m_preset_cat_filter.clear();
                        }
                        m_preset_scroll = 0;
                        m_preset_hl = 0;
                    }
                    return true;
                }
            }
            const auto filtered = filtered_preset_indices();
            const int total = static_cast<int>(filtered.size());
            if (key_code == Key_Down && total > 0) {
                m_preset_hl = (m_preset_hl < 0) ? 0 : std::min(total - 1, m_preset_hl + 1);
                const int max_vis = std::max(1, preset_menu_max_visible());
                if (m_preset_hl >= m_preset_scroll + max_vis) m_preset_scroll = m_preset_hl - max_vis + 1;
                return true;
            }
            if (key_code == Key_Up && total > 0) {
                m_preset_hl = (m_preset_hl <= 0) ? 0 : (m_preset_hl - 1);
                if (m_preset_hl < m_preset_scroll) m_preset_scroll = m_preset_hl;
                return true;
            }
            if (key_code == Key_Return && total > 0) {
                const int pick_fidx = (m_preset_hl >= 0 && m_preset_hl < total) ? m_preset_hl : 0;
                apply_preset(filtered[static_cast<size_t>(pick_fidx)]);
                m_preset_menu_open = false;
                return true;
            }
            return true;
        }
        if (m_cb.on_key_down) {
            return m_cb.on_key_down(key_code, ascii_ch, ctrl, shift);
        }
        return false;
    }

    void set_resize_callback(std::function<bool(uint32_t, uint32_t)> fn) {
        m_cb.on_resize_request = std::move(fn);
    }

    void set_backing_scale(float dpi_scale) {
        const float bs = std::clamp(dpi_scale, 1.0f, 2.0f);
        if (std::abs(bs - m_backing_scale) < 0.02f) return;
        m_backing_scale = bs;
        rebuild_canvas_backing();
    }

    // Fluid responsive architectural CAD viewport: fills 100% of ANY (view_w x view_h) edge-to-edge!
    // Mathematically guarantees m_log_w >= m_base_w and m_log_h >= m_base_h so NO controls ever clip!
    void set_viewport_size(int view_w, int view_h) {
        if (view_w < 64 || view_h < 64) return;
        const float sx = static_cast<float>(view_w) / static_cast<float>(m_base_w);
        const float sy = static_cast<float>(view_h) / static_cast<float>(m_base_h);
        const float new_scale = std::clamp(std::min(sx, sy), 0.70f, 2.0f);
        const float new_lw = static_cast<float>(view_w) / new_scale;
        const float new_lh = static_cast<float>(view_h) / new_scale;
        const bool changed = (view_w != m_view_w) || (view_h != m_view_h) ||
                             (std::abs(new_scale - m_scale) > 0.002f);
        m_view_w = view_w;
        m_view_h = view_h;
        m_scale = new_scale;
        m_log_w = new_lw;
        m_log_h = new_lh;
        if (changed) {
            compute_layout();
            rebuild_canvas_backing();
        }
    }

    void set_scale_from_host(float new_scale) {
        const float s = std::clamp(new_scale, 0.70f, 2.5f);
        set_viewport_size(static_cast<int>(std::lround(m_base_w * s)),
                          static_cast<int>(std::lround(m_base_h * s)));
    }

    bool request_viewport_resize(int req_w, int req_h) {
        const int cw = std::clamp(req_w, 480, 2240);
        const int ch = std::clamp(req_h, 348, 1624);
        if (std::abs(cw - m_view_w) < 2 && std::abs(ch - m_view_h) < 2) return true;
        if (m_cb.on_resize_request) {
            if (!m_cb.on_resize_request(static_cast<uint32_t>(cw), static_cast<uint32_t>(ch))) {
                return false;
            }
        }
        set_viewport_size(cw, ch);
        return true;
    }

    bool set_scale(float new_scale) {
        const float s = std::clamp(new_scale, 0.70f, 2.5f);
        return request_viewport_resize(static_cast<int>(std::lround(m_base_w * s)),
                                       static_cast<int>(std::lround(m_base_h * s)));
    }

    void render(float dt_sec = 0.033f) {
        const float dt = std::clamp(dt_sec, 0.0f, 0.1f);
        m_time_sec += dt;
        m_test_flash_sec = std::max(0.0f, m_test_flash_sec - dt);
        m_panic_flash_sec = std::max(0.0f, m_panic_flash_sec - dt);
        auto &c = m_canvas;
        const auto &p = m_pal;

        c.clear(p.bg);

        draw_title_block();
        draw_utility_bar();
        draw_analyzer_viewport();
        draw_mode_matrix();
        draw_attenuator_matrix();
        draw_footer_strip();

        if (m_preset_menu_open) {
            draw_preset_menu();
        } else if (m_picker_open) {
            draw_picker_menu();
        }

        c.stroke_rect_sharp({0, 0, m_log_w, m_log_h}, p.border_hi);
    }

    // Pointer inputs arrive in physical window pixels and map cleanly into fluid (m_log_w x m_log_h)
    void on_mouse_down(float phys_x, float phys_y, bool shift_held, bool right_button = false) {
        if (m_drag_kind != DragKind::None) on_mouse_up();
        const float x = phys_x / m_scale;
        const float y = phys_y / m_scale;
        m_hover_x = x;
        m_hover_y = y;

        // 0a. Active Contextual Picker or CAD Preset Dropdown intercepts clicks cleanly
        if (m_picker_open) {
            if (!right_button && handle_picker_menu_click(x, y)) return;
            m_picker_open = false;
            return;
        }
        if (m_preset_menu_open) {
            if (!right_button && handle_preset_menu_click(x, y)) return;
            m_preset_menu_open = false;
            if (!m_ub.pre_name.contains(x, y)) return;
        }

        // 0b. Pro Utility Bar (Row 1) — Left click only
        if (!right_button && m_util_rect.contains(x, y)) {
            handle_utility_click(x, y);
            return;
        }

        if (right_button) {
            if (m_cb.on_stage_click && m_stage_rect.contains(x, y)) {
                if (m_cb.on_stage_click(x, y, m_stage_rect, shift_held, true, false)) return;
            }
            if (m_spec.xy_pad.enabled && m_stage_rect.contains(x, y)) {
                push_undo_before_edit();
                send_single_reset(m_spec.xy_pad.param_x, m_spec.xy_pad.x_def);
                send_single_reset(m_spec.xy_pad.param_y, m_spec.xy_pad.y_def);
                commit_undo_after_edit();
                return;
            }
            for (size_t i = 0; i < m_slider_rects.size(); ++i) {
                if (m_slider_rects[i].contains(x, y)) {
                    push_undo_before_edit();
                    send_single_reset(m_spec.sliders[i].param_id, m_spec.sliders[i].def_val);
                    commit_undo_after_edit();
                    return;
                }
            }
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        const auto dt_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_last_click_time).count();
        const bool is_dbl = (dt_ms < 320 && std::hypot(x - m_last_click_x, y - m_last_click_y) < 10.0f);
        m_last_click_time = now;
        m_last_click_x = x;
        m_last_click_y = y;

        // 0b. Bottom-Right Continuous CAD Corner Resize Handle (drag = fluid resize, Shift = lock aspect, dbl-click = 100%)
        if (m_resize_rect.contains(x, y)) {
            if (is_dbl) {
                set_scale(1.0f);
                return;
            }
            m_drag_kind = DragKind::ResizeCorner;
            m_drag_start_x = phys_x;
            m_drag_start_y = phys_y;
            m_drag_start_w = m_view_w;
            m_drag_start_h = m_view_h;
            return;
        }

        // 1. Mode segmented matrix
        if (m_spec.mode_bar.enabled && m_mode_rect.contains(x, y) && m_spec.mode_bar.count > 0) {
            const float seg_w = m_mode_rect.w / static_cast<float>(m_spec.mode_bar.count);
            const int idx = std::clamp(static_cast<int>((x - m_mode_rect.x) / seg_w), 0, m_spec.mode_bar.count - 1);
            push_undo_before_edit();
            send_single_reset(m_spec.mode_bar.param_id, static_cast<double>(idx));
            commit_undo_after_edit();
            return;
        }

        // 1b. Optional interactive stage click handler (e.g. formula editor focus / modular rack / XY pad)
        if (m_cb.on_stage_click && m_stage_rect.contains(x, y)) {
            if (m_cb.on_stage_click(x, y, m_stage_rect, shift_held, false, is_dbl)) {
                if (m_cb.on_stage_drag) {
                    m_drag_kind = DragKind::CustomStage;
                    m_drag_start_x = x;
                    m_drag_start_y = y;
                }
                return;
            }
        }

        // 2. Live Physics Stage 2D XY Reticle
        if (m_spec.xy_pad.enabled && m_stage_rect.contains(x, y)) {
            if (is_dbl) {
                push_undo_before_edit();
                send_single_reset(m_spec.xy_pad.param_x, m_spec.xy_pad.x_def);
                send_single_reset(m_spec.xy_pad.param_y, m_spec.xy_pad.y_def);
                commit_undo_after_edit();
                return;
            }
            push_undo_before_edit();
            m_drag_kind = DragKind::XyStage;
            m_drag_start_x = x;
            m_drag_start_y = y;
            m_drag_start_val_x = get_param(m_spec.xy_pad.param_x);
            m_drag_start_val_y = get_param(m_spec.xy_pad.param_y);
            emit(UiParamEvent::Begin, m_spec.xy_pad.param_x, m_drag_start_val_x);
            emit(UiParamEvent::Begin, m_spec.xy_pad.param_y, m_drag_start_val_y);
            if (!shift_held) apply_xy_absolute(x, y);
            return;
        }

        // 3. Modular Controls (Vernier Caliper Faders / Braun Precision Dials / Vertical Faders / Stepped Switches)
        for (size_t i = 0; i < m_slider_rects.size(); ++i) {
            if (m_slider_rects[i].contains(x, y)) {
                const auto &s = m_spec.sliders[i];
                const char *dyn_lbl = m_cb.get_param_label ? m_cb.get_param_label(s.param_id) : nullptr;
                if (dyn_lbl && dyn_lbl[0] == '-' && dyn_lbl[1] == '\0') return; // Open blank bay
                if (is_dbl) {
                    push_undo_before_edit();
                    send_single_reset(s.param_id, s.def_val);
                    commit_undo_after_edit();
                    return;
                }
                const ControlKind kind = resolve_control_kind(i);
                push_undo_before_edit();
                m_drag_kind = DragKind::Slider;
                m_drag_slider_idx = static_cast<int>(i);
                m_drag_start_x = x;
                m_drag_start_y = y;
                m_drag_start_val_x = get_param(s.param_id);
                emit(UiParamEvent::Begin, s.param_id, m_drag_start_val_x);
                if (!shift_held) {
                    if (kind == ControlKind::VernierFader || kind == ControlKind::SteppedSwitch) {
                        apply_slider_absolute(i, x);
                        m_drag_start_x = x;
                        m_drag_start_val_x = get_param(s.param_id);
                    } else if (kind == ControlKind::VerticalFader) {
                        apply_vertical_slider_absolute(i, y);
                        m_drag_start_y = y;
                        m_drag_start_val_x = get_param(s.param_id);
                    }
                    // PrecisionDial uses smooth relative vertical/diagonal pickup from current value (no jump!)
                }
                return;
            }
        }
    }

    void on_mouse_move(float phys_x, float phys_y, bool shift_held) {
        if (m_drag_kind == DragKind::ResizeCorner) {
            // Smooth fluid resize following cursor (16px quantization avoids X11/VST3 flood; Shift locks 640:464)
            int req_w = m_drag_start_w + static_cast<int>(std::lround(phys_x - m_drag_start_x));
            int req_h = m_drag_start_h + static_cast<int>(std::lround(phys_y - m_drag_start_y));
            if (shift_held) {
                const float sc = std::clamp(std::max(static_cast<float>(req_w) / kLogicalWidth,
                                                     static_cast<float>(req_h) / kLogicalHeight), 0.75f, 2.25f);
                req_w = static_cast<int>(std::lround(kLogicalWidth * sc));
                req_h = static_cast<int>(std::lround(kLogicalHeight * sc));
            } else {
                req_w = std::clamp((req_w + 8) / 16 * 16, 480, 2240);
                req_h = std::clamp((req_h + 8) / 16 * 16, 348, 1624);
            }
            if (std::abs(req_w - m_view_w) >= 12 || std::abs(req_h - m_view_h) >= 12) {
                request_viewport_resize(req_w, req_h);
            }
            m_hover_x = phys_x / m_scale;
            m_hover_y = phys_y / m_scale;
            return;
        }
        const float x = phys_x / m_scale;
        const float y = phys_y / m_scale;
        m_hover_x = x;
        m_hover_y = y;

        if (m_drag_kind == DragKind::CustomStage) {
            if (m_cb.on_stage_drag) m_cb.on_stage_drag(x, y, m_stage_rect, shift_held);
            return;
        }
        if (m_drag_kind == DragKind::None && m_cb.on_stage_hover) {
            m_cb.on_stage_hover(x, y, m_stage_rect);
        }

        if (m_drag_kind == DragKind::XyStage && m_spec.xy_pad.enabled) {
            if (shift_held) {
                const auto &xy = m_spec.xy_pad;
                const Rect plot = stage_plot_rect();
                const double dx = ((x - m_drag_start_x) / std::max(40.0f, plot.w)) * 0.20 * (xy.x_max - xy.x_min);
                const double dy = (-(y - m_drag_start_y) / std::max(40.0f, plot.h)) * 0.20 * (xy.y_max - xy.y_min);
                emit(UiParamEvent::Change, xy.param_x, std::clamp(m_drag_start_val_x + dx, xy.x_min, xy.x_max));
                emit(UiParamEvent::Change, xy.param_y, std::clamp(m_drag_start_val_y + dy, xy.y_min, xy.y_max));
            } else {
                apply_xy_absolute(x, y);
                m_drag_start_x = x;
                m_drag_start_y = y;
                m_drag_start_val_x = get_param(m_spec.xy_pad.param_x);
                m_drag_start_val_y = get_param(m_spec.xy_pad.param_y);
            }
        } else if (m_drag_kind == DragKind::Slider && m_drag_slider_idx >= 0 &&
                   m_drag_slider_idx < static_cast<int>(m_spec.sliders.size())) {
            const size_t idx = static_cast<size_t>(m_drag_slider_idx);
            const auto &s = m_spec.sliders[idx];
            const ControlKind kind = resolve_control_kind(idx);
            if (kind == ControlKind::PrecisionDial) {
                // Standard DAW vertical drag + subtle horizontal assist (Shift = 6x fine vernier!)
                const float sens = shift_held ? 540.0f : 115.0f;
                const double delta = (static_cast<double>(m_drag_start_y - y) + 0.30 * static_cast<double>(x - m_drag_start_x))
                                   / static_cast<double>(sens) * (s.max_val - s.min_val);
                emit(UiParamEvent::Change, s.param_id, std::clamp(m_drag_start_val_x + delta, s.min_val, s.max_val));
            } else if (kind == ControlKind::VerticalFader) {
                if (shift_held) {
                    const double delta = (static_cast<double>(m_drag_start_y - y) / 260.0) * (s.max_val - s.min_val);
                    emit(UiParamEvent::Change, s.param_id, std::clamp(m_drag_start_val_x + delta, s.min_val, s.max_val));
                } else {
                    apply_vertical_slider_absolute(idx, y);
                    m_drag_start_y = y;
                    m_drag_start_val_x = get_param(s.param_id);
                }
            } else if (shift_held) {
                const Rect tr = slider_track_rect(m_slider_rects[idx]);
                const double delta = ((x - m_drag_start_x) / std::max(40.0f, tr.w)) * 0.15 * (s.max_val - s.min_val);
                emit(UiParamEvent::Change, s.param_id, std::clamp(m_drag_start_val_x + delta, s.min_val, s.max_val));
            } else {
                apply_slider_absolute(idx, x);
                m_drag_start_x = x;
                m_drag_start_val_x = get_param(s.param_id);
            }
        }
    }

    void on_mouse_up() {
        if (m_drag_kind == DragKind::CustomStage) {
            if (m_cb.on_stage_up) m_cb.on_stage_up();
        } else if (m_drag_kind == DragKind::XyStage && m_spec.xy_pad.enabled) {
            emit(UiParamEvent::End, m_spec.xy_pad.param_x, get_param(m_spec.xy_pad.param_x));
            emit(UiParamEvent::End, m_spec.xy_pad.param_y, get_param(m_spec.xy_pad.param_y));
            commit_undo_after_edit();
        } else if (m_drag_kind == DragKind::Slider && m_drag_slider_idx >= 0 &&
                   m_drag_slider_idx < static_cast<int>(m_spec.sliders.size())) {
            const auto &s = m_spec.sliders[static_cast<size_t>(m_drag_slider_idx)];
            emit(UiParamEvent::End, s.param_id, get_param(s.param_id));
            commit_undo_after_edit();
        }
        m_drag_kind = DragKind::None;
        m_drag_slider_idx = -1;
    }

    void on_mouse_wheel(float phys_x, float phys_y, float delta_steps, bool shift_held) {
        const float x = phys_x / m_scale;
        const float y = phys_y / m_scale;
        if (m_picker_open && picker_menu_rect().contains(x, y)) {
            const int total = static_cast<int>(filtered_picker_indices().size());
            const int max_vis = std::max(1, picker_menu_max_visible());
            const int max_scroll = std::max(0, total - max_vis);
            const int step = (total > 20) ? 3 : 1;
            m_picker_scroll = std::clamp(m_picker_scroll + ((delta_steps > 0.0f) ? -step : step), 0, max_scroll);
            return;
        }
        if (m_preset_menu_open && preset_menu_rect().contains(x, y)) {
            const int total = static_cast<int>(filtered_preset_indices().size());
            const int max_vis = std::max(1, preset_menu_max_visible());
            const int max_scroll = std::max(0, total - max_vis);
            const int step = (total > 24) ? 3 : 1;
            m_preset_scroll = std::clamp(m_preset_scroll + ((delta_steps > 0.0f) ? -step : step), 0, max_scroll);
            return;
        }
        const double scale = shift_held ? 0.008 : 0.032;
        for (size_t i = 0; i < m_slider_rects.size(); ++i) {
            if (m_slider_rects[i].contains(x, y)) {
                const auto &s = m_spec.sliders[i];
                const double cur = get_param(s.param_id);
                const double nv = std::clamp(cur + delta_steps * scale * (s.max_val - s.min_val), s.min_val, s.max_val);
                send_single_reset(s.param_id, nv);
                return;
            }
        }
    }

    bool on_file_drop(const std::string &path) {
        if (path.empty() || !m_cb.on_file_drop) return false;
        return m_cb.on_file_drop(path);
    }

private:
    enum class DragKind { None, XyStage, Slider, ResizeCorner, CustomStage };

    ControlKind resolve_control_kind(size_t idx) const {
        const auto &s = m_spec.sliders[idx];
        if (m_cb.get_control_kind) return m_cb.get_control_kind(s.param_id);
        return s.kind;
    }

    void apply_theme_palette() noexcept {
        if (m_light_theme) {
            m_pal = Palette::braun_light();
        } else {
            m_pal = Palette{};
            m_pal.accent = m_spec.accent;
            m_pal.accent2 = m_spec.accent2;
        }
    }

    void rebuild_canvas_backing() {
        // Exact 2x SSAA for crisp subpixel typography, gracefully capping pixel budget on 4K/maximized screens
        float ssaa = m_backing_scale;
        const float base_px = static_cast<float>(m_view_w) * static_cast<float>(m_view_h);
        if (base_px * ssaa * ssaa > 2800000.0f) {
            ssaa = std::clamp(std::sqrt(2800000.0f / std::max(1.0f, base_px)), 1.0f, 2.0f);
        }
        if (ssaa >= 1.98f) {
            // Exact integer 2x pixel dimensions -> triggers ultra-fast 2x2 box-filter fast path!
            m_canvas.resize_exact(m_view_w * 2, m_view_h * 2, m_scale * 2.0f);
        } else {
            const int pw = std::max(m_view_w, static_cast<int>(std::lround(m_view_w * ssaa)));
            const int ph = std::max(m_view_h, static_cast<int>(std::lround(m_view_h * ssaa)));
            m_canvas.resize_exact(pw, ph, m_scale * (static_cast<float>(pw) / static_cast<float>(m_view_w)));
        }
    }

    // Quiet 26-px TDR/FabFilter utility bar button rects
    struct UtilRects {
        Rect pre_prev, pre_name, pre_next;
        Rect ab_a, ab_b, ab_copy;
        Rect undo, redo;
        Rect routing, hq, delta, bypass, theme;
    } m_ub{};

    void compute_layout() {
        const float W = m_log_w;
        const float H = m_log_h;
        constexpr float kHeaderH = 36.0f;
        constexpr float kUtilH   = 26.0f;
        constexpr float kFooterH = 22.0f;
        const float mode_h = (m_spec.mode_bar.enabled && m_spec.mode_bar.count > 0) ? 28.0f : 0.0f;

        m_header_rect = {0.0f, 0.0f, W, kHeaderH};
        m_util_rect   = {0.0f, kHeaderH, W, kUtilH};
        m_resize_rect = {W - 18.0f, H - 18.0f, 18.0f, 18.0f};

        // Fluid Row 1 (Pro Utility Bar): fixed right tool clusters + flex-growing Preset Selector!
        // Total fixed buttons = 474px -> pre_name gets (W - 474) >= 166px (exact original at W=640!)
        const float uy = m_util_rect.y, uh = m_util_rect.h;
        const float pre_w = std::max(120.0f, W - 474.0f);
        float cx = 0.0f;
        auto push_ub = [&](float w) -> Rect { Rect r{cx, uy, w, uh}; cx += w; return r; };
        m_ub.pre_prev = push_ub(22.0f);
        m_ub.pre_name = push_ub(pre_w);
        m_ub.pre_next = push_ub(22.0f);
        m_ub.ab_a     = push_ub(24.0f);
        m_ub.ab_b     = push_ub(24.0f);
        m_ub.ab_copy  = push_ub(34.0f);
        m_ub.undo     = push_ub(42.0f);
        m_ub.redo     = push_ub(42.0f);
        // Right-aligned DSP Shell controls (264px total)
        m_ub.routing  = push_ub(56.0f); // CH:ST / MID / SID
        m_ub.hq       = push_ub(54.0f); // HQ:1X / HQ:2X
        m_ub.delta    = push_ub(58.0f); // DELTA
        m_ub.bypass   = push_ub(52.0f); // BYP
        m_ub.theme    = {cx, uy, std::max(44.0f, W - cx), uh}; // DK / LT flush to right edge

        // Responsive Multi-Column Vernier Caliper Attenuator Matrix:
        //   - Widescreen (W >= 860 && H <= 600 && N >= 6): sleek 3 columns x 2 rows (extra room for Analyzer!)
        //   - Default / Tall: classic 2 columns x ceil(N/2) rows, capped row height so extra height goes to Analyzer!
        const int n_sliders = static_cast<int>(m_spec.sliders.size());
        if (m_spec.preferred_slider_cols >= 2 && m_spec.preferred_slider_cols <= 3 && n_sliders >= m_spec.preferred_slider_cols) {
            m_slider_cols = m_spec.preferred_slider_cols;
        } else {
            m_slider_cols = (n_sliders >= 6 && W >= 860.0f && H <= 600.0f) ? 3 : 2;
        }
        const int rows = std::max(1, (n_sliders + m_slider_cols - 1) / m_slider_cols);
        const float base_row_h = (rows >= 4) ? 45.0f : ((m_slider_cols == 3) ? 52.0f : (146.0f / 3.0f));
        const float extra_row_h = std::clamp((H - static_cast<float>(m_base_h)) * 0.03f, 0.0f, 8.0f);
        const float row_h = base_row_h + extra_row_h;
        const float matrix_h = row_h * static_cast<float>(rows);

        const bool has_col_hdrs = (m_slider_cols == 3 && m_spec.col_headers[0] != nullptr);
        const float col_hdr_h = has_col_hdrs ? 18.0f : 0.0f;

        const float footer_y = H - kFooterH;
        const float matrix_y = footer_y - matrix_h;
        const float col_hdr_y = matrix_y - col_hdr_h;
        const float mode_y   = col_hdr_y - mode_h;

        m_stage_rect   = {0.0f, kHeaderH + kUtilH, W, std::max(120.0f, mode_y - (kHeaderH + kUtilH))};
        m_mode_rect    = (mode_h > 0.0f) ? Rect{0.0f, mode_y, W, mode_h} : Rect{};
        m_col_hdr_rect = has_col_hdrs ? Rect{0.0f, col_hdr_y, W, col_hdr_h} : Rect{};

        m_slider_rects.clear();
        const float col_w = W / static_cast<float>(m_slider_cols);
        for (int i = 0; i < n_sliders; ++i) {
            const int col = i % m_slider_cols;
            const int row = i / m_slider_cols;
            m_slider_rects.push_back({col * col_w, matrix_y + row * row_h, col_w, row_h});
        }
    }

    Rect stage_plot_rect() const noexcept {
        const float full_w = m_stage_rect.w - 50.0f;
        const float ratio = std::clamp(m_spec.xy_pad.plot_width_ratio, 0.25f, 1.0f);
        return {m_stage_rect.x + 36.0f, m_stage_rect.y + 22.0f,
                full_w * ratio, m_stage_rect.h - 22.0f - m_spec.xy_pad.plot_bottom_inset};
    }

    static Rect slider_track_rect(Rect cell) noexcept {
        return {cell.x + 14.0f, cell.y + cell.h - 16.0f, cell.w - 28.0f, 3.0f};
    }

    double get_param(uint32_t id) const { return m_cb.get_param ? m_cb.get_param(id) : 0.0; }
    void emit(UiParamEvent::Type t, uint32_t id, double val) { if (m_cb.send_param) m_cb.send_param(t, id, val); }
    void send_single_reset(uint32_t id, double val) {
        emit(UiParamEvent::Begin, id, val);
        emit(UiParamEvent::Change, id, val);
        emit(UiParamEvent::End, id, val);
    }

    std::vector<double> capture_state() const {
        std::vector<double> st(m_spec.param_count, 0.0);
        for (uint32_t i = 0; i < m_spec.param_count; ++i) st[i] = get_param(i);
        return st;
    }

    void apply_state(const std::vector<double> &st) {
        const uint32_t n = std::min(static_cast<uint32_t>(st.size()), m_spec.param_count);
        for (uint32_t i = 0; i < n; ++i) {
            send_single_reset(i, st[i]);
        }
    }

    void push_undo_before_edit() {
        auto cur = capture_state();
        if (m_undo_stack.empty()) {
            m_undo_stack.push_back(cur);
            m_undo_idx = 0;
        } else {
            m_undo_stack[m_undo_idx] = cur;
        }
    }

    void commit_undo_after_edit() {
        auto after = capture_state();
        if (!m_undo_stack.empty() && m_undo_stack[m_undo_idx] == after) return;
        if (m_undo_idx + 1u < m_undo_stack.size()) {
            m_undo_stack.resize(m_undo_idx + 1u);
        }
        m_undo_stack.push_back(after);
        if (m_undo_stack.size() > 32u) {
            m_undo_stack.erase(m_undo_stack.begin());
        }
        m_undo_idx = m_undo_stack.size() - 1u;
        m_preset_modified = true;
    }

    int total_preset_count() const noexcept {
        return static_cast<int>(m_spec.presets.size() + m_user_presets.size());
    }

    void apply_preset(int idx) {
        const int n_fac = static_cast<int>(m_spec.presets.size());
        const int total = total_preset_count();
        if (total <= 0) return;
        m_preset_idx = ((idx % total) + total) % total;
        push_undo_before_edit();
        if (m_preset_idx < n_fac) {
            apply_state(m_spec.presets[static_cast<size_t>(m_preset_idx)].values);
        } else {
            const auto &up = m_user_presets[static_cast<size_t>(m_preset_idx - n_fac)];
            apply_state(up.values);
            if (up.has_shell && m_cb.shell_params) {
                m_cb.shell_params->routing.store(std::clamp(up.routing, 0, 2), std::memory_order_relaxed);
                m_cb.shell_params->hq_2x.store(up.hq_2x, std::memory_order_relaxed);
            }
        }
        commit_undo_after_edit();
        m_preset_modified = false;
        if (m_cb.on_preset_loaded) {
            m_cb.on_preset_loaded(m_preset_idx);
        }
    }

    void save_current_as_user_preset() {
        const int next_num = static_cast<int>(m_user_presets.size()) + 1;
        char name_buf[32]{};
        std::snprintf(name_buf, sizeof(name_buf), "USER %02d", next_num);
        const int routing = m_cb.shell_params ? m_cb.shell_params->routing.load(std::memory_order_relaxed) : 0;
        const bool hq = m_cb.shell_params ? m_cb.shell_params->hq_2x.load(std::memory_order_relaxed) : false;
        UserPresetEntry created{};
        if (PresetStore::save_user_preset(m_spec.catalog_id, name_buf, capture_state(), routing, hq, &created)) {
            m_user_presets.push_back(std::move(created));
            m_preset_idx = total_preset_count() - 1;
            m_preset_modified = false;
        }
    }

    static bool matches_search_query(const std::string &haystack, const std::string &query) {
        if (query.empty()) return true;
        std::string hay_lo;
        std::string hay_compact;
        hay_lo.reserve(haystack.size());
        hay_compact.reserve(haystack.size());
        for (unsigned char ch : haystack) {
            const char lc = static_cast<char>(std::tolower(ch));
            hay_lo.push_back(lc);
            if (std::isalnum(ch)) hay_compact.push_back(lc);
        }
        size_t pos = 0;
        while (pos < query.size()) {
            while (pos < query.size() && std::isspace(static_cast<unsigned char>(query[pos]))) ++pos;
            if (pos >= query.size()) break;
            size_t end = pos;
            while (end < query.size() && !std::isspace(static_cast<unsigned char>(query[end]))) ++end;
            std::string tok_lo;
            std::string tok_compact;
            for (size_t i = pos; i < end; ++i) {
                const unsigned char ch = static_cast<unsigned char>(query[i]);
                const char lc = static_cast<char>(std::tolower(ch));
                tok_lo.push_back(lc);
                if (std::isalnum(ch)) tok_compact.push_back(lc);
            }
            const bool m_lo = !tok_lo.empty() && (hay_lo.find(tok_lo) != std::string::npos);
            const bool m_cp = !tok_compact.empty() && (hay_compact.find(tok_compact) != std::string::npos);
            if (!m_lo && !m_cp) return false;
            pos = end;
        }
        return true;
    }

    bool has_preset_search() const noexcept {
        return total_preset_count() >= 10;
    }

    int preset_menu_max_visible() const noexcept {
        const float reserve = has_preset_search() ? 164.0f : 140.0f;
        return std::clamp(static_cast<int>((m_log_h - reserve) / 22.0f), 4, 14);
    }

    // Extract short category label from "01 SUB / MINIMOOG" -> "SUB", "00 CORE / ..." -> "CORE", etc.
    std::string preset_category_short(int idx) const {
        const int n_fac = static_cast<int>(m_spec.presets.size());
        if (idx >= n_fac) return "USER";
        if (idx < 0 || idx >= n_fac) return "";
        const std::string &nm = m_spec.presets[static_cast<size_t>(idx)].name;
        const auto pos = nm.find(" / ");
        if (pos == std::string::npos) return "";
        std::string cat = nm.substr(0, pos);
        // Strip leading numeric prefix like "01 " -> "SUB"
        if (cat.size() > 3 && std::isdigit(static_cast<unsigned char>(cat[0])) &&
            std::isdigit(static_cast<unsigned char>(cat[1])) && cat[2] == ' ') {
            cat = cat.substr(3);
        }
        return cat;
    }

    std::string preset_display_title(int idx) const {
        const int n_fac = static_cast<int>(m_spec.presets.size());
        if (idx < 0 || idx >= total_preset_count()) return "";
        if (idx >= n_fac) return m_user_presets[static_cast<size_t>(idx - n_fac)].name;
        const std::string &nm = m_spec.presets[static_cast<size_t>(idx)].name;
        const auto pos = nm.find(" / ");
        return (pos == std::string::npos) ? nm : nm.substr(pos + 3);
    }

    std::vector<std::string> preset_category_tabs() const {
        std::vector<std::string> cats;
        const int total = total_preset_count();
        for (int i = 0; i < total; ++i) {
            std::string c = preset_category_short(i);
            if (c.empty()) continue;
            if (std::find(cats.begin(), cats.end(), c) == cats.end()) cats.push_back(std::move(c));
        }
        if (cats.size() < 2) return {};
        cats.insert(cats.begin(), "ALL");
        return cats;
    }

    std::vector<int> filtered_preset_indices() const {
        std::vector<int> out;
        const int total = total_preset_count();
        const int n_fac = static_cast<int>(m_spec.presets.size());
        out.reserve(static_cast<size_t>(total));
        for (int i = 0; i < total; ++i) {
            if (!m_preset_cat_filter.empty() && m_preset_cat_filter != "ALL" &&
                preset_category_short(i) != m_preset_cat_filter) {
                continue;
            }
            if (!m_preset_search.empty()) {
                const std::string &full_name = (i < n_fac)
                    ? m_spec.presets[static_cast<size_t>(i)].name
                    : m_user_presets[static_cast<size_t>(i - n_fac)].name;
                if (!matches_search_query(full_name, m_preset_search)) continue;
            }
            out.push_back(i);
        }
        return out;
    }

    Rect preset_menu_rect() const noexcept {
        constexpr float kRowH = 22.0f;
        const auto tabs = preset_category_tabs();
        const bool has_tabs = !tabs.empty();
        const bool has_search = has_preset_search();
        const int filtered_n = static_cast<int>(filtered_preset_indices().size());
        const int vis = std::min(std::max(1, filtered_n), preset_menu_max_visible());
        const float min_w = has_tabs ? 440.0f : 300.0f;
        const float w = std::max(min_w, m_ub.pre_next.right() - m_ub.pre_prev.x);
        const float extra_rows = 1.0f + (has_tabs ? 1.0f : 0.0f) + (has_search ? 1.0f : 0.0f);
        const float h = kRowH * (static_cast<float>(vis) + extra_rows) + 2.0f;
        return {m_ub.pre_prev.x, m_util_rect.bottom() - 1.0f, std::min(w, m_log_w - 8.0f), h};
    }

    bool handle_preset_menu_click(float x, float y) {
        const Rect mr = preset_menu_rect();
        if (!mr.contains(x, y)) return false;
        constexpr float kRowH = 22.0f;
        const auto tabs = preset_category_tabs();
        const bool has_tabs = !tabs.empty();
        const bool has_search = has_preset_search();
        float cur_y = mr.y + 1.0f;

        // Row 0 (optional): Category Filter Tab Bar
        if (has_tabs) {
            if (y >= cur_y && y < cur_y + kRowH) {
                const float tw = (mr.w - 2.0f) / static_cast<float>(tabs.size());
                const int ti = std::clamp(static_cast<int>((x - (mr.x + 1.0f)) / tw), 0, static_cast<int>(tabs.size()) - 1);
                m_preset_cat_filter = (tabs[static_cast<size_t>(ti)] == "ALL") ? "" : tabs[static_cast<size_t>(ti)];
                m_preset_scroll = 0;
                m_preset_hl = -1;
                return true;
            }
            cur_y += kRowH;
        }

        // Row 1 (optional): Live Search Row (click [X] clears query; clicking bar keeps menu focused)
        if (has_search) {
            if (y >= cur_y && y < cur_y + kRowH) {
                if (!m_preset_search.empty() && x >= mr.right() - 26.0f) {
                    m_preset_search.clear();
                    m_preset_scroll = 0;
                    m_preset_hl = -1;
                }
                return true;
            }
            cur_y += kRowH;
        }

        // Next Row: [+ SAVE CURRENT AS USER PRESET]
        if (y >= cur_y && y < cur_y + kRowH) {
            save_current_as_user_preset();
            m_preset_menu_open = false;
            return true;
        }
        cur_y += kRowH;

        const auto filtered = filtered_preset_indices();
        const int total = static_cast<int>(filtered.size());
        const int max_vis = preset_menu_max_visible();
        const int max_scroll = std::max(0, total - max_vis);

        // Right-edge scrollbar click jumps cleanly through long lists!
        if (total > max_vis && x >= mr.right() - 14.0f) {
            const float list_h = std::max(1.0f, mr.bottom() - cur_y);
            const float u = std::clamp((y - cur_y) / list_h, 0.0f, 1.0f);
            m_preset_scroll = std::clamp(static_cast<int>(std::lround(u * static_cast<float>(max_scroll))), 0, max_scroll);
            return true;
        }

        const int row = static_cast<int>((y - cur_y) / kRowH);
        const int fidx = m_preset_scroll + row;
        const int n_fac = static_cast<int>(m_spec.presets.size());
        if (fidx >= 0 && fidx < total) {
            const int idx = filtered[static_cast<size_t>(fidx)];
            if (idx >= n_fac && x >= (mr.right() - 32.0f)) {
                const size_t uidx = static_cast<size_t>(idx - n_fac);
                PresetStore::delete_user_preset(m_user_presets[uidx].file_path);
                m_user_presets.erase(m_user_presets.begin() + static_cast<ptrdiff_t>(uidx));
                if (m_preset_idx >= total_preset_count()) {
                    m_preset_idx = std::max(0, total_preset_count() - 1);
                }
                return true;
            }
            apply_preset(idx);
            m_preset_menu_open = false;
            return true;
        }
        return true;
    }

    void handle_utility_click(float x, float y) {
        if (m_ub.pre_prev.contains(x, y) && total_preset_count() > 0) {
            apply_preset(m_preset_idx - 1);
            return;
        }
        if (m_ub.pre_next.contains(x, y) && total_preset_count() > 0) {
            apply_preset(m_preset_idx + 1);
            return;
        }
        if (m_ub.pre_name.contains(x, y)) {
            m_picker_open = false;
            m_preset_menu_open = !m_preset_menu_open;
            if (m_preset_menu_open) {
                m_user_presets = PresetStore::load_user_presets(m_spec.catalog_id);
                m_preset_search.clear();
                m_preset_hl = -1;
                const auto flt = filtered_preset_indices();
                int sel_pos = 0;
                for (size_t i = 0; i < flt.size(); ++i) {
                    if (flt[i] == m_preset_idx) { sel_pos = static_cast<int>(i); break; }
                }
                const int max_vis = preset_menu_max_visible();
                m_preset_scroll = std::clamp(sel_pos - max_vis / 2, 0, std::max(0, static_cast<int>(flt.size()) - max_vis));
            }
            return;
        }
        if (m_ub.ab_a.contains(x, y) && m_active_slot != 0) {
            m_slot_b = capture_state();
            m_active_slot = 0;
            apply_state(m_slot_a);
            return;
        }
        if (m_ub.ab_b.contains(x, y) && m_active_slot != 1) {
            m_slot_a = capture_state();
            m_active_slot = 1;
            apply_state(m_slot_b);
            return;
        }
        if (m_ub.ab_copy.contains(x, y)) {
            auto cur = capture_state();
            if (m_active_slot == 0) m_slot_b = cur;
            else m_slot_a = cur;
            return;
        }
        if (m_ub.undo.contains(x, y) && m_undo_idx > 0) {
            --m_undo_idx;
            apply_state(m_undo_stack[m_undo_idx]);
            return;
        }
        if (m_ub.redo.contains(x, y) && (m_undo_idx + 1u) < m_undo_stack.size()) {
            ++m_undo_idx;
            apply_state(m_undo_stack[m_undo_idx]);
            return;
        }
        if (m_spec.is_instrument) {
            if (m_cb.shell_params && m_ub.routing.contains(x, y)) {
                const int next = (m_cb.shell_params->routing.load(std::memory_order_relaxed) + 1) % 3;
                m_cb.shell_params->routing.store(next, std::memory_order_relaxed);
                return;
            }
            if (m_cb.shell_params && m_ub.hq.contains(x, y)) {
                m_cb.shell_params->hq_2x.store(!m_cb.shell_params->hq_2x.load(std::memory_order_relaxed), std::memory_order_relaxed);
                return;
            }
            if (m_ub.delta.contains(x, y) && m_cb.on_test_trigger) {
                m_cb.on_test_trigger();
                m_test_flash_sec = 0.28f;
                return;
            }
            if (m_ub.bypass.contains(x, y) && m_cb.on_panic) {
                m_cb.on_panic();
                m_panic_flash_sec = 0.28f;
                return;
            }
        } else if (m_cb.shell_params) {
            auto *sp = m_cb.shell_params;
            if (m_ub.routing.contains(x, y)) {
                const int next = (sp->routing.load(std::memory_order_relaxed) + 1) % 3;
                sp->routing.store(next, std::memory_order_relaxed);
                return;
            }
            if (m_ub.hq.contains(x, y)) {
                sp->hq_2x.store(!sp->hq_2x.load(std::memory_order_relaxed), std::memory_order_relaxed);
                return;
            }
            if (m_ub.delta.contains(x, y)) {
                sp->delta.store(!sp->delta.load(std::memory_order_relaxed), std::memory_order_relaxed);
                return;
            }
            if (m_ub.bypass.contains(x, y)) {
                sp->bypass.store(!sp->bypass.load(std::memory_order_relaxed), std::memory_order_relaxed);
                return;
            }
        }
        if (m_ub.theme.contains(x, y)) {
            set_light_theme(!m_light_theme, true);
            return;
        }
    }

    void apply_xy_absolute(float x, float y) {
        const auto &xy = m_spec.xy_pad;
        const Rect plot = stage_plot_rect();
        const float nx = std::clamp((x - plot.x) / std::max(10.0f, plot.w), 0.0f, 1.0f);
        const float ny = std::clamp(1.0f - (y - plot.y) / std::max(10.0f, plot.h), 0.0f, 1.0f);
        emit(UiParamEvent::Change, xy.param_x, xy.x_min + nx * (xy.x_max - xy.x_min));
        emit(UiParamEvent::Change, xy.param_y, xy.y_min + ny * (xy.y_max - xy.y_min));
    }

    void apply_slider_absolute(size_t idx, float x) {
        const auto &s = m_spec.sliders[idx];
        const Rect tr = slider_track_rect(m_slider_rects[idx]);
        float n = std::clamp((x - tr.x) / std::max(10.0f, tr.w), 0.0f, 1.0f);
        if (resolve_control_kind(idx) == ControlKind::SteppedSwitch && s.step_count > 1) {
            n = std::round(n * static_cast<float>(s.step_count - 1)) / static_cast<float>(s.step_count - 1);
        }
        emit(UiParamEvent::Change, s.param_id, s.min_val + n * (s.max_val - s.min_val));
    }

    static Rect vertical_track_rect(Rect cell) noexcept {
        return {cell.right() - 26.0f, cell.y + 8.0f, 4.0f, std::max(22.0f, cell.h - 16.0f)};
    }

    void apply_vertical_slider_absolute(size_t idx, float y) {
        const auto &s = m_spec.sliders[idx];
        const Rect vt = vertical_track_rect(m_slider_rects[idx]);
        const float n = std::clamp(1.0f - (y - vt.y) / std::max(10.0f, vt.h), 0.0f, 1.0f);
        emit(UiParamEvent::Change, s.param_id, s.min_val + n * (s.max_val - s.min_val));
    }

    void draw_title_block() {
        auto &c = m_canvas;
        const auto &p = m_pal;
        const Rect h = m_header_rect;

        c.fill_rect(h.x, h.y, h.w, h.h, p.panel);

        c.fill_rect(0.0f, 0.0f, 44.0f, h.h, p.inv_bg);
        c.draw_text(22.0f, 13.0f, m_spec.catalog_id, 10.0f, p.inv_fg, CadCanvas::Align::Center, 1.45f);
        c.draw_vline(44.0f, 0.0f, h.h, p.border);

        char title_buf[80]{};
        std::snprintf(title_buf, sizeof(title_buf), "%s  %s", m_spec.brand, m_spec.title);
        c.draw_text(56.0f, 7.0f, title_buf, 11.2f, p.text_pri, CadCanvas::Align::Left, 1.35f);
        c.draw_text(56.0f, 22.5f, m_spec.subtitle, 6.6f, p.text_sec, CadCanvas::Align::Left, 0.95f);

        const float meter_box_x = h.right() - 168.0f;
        c.draw_vline(meter_box_x, 0.0f, h.h, p.border);

        MeterSnapshot m{};
        if (m_cb.get_meters) m = m_cb.get_meters();
        m_smooth_in = std::max(m.in_peak, m_smooth_in * 0.85f);
        m_smooth_out = std::max(m.out_peak, m_smooth_out * 0.85f);

        auto pk_norm = [](float pk) -> float {
            if (pk < 1e-5f) return 0.0f;
            return std::clamp((20.0f * std::log10(pk) + 48.0f) / 48.0f, 0.0f, 1.0f);
        };

        const float mx = meter_box_x + 30.0f;
        const float mw = 126.0f;
        auto draw_seg_meter = [&](float y, const char *lbl, float norm, Color active_col, bool clip) {
            c.draw_text(mx - 6.0f, y - 1.0f, lbl, 6.2f, p.text_dim, CadCanvas::Align::Right, 1.0f);
            const int segs = 24;
            const float step = mw / static_cast<float>(segs);
            const int lit = static_cast<int>(std::round(norm * segs));
            for (int i = 0; i < segs; ++i) {
                const bool on = (i < lit);
                const bool red_zone = (i >= 21);
                Color sc = on ? ((red_zone || clip) ? p.warn : active_col) : p.track_bg;
                c.fill_rect(mx + i * step, y, step - 1.5f, 4.0f, sc);
            }
        };

        draw_seg_meter(8.0f,  m_spec.is_instrument ? "L" : "IN",  pk_norm(m_smooth_in),  m_spec.is_instrument ? p.text_pri : p.text_sec, m_smooth_in > 0.99f);
        draw_seg_meter(16.5f, m_spec.is_instrument ? "R" : "OUT", pk_norm(m_smooth_out), p.text_pri, m_smooth_out > 0.99f);

        static constexpr float kDbPos[5] = {0.0f, 0.50f, 0.75f, 0.875f, 1.0f};
        static constexpr const char *kDbLbl[5] = {"-48", "-24", "-12", "-6", "0"};
        for (int i = 0; i < 5; ++i) {
            const float tx = mx + kDbPos[i] * (mw - 1.5f);
            c.draw_vline(tx, 22.5f, 25.5f, p.border_hi);
            c.draw_text(tx, 27.0f, kDbLbl[i], 5.5f, p.text_dim,
                        (i == 0) ? CadCanvas::Align::Left : (i == 4 ? CadCanvas::Align::Right : CadCanvas::Align::Center), 0.9f);
        }

        c.draw_hline(0.0f, h.w, h.bottom() - 1.0f, p.border);
    }

    void draw_utility_bar() {
        auto &c = m_canvas;
        const auto &p = m_pal;
        const Rect u = m_util_rect;

        c.fill_rect(u.x, u.y, u.w, u.h, p.bg);

        auto draw_ubtn = [&](Rect r, const char *lbl, bool active, bool accent_hot, bool enabled = true) {
            const bool hov = enabled && r.contains(m_hover_x, m_hover_y);
            if (active && accent_hot) {
                c.fill_rect(r.x, r.y, r.w, r.h, p.accent);
                c.draw_text(r.cx(), r.y + 9.5f, lbl, 6.8f, Color::hex(0xF6F7F9), CadCanvas::Align::Center, 1.25f);
            } else if (active) {
                c.fill_rect(r.x, r.y, r.w, r.h, p.inv_bg);
                c.draw_text(r.cx(), r.y + 9.5f, lbl, 6.8f, p.inv_fg, CadCanvas::Align::Center, 1.25f);
            } else {
                if (hov) c.fill_rect(r.x, r.y, r.w, r.h, p.panel_hov);
                const Color tc = !enabled ? p.text_dim.with_alpha(120) : (hov ? p.text_pri : p.text_sec);
                c.draw_text(r.cx(), r.y + 9.5f, lbl, 6.8f, tc, CadCanvas::Align::Center, 1.0f);
            }
            c.draw_vline(r.right(), r.y, r.bottom(), p.border);
        };

        // 1. Factory + User Preset Selector: [ < ]  PRESET NAME v  [ > ]
        const int n_fac = static_cast<int>(m_spec.presets.size());
        const int total_pre = total_preset_count();
        const bool has_pre = total_pre > 0;
        draw_ubtn(m_ub.pre_prev, "<", false, false, has_pre);
        {
            const Rect r = m_ub.pre_name;
            const bool hov = r.contains(m_hover_x, m_hover_y) || m_preset_menu_open;
            if (m_preset_menu_open) c.fill_rect(r.x, r.y, r.w, r.h, p.inv_bg);
            else if (hov) c.fill_rect(r.x, r.y, r.w, r.h, p.panel_hov);
            char plbl[80]{};
            if (has_pre) {
                const int idx = std::clamp(m_preset_idx, 0, total_pre - 1);
                if (idx < n_fac) {
                    std::snprintf(plbl, sizeof(plbl), "%02d/%d %s%s", idx + 1, total_pre,
                                  m_spec.presets[static_cast<size_t>(idx)].name.c_str(), m_preset_modified ? "*" : "");
                } else {
                    const int uidx = idx - n_fac;
                    std::snprintf(plbl, sizeof(plbl), "U%d/%d %s%s", uidx + 1, total_pre,
                                  m_user_presets[static_cast<size_t>(uidx)].name.c_str(), m_preset_modified ? "*" : "");
                }
            } else {
                std::snprintf(plbl, sizeof(plbl), "01 DEFAULT");
            }
            std::string ptxt(plbl);
            const float max_pw = std::max(40.0f, r.w - 28.0f);
            if (CadCanvas::measure_text(ptxt.c_str(), 6.8f) > max_pw) {
                while (ptxt.size() > 6u && CadCanvas::measure_text((ptxt + "..").c_str(), 6.8f) > max_pw) {
                    ptxt.pop_back();
                }
                ptxt += "..";
            }
            const Color fg = m_preset_menu_open ? p.inv_fg : p.text_pri;
            const Color caret_c = m_preset_menu_open ? p.inv_fg : p.text_dim;
            c.draw_text(r.x + 8.0f, r.y + 9.5f, ptxt.c_str(), 6.8f, fg, CadCanvas::Align::Left, 1.05f);
            c.draw_text(r.right() - 8.0f, r.y + 9.5f, m_preset_menu_open ? "^" : "V", 5.8f, caret_c, CadCanvas::Align::Right, 1.0f);
            c.draw_vline(r.right(), r.y, r.bottom(), p.border);
        }
        draw_ubtn(m_ub.pre_next, ">", false, false, has_pre);

        // 2. A / B Compare & Copy
        draw_ubtn(m_ub.ab_a, "A", m_active_slot == 0, false, true);
        draw_ubtn(m_ub.ab_b, "B", m_active_slot == 1, false, true);
        draw_ubtn(m_ub.ab_copy, (m_active_slot == 0) ? "A>B" : "B>A", false, false, true);

        // 3. Plugin Undo / Redo
        draw_ubtn(m_ub.undo, "UNDO", false, false, m_undo_idx > 0);
        draw_ubtn(m_ub.redo, "REDO", false, false, (m_undo_idx + 1u) < m_undo_stack.size());

        // 4. Shared DSP Shell Controls: Effect vs Synth Instrument mode
        int routing = 0;
        bool hq = false, delta = false, byp = false;
        if (m_cb.shell_params) {
            routing = m_cb.shell_params->routing.load(std::memory_order_relaxed);
            hq = m_cb.shell_params->hq_2x.load(std::memory_order_relaxed);
            delta = m_cb.shell_params->delta.load(std::memory_order_relaxed);
            byp = m_cb.shell_params->bypass.load(std::memory_order_relaxed);
        }
        if (m_spec.is_instrument) {
            static constexpr const char *kVoiceLbl[3] = {"POLY8", "MONO", "UNI2"};
            draw_ubtn(m_ub.routing, kVoiceLbl[std::clamp(routing, 0, 2)], routing != 0, false, m_cb.shell_params != nullptr);
            draw_ubtn(m_ub.hq, hq ? "HQ:2X" : "HQ:1X", hq, false, m_cb.shell_params != nullptr);
            draw_ubtn(m_ub.delta, "TEST", m_test_flash_sec > 0.0f, true, static_cast<bool>(m_cb.on_test_trigger));
            draw_ubtn(m_ub.bypass, "PANIC", m_panic_flash_sec > 0.0f, true, static_cast<bool>(m_cb.on_panic));
        } else {
            static constexpr const char *kRouteLbl[3] = {"CH:ST", "CH:MID", "CH:SID"};
            draw_ubtn(m_ub.routing, kRouteLbl[std::clamp(routing, 0, 2)], routing != 0, false, m_cb.shell_params != nullptr);
            draw_ubtn(m_ub.hq, hq ? "HQ:2X" : "HQ:1X", hq, false, m_cb.shell_params != nullptr);
            draw_ubtn(m_ub.delta, "DELTA", delta, true, m_cb.shell_params != nullptr);
            draw_ubtn(m_ub.bypass, "BYP", byp, true, m_cb.shell_params != nullptr);
        }
        draw_ubtn(m_ub.theme, m_light_theme ? "LT" : "DK", false, false, true);

        c.draw_hline(0.0f, u.w, u.bottom() - 1.0f, p.border);
    }

    void draw_analyzer_viewport() {
        auto &c = m_canvas;
        const auto &p = m_pal;
        const Rect s = m_stage_rect;

        c.fill_rect(s.x, s.y, s.w, s.h, p.stage_bg);

        if (m_cb.draw_stage) {
            m_cb.draw_stage(c, s, p, m_time_sec);
        }

        if (m_spec.xy_pad.enabled) {
            const auto &xy = m_spec.xy_pad;
            const Rect plot = stage_plot_rect();
            const double vx = get_param(xy.param_x);
            const double vy = get_param(xy.param_y);
            const float nx = std::clamp(static_cast<float>((vx - xy.x_min) / std::max(1e-9, xy.x_max - xy.x_min)), 0.0f, 1.0f);
            const float ny = std::clamp(static_cast<float>((vy - xy.y_min) / std::max(1e-9, xy.y_max - xy.y_min)), 0.0f, 1.0f);
            const float px = plot.x + nx * plot.w;
            const float py = plot.y + (1.0f - ny) * plot.h;

            const bool active = (m_drag_kind == DragKind::XyStage) || s.contains(m_hover_x, m_hover_y);
            const Color line_c = active ? p.accent.with_alpha(110) : p.border_hi.with_alpha(95);
            c.draw_dashed_vline(px, plot.y, plot.bottom(), 3.0f, 3.0f, line_c);
            c.draw_dashed_hline(plot.x, plot.right(), py, 3.0f, 3.0f, line_c);

            c.draw_reticle(px, py, 9.0f, 3.0f, active ? p.accent : p.text_pri);
            c.stroke_rect_sharp({px - 3.0f, py - 3.0f, 7.0f, 7.0f}, active ? p.accent : p.text_pri);
            c.fill_rect(std::round(px), std::round(py), 1.0f, 1.0f, p.accent);

            char tx[40]{}, ty[40]{}, hud[112]{};
            if (m_cb.format_param) {
                m_cb.format_param(xy.param_x, vx, tx, sizeof(tx));
                m_cb.format_param(xy.param_y, vy, ty, sizeof(ty));
            }
            std::snprintf(hud, sizeof(hud), "%s:%s   %s:%s", xy.x_label, tx, xy.y_label, ty);
            c.draw_text(s.right() - 12.0f, s.y + 7.5f, hud, 7.0f, p.text_sec, CadCanvas::Align::Right, 1.0f);
        }

        // Subtle monitoring badge when DELTA or BYPASS is active so engineer never forgets!
        if (!m_spec.is_instrument && m_cb.shell_params) {
            const bool byp = m_cb.shell_params->bypass.load(std::memory_order_relaxed);
            const bool del = m_cb.shell_params->delta.load(std::memory_order_relaxed);
            if (byp || del) {
                const Rect badge{s.right() - 120.0f, s.y + 24.0f, 106.0f, 16.0f};
                c.fill_rect(badge.x, badge.y, badge.w, badge.h, p.accent);
                c.draw_text(badge.cx(), badge.y + 4.5f,
                            byp ? "BYPASS ACTIVE" : "DELTA: WET - DRY",
                            6.6f, Color::hex(0xF6F7F9), CadCanvas::Align::Center, 1.25f);
            }
        }

        c.draw_hline(0.0f, s.w, s.bottom() - 1.0f, p.border);
    }

    void draw_mode_matrix() {
        if (!m_spec.mode_bar.enabled || m_spec.mode_bar.count <= 0) return;
        auto &c = m_canvas;
        const auto &p = m_pal;
        const Rect r = m_mode_rect;
        const int cur = static_cast<int>(std::round(get_param(m_spec.mode_bar.param_id)));
        const int n = m_spec.mode_bar.count;
        const float seg_w = r.w / static_cast<float>(n);

        for (int i = 0; i < n; ++i) {
            const Rect seg{r.x + i * seg_w, r.y, seg_w, r.h};
            const bool is_sel = (i == cur);
            const bool is_hov = seg.contains(m_hover_x, m_hover_y);

            if (is_sel) {
                c.fill_rect(seg.x, seg.y, seg.w, seg.h, p.inv_bg);
                c.fill_rect(seg.x, seg.y, seg.w, 2.0f, p.accent);
            } else {
                c.fill_rect(seg.x, seg.y, seg.w, seg.h, is_hov ? p.panel_hov : p.bg);
            }
            if (i > 0) c.draw_vline(seg.x, seg.y, seg.bottom(), p.border);

            char lbl[48]{};
            std::snprintf(lbl, sizeof(lbl), "0%d  %s", i + 1, m_spec.mode_bar.labels[i]);
            c.draw_text(seg.cx(), seg.y + 10.5f, lbl, 7.6f,
                        is_sel ? p.inv_fg : (is_hov ? p.text_pri : p.text_sec),
                        CadCanvas::Align::Center, is_sel ? 1.3f : 1.0f);
        }
        c.draw_hline(0.0f, r.w, r.bottom() - 1.0f, p.border);
    }

    void draw_attenuator_matrix() {
        auto &c = m_canvas;
        const auto &p = m_pal;

        // Optional 18px Flagship 3-Column Architectural Section Header Strip
        if (m_col_hdr_rect.h > 0.5f && m_slider_cols == 3) {
            const float cw = m_col_hdr_rect.w / 3.0f;
            c.fill_rect(m_col_hdr_rect.x, m_col_hdr_rect.y, m_col_hdr_rect.w, m_col_hdr_rect.h, p.bg);
            for (int col = 0; col < 3; ++col) {
                const float cx = m_col_hdr_rect.x + col * cw;
                if (col > 0) c.draw_vline(cx, m_col_hdr_rect.y, m_col_hdr_rect.bottom(), p.border);
                const Color dot_c = (col == 0) ? p.accent : ((col == 1) ? p.accent2 : p.text_pri);
                c.fill_rect(cx + 12.0f, m_col_hdr_rect.y + 6.0f, 4.0f, 5.0f, dot_c);
                if (m_spec.col_headers[col]) {
                    c.draw_text(cx + 22.0f, m_col_hdr_rect.y + 6.0f, m_spec.col_headers[col],
                                5.8f, p.text_dim, CadCanvas::Align::Left, 1.05f);
                }
            }
            c.draw_hline(m_col_hdr_rect.x, m_col_hdr_rect.right(), m_col_hdr_rect.bottom() - 1.0f, p.border);
        }

        for (size_t i = 0; i < m_spec.sliders.size() && i < m_slider_rects.size(); ++i) {
            const auto &s = m_spec.sliders[i];
            const Rect cell = m_slider_rects[i];
            const bool is_drag = (m_drag_kind == DragKind::Slider && m_drag_slider_idx == static_cast<int>(i));
            const bool is_hov  = cell.contains(m_hover_x, m_hover_y);
            const bool is_hi   = m_cb.is_param_highlighted && m_cb.is_param_highlighted(s.param_id);

            const char *dyn_lbl = m_cb.get_param_label ? m_cb.get_param_label(s.param_id) : nullptr;
            const char *eff_lbl = (dyn_lbl && *dyn_lbl) ? dyn_lbl : s.label;
            const bool dim_unused = (eff_lbl[0] == '-' && eff_lbl[1] == '\0');

            // Base cell surface + architectural blueprint borders
            c.fill_rect(cell.x, cell.y, cell.w, cell.h,
                        dim_unused ? p.bg : ((is_drag || is_hov) ? p.panel_hov : p.panel));
            if (is_hi && !dim_unused) {
                c.fill_rect(cell.x, cell.y, 3.0f, cell.h - 1.0f, p.accent);
                c.fill_rect(cell.x + 3.0f, cell.y, cell.w - 3.0f, cell.h - 1.0f, p.accent.with_alpha(16));
            }
            if ((static_cast<int>(i) % m_slider_cols) > 0) c.draw_vline(cell.x, cell.y, cell.bottom(), p.border);
            c.draw_hline(cell.x, cell.right(), cell.bottom() - 1.0f, p.border);

            char idx_buf[8]{};
            std::snprintf(idx_buf, sizeof(idx_buf), "P%u", static_cast<unsigned>(s.param_id + 1u));

            // Clean architectural hatched blank bay for unpopulated formula variable slots
            if (dim_unused) {
                c.draw_hatch_rect({cell.x + 6.0f, cell.y + 6.0f, cell.w - 12.0f, cell.h - 12.0f},
                                  10.0f, p.border.with_alpha(65));
                c.draw_text(cell.x + 14.0f, cell.cy() - 3.0f, idx_buf, 6.0f,
                            p.text_dim.with_alpha(110), CadCanvas::Align::Left, 0.95f);
                c.draw_text(cell.cx(), cell.cy() - 3.0f, "OPEN BAY", 5.8f,
                            p.text_dim.with_alpha(115), CadCanvas::Align::Center, 0.95f);
                continue;
            }

            const double val = get_param(s.param_id);
            const float norm  = std::clamp(static_cast<float>((val - s.min_val) / std::max(1e-9, s.max_val - s.min_val)), 0.0f, 1.0f);
            const float def_n = std::clamp(static_cast<float>((s.def_val - s.min_val) / std::max(1e-9, s.max_val - s.min_val)), 0.0f, 1.0f);

            char val_txt[48]{};
            if (m_cb.format_param) m_cb.format_param(s.param_id, val, val_txt, sizeof(val_txt));

            const ControlKind kind = resolve_control_kind(i);
            const bool hot = is_drag || is_hi;

            if (kind == ControlKind::PrecisionDial) {
                // ============================================================
                // BRAUN ATELIER / R&S 270-DEG MACHINED PRECISION ROTARY DIAL
                // ============================================================
                constexpr float kPi = 3.14159265359f;
                constexpr float kMinA = 0.75f * kPi;   // 7:30 o'clock (135 deg)
                constexpr float kSweep = 1.50f * kPi;  // 270 deg sweep -> 4:30 o'clock
                const float dial_r = std::clamp(cell.h * 0.35f, 13.5f, 17.5f);
                const float dcx = cell.x + dial_r + 14.0f;
                const float dcy = cell.y + cell.h * 0.52f;
                const float cap_r = dial_r * 0.67f;

                // 17 calibrated radial vernier ticks around the outer crown
                for (int tk = 0; tk <= 16; ++tk) {
                    const float tu = static_cast<float>(tk) / 16.0f;
                    const float ang = kMinA + tu * kSweep;
                    const bool major = (tk % 4) == 0;
                    const float r0 = dial_r - 0.6f;
                    const float r1 = dial_r + (major ? 2.5f : 1.3f);
                    c.draw_line_aa(dcx + std::cos(ang) * r0, dcy + std::sin(ang) * r0,
                                   dcx + std::cos(ang) * r1, dcy + std::sin(ang) * r1,
                                   major ? 0.48f : 0.34f, major ? p.border_hi : p.border);
                }

                // Background recessed arc + live value sweep arc
                const float arc_r = dial_r - 2.2f;
                c.draw_arc_aa(dcx, dcy, arc_r, kMinA, kMinA + kSweep, 0.92f, p.track_bg);
                const float val_a = kMinA + norm * kSweep;
                const Color arc_c = hot ? p.accent : p.text_pri.with_alpha(205);
                if (s.bipolar) {
                    const float mid_a = kMinA + 0.5f * kSweep;
                    if (std::abs(val_a - mid_a) > 0.02f) {
                        c.draw_arc_aa(dcx, dcy, arc_r, std::min(mid_a, val_a), std::max(mid_a, val_a), 1.12f, arc_c);
                    }
                } else if (norm > 0.008f) {
                    c.draw_arc_aa(dcx, dcy, arc_r, kMinA, val_a, 1.12f, arc_c);
                }

                // Default calibration reference pip on rim
                const float def_a = kMinA + def_n * kSweep;
                c.fill_circle_aa(dcx + std::cos(def_a) * (dial_r + 3.2f),
                                 dcy + std::sin(def_a) * (dial_r + 3.2f), 0.95f, p.text_dim);

                // Machined anodized knob body + fine concentric lathe bevel
                c.fill_circle_aa(dcx, dcy, cap_r, is_hov || is_drag ? p.panel : p.bg);
                c.draw_circle_aa(dcx, dcy, cap_r, 0.58f, hot ? p.accent : (is_hov ? p.text_sec : p.border_hi));
                c.draw_circle_aa(dcx, dcy, cap_r * 0.62f, 0.32f, p.border.with_alpha(120));

                // Razor-sharp Dieter Rams indicator needle
                const float nx0 = dcx + std::cos(val_a) * (cap_r * 0.24f);
                const float ny0 = dcy + std::sin(val_a) * (cap_r * 0.24f);
                const float nx1 = dcx + std::cos(val_a) * (cap_r * 0.92f);
                const float ny1 = dcy + std::sin(val_a) * (cap_r * 0.92f);
                c.draw_line_aa(nx0, ny0, nx1, ny1, 0.92f, hot ? p.accent : p.text_pri);

                // Right-aligned technical readout block (Index + Label / Value + micro-gauge)
                const float tx = dcx + dial_r + 12.0f;
                const float tw = std::max(40.0f, cell.right() - 12.0f - tx);
                c.draw_text(tx, cell.y + 8.5f, idx_buf, 6.0f,
                            hot ? p.accent : p.text_dim, CadCanvas::Align::Left, 1.0f);
                const float lx = tx + ((i >= 9) ? 24.0f : 19.0f);
                c.draw_text(lx, cell.y + 8.0f, eff_lbl, 6.8f,
                            hot ? p.text_pri : p.text_sec, CadCanvas::Align::Left, 1.05f);
                c.draw_text(tx, cell.y + cell.h * 0.46f, val_txt, 9.2f,
                            p.text_pri, CadCanvas::Align::Left, 1.25f);

                // Subtle 1.5px bottom scan-bar under numerical value
                const float by = cell.bottom() - 8.5f;
                c.fill_rect(tx, by, tw, 1.5f, p.track_bg);
                if (s.bipolar) {
                    const float mx = tx + tw * 0.5f;
                    const float vx = tx + tw * norm;
                    c.fill_rect(std::min(mx, vx), by, std::abs(vx - mx), 1.5f, hot ? p.accent : p.accent2);
                } else {
                    c.fill_rect(tx, by, tw * norm, 1.5f, hot ? p.accent : p.accent2);
                }
            } else if (kind == ControlKind::VerticalFader) {
                // ============================================================
                // CONSOLE CHANNEL-STRIP VERTICAL ATTENUATOR
                // ============================================================
                const Rect vt = vertical_track_rect(cell);
                c.draw_text(cell.x + 14.0f, cell.y + 9.0f, idx_buf, 6.4f,
                            hot ? p.accent : p.text_dim, CadCanvas::Align::Left, 1.0f);
                const float lbl_x = cell.x + ((i >= 9) ? 38.0f : 32.0f);
                c.draw_text(lbl_x, cell.y + 8.5f, eff_lbl, 7.0f,
                            hot ? p.text_pri : p.text_sec, CadCanvas::Align::Left, 1.05f);
                c.draw_text(cell.x + 14.0f, cell.y + cell.h * 0.50f, val_txt, 9.4f,
                            p.text_pri, CadCanvas::Align::Left, 1.25f);

                // Calibrated horizontal ladder ticks beside rail
                for (int tk = 0; tk <= 6; ++tk) {
                    const float ty = vt.y + (static_cast<float>(tk) / 6.0f) * vt.h;
                    const bool maj = (tk == 0 || tk == 3 || tk == 6);
                    c.draw_hline(vt.x - (maj ? 7.0f : 4.5f), vt.x - 1.5f, ty, maj ? p.border_hi : p.border);
                    c.draw_hline(vt.right() + 1.5f, vt.right() + (maj ? 7.0f : 4.5f), ty, maj ? p.border_hi : p.border);
                }
                c.fill_rect(vt.x + 1.0f, vt.y, 2.0f, vt.h, p.track_bg);
                const float pos_y = vt.y + (1.0f - norm) * vt.h;
                const Color fill_c = hot ? p.accent : p.text_pri.with_alpha(190);
                if (s.bipolar) {
                    const float mid_y = vt.y + 0.5f * vt.h;
                    c.fill_rect(vt.x + 1.0f, std::min(mid_y, pos_y), 2.0f, std::abs(pos_y - mid_y), fill_c);
                } else {
                    c.fill_rect(vt.x + 1.0f, pos_y, 2.0f, vt.bottom() - pos_y, fill_c);
                }
                // Machined horizontal console fader cap
                c.fill_rect(vt.cx() - 8.0f, std::round(pos_y) - 2.5f, 16.0f, 5.0f, hot ? p.accent : p.text_pri);
                c.draw_hline(vt.cx() - 6.0f, vt.cx() + 6.0f, std::round(pos_y), hot ? p.inv_fg : p.bg);
            } else if (kind == ControlKind::SteppedSwitch && s.step_count > 1) {
                // ============================================================
                // DETENTED HARDWARE STEPPED SWITCH
                // ============================================================
                c.draw_text(cell.x + 14.0f, cell.y + 8.5f, idx_buf, 6.4f,
                            hot ? p.accent : p.text_dim, CadCanvas::Align::Left, 1.0f);
                const float lbl_x = cell.x + ((i >= 9) ? 38.0f : 32.0f);
                c.draw_text(lbl_x, cell.y + 8.0f, eff_lbl, 7.0f,
                            hot ? p.text_pri : p.text_sec, CadCanvas::Align::Left, 1.05f);
                c.draw_text(cell.right() - 14.0f, cell.y + 7.5f, val_txt, 8.8f,
                            p.text_pri, CadCanvas::Align::Right, 1.2f);
                const Rect tr = slider_track_rect(cell);
                const int steps = std::clamp(s.step_count, 2, 8);
                const int cur_step = std::clamp(static_cast<int>(std::lround(norm * static_cast<float>(steps - 1))), 0, steps - 1);
                const float sw = tr.w / static_cast<float>(steps);
                for (int st = 0; st < steps; ++st) {
                    const Rect sr{tr.x + st * sw + 1.0f, tr.y - 5.0f, sw - 2.0f, 11.0f};
                    const bool on = (st == cur_step);
                    c.fill_rect(sr.x, sr.y, sr.w, sr.h, on ? (hot ? p.accent : p.inv_bg) : p.track_bg);
                    c.stroke_rect_sharp(sr, on ? (hot ? p.accent : p.border_hi) : p.border);
                }
            } else {
                // ============================================================
                // CLASSIC VERNIER CALIPER ATTENUATOR RAIL
                // ============================================================
                c.draw_text(cell.x + 14.0f, cell.y + 8.5f, idx_buf, 6.6f,
                            hot ? p.accent : p.text_dim, CadCanvas::Align::Left, 1.0f);
                const float lbl_x = cell.x + ((i >= 9) ? 39.0f : 33.0f);
                c.draw_text(lbl_x, cell.y + 8.0f, eff_lbl, 7.2f,
                            hot ? p.text_pri : p.text_sec, CadCanvas::Align::Left, 1.05f);
                c.draw_text(cell.right() - 14.0f, cell.y + 7.5f, val_txt, 9.2f,
                            p.text_pri, CadCanvas::Align::Right, 1.25f);

                const Rect tr = slider_track_rect(cell);
                for (int tk = 0; tk <= 10; ++tk) {
                    const float tx = tr.x + (static_cast<float>(tk) / 10.0f) * tr.w;
                    const bool major = (tk == 0 || tk == 5 || tk == 10);
                    c.draw_vline(tx, tr.y - (major ? 4.0f : 2.5f), tr.y - 0.5f, major ? p.border_hi : p.border);
                }

                c.fill_rect(tr.x, tr.y, tr.w, 2.0f, p.track_bg);
                const float def_x = tr.x + def_n * tr.w;
                c.draw_vline(def_x, tr.y + 3.0f, tr.y + 6.5f, p.text_dim);

                const float pos_x = tr.x + norm * tr.w;
                const Color fill_c = hot ? p.accent : p.text_pri.with_alpha(190);
                if (s.bipolar) {
                    const float mid_x = tr.x + 0.5f * tr.w;
                    c.fill_rect(std::min(mid_x, pos_x), tr.y, std::abs(pos_x - mid_x), 2.0f, fill_c);
                } else {
                    c.fill_rect(tr.x, tr.y, tr.w * norm, 2.0f, fill_c);
                }

                c.fill_rect(std::round(pos_x) - 1.0f, tr.y - 5.0f, 3.0f, 11.0f, hot ? p.accent : p.text_pri);
                c.fill_rect(std::round(pos_x), tr.y - 4.0f, 1.0f, 9.0f, hot ? p.inv_fg : p.bg);
            }
        }
    }

    void draw_preset_menu() {
        auto &c = m_canvas;
        const auto &p = m_pal;
        const Rect mr = preset_menu_rect();
        constexpr float kRowH = 22.0f;

        // Crisp architectural dropdown overlay with dark drop shadow frame
        c.fill_rect(mr.x + 3.0f, mr.y + 3.0f, mr.w, mr.h, Color::hex(0x000000, 95));
        c.fill_rect(mr.x, mr.y, mr.w, mr.h, p.panel);

        const auto tabs = preset_category_tabs();
        const bool has_tabs = !tabs.empty();
        const bool has_search = has_preset_search();
        const auto filtered = filtered_preset_indices();
        const int total = static_cast<int>(filtered.size());
        const int max_vis = preset_menu_max_visible();
        const int vis = std::min(std::max(1, total), max_vis);
        const bool has_sb = (total > max_vis);
        const float sb_w = has_sb ? 12.0f : 0.0f;

        float cur_y = mr.y + 1.0f;

        // Optional Row 0: Archival Category Filter Tab Strip (ALL | CORE | SUB | FM | PHYS | CLUB | USER)
        if (has_tabs) {
            const float tw = (mr.w - 2.0f) / static_cast<float>(tabs.size());
            for (size_t ti = 0; ti < tabs.size(); ++ti) {
                const Rect tr{mr.x + 1.0f + static_cast<float>(ti) * tw, cur_y, tw, kRowH};
                const bool is_all = (tabs[ti] == "ALL");
                const bool active = is_all ? (m_preset_cat_filter.empty() || m_preset_cat_filter == "ALL")
                                           : (m_preset_cat_filter == tabs[ti]);
                const bool hov = tr.contains(m_hover_x, m_hover_y);
                c.fill_rect(tr.x, tr.y, tr.w, tr.h, active ? p.inv_bg : (hov ? p.panel_hov : p.bg));
                if (active) c.fill_rect(tr.x, tr.y, tr.w, 2.0f, p.accent);
                if (ti > 0) c.draw_vline(tr.x, tr.y, tr.bottom(), p.border);
                c.draw_text(tr.cx(), tr.y + 7.5f, tabs[ti].c_str(), 5.8f,
                            active ? p.inv_fg : (hov ? p.text_pri : p.text_sec),
                            CadCanvas::Align::Center, active ? 1.15f : 1.0f);
            }
            cur_y += kRowH;
            c.draw_hline(mr.x, mr.right(), cur_y, p.border_hi);
        }

        // Optional Row 1: Instant Live Search Input Bar (active immediately on keyboard typing!)
        if (has_search) {
            const Rect sr{mr.x + 1.0f, cur_y, mr.w - 2.0f, kRowH};
            c.fill_rect(sr.x, sr.y, sr.w, sr.h, p.stage_bg);
            c.fill_rect(sr.x, sr.y, 3.0f, sr.h, p.accent);
            c.draw_text(sr.x + 10.0f, sr.y + 7.5f, "FIND:", 5.8f, p.accent, CadCanvas::Align::Left, 1.15f);
            const bool blink = (static_cast<int>(m_time_sec * 2.2f) & 1) == 0;
            if (m_preset_search.empty()) {
                const char *ph = blink ? "_ TYPE TO FILTER (MS-20, 303, TAPE, FDN...)" : "  TYPE TO FILTER (MS-20, 303, TAPE, FDN...)";
                c.draw_text(sr.x + 48.0f, sr.y + 7.5f, ph, 5.7f, p.text_dim, CadCanvas::Align::Left, 0.95f);
            } else {
                std::string qdisp;
                qdisp.reserve(m_preset_search.size() + 2u);
                for (unsigned char ch : m_preset_search) qdisp.push_back(static_cast<char>(std::toupper(ch)));
                if (blink) qdisp.push_back('_');
                c.draw_text(sr.x + 48.0f, sr.y + 7.5f, qdisp.c_str(), 6.3f, p.text_pri, CadCanvas::Align::Left, 1.15f);

                const Rect clr_r{sr.right() - 22.0f, sr.y, 22.0f, kRowH};
                const bool clr_hov = clr_r.contains(m_hover_x, m_hover_y);
                if (clr_hov) c.fill_rect(clr_r.x, clr_r.y, clr_r.w, clr_r.h, p.warn);
                c.draw_vline(clr_r.x, clr_r.y, clr_r.bottom(), p.border);
                c.draw_text(clr_r.cx(), clr_r.y + 7.5f, "X", 5.8f,
                            clr_hov ? Color::hex(0xF6F7F9) : p.text_sec, CadCanvas::Align::Center, 1.1f);
            }
            cur_y += kRowH;
            c.draw_hline(mr.x, mr.right(), cur_y, p.border_hi);
        }

        // Action Row: [+ SAVE CURRENT AS USER PRESET] + live scroll range badge
        const Rect save_r{mr.x + 1.0f, cur_y, mr.w - 2.0f, kRowH};
        const bool save_hov = save_r.contains(m_hover_x, m_hover_y);
        c.fill_rect(save_r.x, save_r.y, save_r.w, save_r.h, save_hov ? p.accent : p.bg);
        c.draw_text(save_r.x + 10.0f, save_r.y + 7.5f, "+ SAVE CURRENT AS USER PRESET", 6.1f,
                    save_hov ? Color::hex(0xF6F7F9) : p.accent, CadCanvas::Align::Left, 1.1f);
        {
            char cnt_buf[40]{};
            if (total == 0) {
                std::snprintf(cnt_buf, sizeof(cnt_buf), "0 / %d MATCHES", total_preset_count());
            } else if (!m_preset_search.empty()) {
                std::snprintf(cnt_buf, sizeof(cnt_buf), "%d / %d MATCHES", total, total_preset_count());
            } else {
                const int lo = std::min(total, m_preset_scroll + 1);
                const int hi = std::min(total, m_preset_scroll + vis);
                std::snprintf(cnt_buf, sizeof(cnt_buf), has_sb ? "%d-%d / %d  (WHEEL)" : "%d PRESETS", lo, hi, total);
            }
            c.draw_text(save_r.right() - 10.0f, save_r.y + 7.5f, cnt_buf, 5.5f,
                        save_hov ? Color::hex(0xF6F7F9) : p.text_dim, CadCanvas::Align::Right, 0.95f);
        }
        cur_y += kRowH;
        c.draw_hline(mr.x, mr.right(), cur_y, p.border_hi);

        const int n_fac = static_cast<int>(m_spec.presets.size());
        const float list_top = cur_y;
        const float row_w = mr.w - 2.0f - sb_w;
        if (total == 0) {
            const Rect rr{mr.x + 1.0f, list_top, row_w, kRowH};
            c.draw_text(rr.cx(), rr.y + 7.5f, "NO MATCHING PRESETS  /  ESC OR [X] TO CLEAR", 5.8f,
                        p.text_dim, CadCanvas::Align::Center, 0.95f);
        }
        for (int r = 0; r < vis; ++r) {
            const int fidx = m_preset_scroll + r;
            if (fidx >= total) break;
            const int idx = filtered[static_cast<size_t>(fidx)];
            const Rect rr{mr.x + 1.0f, list_top + r * kRowH, row_w, kRowH};
            const bool is_sel = (idx == m_preset_idx);
            const bool is_hl  = (fidx == m_preset_hl);
            const bool is_hov = rr.contains(m_hover_x, m_hover_y) || is_hl;
            const bool is_user = (idx >= n_fac);

            if (is_sel) {
                c.fill_rect(rr.x, rr.y, rr.w, rr.h, p.inv_bg);
                c.fill_rect(rr.x, rr.y, 3.0f, rr.h, p.accent);
            } else if (is_hov) {
                c.fill_rect(rr.x, rr.y, rr.w, rr.h, p.panel_hov);
                if (is_hl) c.fill_rect(rr.x, rr.y, 3.0f, rr.h, p.accent2);
            }

            if (has_tabs) {
                const std::string cat = preset_category_short(idx);
                const std::string title = preset_display_title(idx);
                // Crisp aligned category tag pill
                const Rect tag_r{rr.x + 8.0f, rr.y + 4.0f, 52.0f, kRowH - 8.0f};
                c.fill_rect(tag_r.x, tag_r.y, tag_r.w, tag_r.h,
                            is_sel ? p.accent : p.stage_bg);
                c.draw_text(tag_r.cx(), rr.y + 7.5f, cat.empty() ? "CORE" : cat.c_str(), 5.4f,
                            is_sel ? Color::hex(0xF6F7F9) : p.accent2, CadCanvas::Align::Center, 1.05f);
                c.draw_text(tag_r.right() + 10.0f, rr.y + 7.5f, title.c_str(), 6.3f,
                            is_sel ? p.inv_fg : (is_hov ? p.text_pri : p.text_sec),
                            CadCanvas::Align::Left, is_sel ? 1.15f : 1.0f);
            } else {
                char line[64]{};
                if (!is_user) {
                    std::snprintf(line, sizeof(line), "%02d  %s", idx + 1, m_spec.presets[static_cast<size_t>(idx)].name.c_str());
                } else {
                    const int ui = idx - n_fac;
                    std::snprintf(line, sizeof(line), "U%d  %s", ui + 1, m_user_presets[static_cast<size_t>(ui)].name.c_str());
                }
                c.draw_text(rr.x + 10.0f, rr.y + 7.5f, line, 6.4f,
                            is_sel ? p.inv_fg : (is_hov ? p.text_pri : p.text_sec),
                            CadCanvas::Align::Left, is_sel ? 1.15f : 1.0f);
            }

            if (is_user) {
                const Rect del_r{rr.right() - 22.0f, rr.y, 22.0f, rr.h};
                const bool del_hov = del_r.contains(m_hover_x, m_hover_y);
                c.draw_text(del_r.cx(), rr.y + 7.5f, "X", 6.2f,
                            del_hov ? p.warn : (is_sel ? p.inv_fg : p.text_dim),
                            CadCanvas::Align::Center, 1.1f);
            }
            if (r + 1 < vis) c.draw_hline(rr.x, rr.right(), rr.bottom() - 1.0f, p.border.with_alpha(120));
        }

        // Visible CAD Scrollbar track & thumb on right edge when list exceeds visible height!
        if (has_sb) {
            const float sb_h = static_cast<float>(vis) * kRowH;
            const Rect sb_r{mr.right() - sb_w - 1.0f, list_top, sb_w, sb_h};
            c.fill_rect(sb_r.x, sb_r.y, sb_r.w, sb_r.h, p.stage_bg);
            c.draw_vline(sb_r.x, sb_r.y, sb_r.bottom(), p.border);
            const float thumb_h = std::max(24.0f, sb_h * (static_cast<float>(vis) / static_cast<float>(total)));
            const float max_scroll = static_cast<float>(std::max(1, total - max_vis));
            const float thumb_y = sb_r.y + (sb_h - thumb_h) * (static_cast<float>(m_preset_scroll) / max_scroll);
            c.fill_rect(sb_r.x + 2.0f, thumb_y + 1.0f, sb_w - 4.0f, thumb_h - 2.0f, p.accent);
        }

        c.stroke_rect_sharp(mr, p.border_hi);
    }

    // ------------------------------------------------------------------------
    // Reusable Contextual Category-Tab Picker Menu (shares Braun Atelier CAD
    // dropdown grammar for FLOW [SWAP] & [+ ADD] with ZERO duplicate UI chrome)
    // ------------------------------------------------------------------------
    bool has_picker_search() const noexcept {
        return m_picker_items.size() >= 10u;
    }

    int picker_menu_max_visible() const noexcept {
        const float reserve = has_picker_search() ? 198.0f : 175.0f;
        return std::clamp(static_cast<int>((m_log_h - reserve) / 22.0f), 4, 12);
    }

    std::vector<std::string> picker_category_tabs() const {
        std::vector<std::string> cats;
        for (const auto &it : m_picker_items) {
            if (it.category.empty()) continue;
            if (std::find(cats.begin(), cats.end(), it.category) == cats.end()) {
                cats.push_back(it.category);
            }
        }
        if (cats.size() < 2) return {};
        cats.push_back("ALL");
        return cats;
    }

    std::vector<int> filtered_picker_indices() const {
        std::vector<int> out;
        out.reserve(m_picker_items.size());
        for (size_t i = 0; i < m_picker_items.size(); ++i) {
            const auto &it = m_picker_items[i];
            if (!m_picker_cat.empty() && m_picker_cat != "ALL" && it.category != m_picker_cat) {
                continue;
            }
            if (!m_picker_search.empty()) {
                const std::string hay = it.category + " " + it.label + " " + it.subtitle;
                if (!matches_search_query(hay, m_picker_search)) continue;
            }
            out.push_back(static_cast<int>(i));
        }
        return out;
    }

    Rect picker_menu_rect() const noexcept {
        constexpr float kRowH = 22.0f;
        const auto tabs = picker_category_tabs();
        const int tab_rows = tabs.empty() ? 0 : (tabs.size() > 8 ? 2 : 1);
        const int search_rows = has_picker_search() ? 1 : 0;
        const int filtered_n = static_cast<int>(filtered_picker_indices().size());
        const int vis = std::min(std::max(1, filtered_n), picker_menu_max_visible());
        const float w = std::min(516.0f, m_log_w - 24.0f);
        const float h = kRowH * (static_cast<float>(vis) + 1.0f + static_cast<float>(tab_rows + search_rows)) + 2.0f;
        float x = (m_picker_anchor.w > 1.0f) ? (m_picker_anchor.right() - w) : (m_stage_rect.x + 12.0f);
        float y = (m_picker_anchor.h > 1.0f) ? (m_picker_anchor.bottom() + 2.0f) : (m_stage_rect.y + 26.0f);
        x = std::clamp(x, 12.0f, std::max(12.0f, m_log_w - w - 12.0f));
        y = std::clamp(y, m_util_rect.bottom(), std::max(m_util_rect.bottom(), m_log_h - h - 8.0f));
        return {x, y, w, h};
    }

    bool handle_picker_menu_click(float x, float y) {
        const Rect mr = picker_menu_rect();
        if (!mr.contains(x, y)) return false;
        constexpr float kRowH = 22.0f;
        float cur_y = mr.y + 1.0f;

        // Row 0: Contextual Header Banner (click right-side [X] closes menu)
        if (y >= cur_y && y < cur_y + kRowH) {
            if (x >= mr.right() - 26.0f) { m_picker_open = false; }
            return true;
        }
        cur_y += kRowH;

        // Row 1 (+ optional Row 2): Category Tab Bar
        const auto tabs = picker_category_tabs();
        if (!tabs.empty()) {
            const int tab_rows = (tabs.size() > 8) ? 2 : 1;
            const size_t per_row = (tab_rows == 2) ? ((tabs.size() + 1u) / 2u) : tabs.size();
            for (int r = 0; r < tab_rows; ++r) {
                if (y >= cur_y && y < cur_y + kRowH) {
                    const size_t start_i = static_cast<size_t>(r) * per_row;
                    const size_t end_i = std::min(tabs.size(), start_i + per_row);
                    const size_t cnt = std::max<size_t>(1, end_i - start_i);
                    const float tw = (mr.w - 2.0f) / static_cast<float>(cnt);
                    const size_t rel = static_cast<size_t>(std::clamp(static_cast<int>((x - (mr.x + 1.0f)) / tw),
                                                                      0, static_cast<int>(cnt) - 1));
                    const std::string &chosen = tabs[start_i + rel];
                    m_picker_cat = (chosen == "ALL") ? "" : chosen;
                    m_picker_scroll = 0;
                    m_picker_hl = -1;
                    return true;
                }
                cur_y += kRowH;
            }
        }

        // Optional Search Input Row
        if (has_picker_search()) {
            if (y >= cur_y && y < cur_y + kRowH) {
                if (!m_picker_search.empty() && x >= mr.right() - 26.0f) {
                    m_picker_search.clear();
                    m_picker_scroll = 0;
                    m_picker_hl = -1;
                }
                return true;
            }
            cur_y += kRowH;
        }

        const auto filtered = filtered_picker_indices();
        const int total = static_cast<int>(filtered.size());
        const int max_vis = picker_menu_max_visible();
        const int max_scroll = std::max(0, total - max_vis);

        if (total > max_vis && x >= mr.right() - 14.0f) {
            const float list_h = std::max(1.0f, mr.bottom() - cur_y);
            const float u = std::clamp((y - cur_y) / list_h, 0.0f, 1.0f);
            m_picker_scroll = std::clamp(static_cast<int>(std::lround(u * static_cast<float>(max_scroll))), 0, max_scroll);
            return true;
        }

        const int row = static_cast<int>((y - cur_y) / kRowH);
        const int fidx = m_picker_scroll + row;
        if (fidx >= 0 && fidx < total) {
            const int orig_idx = filtered[static_cast<size_t>(fidx)];
            const PickerItem picked = m_picker_items[static_cast<size_t>(orig_idx)];
            auto cb = m_picker_on_pick;
            m_picker_open = false;
            if (cb) cb(orig_idx, picked);
            return true;
        }
        return true;
    }

    void draw_picker_menu() {
        auto &c = m_canvas;
        const auto &p = m_pal;
        const Rect mr = picker_menu_rect();
        constexpr float kRowH = 22.0f;

        c.fill_rect(mr.x + 4.0f, mr.y + 4.0f, mr.w, mr.h, Color::hex(0x000000, 110));
        c.fill_rect(mr.x, mr.y, mr.w, mr.h, p.panel);

        const auto tabs = picker_category_tabs();
        const auto filtered = filtered_picker_indices();
        const int total = static_cast<int>(filtered.size());
        const int max_vis = picker_menu_max_visible();
        const int vis = std::min(std::max(1, total), max_vis);
        const bool has_sb = (total > max_vis);
        const float sb_w = has_sb ? 12.0f : 0.0f;

        float cur_y = mr.y + 1.0f;

        // Row 0: Contextual Cyan Action Banner
        const Rect hdr_r{mr.x + 1.0f, cur_y, mr.w - 2.0f, kRowH};
        c.fill_rect(hdr_r.x, hdr_r.y, hdr_r.w, hdr_r.h, p.inv_bg);
        c.fill_rect(hdr_r.x, hdr_r.y, 4.0f, hdr_r.h, p.accent2);
        std::string htxt = m_picker_header;
        const float max_hw = hdr_r.w - 92.0f;
        while (htxt.size() > 8 && CadCanvas::measure_text(htxt.c_str(), 5.9f) > max_hw) htxt.pop_back();
        c.draw_text(hdr_r.x + 11.0f, hdr_r.y + 7.5f, htxt.c_str(), 5.9f, p.inv_fg, CadCanvas::Align::Left, 1.15f);

        char cnt_buf[32]{};
        std::snprintf(cnt_buf, sizeof(cnt_buf), has_sb ? "%d ITEMS" : "%d", total);
        c.draw_text(hdr_r.right() - 28.0f, hdr_r.y + 7.5f, cnt_buf, 5.4f, p.inv_fg.with_alpha(195), CadCanvas::Align::Right, 1.0f);
        const Rect x_r{hdr_r.right() - 22.0f, hdr_r.y, 22.0f, kRowH};
        const bool x_hov = x_r.contains(m_hover_x, m_hover_y);
        if (x_hov) c.fill_rect(x_r.x, x_r.y, x_r.w, x_r.h, p.warn);
        c.draw_vline(x_r.x, x_r.y, x_r.bottom(), p.border);
        c.draw_text(x_r.cx(), x_r.y + 7.5f, "X", 6.0f, x_hov ? Color::hex(0xF6F7F9) : p.inv_fg,
                    CadCanvas::Align::Center, 1.15f);
        cur_y += kRowH;
        c.draw_hline(mr.x, mr.right(), cur_y, p.border_hi);

        // Category Filter Tab Bar (1 or 2 crisp rows)
        if (!tabs.empty()) {
            const int tab_rows = (tabs.size() > 8) ? 2 : 1;
            const size_t per_row = (tab_rows == 2) ? ((tabs.size() + 1u) / 2u) : tabs.size();
            for (int r = 0; r < tab_rows; ++r) {
                const size_t start_i = static_cast<size_t>(r) * per_row;
                const size_t end_i = std::min(tabs.size(), start_i + per_row);
                const size_t cnt = std::max<size_t>(1, end_i - start_i);
                const float tw = (mr.w - 2.0f) / static_cast<float>(cnt);
                for (size_t ti = 0; ti < cnt; ++ti) {
                    const std::string &tname = tabs[start_i + ti];
                    const Rect tr{mr.x + 1.0f + static_cast<float>(ti) * tw, cur_y, tw, kRowH};
                    const bool is_all = (tname == "ALL");
                    const bool active = is_all ? (m_picker_cat.empty() || m_picker_cat == "ALL")
                                               : (m_picker_cat == tname);
                    const bool hov = tr.contains(m_hover_x, m_hover_y);
                    c.fill_rect(tr.x, tr.y, tr.w, tr.h, active ? p.inv_bg : (hov ? p.panel_hov : p.bg));
                    if (active) c.fill_rect(tr.x, tr.y, tr.w, 2.0f, (tname == "QUICK") ? p.accent2 : p.accent);
                    if (ti > 0) c.draw_vline(tr.x, tr.y, tr.bottom(), p.border);
                    c.draw_text(tr.cx(), tr.y + 7.5f, tname.c_str(), 5.6f,
                                active ? p.inv_fg : (hov ? p.text_pri : p.text_sec),
                                CadCanvas::Align::Center, active ? 1.15f : 1.0f);
                }
                cur_y += kRowH;
                c.draw_hline(mr.x, mr.right(), cur_y, (r + 1 == tab_rows) ? p.border_hi : p.border);
            }
        }

        // Optional Live Search Row for Component Picker
        if (has_picker_search()) {
            const Rect sr{mr.x + 1.0f, cur_y, mr.w - 2.0f, kRowH};
            c.fill_rect(sr.x, sr.y, sr.w, sr.h, p.stage_bg);
            c.fill_rect(sr.x, sr.y, 3.0f, sr.h, p.accent2);
            c.draw_text(sr.x + 10.0f, sr.y + 7.5f, "FIND:", 5.8f, p.accent2, CadCanvas::Align::Left, 1.15f);
            const bool blink = (static_cast<int>(m_time_sec * 2.2f) & 1) == 0;
            if (m_picker_search.empty()) {
                const char *ph = blink ? "_ TYPE TO FILTER MODULES & FORMULAS..." : "  TYPE TO FILTER MODULES & FORMULAS...";
                c.draw_text(sr.x + 48.0f, sr.y + 7.5f, ph, 5.7f, p.text_dim, CadCanvas::Align::Left, 0.95f);
            } else {
                std::string qdisp;
                qdisp.reserve(m_picker_search.size() + 2u);
                for (unsigned char ch : m_picker_search) qdisp.push_back(static_cast<char>(std::toupper(ch)));
                if (blink) qdisp.push_back('_');
                c.draw_text(sr.x + 48.0f, sr.y + 7.5f, qdisp.c_str(), 6.3f, p.text_pri, CadCanvas::Align::Left, 1.15f);

                const Rect clr_r{sr.right() - 22.0f, sr.y, 22.0f, kRowH};
                const bool clr_hov = clr_r.contains(m_hover_x, m_hover_y);
                if (clr_hov) c.fill_rect(clr_r.x, clr_r.y, clr_r.w, clr_r.h, p.warn);
                c.draw_vline(clr_r.x, clr_r.y, clr_r.bottom(), p.border);
                c.draw_text(clr_r.cx(), clr_r.y + 7.5f, "X", 5.8f,
                            clr_hov ? Color::hex(0xF6F7F9) : p.text_sec, CadCanvas::Align::Center, 1.1f);
            }
            cur_y += kRowH;
            c.draw_hline(mr.x, mr.right(), cur_y, p.border_hi);
        }

        const float list_top = cur_y;
        const float row_w = mr.w - 2.0f - sb_w;
        if (total == 0) {
            const Rect rr{mr.x + 1.0f, list_top, row_w, kRowH};
            c.draw_text(rr.cx(), rr.y + 7.5f, "NO MATCHING MODULES  /  ESC OR [X] TO CLEAR", 5.8f,
                        p.text_dim, CadCanvas::Align::Center, 0.95f);
        }
        for (int r = 0; r < vis; ++r) {
            const int fidx = m_picker_scroll + r;
            if (fidx >= total) break;
            const auto &it = m_picker_items[static_cast<size_t>(filtered[static_cast<size_t>(fidx)])];
            const Rect rr{mr.x + 1.0f, list_top + r * kRowH, row_w, kRowH};
            const bool is_hov = rr.contains(m_hover_x, m_hover_y) || (fidx == m_picker_hl);
            const bool is_quick = (it.category == "QUICK");

            if (is_hov) {
                c.fill_rect(rr.x, rr.y, rr.w, rr.h, p.inv_bg);
                c.fill_rect(rr.x, rr.y, 3.0f, rr.h, is_quick ? p.accent2 : p.accent);
            }

            const Rect tag_r{rr.x + 8.0f, rr.y + 4.0f, 54.0f, kRowH - 8.0f};
            c.fill_rect(tag_r.x, tag_r.y, tag_r.w, tag_r.h,
                        is_hov ? (is_quick ? p.accent2 : p.accent) : p.stage_bg);
            const Color tag_fg = is_hov
                ? ((is_quick && p.bg.r <= 128) ? Color::hex(0x0B0C0E) : Color::hex(0xF6F7F9))
                : (is_quick ? p.accent : p.accent2);
            c.draw_text(tag_r.cx(), rr.y + 7.5f, it.category.empty() ? "MOD" : it.category.c_str(), 5.3f,
                        tag_fg, CadCanvas::Align::Center, 1.05f);

            const float sub_w = it.subtitle.empty() ? 0.0f : (CadCanvas::measure_text(it.subtitle.c_str(), 5.2f) + 14.0f);
            std::string lbl = it.label;
            const float max_lw = std::max(80.0f, rr.w - (tag_r.right() - rr.x) - 18.0f - sub_w);
            while (lbl.size() > 8 && CadCanvas::measure_text(lbl.c_str(), 6.2f) > max_lw) lbl.pop_back();
            c.draw_text(tag_r.right() + 10.0f, rr.y + 7.5f, lbl.c_str(), 6.2f,
                        is_hov ? p.inv_fg : p.text_pri, CadCanvas::Align::Left, is_hov ? 1.15f : 1.0f);

            if (!it.subtitle.empty()) {
                c.draw_text(rr.right() - 8.0f, rr.y + 8.0f, it.subtitle.c_str(), 5.2f,
                            is_hov ? p.inv_fg.with_alpha(195) : p.text_dim, CadCanvas::Align::Right, 0.95f);
            }
            if (r + 1 < vis) c.draw_hline(rr.x, rr.right(), rr.bottom() - 1.0f, p.border.with_alpha(120));
        }

        if (has_sb) {
            const float sb_h = static_cast<float>(vis) * kRowH;
            const Rect sb_r{mr.right() - sb_w - 1.0f, list_top, sb_w, sb_h};
            c.fill_rect(sb_r.x, sb_r.y, sb_r.w, sb_r.h, p.stage_bg);
            c.draw_vline(sb_r.x, sb_r.y, sb_r.bottom(), p.border);
            const float thumb_h = std::max(24.0f, sb_h * (static_cast<float>(vis) / static_cast<float>(total)));
            const float max_scroll = static_cast<float>(std::max(1, total - max_vis));
            const float thumb_y = sb_r.y + (sb_h - thumb_h) * (static_cast<float>(m_picker_scroll) / max_scroll);
            c.fill_rect(sb_r.x + 2.0f, thumb_y + 1.0f, sb_w - 4.0f, thumb_h - 2.0f, p.accent2);
        }

        c.stroke_rect_sharp(mr, p.accent2);
    }

    void build_hover_tooltip(char *buf, size_t sz) const noexcept {
        if (m_picker_open) {
            std::snprintf(buf, sz, "COMPONENT PICKER  /  TYPE TO SEARCH  /  UP/DN + ENTER  /  ESC: CLEAR/CLOSE");
            return;
        }
        if (m_preset_menu_open) {
            std::snprintf(buf, sz, "PRESET BROWSER  /  TYPE TO SEARCH  /  UP/DN + ENTER  /  ESC: CLEAR/CLOSE");
            return;
        }
        const float x = m_hover_x, y = m_hover_y;
        if (m_ub.pre_name.contains(x, y)) { std::snprintf(buf, sz, "PRESET MENU  /  CLICK TO BROWSE OR SAVE LOCAL USER PRESETS"); return; }
        if (m_ub.pre_prev.contains(x, y) || m_ub.pre_next.contains(x, y)) { std::snprintf(buf, sz, "PRESET STEP  /  CYCLE FACTORY AND SAVED USER PRESETS"); return; }
        if (m_ub.ab_a.contains(x, y) || m_ub.ab_b.contains(x, y) || m_ub.ab_copy.contains(x, y)) { std::snprintf(buf, sz, "A/B COMPARE  /  INSTANTLY AUDITION TWO PARAMETER SNAPSHOTS"); return; }
        if (m_ub.undo.contains(x, y) || m_ub.redo.contains(x, y)) { std::snprintf(buf, sz, "HISTORY  /  32-STEP PLUGIN UNDO / REDO STACK"); return; }
        if (m_spec.is_instrument) {
            if (m_ub.routing.contains(x, y)) { std::snprintf(buf, sz, "VOICE ALLOCATOR  /  CYCLE POLY 8 / MONO LEGATO / UNISON 2X"); return; }
            if (m_ub.hq.contains(x, y)) { std::snprintf(buf, sz, "HQ:2X  /  2X OVERSAMPLED WAVEGUIDE & SATURATION"); return; }
            if (m_ub.delta.contains(x, y)) { std::snprintf(buf, sz, "AUDITION TEST  /  TRIGGER MUSICAL CHORD DIRECTLY FROM UI"); return; }
            if (m_ub.bypass.contains(x, y)) { std::snprintf(buf, sz, "ALL NOTES OFF  /  CLEAN 4MS VOICE FADE PANIC"); return; }
        } else {
            if (m_ub.routing.contains(x, y)) { std::snprintf(buf, sz, "MATRIX ROUTING  /  CYCLE STEREO (ST) / MID-ONLY / SIDE-ONLY"); return; }
            if (m_ub.hq.contains(x, y)) { std::snprintf(buf, sz, "HQ:2X  /  ZERO-LATENCY 2X POLYPHASE IIR OVERSAMPLING (>60DB)"); return; }
            if (m_ub.delta.contains(x, y)) { std::snprintf(buf, sz, "DELTA MONITOR  /  SOLO (WET - DRY) ADDED ARTIFACTS ONLY"); return; }
            if (m_ub.bypass.contains(x, y)) { std::snprintf(buf, sz, "TRUE BYPASS  /  CLICK-FREE 5MS CROSSFADE TO DRY INPUT"); return; }
        }
        if (m_ub.theme.contains(x, y)) { std::snprintf(buf, sz, "THEME SWITCH  /  DARK LAB (DK) / BRAUN ATELIER LIGHT (LT)"); return; }
        if (m_resize_rect.contains(x, y)) { std::snprintf(buf, sz, "FLUID RESIZE  /  DRAG FREELY  /  SHIFT: ASPECT  /  DBL: 100%%"); return; }
        if (m_spec.mode_bar.enabled && m_mode_rect.contains(x, y)) { std::snprintf(buf, sz, "ENGINE TOPOLOGY  /  CLICK TAB TO SWITCH DSP ARCHITECTURE"); return; }
        for (size_t i = 0; i < m_slider_rects.size() && i < m_spec.sliders.size(); ++i) {
            if (m_slider_rects[i].contains(x, y)) {
                const auto &s = m_spec.sliders[i];
                if (s.hint && *s.hint) std::snprintf(buf, sz, "%s", s.hint);
                else std::snprintf(buf, sz, "P%u %s  /  DRAG  /  SHIFT: 10X FINE  /  R-CLICK: RESET", static_cast<unsigned>(i + 1), s.label);
                return;
            }
        }
        if (m_spec.xy_pad.enabled && m_stage_rect.contains(x, y)) {
            std::snprintf(buf, sz, "2D XY RETICLE  /  DRAG TO CALIBRATE  /  SHIFT: 10X FINE  /  R-CLICK: RESET");
            return;
        }
        if (m_spec.xy_pad.enabled) {
            std::snprintf(buf, sz, "XY RETICLE: DRAG   /   SHIFT: 10X FINE   /   R-CLICK: RESET   /   WHEEL: STEP");
        } else {
            std::snprintf(buf, sz, "SLIDERS: DRAG   /   SHIFT: 10X FINE   /   R-CLICK: RESET   /   WHEEL: STEP");
        }
    }

    void draw_footer_strip() {
        auto &c = m_canvas;
        const auto &p = m_pal;
        const float fy = m_log_h - 22.0f;
        c.fill_rect(0.0f, fy, m_log_w, 22.0f, p.bg);
        char tip[128]{};
        build_hover_tooltip(tip, sizeof(tip));
        c.draw_text(14.0f, fy + 8.0f, tip, 6.1f, p.text_dim, CadCanvas::Align::Left, 0.95f);
        const bool hq = m_cb.shell_params && m_cb.shell_params->hq_2x.load(std::memory_order_relaxed);
        char foot_r[96]{};
        if (m_spec.is_instrument) {
            std::snprintf(foot_r, sizeof(foot_r), "%s   /   0 SMP LATENCY   /   AETHEL BERLIN",
                          hq ? "2X WAVEGUIDE SYNTH" : "POLY SYNTH ENGINE");
        } else if (m_spec.latency_samples > 0u) {
            std::snprintf(foot_r, sizeof(foot_r), "%s   /   %u SMP LOOKAHEAD   /   AETHEL BERLIN",
                          hq ? "2X POLYPHASE IIR" : "1X DIRECT", m_spec.latency_samples);
        } else {
            std::snprintf(foot_r, sizeof(foot_r), "%s   /   0 SMP LATENCY   /   AETHEL BERLIN",
                          hq ? "2X POLYPHASE IIR" : "1X DIRECT");
        }
        c.draw_text(m_log_w - 24.0f, fy + 8.0f, foot_r, 6.2f, p.text_dim, CadCanvas::Align::Right, 0.95f);

        // Subtle modern CAD corner drag-resize handle (bottom-right)
        const bool r_hot = (m_drag_kind == DragKind::ResizeCorner) || m_resize_rect.contains(m_hover_x, m_hover_y);
        const Color rc = r_hot ? p.accent : p.border_hi;
        const float rx = m_log_w - 3.0f;
        const float ry = m_log_h - 3.0f;
        c.draw_line_aa(rx - 10.0f, ry, rx, ry - 10.0f, 0.55f, rc);
        c.draw_line_aa(rx - 6.0f,  ry, rx, ry - 6.0f,  0.55f, rc);
        c.draw_line_aa(rx - 2.0f,  ry, rx, ry - 2.0f,  0.55f, rc);
    }

    PluginUiSpec m_spec;
    PluginUiCallbacks m_cb;
    Palette m_pal;
    CadCanvas m_canvas;
    float m_scale{1.0f};
    float m_backing_scale{2.0f}; // Native 2x Subpixel HiDPI / 2x SSAA default!
    int m_base_w{kLogicalWidth};
    int m_base_h{kLogicalHeight};
    int m_view_w{kLogicalWidth};
    int m_view_h{kLogicalHeight};
    float m_log_w{static_cast<float>(kLogicalWidth)};
    float m_log_h{static_cast<float>(kLogicalHeight)};
    int m_slider_cols{2};
    bool m_light_theme{false};

    Rect m_header_rect{};
    Rect m_util_rect{};
    Rect m_stage_rect{};
    Rect m_mode_rect{};
    Rect m_col_hdr_rect{};
    Rect m_resize_rect{};
    std::vector<Rect> m_slider_rects;

    // A/B Compare, Factory & User Preset Dropdown & Undo/Redo state
    int m_preset_idx{0};
    bool m_preset_modified{false};
    bool m_preset_menu_open{false};
    int m_preset_scroll{0};
    int m_preset_hl{-1};
    std::string m_preset_cat_filter;
    std::string m_preset_search;
    std::vector<UserPresetEntry> m_user_presets;
    bool m_picker_open{false};
    int m_picker_scroll{0};
    int m_picker_hl{-1};
    std::string m_picker_header;
    std::string m_picker_cat;
    std::string m_picker_search;
    Rect m_picker_anchor{};
    std::vector<PickerItem> m_picker_items;
    std::function<void(int, const PickerItem &)> m_picker_on_pick;
    int m_active_slot{0};
    std::vector<double> m_slot_a;
    std::vector<double> m_slot_b;
    std::vector<std::vector<double>> m_undo_stack;
    size_t m_undo_idx{0};

    DragKind m_drag_kind{DragKind::None};
    int m_drag_slider_idx{-1};
    float m_drag_start_x{0.0f};
    float m_drag_start_y{0.0f};
    int m_drag_start_w{kLogicalWidth};
    int m_drag_start_h{kLogicalHeight};
    double m_drag_start_val_x{0.0};
    double m_drag_start_val_y{0.0};
    float m_hover_x{-100.0f};
    float m_hover_y{-100.0f};
    float m_time_sec{0.0f};
    float m_test_flash_sec{0.0f};
    float m_panic_flash_sec{0.0f};
    float m_smooth_in{0.0f};
    float m_smooth_out{0.0f};

    std::chrono::steady_clock::time_point m_last_click_time{};
    float m_last_click_x{-100.0f};
    float m_last_click_y{-100.0f};
};

} // namespace aethel_ui
