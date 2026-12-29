#pragma once

#include "aethel_cad_canvas.hpp"
#include "aethel_dsp_shell.hpp"
#include "aethel_preset_store.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace aethel_ui {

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

struct SliderSpec {
    uint32_t param_id{0};
    const char *label{""};
    double min_val{0.0};
    double max_val{1.0};
    double def_val{0.5};
    bool bipolar{false};
    const char *hint{nullptr};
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
    const char *name{""};
    std::vector<double> values; // indexed by param_id 0..param_count-1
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
    void set_preset_menu_open(bool open) noexcept { m_preset_menu_open = open; }
    [[nodiscard]] size_t user_preset_count() const noexcept { return m_user_presets.size(); }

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

        // 0a. Active CAD Preset Dropdown Menu intercepts clicks cleanly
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

        // 3. Vernier Caliper Attenuators
        for (size_t i = 0; i < m_slider_rects.size(); ++i) {
            if (m_slider_rects[i].contains(x, y)) {
                const auto &s = m_spec.sliders[i];
                if (is_dbl) {
                    push_undo_before_edit();
                    send_single_reset(s.param_id, s.def_val);
                    commit_undo_after_edit();
                    return;
                }
                push_undo_before_edit();
                m_drag_kind = DragKind::Slider;
                m_drag_slider_idx = static_cast<int>(i);
                m_drag_start_x = x;
                m_drag_start_y = y;
                m_drag_start_val_x = get_param(s.param_id);
                emit(UiParamEvent::Begin, s.param_id, m_drag_start_val_x);
                if (!shift_held) {
                    apply_slider_absolute(i, x);
                    m_drag_start_x = x;
                    m_drag_start_val_x = get_param(s.param_id);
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
            if (shift_held) {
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
        if (m_drag_kind == DragKind::XyStage && m_spec.xy_pad.enabled) {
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
        if (m_preset_menu_open && preset_menu_rect().contains(x, y)) {
            const int total = total_preset_count();
            const int max_vis = std::max(1, preset_menu_max_visible());
            const int max_scroll = std::max(0, total - max_vis);
            m_preset_scroll = std::clamp(m_preset_scroll + ((delta_steps > 0.0f) ? -1 : 1), 0, max_scroll);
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

private:
    enum class DragKind { None, XyStage, Slider, ResizeCorner };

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

    int preset_menu_max_visible() const noexcept {
        return std::clamp(static_cast<int>((m_log_h - 118.0f) / 22.0f), 4, 12);
    }

    Rect preset_menu_rect() const noexcept {
        constexpr float kRowH = 22.0f;
        const int vis = std::min(std::max(1, total_preset_count()), preset_menu_max_visible());
        const float w = std::max(236.0f, m_ub.pre_next.right() - m_ub.pre_prev.x);
        const float h = kRowH * static_cast<float>(vis + 1) + 2.0f; // +1 for [+ SAVE USER PRESET] row
        return {m_ub.pre_prev.x, m_util_rect.bottom() - 1.0f, std::min(w, m_log_w - 8.0f), h};
    }

    bool handle_preset_menu_click(float x, float y) {
        const Rect mr = preset_menu_rect();
        if (!mr.contains(x, y)) return false;
        constexpr float kRowH = 22.0f;
        const int row = static_cast<int>((y - (mr.y + 1.0f)) / kRowH);
        if (row == 0) {
            save_current_as_user_preset();
            m_preset_menu_open = false;
            return true;
        }
        const int idx = m_preset_scroll + (row - 1);
        const int n_fac = static_cast<int>(m_spec.presets.size());
        const int total = total_preset_count();
        if (idx >= 0 && idx < total) {
            // Check inline [X] delete button on user presets
            if (idx >= n_fac && x >= (mr.right() - 24.0f)) {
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
            m_preset_menu_open = !m_preset_menu_open;
            if (m_preset_menu_open) {
                m_user_presets = PresetStore::load_user_presets(m_spec.catalog_id);
                const int max_vis = preset_menu_max_visible();
                m_preset_scroll = std::clamp(m_preset_idx - max_vis / 2, 0, std::max(0, total_preset_count() - max_vis));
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
        const float n = std::clamp((x - tr.x) / std::max(10.0f, tr.w), 0.0f, 1.0f);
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
            char plbl[64]{};
            if (has_pre) {
                const int idx = std::clamp(m_preset_idx, 0, total_pre - 1);
                if (idx < n_fac) {
                    std::snprintf(plbl, sizeof(plbl), "%02d %s%s", idx + 1, m_spec.presets[static_cast<size_t>(idx)].name, m_preset_modified ? "*" : "");
                } else {
                    const int uidx = idx - n_fac;
                    std::snprintf(plbl, sizeof(plbl), "U%d %s%s", uidx + 1, m_user_presets[static_cast<size_t>(uidx)].name.c_str(), m_preset_modified ? "*" : "");
                }
            } else {
                std::snprintf(plbl, sizeof(plbl), "01 DEFAULT");
            }
            const Color fg = m_preset_menu_open ? p.inv_fg : p.text_pri;
            const Color caret_c = m_preset_menu_open ? p.inv_fg : p.text_dim;
            c.draw_text(r.x + 8.0f, r.y + 9.5f, plbl, 6.8f, fg, CadCanvas::Align::Left, 1.05f);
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
            const bool is_hov = cell.contains(m_hover_x, m_hover_y);

            c.fill_rect(cell.x, cell.y, cell.w, cell.h, (is_drag || is_hov) ? p.panel_hov : p.panel);
            if ((static_cast<int>(i) % m_slider_cols) > 0) c.draw_vline(cell.x, cell.y, cell.bottom(), p.border);
            c.draw_hline(cell.x, cell.right(), cell.bottom() - 1.0f, p.border);

            const double val = get_param(s.param_id);
            const float norm = std::clamp(static_cast<float>((val - s.min_val) / std::max(1e-9, s.max_val - s.min_val)), 0.0f, 1.0f);
            const float def_n = std::clamp(static_cast<float>((s.def_val - s.min_val) / std::max(1e-9, s.max_val - s.min_val)), 0.0f, 1.0f);

            char idx_buf[8]{};
            std::snprintf(idx_buf, sizeof(idx_buf), "P%u", static_cast<unsigned>(i + 1));
            c.draw_text(cell.x + 14.0f, cell.y + 8.5f, idx_buf, 6.6f, is_drag ? p.accent : p.text_dim, CadCanvas::Align::Left, 1.0f);
            const float lbl_x = cell.x + ((i >= 9) ? 39.0f : 33.0f);
            c.draw_text(lbl_x, cell.y + 8.0f, s.label, 7.2f, is_drag ? p.text_pri : p.text_sec, CadCanvas::Align::Left, 1.05f);

            char val_txt[48]{};
            if (m_cb.format_param) {
                m_cb.format_param(s.param_id, val, val_txt, sizeof(val_txt));
            }
            c.draw_text(cell.right() - 14.0f, cell.y + 7.5f, val_txt, 9.2f, p.text_pri, CadCanvas::Align::Right, 1.25f);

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
            const Color fill_c = is_drag ? p.accent : p.text_pri.with_alpha(190);
            if (s.bipolar) {
                const float mid_x = tr.x + 0.5f * tr.w;
                c.fill_rect(std::min(mid_x, pos_x), tr.y, std::abs(pos_x - mid_x), 2.0f, fill_c);
            } else {
                c.fill_rect(tr.x, tr.y, tr.w * norm, 2.0f, fill_c);
            }

            c.fill_rect(std::round(pos_x) - 1.0f, tr.y - 5.0f, 3.0f, 11.0f, is_drag ? p.accent : p.text_pri);
            c.fill_rect(std::round(pos_x), tr.y - 4.0f, 1.0f, 9.0f, is_drag ? p.inv_fg : p.bg);
        }
    }

    void draw_preset_menu() {
        auto &c = m_canvas;
        const auto &p = m_pal;
        const Rect mr = preset_menu_rect();
        constexpr float kRowH = 22.0f;

        // Crisp architectural dropdown overlay with dark drop shadow frame
        c.fill_rect(mr.x + 3.0f, mr.y + 3.0f, mr.w, mr.h, Color::hex(0x000000, 90));
        c.fill_rect(mr.x, mr.y, mr.w, mr.h, p.panel);

        // Row 0: [+ SAVE CURRENT AS USER PRESET]
        const Rect save_r{mr.x + 1.0f, mr.y + 1.0f, mr.w - 2.0f, kRowH};
        const bool save_hov = save_r.contains(m_hover_x, m_hover_y);
        c.fill_rect(save_r.x, save_r.y, save_r.w, save_r.h, save_hov ? p.accent : p.bg);
        c.draw_text(save_r.x + 10.0f, save_r.y + 7.5f, "+ SAVE CURRENT AS USER PRESET", 6.4f,
                    save_hov ? Color::hex(0xF6F7F9) : p.accent, CadCanvas::Align::Left, 1.15f);
        c.draw_hline(mr.x, mr.right(), save_r.bottom(), p.border_hi);

        const int n_fac = static_cast<int>(m_spec.presets.size());
        const int total = total_preset_count();
        const int vis = std::min(std::max(1, total), preset_menu_max_visible());
        for (int r = 0; r < vis; ++r) {
            const int idx = m_preset_scroll + r;
            if (idx >= total) break;
            const Rect rr{mr.x + 1.0f, save_r.bottom() + r * kRowH, mr.w - 2.0f, kRowH};
            const bool is_sel = (idx == m_preset_idx);
            const bool is_hov = rr.contains(m_hover_x, m_hover_y);
            const bool is_user = (idx >= n_fac);

            if (is_sel) {
                c.fill_rect(rr.x, rr.y, rr.w, rr.h, p.inv_bg);
                c.fill_rect(rr.x, rr.y, 3.0f, rr.h, p.accent);
            } else if (is_hov) {
                c.fill_rect(rr.x, rr.y, rr.w, rr.h, p.panel_hov);
            }
            char line[64]{};
            if (!is_user) {
                std::snprintf(line, sizeof(line), "%02d  %s", idx + 1, m_spec.presets[static_cast<size_t>(idx)].name);
            } else {
                const int ui = idx - n_fac;
                std::snprintf(line, sizeof(line), "U%d  %s", ui + 1, m_user_presets[static_cast<size_t>(ui)].name.c_str());
            }
            c.draw_text(rr.x + 10.0f, rr.y + 7.5f, line, 6.6f,
                        is_sel ? p.inv_fg : (is_hov ? p.text_pri : p.text_sec),
                        CadCanvas::Align::Left, is_sel ? 1.15f : 1.0f);

            if (is_user) {
                const Rect del_r{rr.right() - 22.0f, rr.y, 22.0f, rr.h};
                const bool del_hov = del_r.contains(m_hover_x, m_hover_y);
                c.draw_text(del_r.cx(), rr.y + 7.5f, "X", 6.2f,
                            del_hov ? p.warn : (is_sel ? p.inv_fg : p.text_dim),
                            CadCanvas::Align::Center, 1.1f);
            }
            if (r + 1 < vis) c.draw_hline(rr.x, rr.right(), rr.bottom() - 1.0f, p.border.with_alpha(120));
        }

        c.stroke_rect_sharp(mr, p.border_hi);
    }

    void build_hover_tooltip(char *buf, size_t sz) const noexcept {
        if (m_preset_menu_open) {
            std::snprintf(buf, sz, "PRESET BROWSER  /  CLICK TO LOAD  /  + SAVE TO DISK  /  X TO DELETE");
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
    std::vector<UserPresetEntry> m_user_presets;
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
