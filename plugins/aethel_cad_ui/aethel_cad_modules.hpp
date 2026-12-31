#pragma once

#include "aethel_cad_canvas.hpp"
#include "aethel_cad_ui.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace aethel_ui::modules {

// ============================================================================
// Aethel CAD Baukasten v3 — Modular Rack, Outside-In Signal-Flow Topology
// Engine & Coupled 2D XY Vector Morph Pad
//
// Zero external deps, zero OpenGL/WebView, 2x SSAA Braun Atelier precision.
// Shared foundation for:
//   - X01 Aethel FORMEL / FORMEL FX (auto-structures any math formula!)
//   - Future Pure Data (.pd) / SuperCollider (.scd) / Max gen~ / Csound IR
//   - All native Aethel C++20 instruments & studio processors
// ============================================================================

enum class ModuleRole : uint8_t {
    Input     = 0, // Audio/MIDI input entry tile
    Source    = 1, // Oscillator / noise / resonator exciter
    Modulator = 2, // Envelope / LFO / transport / control source
    Shaper    = 3, // ADAA / waveshaper / fold / crush / drive
    Filter    = 4, // 24dB ladder / SVF / parametric EQ / modal resonator
    TimeFx    = 5, // Delay / comb / allpass / feedback / space
    Bus       = 6  // Final converging master / mix output bus
};

inline const char *role_badge(ModuleRole r) noexcept {
    switch (r) {
        case ModuleRole::Input:     return "IN";
        case ModuleRole::Source:    return "OSC";
        case ModuleRole::Modulator: return "MOD";
        case ModuleRole::Shaper:    return "NL";
        case ModuleRole::Filter:    return "FLT";
        case ModuleRole::TimeFx:    return "DLY";
        case ModuleRole::Bus:       return "BUS";
    }
    return "DSP";
}

inline Color role_accent(ModuleRole r, const Palette &p) noexcept {
    switch (r) {
        case ModuleRole::Input:     return p.text_sec;
        case ModuleRole::Source:    return p.text_pri;
        case ModuleRole::Modulator: return p.text_sec;
        case ModuleRole::Shaper:    return p.accent;
        case ModuleRole::Filter:    return p.accent2;
        case ModuleRole::TimeFx:    return p.accent2;
        case ModuleRole::Bus:       return p.accent;
    }
    return p.text_pri;
}

// Smart semantic widget chooser: picks PrecisionDial vs VernierFader automatically!
inline ControlKind suggest_control_kind(const std::string &raw_name) {
    std::string s;
    s.reserve(raw_name.size());
    for (char ch : raw_name) {
        s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    auto has = [&](const char *sub) { return s.find(sub) != std::string::npos; };
    // Linear levels, mixes, gain trims & envelope times feel super tactile on Vernier Faders
    if (has("mix") || has("wet") || has("dry") || has("gain") || has("lvl") || has("level") ||
        has("vol") || has("out") || has("att") || has("dec") || has("rel") || has("sus") ||
        has("env") || has("trim") || has("sub") || has("amp") || has("bal")) {
        return ControlKind::VernierFader;
    }
    // Everything harmonic, resonant, nonlinear, rhythmic, spatial or pitch-related -> Braun Precision Dial!
    return ControlKind::PrecisionDial;
}

struct FlowModule {
    std::string id;                    // Symbolic name (e.g. "a", "flt", "out")
    std::string title;                 // Clean readable tile header (e.g. "24DB LADDER")
    std::string expr_preview;          // Compact formula excerpt
    std::string raw_rhs;               // Untouched statement RHS (for clean zero-click bypass rebuild)
    ModuleRole role{ModuleRole::Source};
    std::vector<int> inputs;           // Upstream FlowModule indices
    std::vector<std::string> input_ports; // Semantic target port per input ("IN", "FM", "FC", "MOD", "DRY", "TRIG", "TIME")
    std::string merge_badge;           // Non-empty when >=2 signals converge ("DRY+WET", "MIX", "SUM", "AM")
    std::vector<int> param_ids;        // Bound parameter IDs (0..5)
    std::vector<std::string> param_labels;
    bool has_feedback{false};          // Uses prev / recursive state / comb feedback
    bool is_mod_source{false};         // Control/modulation generator
    bool bypassable{false};            // True for SSA stages that support 1-click live BYP audition
    bool bypassed{false};              // Current live bypass state (synced from plugin)
    bool swappable{false};             // True when tile exposes a 1-click [<>] DSP component swapper
    std::string bypass_fallback;       // Signal substituted when bypassed (e.g. upstream audio var or "0")
    int col{0};                        // Computed topological Outside-In stage column
    int row{0};                        // Computed vertical slot within column
    int source_stmt{-1};               // Statement index in source formula
    size_t source_char_start{0};       // Byte start offset of this statement in raw formula string
    size_t source_char_end{0};         // Byte end offset (exclusive) in raw formula string
    Rect rect{};                       // Computed layout rectangle
    Rect bypass_btn_rect{};            // Hit rect for 1-click [BYP] pill in tile header
    Rect swap_btn_rect{};              // Hit rect for 1-click [<>] component swap pill in tile header
};

// ============================================================================
// SignalFlowGraph — Outside-In Orthogonal Modular Schematic Renderer
// ============================================================================
class SignalFlowGraph {
public:
    std::vector<FlowModule> nodes;
    bool has_global_feedback{false};

    void clear() {
        nodes.clear();
        has_global_feedback = false;
    }

    [[nodiscard]] bool empty() const noexcept { return nodes.empty(); }

    // Compute clean Outside-In / Left-to-Final-Bus topological columns & tile Rects
    void layout(Rect area) {
        const int N = static_cast<int>(nodes.size());
        if (N == 0) return;

        // 1. Longest-path topological column assignment (strictly DAG-safe against cycles)
        for (auto &n : nodes) n.col = 0;
        for (int pass = 0; pass < N; ++pass) {
            bool changed = false;
            for (int i = 0; i < N; ++i) {
                for (int src : nodes[static_cast<size_t>(i)].inputs) {
                    if (src >= 0 && src < i) {
                        if (nodes[static_cast<size_t>(i)].col <= nodes[static_cast<size_t>(src)].col) {
                            nodes[static_cast<size_t>(i)].col = nodes[static_cast<size_t>(src)].col + 1;
                            changed = true;
                        }
                    }
                }
            }
            if (!changed) break;
        }

        int max_col = 0;
        for (const auto &n : nodes) max_col = std::max(max_col, n.col);

        // Pin final Bus tile strictly to the rightmost converging column
        if (nodes.back().role == ModuleRole::Bus && N > 1) {
            int max_other = 0;
            for (int i = 0; i < N - 1; ++i) max_other = std::max(max_other, nodes[static_cast<size_t>(i)].col);
            nodes.back().col = max_other + 1;
            max_col = nodes.back().col;
        }

        // Cap visual columns to 5 by gently merging deepest interior columns if ultra-long chain
        constexpr int kMaxCols = 5;
        if (max_col >= kMaxCols) {
            for (int i = 0; i < N; ++i) {
                if (i == N - 1 && nodes[static_cast<size_t>(i)].role == ModuleRole::Bus) {
                    nodes[static_cast<size_t>(i)].col = kMaxCols - 1;
                } else {
                    nodes[static_cast<size_t>(i)].col =
                        std::min(kMaxCols - 2, (nodes[static_cast<size_t>(i)].col * (kMaxCols - 1)) / std::max(1, max_col));
                }
            }
            max_col = kMaxCols - 1;
        }

        const int num_cols = max_col + 1;
        std::vector<std::vector<int>> cols(static_cast<size_t>(num_cols));
        for (int i = 0; i < N; ++i) {
            const int c = std::clamp(nodes[static_cast<size_t>(i)].col, 0, num_cols - 1);
            cols[static_cast<size_t>(c)].push_back(i);
        }

        const float pad_x = 10.0f;
        const float pad_top = has_global_feedback ? 16.0f : 10.0f;
        const float pad_bot = 14.0f;
        const float col_gap = (num_cols >= 5) ? 20.0f : 26.0f;
        const float row_gap = 10.0f;
        const float usable_w = std::max(60.0f, area.w - pad_x * 2.0f - col_gap * static_cast<float>(std::max(0, num_cols - 1)));
        const float tile_w = std::clamp(usable_w / static_cast<float>(num_cols), 76.0f, 168.0f);
        const float total_w = tile_w * static_cast<float>(num_cols) + col_gap * static_cast<float>(std::max(0, num_cols - 1));
        const float start_x = area.x + (area.w - total_w) * 0.5f;
        const float usable_h = std::max(40.0f, area.h - pad_top - pad_bot);

        for (int c = 0; c < num_cols; ++c) {
            const auto &vec = cols[static_cast<size_t>(c)];
            const int rows = static_cast<int>(vec.size());
            if (rows == 0) continue;
            const float tile_h = std::clamp(
                (usable_h - row_gap * static_cast<float>(rows - 1)) / static_cast<float>(rows),
                36.0f, 76.0f);
            const float stack_h = tile_h * static_cast<float>(rows) + row_gap * static_cast<float>(rows - 1);
            const float start_y = area.y + pad_top + (usable_h - stack_h) * 0.5f;
            for (int r = 0; r < rows; ++r) {
                auto &nd = nodes[static_cast<size_t>(vec[static_cast<size_t>(r)])];
                nd.row = r;
                nd.rect = {
                    std::round(start_x + static_cast<float>(c) * (tile_w + col_gap)),
                    std::round(start_y + static_cast<float>(r) * (tile_h + row_gap)),
                    std::round(tile_w),
                    std::round(tile_h)
                };
                if (nd.bypassable) {
                    nd.bypass_btn_rect = {nd.rect.right() - 23.0f, nd.rect.y + 1.0f, 22.0f, 13.0f};
                } else {
                    nd.bypass_btn_rect = {};
                }
                if (nd.swappable) {
                    const float sx = nd.bypassable ? (nd.rect.right() - 44.0f) : (nd.rect.right() - 22.0f);
                    nd.swap_btn_rect = {sx, nd.rect.y + 1.0f, 20.0f, 13.0f};
                } else {
                    nd.swap_btn_rect = {};
                }
            }
        }
    }

    [[nodiscard]] int hit_test(float x, float y) const noexcept {
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (nodes[i].rect.contains(x, y)) return static_cast<int>(i);
        }
        return -1;
    }

    [[nodiscard]] int hit_test_bypass(float x, float y) const noexcept {
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (nodes[i].bypassable && nodes[i].bypass_btn_rect.contains(x, y)) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    [[nodiscard]] int hit_test_swap(float x, float y) const noexcept {
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (nodes[i].swappable && nodes[i].swap_btn_rect.contains(x, y)) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    [[nodiscard]] bool module_contains_param(int mod_idx, int param_id) const noexcept {
        if (mod_idx < 0 || static_cast<size_t>(mod_idx) >= nodes.size() || param_id < 0) return false;
        for (int pid : nodes[static_cast<size_t>(mod_idx)].param_ids) {
            if (pid == param_id) return true;
        }
        return false;
    }

    void draw(CadCanvas &c, Rect area, const Palette &p,
              int selected_idx, int hover_idx, int active_param_id,
              float out_peak_level = 0.0f) {
        layout(area);

        // Subtle architectural blueprint background graticule
        for (float gx = area.x + 24.0f; gx < area.right() - 8.0f; gx += 24.0f) {
            c.draw_vline(gx, area.y + 1.0f, area.bottom() - 1.0f, p.grid_sub);
        }
        for (float gy = area.y + 24.0f; gy < area.bottom() - 8.0f; gy += 24.0f) {
            c.draw_hline(area.x + 1.0f, area.right() - 1.0f, gy, p.grid_sub);
        }

        if (nodes.empty()) {
            c.draw_text(area.cx(), area.cy() - 4.0f, "NO SIGNAL MODULES DETECTED", 6.5f,
                        p.text_dim, CadCanvas::Align::Center, 1.0f);
            return;
        }

        const int N = static_cast<int>(nodes.size());

        // Deferred port-label draw list so labels render cleanly ON TOP of wires without clipping!
        struct PortTag {
            float x, y;
            std::string label;
            Color col;
            bool emphasized;
        };
        std::vector<PortTag> port_tags;

        // 1. Orthogonal Bus Traces (clean Manhattan wiring — zero spaghetti curves!)
        for (int dst_i = 0; dst_i < N; ++dst_i) {
            const auto &dst = nodes[static_cast<size_t>(dst_i)];
            const bool dst_hot = (dst_i == selected_idx || dst_i == hover_idx ||
                                  module_contains_param(dst_i, active_param_id));
            for (size_t k = 0; k < dst.inputs.size(); ++k) {
                const int src_i = dst.inputs[k];
                if (src_i < 0 || src_i >= N || src_i == dst_i) continue;
                const auto &src = nodes[static_cast<size_t>(src_i)];
                const bool src_hot = (src_i == selected_idx || src_i == hover_idx ||
                                      module_contains_param(src_i, active_param_id));
                const bool hot = src_hot || dst_hot;
                const std::string port = (k < dst.input_ports.size() && !dst.input_ports[k].empty())
                    ? dst.input_ports[k] : std::string("IN");
                const bool is_mod = src.is_mod_source || port == "FM" || port == "FC" ||
                                    port == "Q" || port == "MOD" || port == "TRIG" || port == "TIME";
                const bool is_dry_bypass = (port == "DRY");
                const bool dimmed = src.bypassed && (src.bypass_fallback == "0");

                const Color wire_c = dimmed
                    ? p.border.with_alpha(110)
                    : (hot
                        ? (is_mod ? p.accent2 : p.accent)
                        : (is_dry_bypass ? p.accent2.with_alpha(185)
                                         : (is_mod ? p.accent2.with_alpha(150) : p.border_hi.with_alpha(205))));

                const float sx = src.rect.right();
                const float sy = src.rect.cy();
                const float dx = dst.rect.x;
                const float dy = dst.rect.cy() + (dst.inputs.size() > 1
                    ? ((static_cast<float>(k) / static_cast<float>(dst.inputs.size() - 1)) - 0.5f) *
                      std::min(20.0f, dst.rect.h * 0.40f)
                    : 0.0f);

                const bool show_port_tag = (port != "IN") || (dst.inputs.size() > 1) || hot;
                float tag_x = (sx + dx) * 0.5f;
                float tag_y = dy - 6.5f;

                if (src.col < dst.col) {
                    const bool skips_col = (dst.col - src.col) > 1;
                    if (skips_col) {
                        // Detour cleanly along bottom/top bus rail so wires NEVER cross behind intermediate tiles!
                        const bool go_bot = (src.rect.cy() >= area.cy()) || is_dry_bypass;
                        const float rail_y = go_bot
                            ? std::min(area.bottom() - 5.5f, std::max(src.rect.bottom(), dst.rect.bottom()) + 7.0f)
                            : std::max(area.y + 5.5f, std::min(src.rect.y, dst.rect.y) - 7.0f);
                        const float x_exit = sx + 7.0f;
                        const float x_ent  = dx - 9.0f;
                        const float lw = hot ? 0.85f : 0.60f;
                        if (is_mod || is_dry_bypass) {
                            c.draw_dashed_hline(sx, x_exit, sy, 3.0f, 2.0f, wire_c);
                            c.draw_dashed_vline(x_exit, sy, rail_y, 3.0f, 2.0f, wire_c);
                            c.draw_dashed_hline(x_exit, x_ent, rail_y, 3.5f, 2.5f, wire_c);
                            c.draw_dashed_vline(x_ent, rail_y, dy, 3.0f, 2.0f, wire_c);
                            c.draw_arrow_aa(x_ent, dy, dx - 1.0f, dy, lw, 4.5f, wire_c);
                        } else {
                            c.draw_line_aa(sx, sy, x_exit, sy, lw, wire_c);
                            c.draw_line_aa(x_exit, sy, x_exit, rail_y, lw, wire_c);
                            c.draw_line_aa(x_exit, rail_y, x_ent, rail_y, lw, wire_c);
                            c.draw_line_aa(x_ent, rail_y, x_ent, dy, lw, wire_c);
                            c.draw_arrow_aa(x_ent, dy, dx - 1.0f, dy, lw, 4.8f, wire_c);
                        }
                        tag_x = (x_exit + x_ent) * 0.5f;
                        tag_y = rail_y;
                    } else {
                        const float mid_x = std::round((sx + dx) * 0.5f);
                        if (std::abs(sy - dy) < 2.0f) {
                            if (is_mod || is_dry_bypass) {
                                c.draw_dashed_hline(sx, dx - 5.0f, sy, 4.0f, 3.0f, wire_c);
                                c.draw_arrow_aa(dx - 6.0f, sy, dx - 1.0f, sy, hot ? 0.85f : 0.60f, 4.5f, wire_c);
                            } else {
                                c.draw_arrow_aa(sx, sy, dx - 1.0f, dy, hot ? 0.90f : 0.62f, 4.8f, wire_c);
                            }
                            tag_x = mid_x;
                            tag_y = sy - 7.5f;
                        } else {
                            if (is_mod || is_dry_bypass) {
                                c.draw_dashed_hline(sx, mid_x, sy, 3.5f, 2.5f, wire_c);
                                c.draw_dashed_vline(mid_x, sy, dy, 3.5f, 2.5f, wire_c);
                                c.draw_dashed_hline(mid_x, dx - 5.0f, dy, 3.5f, 2.5f, wire_c);
                                c.draw_arrow_aa(dx - 6.0f, dy, dx - 1.0f, dy, hot ? 0.85f : 0.60f, 4.5f, wire_c);
                            } else {
                                c.draw_line_aa(sx, sy, mid_x, sy, hot ? 0.85f : 0.58f, wire_c);
                                c.draw_line_aa(mid_x, sy, mid_x, dy, hot ? 0.85f : 0.58f, wire_c);
                                c.draw_arrow_aa(mid_x, dy, dx - 1.0f, dy, hot ? 0.85f : 0.58f, 4.8f, wire_c);
                            }
                            tag_x = mid_x;
                            tag_y = (sy + dy) * 0.5f;
                        }
                    }
                    // Tiny solder terminal pad on source edge
                    c.fill_rect(sx - 1.0f, sy - 2.0f, 3.0f, 4.0f, wire_c);
                } else {
                    // Same-column vertical feed
                    const float rx = src.rect.cx();
                    const float y0 = (src.rect.cy() < dst.rect.cy()) ? src.rect.bottom() : src.rect.y;
                    const float y1 = (src.rect.cy() < dst.rect.cy()) ? dst.rect.y - 1.0f : dst.rect.bottom() + 1.0f;
                    c.draw_arrow_aa(rx, y0, rx, y1, hot ? 0.85f : 0.58f, 4.2f, wire_c);
                    tag_x = rx + 13.0f;
                    tag_y = (y0 + y1) * 0.5f;
                    if (port == "IN") continue; // Keep tight vertical stack clean unless port is non-trivial (e.g. FM/MOD!)
                }

                if (show_port_tag) {
                    const Color tc = (port == "DRY") ? p.accent2
                                   : (is_mod ? p.accent2 : (hot ? p.accent : p.text_sec));
                    port_tags.push_back({tag_x, tag_y, port, tc, hot || port != "IN"});
                }
            }

            // Self-feedback architectural top bracket (prev / comb / delay feedback!)
            if (dst.has_feedback && !dst.bypassed) {
                const float rail_y = std::max(area.y + 5.0f, dst.rect.y - 8.0f);
                const float x_out  = dst.rect.right() - 12.0f;
                const float x_in   = dst.rect.x + 12.0f;
                const Color fb_c   = dst_hot ? p.accent : p.accent.with_alpha(175);
                c.draw_dashed_vline(x_out, rail_y, dst.rect.y, 2.5f, 2.0f, fb_c);
                c.draw_dashed_hline(x_in, x_out, rail_y, 3.5f, 2.5f, fb_c);
                c.draw_arrow_aa(x_in, rail_y, x_in, dst.rect.y - 1.0f, 0.65f, 3.8f, fb_c);
                c.draw_text(dst.rect.cx(), rail_y - 3.5f, "FB", 4.6f, fb_c, CadCanvas::Align::Center, 1.0f);
            }
        }

        // 2. Module Tiles (Braun Atelier Sharp Architectural Cards)
        for (int i = 0; i < N; ++i) {
            const auto &nd = nodes[static_cast<size_t>(i)];
            const Rect r = nd.rect;
            const bool is_sel = (i == selected_idx);
            const bool is_hov = (i == hover_idx);
            const bool param_hot = module_contains_param(i, active_param_id);
            const bool hot = is_sel || param_hot;
            const Color rc = role_accent(nd.role, p);

            // Subtle drop shadow + flush architectural card fill
            c.fill_rect(r.x + 2.0f, r.y + 2.0f, r.w, r.h, Color::hex(0x000000, (p.bg.r > 128) ? 28 : 85));
            c.fill_rect(r.x, r.y, r.w, r.h, nd.bypassed ? p.stage_bg : (is_hov ? p.panel_hov : p.panel));

            // Header strip (15px): role tag + title + optional 1-click [ON/BYP] pill
            const float hdr_h = 15.0f;
            c.fill_rect(r.x, r.y, r.w, hdr_h, nd.bypassed ? p.stage_bg : (hot ? p.inv_bg : p.bg));
            c.fill_rect(r.x, r.y, 26.0f, hdr_h,
                        nd.bypassed ? p.border : (hot ? p.accent : rc.with_alpha((nd.role == ModuleRole::Source) ? 210 : 235)));
            const Color badge_fg = (nd.role == ModuleRole::Source && !hot && !nd.bypassed)
                ? p.bg
                : Color::hex(0xF6F7F9);
            c.draw_text(r.x + 13.0f, r.y + 4.5f, role_badge(nd.role), 5.1f, badge_fg, CadCanvas::Align::Center, 1.15f);

            // Clean uncluttered module header: full width for readable title (+ clear BYP stamp only when bypassed!)
            const float right_reserve = nd.bypassed ? 26.0f : 5.0f;
            std::string t = nd.title;
            const float max_tw = std::max(28.0f, r.w - 31.0f - right_reserve);
            while (t.size() > 4 && CadCanvas::measure_text(t.c_str(), 5.4f) > max_tw) t.pop_back();
            c.draw_text(r.x + 29.0f, r.y + 4.5f, t.c_str(), 5.4f,
                        nd.bypassed ? p.text_dim : (hot ? p.inv_fg : p.text_pri), CadCanvas::Align::Left, 1.08f);

            if (nd.bypassed) {
                const Rect br{r.right() - 24.0f, r.y + 1.0f, 23.0f, 13.0f};
                c.fill_rect(br.x, br.y, br.w, br.h, p.warn);
                c.stroke_rect_sharp(br, p.warn);
                c.draw_text(br.cx(), br.y + 4.0f, "BYP", 4.6f, Color::hex(0xF6F7F9), CadCanvas::Align::Center, 1.05f);
            }
            c.draw_hline(r.x, r.right(), r.y + hdr_h, nd.bypassed ? p.warn.with_alpha(150) : (hot ? p.accent : p.border));

            // Body: either architectural Bypassed Hatch + Jumper OR live expression + badges
            const Rect body_r{r.x + 1.0f, r.y + hdr_h + 1.0f, r.w - 2.0f, std::max(8.0f, r.h - hdr_h - 2.0f)};
            if (nd.bypassed) {
                c.draw_hatch_rect(body_r, 6.0f, p.border.with_alpha(110));
                const float jy = body_r.cy();
                c.draw_dashed_hline(r.x + 2.0f, r.right() - 6.0f, jy, 4.0f, 2.5f, p.warn);
                c.draw_arrow_aa(r.right() - 8.0f, jy, r.right() - 1.0f, jy, 0.75f, 4.0f, p.warn);
                std::string btag = (nd.bypass_fallback == "0") ? "MUTED (0)" : ("BYP -> " + nd.bypass_fallback);
                for (char &ch : btag) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                const float bw = std::min(body_r.w - 6.0f, CadCanvas::measure_text(btag.c_str(), 4.7f) + 8.0f);
                const Rect pill{body_r.cx() - bw * 0.5f, jy - 5.5f, bw, 11.0f};
                c.fill_rect(pill.x, pill.y, pill.w, pill.h, p.stage_bg);
                c.stroke_rect_sharp(pill, p.warn);
                c.draw_text(pill.cx(), pill.y + 3.0f, btag.c_str(), 4.7f, p.warn, CadCanvas::Align::Center, 1.0f);
            } else {
                const float body_y = r.y + hdr_h + 4.0f;
                if (!nd.expr_preview.empty() && r.h >= 46.0f) {
                    std::string ep = nd.expr_preview;
                    const float max_ew = std::max(24.0f, r.w - (nd.role == ModuleRole::Bus ? 18.0f : 12.0f));
                    while (ep.size() > 4 && CadCanvas::measure_text_mono(ep.c_str(), 5.3f) > max_ew) ep.pop_back();
                    c.draw_text_mono(r.x + 6.0f, body_y, ep.c_str(), 5.3f, p.text_dim, 0.95f);
                }

                // Bottom micro-row: Attached Parameter Pills (left) + Parallel/Merge Badge (right)!
                const float py = r.bottom() - 15.0f;
                float merge_x_limit = r.right() - (nd.role == ModuleRole::Bus ? 10.0f : 5.0f);
                if (!nd.merge_badge.empty()) {
                    const float mw = CadCanvas::measure_text(nd.merge_badge.c_str(), 4.6f) + 8.0f;
                    const Rect mchip{merge_x_limit - mw, py, mw, 11.0f};
                    const bool is_dw = (nd.merge_badge == "DRY+WET" || nd.merge_badge == "MIX");
                    const Color mcol = is_dw ? p.accent2 : p.text_sec;
                    c.fill_rect(mchip.x, mchip.y, mchip.w, mchip.h, mcol.with_alpha(30));
                    c.stroke_rect_sharp(mchip, mcol.with_alpha(190));
                    c.draw_text(mchip.cx(), mchip.y + 3.0f, nd.merge_badge.c_str(), 4.6f, mcol, CadCanvas::Align::Center, 1.0f);
                    merge_x_limit = mchip.x - 4.0f;
                }

                if (!nd.param_ids.empty()) {
                    float px = r.x + 5.0f;
                    for (size_t pi = 0; pi < nd.param_ids.size() && px < merge_x_limit - 16.0f; ++pi) {
                        const int pid = nd.param_ids[pi];
                        const bool p_active = (pid == active_param_id);
                        const std::string &pl = (pi < nd.param_labels.size() && !nd.param_labels[pi].empty())
                            ? nd.param_labels[pi]
                            : ("P" + std::to_string(pid + 1));
                        std::string short_lbl = pl.substr(0, 6);
                        const float pw = std::min(merge_x_limit - px,
                                                  CadCanvas::measure_text(short_lbl.c_str(), 4.8f) + 8.0f);
                        if (pw < 16.0f) break;
                        const Rect chip{px, py, pw, 11.0f};
                        c.fill_rect(chip.x, chip.y, chip.w, chip.h, p_active ? p.accent : p.stage_bg);
                        c.stroke_rect_sharp(chip, p_active ? p.accent : p.border);
                        c.draw_text(chip.cx(), chip.y + 3.0f, short_lbl.c_str(), 4.8f,
                                    p_active ? Color::hex(0xF6F7F9) : p.accent2, CadCanvas::Align::Center, 1.0f);
                        px += pw + 3.0f;
                    }
                }
            }

            // Live vertical audio-energy micro-bar on the Final BUS tile!
            if (nd.role == ModuleRole::Bus) {
                const float lvl = std::clamp(out_peak_level, 0.0f, 1.0f);
                const float bar_h = std::max(4.0f, r.h - hdr_h - 6.0f);
                const float bx = r.right() - 6.0f;
                const float by = r.y + hdr_h + 3.0f;
                c.fill_rect(bx, by, 3.0f, bar_h, p.track_bg);
                const float fill_h = bar_h * lvl;
                if (fill_h > 0.5f) {
                    c.fill_rect(bx, by + bar_h - fill_h, 3.0f, fill_h, (lvl > 0.92f) ? p.warn : p.accent);
                }
            }

            // Outer frame highlight
            c.stroke_rect_sharp(r, nd.bypassed ? p.warn.with_alpha(190) : (hot ? p.accent : (is_hov ? p.border_hi : p.border)));
        }

        // 3. Crisp Wire Port-Target Micro-Tags (drawn last so wire arrows never obscure them!)
        for (const auto &pt : port_tags) {
            const float tw = CadCanvas::measure_text(pt.label.c_str(), 4.4f) + 6.0f;
            const float th = 9.0f;
            const Rect pr{
                std::clamp(std::round(pt.x - tw * 0.5f), area.x + 2.0f, area.right() - tw - 2.0f),
                std::clamp(std::round(pt.y - th * 0.5f), area.y + 2.0f, area.bottom() - th - 2.0f),
                tw, th
            };
            c.fill_rect(pr.x, pr.y, pr.w, pr.h, p.stage_bg.with_alpha(238));
            c.stroke_rect_sharp(pr, pt.emphasized ? pt.col.with_alpha(210) : p.border);
            c.draw_text(pr.cx(), pr.y + 2.3f, pt.label.c_str(), 4.4f, pt.col, CadCanvas::Align::Center, 1.0f);
        }
    }
};

// ============================================================================
// FormulaTopologyExtractor — Automatic Math/DSL -> Structured Module Graph!
//
// Parses ANY Aethel FORMEL expression (multi-stage SSA or nested 1-liner) into
// clean Outside-In SignalFlowGraph modules with parameter bindings & feedback!
// ============================================================================
class FormulaTopologyExtractor {
public:
    static SignalFlowGraph extract(const std::string &formula, bool is_fx,
                                   const std::array<std::string, 6> &var_names) {
        SignalFlowGraph g;
        auto stmts = split_statements_with_spans(formula);
        if (stmts.empty()) return g;

        // Parse each statement into (lhs, rhs, idx, char_start, char_end)
        struct Stmt {
            std::string lhs;
            std::string rhs;
            int idx{0};
            size_t c_start{0};
            size_t c_end{0};
        };
        std::vector<Stmt> parsed;
        for (size_t i = 0; i < stmts.size(); ++i) {
            const std::string s = trim(stmts[i].text);
            if (s.empty()) continue;
            size_t eq = find_assign_eq(s);
            if (eq != std::string::npos) {
                parsed.push_back({trim(s.substr(0, eq)), trim(s.substr(eq + 1)),
                                  static_cast<int>(i), stmts[i].start, stmts[i].end});
            } else {
                parsed.push_back({"out", s, static_cast<int>(i), stmts[i].start, stmts[i].end});
            }
        }
        if (parsed.empty()) return g;

        // For FX plugins, always anchor an explicit left-side Audio IN tile so routing reads unmistakably!
        int fx_in_idx = -1;
        if (is_fx) {
            FlowModule in_mod{};
            in_mod.id = "x";
            in_mod.title = "AUDIO IN";
            in_mod.expr_preview = "X (L/R)";
            in_mod.role = ModuleRole::Input;
            fx_in_idx = static_cast<int>(g.nodes.size());
            g.nodes.push_back(std::move(in_mod));
        }

        // Special clean decomposition for compact single-expression formulas:
        // e.g. `adaa_tanh(drive * lp(x, fc))` -> [AUDIO IN] -> [SVF FILTER] -> [ADAA SHAPER] -> [OUT BUS]
        if (parsed.size() == 1) {
            decompose_single_expression(g, parsed[0].rhs, is_fx, fx_in_idx, var_names,
                                        parsed[0].c_start, parsed[0].c_end);
            return g;
        }

        // Multi-statement SSA formula: each assignment becomes an architectural Module Tile!
        std::vector<std::string> sym_names;
        std::vector<int> sym_node_idx;
        if (fx_in_idx >= 0) {
            sym_names.push_back("x");    sym_node_idx.push_back(fx_in_idx);
            sym_names.push_back("l");    sym_node_idx.push_back(fx_in_idx);
            sym_names.push_back("r");    sym_node_idx.push_back(fx_in_idx);
            sym_names.push_back("mid");  sym_node_idx.push_back(fx_in_idx);
            sym_names.push_back("side"); sym_node_idx.push_back(fx_in_idx);
        }

        for (size_t i = 0; i < parsed.size(); ++i) {
            const auto &st = parsed[i];
            const bool is_last = (i + 1 == parsed.size()) || (to_lower(st.lhs) == "out");

            FlowModule mod{};
            mod.id = st.lhs;
            mod.raw_rhs = st.rhs;
            mod.expr_preview = compact_expr(st.rhs, 22);
            mod.source_stmt = st.idx;
            mod.source_char_start = st.c_start;
            mod.source_char_end = st.c_end;
            classify_expression(st.lhs, st.rhs, is_last, mod);

            // Detect upstream module references by identifier token scan + exact semantic port target!
            auto tokens = extract_idents(st.rhs);
            for (const auto &tok : tokens) {
                const std::string tl = to_lower(tok);
                if (tl == "prev") {
                    mod.has_feedback = true;
                    g.has_global_feedback = true;
                }
                // Match against previously created module symbols
                for (size_t si = 0; si < sym_names.size(); ++si) {
                    if (sym_names[si] == tl) {
                        const int src_i = sym_node_idx[si];
                        if (std::find(mod.inputs.begin(), mod.inputs.end(), src_i) == mod.inputs.end()) {
                            mod.inputs.push_back(src_i);
                            const auto &src_nd = g.nodes[static_cast<size_t>(src_i)];
                            const bool is_fx_root = (src_i == fx_in_idx);
                            mod.input_ports.push_back(
                                classify_input_port(st.rhs, tl, src_nd.role, mod.role, is_fx_root));
                        }
                    }
                }
                // Match against P1..P6 auto-mapped formula variables
                for (int vi = 0; vi < 6; ++vi) {
                    if (!var_names[static_cast<size_t>(vi)].empty() &&
                        to_lower(var_names[static_cast<size_t>(vi)]) == tl) {
                        if (std::find(mod.param_ids.begin(), mod.param_ids.end(), vi) == mod.param_ids.end()) {
                            mod.param_ids.push_back(vi);
                            mod.param_labels.push_back(to_upper(var_names[static_cast<size_t>(vi)]));
                        }
                    }
                }
            }

            // If this is a delay/comb/FDN feedback call, flag feedback arc cleanly
            const std::string rl = to_lower(st.rhs);
            if (rl.find("comb(") != std::string::npos || rl.find("apf(") != std::string::npos ||
                rl.find("fdn4(") != std::string::npos || rl.find("tank(") != std::string::npos) {
                mod.has_feedback = true;
                g.has_global_feedback = true;
            }

            // Flag 1-click component swapper readiness when stage contains a swappable OSC / FLT / NL / DLY call
            mod.swappable = has_swappable_call(st.rhs, mod.role);

            // Configure 1-click Live Bypass audition for non-Bus SSA stages!
            if (!is_last && mod.role != ModuleRole::Input) {
                mod.bypassable = true;
                mod.bypass_fallback = "0";
                // Pick the first non-modulator upstream audio signal as passthrough wire
                for (size_t k = 0; k < mod.inputs.size(); ++k) {
                    const int src_i = mod.inputs[k];
                    if (src_i >= 0 && static_cast<size_t>(src_i) < g.nodes.size()) {
                        const auto &src_nd = g.nodes[static_cast<size_t>(src_i)];
                        if (!src_nd.is_mod_source) {
                            mod.bypass_fallback = src_nd.id;
                            break;
                        }
                    }
                }
                // If an FX stage reads x/inp directly as a passthrough, don't offer pointless bypass on pure alias `inp = x`
                if (trim(to_lower(st.rhs)) == to_lower(mod.bypass_fallback)) {
                    mod.bypassable = false;
                }
            }

            const int cur_idx = static_cast<int>(g.nodes.size());
            // Ensure final Bus connects to any dangling leaf branches so no tile floats orphaned!
            if (is_last && mod.inputs.empty() && cur_idx > 0) {
                mod.inputs.push_back(cur_idx - 1);
                mod.input_ports.push_back("IN");
            }
            g.nodes.push_back(std::move(mod));
            sym_names.push_back(to_lower(st.lhs));
            sym_node_idx.push_back(cur_idx);
        }

        // Collapse ultra-dense >7-node graphs down cleanly while preserving Bus + key DSP stages
        while (g.nodes.size() > 7) {
            int drop_idx = -1;
            for (size_t i = 0; i + 1 < g.nodes.size(); ++i) {
                if (g.nodes[i].role == ModuleRole::Modulator && g.nodes[i].param_ids.empty()) {
                    drop_idx = static_cast<int>(i);
                    break;
                }
            }
            if (drop_idx < 0) drop_idx = (fx_in_idx >= 0) ? 1 : 0;
            merge_and_remove_node(g, drop_idx);
        }

        // Second pass: detect parallel DRY bypass rails + convergence MIX/DRY+WET/SUM/AM badges!
        annotate_parallel_branches(g, fx_in_idx);
        return g;
    }

    // Build an effective compilable formula with the selected SSA stages zero-click bypassed,
    // preserving ALL P1..P6 variable slot bindings & range declarations identically!
    static std::string build_bypassed_formula(const std::string &formula,
                                              const SignalFlowGraph &g,
                                              const std::vector<int> &bypassed_stmts,
                                              const std::array<std::string, 6> &var_names) {
        if (bypassed_stmts.empty()) return formula;
        auto stmts = split_statements_with_spans(formula);
        if (stmts.size() <= 1) return formula;

        std::string out;
        for (size_t i = 0; i < stmts.size(); ++i) {
            const int s_idx = static_cast<int>(i);
            const std::string s = trim(stmts[i].text);
            if (s.empty()) continue;

            const bool is_byp = std::find(bypassed_stmts.begin(), bypassed_stmts.end(), s_idx) != bypassed_stmts.end();
            if (!out.empty()) out += "; ";

            if (!is_byp) {
                out += s;
                continue;
            }

            // Find matching FlowModule to get exact bypass_fallback
            std::string fallback = "0";
            for (const auto &nd : g.nodes) {
                if (nd.source_stmt == s_idx) {
                    fallback = nd.bypass_fallback.empty() ? "0" : nd.bypass_fallback;
                    break;
                }
            }
            const size_t eq = find_assign_eq(s);
            if (eq == std::string::npos) {
                out += s;
                continue;
            }
            const std::string lhs = trim(s.substr(0, eq));
            const std::string rhs = trim(s.substr(eq + 1));
            const std::string kept_decls = extract_var_decls_from_rhs(rhs, var_names);
            if (kept_decls.empty()) {
                out += lhs + " = " + fallback;
            } else {
                // Zero-weighted variable anchors keep P1..P6 indices, ranges & current knob values 100% frozen!
                out += lhs + " = (0 * (" + kept_decls + ")) + (" + fallback + ")";
            }
        }
        return out;
    }

    // 1-Click Modular Component Swapper: cycles OSC / FLT / NL / DLY primitives in-place inside the
    // selected stage's statement while preserving ALL wiring, arguments, and P1..P6 variable slots!
    static bool cycle_stage_component(const std::string &formula,
                                      const FlowModule &nd,
                                      const std::array<std::string, 6> &var_names,
                                      std::string &out_formula,
                                      std::string &out_swap_label) {
        if (nd.source_char_end <= nd.source_char_start || nd.source_char_end > formula.size()) return false;
        const std::string stmt = formula.substr(nd.source_char_start, nd.source_char_end - nd.source_char_start);
        const size_t eq = find_assign_eq(stmt);
        const std::string prefix = (eq != std::string::npos) ? stmt.substr(0, eq + 1) : std::string();
        const std::string rhs_raw = (eq != std::string::npos) ? stmt.substr(eq + 1) : stmt;
        const size_t lead_ws = rhs_raw.find_first_not_of(" \t\r\n");
        const std::string rhs_lead = (lead_ws == std::string::npos) ? "" : rhs_raw.substr(0, lead_ws);
        const std::string rhs = trim(rhs_raw);
        if (rhs.empty()) return false;

        std::string new_rhs;
        if (!swap_rhs_by_role(rhs, nd.role, var_names, new_rhs, out_swap_label)) return false;

        out_formula = formula.substr(0, nd.source_char_start) +
                      prefix + rhs_lead + new_rhs +
                      formula.substr(nd.source_char_end);
        return true;
    }

    // Quick-Pick targeted primitive options for any FLOW tile role (populates `00 QUICK` in the unified dropdown!)
    struct QuickOption {
        std::string key;   // e.g. "ladder", "lp", "bp", "saw", "pwm35", "adaa_fold", "comb"
        std::string label; // e.g. "24DB LADDER FILTER", "BUCHLA WAVEFOLDER"
    };

    static std::vector<QuickOption> quick_swap_options_for_role(ModuleRole role) {
        if (role == ModuleRole::Source) {
            return {
                {"saw",      "POLYBLEP SAW OSC"},
                {"pwm35",    "PWM PULSE (35%)"},
                {"pwm14",    "NARROW PULSE (14%)"},
                {"tri",      "TRIANGLE OSC"},
                {"sine",     "PURE SINE OSC"},
                {"fold_tri", "WEST-COAST FOLD-TRI"}
            };
        }
        if (role == ModuleRole::Filter) {
            return {
                {"ladder",     "24DB MOOG LADDER"},
                {"diode",      "18DB TB-303 DIODE"},
                {"sallen_key", "KORG35 MS-20 SALLEN"},
                {"lp",         "SVF LOWPASS (12DB)"},
                {"bp",         "SVF BANDPASS RESONATOR"},
                {"hp",         "SVF HIGHPASS"},
                {"notch",      "SVF NOTCH PHASER"}
            };
        }
        if (role == ModuleRole::Shaper) {
            return {
                {"adaa_tanh", "ADAA TUBE SATURATION"},
                {"hyst",      "JILES-ATHERTON TAPE"},
                {"adaa_fold", "BUCHLA WAVEFOLDER"},
                {"softclip",  "WARM CONSOLE SOFTCLIP"},
                {"crush",     "LOFI BIT CRUSHER"},
                {"slew",      "ANALOG SLEW LIMITER"}
            };
        }
        if (role == ModuleRole::TimeFx) {
            return {
                {"delay", "CLEAN DELAY LINE"},
                {"comb",  "COMB RESONATOR (FB)"},
                {"apf",   "ALLPASS DIFFUSER"},
                {"fdn4",  "4X4 HADAMARD FDN"},
                {"pitch", "EVENTIDE MICRO-PITCH"}
            };
        }
        // Fallback / Bus / FX Insert quick primitives
        return {
            {"adaa_tanh",  "ADAA TUBE SATURATION"},
            {"hyst",       "JILES-ATHERTON TAPE"},
            {"adaa_fold",  "BUCHLA WAVEFOLDER"},
            {"ladder",     "24DB MOOG LADDER"},
            {"diode",      "18DB TB-303 DIODE"},
            {"sallen_key", "KORG35 MS-20 SALLEN"},
            {"fdn4",       "4X4 HADAMARD FDN"},
            {"pitch",      "EVENTIDE MICRO-PITCH"},
            {"comb",       "COMB RESONATOR (FB)"}
        };
    }

    // Targeted 1:1 replacement of a stage's primitive with a specific `00 QUICK` key
    static bool replace_stage_with_quick(const std::string &formula,
                                         const FlowModule &nd,
                                         const std::string &key,
                                         const std::array<std::string, 6> &var_names,
                                         std::string &out_formula) {
        if (nd.source_char_end <= nd.source_char_start || nd.source_char_end > formula.size()) return false;
        const std::string stmt = formula.substr(nd.source_char_start, nd.source_char_end - nd.source_char_start);
        const size_t eq = find_assign_eq(stmt);
        const std::string prefix = (eq != std::string::npos) ? stmt.substr(0, eq + 1) : std::string();
        const std::string rhs_raw = (eq != std::string::npos) ? stmt.substr(eq + 1) : stmt;
        const size_t lead_ws = rhs_raw.find_first_not_of(" \t\r\n");
        const std::string rhs_lead = (lead_ws == std::string::npos) ? "" : rhs_raw.substr(0, lead_ws);
        const std::string rhs = trim(rhs_raw);
        if (rhs.empty()) return false;

        FoundCall fc{};
        std::string new_rhs;

        if (key == "ladder" || key == "diode" || key == "sallen_key" ||
            key == "lp" || key == "bp" || key == "hp" || key == "notch") {
            if (!find_first_call(rhs, {"ladder", "moog", "diode", "tb303", "sallen_key", "korg35", "ms20",
                                       "lp", "bp", "hp", "notch"}, fc) || fc.args.size() < 2) return false;
            std::string q = (fc.args.size() >= 3) ? fc.args[2] : "1.2";
            if (key == "diode") {
                if (fc.fn != "diode" && fc.fn != "tb303") q = "clamp((" + q + ")*0.28, 0, 0.94)";
            } else if (key == "sallen_key") {
                if (fc.fn != "sallen_key" && fc.fn != "korg35" && fc.fn != "ms20") q = "clamp((" + q + ")*0.55, 0, 1.92)";
            }
            new_rhs = rhs.substr(0, fc.start) + key + "(" + fc.args[0] + ", " + fc.args[1] + ", " + q + ")" + rhs.substr(fc.end);
        } else if (key == "adaa_tanh" || key == "hyst" || key == "adaa_fold" || key == "softclip" || key == "crush" || key == "slew") {
            if (!find_first_call(rhs, {"adaa_tanh", "tanh", "hyst", "tape_hyst", "adaa_fold", "fold", "softclip", "clip", "crush", "slew"}, fc) || fc.args.empty()) return false;
            std::string x_in = fc.args[0];
            std::string keep;
            for (size_t a = 1; a < fc.args.size(); ++a) {
                const std::string d = extract_var_decls_from_rhs(fc.args[a], var_names);
                if (!d.empty()) keep += (keep.empty() ? "" : " + ") + d;
            }
            if (!keep.empty()) x_in = "(" + x_in + ") + 0*(" + keep + ")";
            std::string rep;
            if (key == "hyst") rep = "hyst(" + x_in + ", 2.6, 0.72, 0.45)";
            else if (key == "crush") rep = "crush(" + x_in + ", 5.5)";
            else if (key == "slew") rep = "slew(" + x_in + ", 14)";
            else rep = key + "(" + x_in + ")";
            new_rhs = rhs.substr(0, fc.start) + rep + rhs.substr(fc.end);
        } else if (key == "delay" || key == "comb" || key == "apf" || key == "fdn4" || key == "pitch") {
            if (!find_first_call(rhs, {"delay", "comb", "apf", "fdn4", "tank", "pitch", "pitchshift"}, fc) || fc.args.size() < 2) return false;
            std::string x_in = fc.args[0];
            const std::string ms = fc.args[1];
            const std::string fb = (fc.args.size() >= 3) ? fc.args[2] : "0.72";
            const std::string damp = (fc.args.size() >= 4) ? fc.args[3] : "4200";
            std::string keep_rest;
            for (size_t a = 1; a < fc.args.size(); ++a) {
                const std::string d = extract_var_decls_from_rhs(fc.args[a], var_names);
                if (!d.empty()) keep_rest += (keep_rest.empty() ? "" : " + ") + d;
            }
            std::string rep;
            if (key == "fdn4") {
                if (!keep_rest.empty()) x_in = "(" + x_in + ") + 0*(" + keep_rest + ")";
                rep = "fdn4(" + x_in + ", 1.15, 2.6, 4800, 0.55)";
            } else if (key == "pitch") {
                if (!keep_rest.empty()) x_in = "(" + x_in + ") + 0*(" + keep_rest + ")";
                rep = "pitch(" + x_in + ", 0.14, 34)";
            } else if (key == "delay") {
                const std::string fk = (fc.args.size() >= 3) ? extract_var_decls_from_rhs(fb, var_names) : "";
                if (!fk.empty()) x_in = "(" + x_in + ") + 0*(" + fk + ")";
                rep = "delay(" + x_in + ", " + ms + ")";
            } else if (key == "comb") {
                rep = "comb(" + x_in + ", " + ms + ", " + fb + ", " + damp + ")";
            } else {
                const std::string dk = (fc.args.size() >= 4) ? extract_var_decls_from_rhs(damp, var_names) : "";
                if (!dk.empty()) x_in = "(" + x_in + ") + 0*(" + dk + ")";
                rep = "apf(" + x_in + ", " + ms + ", clamp(" + fb + ", 0.05, 0.90))";
            }
            new_rhs = rhs.substr(0, fc.start) + rep + rhs.substr(fc.end);
        } else if (key == "saw" || key == "pwm35" || key == "pwm14" || key == "tri" || key == "sine" || key == "fold_tri") {
            // Unwrap `adaa_fold(tri(P)*2.4)` OR standard osc call to recover normalized 0..1 phase P!
            size_t rep_start = 0, rep_end = 0;
            std::string p_expr;
            FoundCall fold_c{};
            if (find_first_call(rhs, {"adaa_fold"}, fold_c) && !fold_c.args.empty()) {
                FoundCall tri_c{};
                if (find_first_call(fold_c.args[0], {"tri"}, tri_c) && !tri_c.args.empty()) {
                    rep_start = fold_c.start; rep_end = fold_c.end;
                    p_expr = tri_c.args[0];
                }
            }
            if (rep_end == 0) {
                if (!find_first_call(rhs, {"saw", "pulse", "tri", "sin", "sine", "cos"}, fc) || fc.args.empty()) return false;
                rep_start = fc.start; rep_end = fc.end;
                std::string raw_p = strip_outer_parens(fc.args[0]);
                const std::string rl = to_lower(raw_p);
                if (fc.fn == "sin" || fc.fn == "cos") {
                    if (rl.rfind("tau*", 0) == 0) raw_p = strip_outer_parens(raw_p.substr(4));
                    else if (rl.rfind("tau *", 0) == 0) raw_p = strip_outer_parens(raw_p.substr(5));
                    else if (rl == "w") raw_p = "phase";
                    else raw_p = "(" + raw_p + ")/tau";
                }
                if (fc.fn == "pulse" && fc.args.size() >= 2) {
                    const std::string pwk = extract_var_decls_from_rhs(fc.args[1], var_names);
                    if (!pwk.empty() && key != "pwm35" && key != "pwm14") raw_p = "(" + raw_p + ") + 0*(" + pwk + ")";
                }
                p_expr = raw_p;
            }
            std::string rep;
            if (key == "saw")      rep = "saw(" + p_expr + ")";
            else if (key == "pwm35") rep = "pulse(" + p_expr + ", 0.35)";
            else if (key == "pwm14") rep = "pulse(" + p_expr + ", 0.14)";
            else if (key == "tri")   rep = "tri(" + p_expr + ")";
            else if (key == "sine")  rep = "sin(tau*(" + p_expr + "))";
            else                     rep = "adaa_fold(tri(" + p_expr + ")*2.4)";
            new_rhs = rhs.substr(0, rep_start) + rep + rhs.substr(rep_end);
        } else {
            return false;
        }

        out_formula = formula.substr(0, nd.source_char_start) +
                      prefix + rhs_lead + new_rhs +
                      formula.substr(nd.source_char_end);
        return true;
    }

    // Opinionated Flat 1-Stage Splicer (SWAP stage OR +ADD stage after selected tile):
    //   - Flattens compact library FX/Synth formulas into ONE readable stage expression (zero subpatch nesting!)
    //   - Automatically wires `x` -> upstream signal & `out` -> stage LHS (or rewires downstream on +ADD)
    //   - Enforces <= 6 total dials (freezes excess spliced params to their calibrated defaults!)
    //   - Enforces readability ceiling (<= 7 stages, <= 780 chars -> never creates unreadable spaghetti!)
    static bool flatten_library_expr(const std::string &lib_formula,
                                     const std::string &input_sig,
                                     bool as_synth_core,
                                     std::string &out_flat) {
        auto stmts = split_statements_with_spans(lib_formula);
        if (stmts.empty() || stmts.size() > 4) return false; // Keep splices crisp & flat (no 12-stage monsters!)

        std::vector<std::pair<std::string, std::string>> locals;
        std::string last_expr;

        auto subst_idents = [](const std::string &expr,
                               const std::vector<std::pair<std::string, std::string>> &repls) -> std::string {
            std::string res;
            size_t i = 0;
            while (i < expr.size()) {
                if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
                    size_t j = i + 1;
                    while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
                    const std::string tok = expr.substr(i, j - i);
                    const std::string tl = to_lower(tok);
                    size_t k = j;
                    while (k < expr.size() && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
                    const bool is_fn = (k < expr.size() && expr[k] == '(');
                    bool matched = false;
                    if (!is_fn) {
                        for (int r = static_cast<int>(repls.size()) - 1; r >= 0; --r) {
                            if (repls[static_cast<size_t>(r)].first == tl) {
                                res += "(" + repls[static_cast<size_t>(r)].second + ")";
                                matched = true;
                                break;
                            }
                        }
                    }
                    if (!matched) res += tok;
                    i = j;
                } else {
                    res.push_back(expr[i++]);
                }
            }
            return res;
        };

        for (const auto &sp : stmts) {
            const std::string s = trim(sp.text);
            if (s.empty()) continue;
            const size_t eq = find_assign_eq(s);
            std::string lhs = "out";
            std::string rhs = s;
            if (eq != std::string::npos) {
                lhs = to_lower(trim(s.substr(0, eq)));
                rhs = trim(s.substr(eq + 1));
            }
            if (!as_synth_core) {
                // Wire FX inputs (`x`, `l`, `r`, `mid`) to the host stage's exact upstream signal!
                std::vector<std::pair<std::string, std::string>> fx_in = {
                    {"x", input_sig}, {"l", input_sig}, {"r", input_sig}, {"mid", input_sig}, {"side", "0"}
                };
                for (const auto &kv : locals) fx_in.push_back(kv);
                rhs = subst_idents(rhs, fx_in);
            } else {
                rhs = subst_idents(rhs, locals);
            }
            if (rhs.size() > 300) return false;
            locals.push_back({lhs, rhs});
            last_expr = rhs;
        }
        if (last_expr.empty() || last_expr.size() > 280) return false;

        // When splicing a Synth core into an OSC tile, strip outer `* env` / `env *` so outer Bus still owns the envelope!
        if (as_synth_core) {
            std::string trimmed = trim(last_expr);
            const std::string tl = to_lower(trimmed);
            if (tl.size() > 5 && tl.substr(tl.size() - 5) == "* env") {
                last_expr = trim(trimmed.substr(0, trimmed.size() - 5));
            } else if (tl.size() > 4 && tl.substr(tl.size() - 4) == "*env") {
                last_expr = trim(trimmed.substr(0, trimmed.size() - 4));
            } else if (tl.size() > 5 && tl.substr(0, 5) == "env *") {
                last_expr = trim(trimmed.substr(5));
            } else if (tl.size() > 4 && tl.substr(0, 4) == "env*") {
                last_expr = trim(trimmed.substr(4));
            }
        }
        out_flat = last_expr;
        return true;
    }

    // Cap newly spliced `name[lo..hi=def]` (and bare user params) so total active sliders stay strictly <= 6!
    static std::string cap_spliced_params(const std::string &expr,
                                          const std::vector<std::string> &reserved_vars,
                                          const std::vector<std::string> &stage_ids = {}) {
        std::vector<std::string> pool = reserved_vars;
        auto has_var = [&](const std::string &low) {
            return std::find(pool.begin(), pool.end(), low) != pool.end();
        };
        auto is_builtin_or_stage = [&](const std::string &low) -> bool {
            static const char *const kBuiltins[] = {
                "x", "in", "l", "in_l", "r", "in_r", "mid", "side", "ch",
                "phase", "ph", "w", "freq", "f", "t", "env", "gate", "vel",
                "note", "mod", "sr", "dt", "prev", "y1", "bpm", "beat",
                "pi", "tau", "e", "phi", "out", "y", "out_l", "out_r", "yl", "yr"
            };
            for (const char *b : kBuiltins) if (low == b) return true;
            for (const auto &sid : stage_ids) if (low == sid) return true;
            return false;
        };
        std::vector<std::pair<std::string, std::string>> frozen_defs; // var_lower -> default literal

        std::string res;
        size_t i = 0;
        while (i < expr.size()) {
            if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
                size_t j = i + 1;
                while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
                const std::string tok = expr.substr(i, j - i);
                const std::string tl = to_lower(tok);

                // Check if already frozen to its default constant
                bool was_frozen = false;
                for (const auto &fd : frozen_defs) {
                    if (fd.first == tl) { res += fd.second; was_frozen = true; break; }
                }
                if (was_frozen) { i = j; continue; }

                // Function call? Leave untouched!
                size_t k = j;
                while (k < expr.size() && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
                if (k < expr.size() && expr[k] == '(') {
                    res += tok;
                    i = j;
                    continue;
                }

                // Check if followed by `[lo..hi=def]` range spec
                if (j < expr.size() && expr[j] == '[') {
                    const size_t rb = expr.find(']', j + 1);
                    if (rb != std::string::npos) {
                        const std::string spec = expr.substr(j + 1, rb - j - 1);
                        if (has_var(tl)) {
                            // Reuse existing dial cleanly without duplicate bracket!
                            res += tok;
                        } else if (pool.size() < 6) {
                            pool.push_back(tl);
                            res += expr.substr(i, rb - i + 1);
                        } else {
                            // All 6 dials full -> freeze cleanly to its calibrated default value!
                            std::string def_s = "0.5";
                            const size_t eq = spec.find('=');
                            if (eq != std::string::npos) def_s = trim(spec.substr(eq + 1));
                            else {
                                const size_t dd = spec.find("..");
                                if (dd != std::string::npos) def_s = trim(spec.substr(0, dd));
                            }
                            if (def_s.empty()) def_s = "0.5";
                            frozen_defs.push_back({tl, def_s});
                            res += def_s;
                        }
                        i = rb + 1;
                        continue;
                    }
                }

                // Bare (unbracketed) formula variable? Count against 6-dial ceiling too!
                if (!is_builtin_or_stage(tl) && !has_var(tl)) {
                    if (pool.size() < 6) {
                        pool.push_back(tl);
                        res += tok;
                    } else {
                        frozen_defs.push_back({tl, "0.5"});
                        res += "0.5";
                    }
                } else {
                    res += tok;
                }
                i = j;
            } else {
                res.push_back(expr[i++]);
            }
        }
        return res;
    }

    static bool splice_formula_into_stage(const std::string &formula,
                                          const SignalFlowGraph &g,
                                          const FlowModule &nd,
                                          const std::string &lib_formula,
                                          bool is_insert_after,
                                          bool as_synth_core,
                                          const std::array<std::string, 6> &existing_vars,
                                          std::string &out_formula,
                                          std::string &out_err) {
        auto stmts = split_statements_with_spans(formula);
        if (stmts.empty()) { out_err = "EMPTY FORMULA"; return false; }
        if (is_insert_after && stmts.size() >= 7) {
            out_err = "CHAIN FULL (7 STAGES) / SWAP A STAGE OR CHAIN FORMEL FX";
            return false;
        }

        // Collect stage IDs so cap_spliced_params never mistakes a stage wire for a formula dial
        std::vector<std::string> stage_ids;
        for (const auto &m : g.nodes) stage_ids.push_back(to_lower(m.id));

        // Collect currently active vars (in SWAP mode, exclude vars ONLY referenced in the replaced stage so freed slots are reclaimed!)
        std::vector<std::string> reserved;
        std::vector<std::string> outside_idents;
        if (!is_insert_after && nd.source_char_end > nd.source_char_start && nd.source_char_end <= formula.size()) {
            const std::string outside = formula.substr(0, nd.source_char_start) + " " + formula.substr(nd.source_char_end);
            for (const auto &id : extract_idents(outside)) outside_idents.push_back(to_lower(id));
        }
        for (int vi = 0; vi < 6; ++vi) {
            if (existing_vars[static_cast<size_t>(vi)].empty()) continue;
            const std::string vl = to_lower(existing_vars[static_cast<size_t>(vi)]);
            if (!is_insert_after && !outside_idents.empty()) {
                if (std::find(outside_idents.begin(), outside_idents.end(), vl) == outside_idents.end()) {
                    continue; // Freed by replacing this stage!
                }
            }
            reserved.push_back(vl);
        }

        auto pick_new_fx_id = [&]() -> std::string {
            for (int n = 1; n <= 9; ++n) {
                std::string cand = "fx" + std::to_string(n);
                bool used = false;
                for (const auto &sid : stage_ids) if (sid == cand) { used = true; break; }
                if (!used && to_lower(formula).find(cand) == std::string::npos) return cand;
            }
            return "fx9";
        };

        auto replace_whole_ident = [](const std::string &s, const std::string &from_low, const std::string &to) {
            std::string o;
            size_t i = 0;
            while (i < s.size()) {
                if (std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_') {
                    size_t j = i + 1;
                    while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_')) ++j;
                    const std::string tok = s.substr(i, j - i);
                    size_t k = j;
                    while (k < s.size() && std::isspace(static_cast<unsigned char>(s[k]))) ++k;
                    const bool is_fn = (k < s.size() && s[k] == '(');
                    if (!is_fn && to_lower(tok) == from_low) o += to;
                    else o += tok;
                    i = j;
                } else {
                    o.push_back(s[i++]);
                }
            }
            return o;
        };

        // 1. SWAP MODE: replace `nd`'s statement RHS cleanly!
        if (!is_insert_after) {
            if (nd.source_char_end <= nd.source_char_start || nd.source_char_end > formula.size()) {
                out_err = "CANNOT SWAP THIS STAGE";
                return false;
            }
            std::string in_sig = nd.bypass_fallback.empty() ? "x" : nd.bypass_fallback;
            if (in_sig == "0") in_sig = "x";
            std::string flat;
            if (!flatten_library_expr(lib_formula, in_sig, as_synth_core, flat)) {
                out_err = "FORMULA TOO DEEP TO SPLICE / USE FORMEL FX CHAIN";
                return false;
            }
            flat = cap_spliced_params(flat, reserved, stage_ids);

            const std::string stmt = formula.substr(nd.source_char_start, nd.source_char_end - nd.source_char_start);
            const size_t eq = find_assign_eq(stmt);
            const std::string prefix = (eq != std::string::npos) ? stmt.substr(0, eq + 1) : std::string();
            const std::string candidate = formula.substr(0, nd.source_char_start) +
                                          prefix + (prefix.empty() ? "" : " ") + flat +
                                          formula.substr(nd.source_char_end);
            if (candidate.size() > 780) {
                out_err = "CHAIN FULL (>780 CHARS) / CHAIN FORMEL FX INSTEAD";
                return false;
            }
            out_formula = candidate;
            return true;
        }

        // 2. +ADD MODE: insert a new stage right after `nd` and rewire all downstream references cleanly!
        const std::string new_id = pick_new_fx_id();
        stage_ids.push_back(new_id);

        // Case 2a: Single unnamed expression (1-liner) -> cleanly promote to 2 flat stages!
        if (stmts.size() == 1 && find_assign_eq(stmts[0].text) == std::string::npos) {
            std::string flat2;
            if (!flatten_library_expr(lib_formula, "s1", false, flat2)) {
                out_err = "FORMULA TOO DEEP TO INSERT";
                return false;
            }
            stage_ids.push_back("s1");
            flat2 = cap_spliced_params(flat2, reserved, stage_ids);
            const std::string cand = "s1 = " + trim(stmts[0].text) + "; out = " + flat2;
            if (cand.size() > 780) { out_err = "CHAIN FULL (>780 CHARS)"; return false; }
            out_formula = cand;
            return true;
        }

        // Case 2b: Inserting right after FX virtual root (`AUDIO IN`, source_stmt < 0): prepend `fx1 = ...` & rewire `x`!
        if (nd.source_stmt < 0) {
            std::string flat;
            if (!flatten_library_expr(lib_formula, "x", false, flat)) {
                out_err = "FORMULA TOO DEEP TO INSERT";
                return false;
            }
            flat = cap_spliced_params(flat, reserved, stage_ids);
            std::string built = new_id + " = " + flat;
            for (const auto &sp : stmts) {
                const std::string st = trim(sp.text);
                const size_t eq = find_assign_eq(st);
                built += "; ";
                if (eq != std::string::npos) {
                    built += st.substr(0, eq + 1) + replace_whole_ident(st.substr(eq + 1), "x", new_id);
                } else {
                    built += replace_whole_ident(st, "x", new_id);
                }
            }
            if (built.size() > 780) { out_err = "CHAIN FULL (>780 CHARS) / CHAIN FORMEL FX"; return false; }
            out_formula = built;
            return true;
        }

        const int target_stmt = std::clamp(nd.source_stmt, 0, static_cast<int>(stmts.size()) - 1);
        const std::string old_id_low = to_lower(nd.id);
        const bool is_output_bus = (old_id_low == "out" || old_id_low == "y" ||
                                    old_id_low == "out_l" || old_id_low == "out_r" ||
                                    old_id_low == "yl" || old_id_low == "yr");

        // Case 2c: Inserting AFTER an output Bus (`out = ...`) -> demote old `out` to `fxN`, new stage becomes `out = flat(fxN)`!
        if (is_output_bus) {
            std::string flat;
            if (!flatten_library_expr(lib_formula, new_id, false, flat)) {
                out_err = "FORMULA TOO DEEP TO INSERT / USE FORMEL FX CHAIN";
                return false;
            }
            flat = cap_spliced_params(flat, reserved, stage_ids);
            std::string built;
            for (size_t i = 0; i < stmts.size(); ++i) {
                if (!built.empty()) built += "; ";
                const std::string st = trim(stmts[i].text);
                if (static_cast<int>(i) == target_stmt) {
                    const size_t eq = find_assign_eq(st);
                    const std::string lhs_orig = (eq != std::string::npos) ? trim(st.substr(0, eq)) : "out";
                    const std::string rhs_orig = (eq != std::string::npos) ? trim(st.substr(eq + 1)) : st;
                    built += new_id + " = " + rhs_orig + "; " + lhs_orig + " = " + flat;
                } else {
                    built += st;
                }
            }
            if (built.size() > 780) {
                out_err = "CHAIN FULL (>780 CHARS) / CHAIN FORMEL FX INSTEAD";
                return false;
            }
            out_formula = built;
            return true;
        }

        // Case 2d: Standard intermediate stage -> insert `fxN = flat(nd.id)` right after it & rewire downstream `nd.id` -> `fxN`!
        std::string flat;
        if (!flatten_library_expr(lib_formula, nd.id, false, flat)) {
            out_err = "FORMULA TOO DEEP TO INSERT / USE FORMEL FX CHAIN";
            return false;
        }
        flat = cap_spliced_params(flat, reserved, stage_ids);
        std::string built;
        for (size_t i = 0; i < stmts.size(); ++i) {
            if (!built.empty()) built += "; ";
            if (static_cast<int>(i) <= target_stmt) {
                built += trim(stmts[i].text);
                if (static_cast<int>(i) == target_stmt) {
                    built += "; " + new_id + " = " + flat;
                }
            } else {
                const std::string st = trim(stmts[i].text);
                const size_t eq = find_assign_eq(st);
                if (eq != std::string::npos) {
                    built += st.substr(0, eq + 1) + replace_whole_ident(st.substr(eq + 1), old_id_low, new_id);
                } else {
                    built += replace_whole_ident(st, old_id_low, new_id);
                }
            }
        }
        if (built.size() > 780) {
            out_err = "CHAIN FULL (>780 CHARS) / CHAIN FORMEL FX INSTEAD";
            return false;
        }
        out_formula = built;
        return true;
    }

    // 3-State Spatial Pedalboard Slide (`delta = -1` push left, `+1` push right):
    //   Intermediate processing pair (A, B):
    //     Serial `A -> B`  <--(< / >)-->  True Dual Parallel `A || B`  <--(< / >)-->  Serial `B -> A`
    //   When pushing against the final DSP `out` bus, swaps cleanly in series (keeping `* env` outside!).
    //   Returns exact `out_new_stmt` so tile selection rides smoothly across all 3 states!
    static bool move_stage(const std::string &formula,
                           const SignalFlowGraph &g,
                           const FlowModule &nd,
                           int delta,
                           std::string &out_formula,
                           std::string &out_err,
                           int *out_new_stmt = nullptr,
                           std::string *out_mode_label = nullptr) {
        if (delta != -1 && delta != 1) { out_err = "INVALID MOVE"; return false; }
        if (nd.source_stmt < 0 || nd.bypassed) { out_err = "CANNOT MOVE THIS STAGE"; return false; }
        auto stmts = split_statements_with_spans(formula);
        if (stmts.size() < 2) { out_err = "NEED AT LEAST 2 STAGES"; return false; }

        auto is_movable_role = [](ModuleRole r) {
            return r == ModuleRole::Filter || r == ModuleRole::Shaper ||
                   r == ModuleRole::TimeFx || r == ModuleRole::Bus;
        };
        auto split_lhs_rhs = [](const std::string &st, std::string &lhs, std::string &rhs) -> bool {
            const size_t eq = find_assign_eq(st);
            if (eq == std::string::npos) return false;
            lhs = trim(st.substr(0, eq));
            rhs = trim(st.substr(eq + 1));
            return !lhs.empty() && !rhs.empty();
        };
        auto find_node_by_stmt = [&](int s_idx) -> const FlowModule * {
            for (const auto &m : g.nodes) if (m.source_stmt == s_idx) return &m;
            return nullptr;
        };

        // Helper: detect if adjacent statements (pa, pb = pa+1) currently form a clean parallel pair `A || B`
        auto check_parallel_pair = [&](int pa, int pb,
                                       const FlowModule *&ma, const FlowModule *&mb,
                                       std::string &shared_in,
                                       std::string &a_lhs, std::string &a_rhs,
                                       std::string &b_lhs, std::string &b_rhs) -> bool {
            if (pa < 0 || pb != pa + 1 || pb >= static_cast<int>(stmts.size())) return false;
            ma = find_node_by_stmt(pa);
            mb = find_node_by_stmt(pb);
            if (!ma || !mb || ma->bypassed || mb->bypassed) return false;
            if (!is_movable_role(ma->role) || !is_movable_role(mb->role)) return false;
            if (is_output_ident(to_lower(ma->id)) || is_output_ident(to_lower(mb->id))) return false;
            if (!ma->merge_badge.empty() || !mb->merge_badge.empty()) return false;
            const std::string in_a = primary_audio_input(g, *ma);
            const std::string in_b = primary_audio_input(g, *mb);
            if (in_a.empty() || to_lower(in_a) != to_lower(in_b)) return false;
            if (!split_lhs_rhs(trim(stmts[static_cast<size_t>(pa)].text), a_lhs, a_rhs) ||
                !split_lhs_rhs(trim(stmts[static_cast<size_t>(pb)].text), b_lhs, b_rhs)) return false;
            const std::string in_low = to_lower(in_a);
            const std::string a_low = to_lower(ma->id);
            const std::string b_low = to_lower(mb->id);
            if (!rhs_uses_ident(a_rhs, in_low) || !rhs_uses_ident(b_rhs, in_low)) return false;
            if (rhs_uses_ident(b_rhs, a_low) || rhs_uses_ident(a_rhs, b_low)) return false;
            // Verify downstream actually merges our canonical `((A + B) * 0.5)` parallel sum!
            bool found_sum = false;
            for (size_t k = static_cast<size_t>(pb + 1); k < stmts.size(); ++k) {
                std::string kl, kr;
                const std::string rc = split_lhs_rhs(trim(stmts[k].text), kl, kr) ? kr : trim(stmts[k].text);
                if (has_parallel_sum_expr(rc, a_low, b_low)) { found_sum = true; break; }
            }
            if (!found_sum) return false;
            shared_in = in_a;
            return true;
        };

        // --------------------------------------------------------------------
        // CASE 1: `nd` is ALREADY inside a Parallel Pair `A || B`!
        //   - Collapse cleanly to Serial `A -> B` OR `B -> A` according to direction!
        // --------------------------------------------------------------------
        {
            const FlowModule *ma = nullptr, *mb = nullptr;
            std::string shared_in, a_lhs, a_rhs, b_lhs, b_rhs;
            bool in_par = false;
            int pa = -1, pb = -1;
            bool sel_is_b = false;

            if (check_parallel_pair(nd.source_stmt - 1, nd.source_stmt, ma, mb, shared_in, a_lhs, a_rhs, b_lhs, b_rhs)) {
                in_par = true; pa = nd.source_stmt - 1; pb = nd.source_stmt; sel_is_b = true;
            } else if (check_parallel_pair(nd.source_stmt, nd.source_stmt + 1, ma, mb, shared_in, a_lhs, a_rhs, b_lhs, b_rhs)) {
                in_par = true; pa = nd.source_stmt; pb = nd.source_stmt + 1; sel_is_b = false;
            }

            if (in_par) {
                // Determine resulting serial order:
                //   - `B` pushed LEFT (-1) or `A` pushed RIGHT (+1) -> `B -> A` (put B first, A second!)
                //   - `B` pushed RIGHT (+1) or `A` pushed LEFT (-1) -> `A -> B` (put A first, B second!)
                const bool put_b_first = (sel_is_b && delta < 0) || (!sel_is_b && delta > 0);
                const std::string in_low = to_lower(shared_in);
                const std::string a_low  = to_lower(ma->id);
                const std::string b_low  = to_lower(mb->id);
                const std::string tail_id = put_b_first ? ma->id : mb->id;

                std::string built;
                for (size_t i = 0; i < stmts.size(); ++i) {
                    if (!built.empty()) built += "; ";
                    if (static_cast<int>(i) == pa) {
                        if (put_b_first) {
                            const std::string new_a_rhs = replace_whole_ident_static(a_rhs, in_low, mb->id);
                            built += b_lhs + " = " + b_rhs + "; " + a_lhs + " = " + new_a_rhs;
                        } else {
                            const std::string new_b_rhs = replace_whole_ident_static(b_rhs, in_low, ma->id);
                            built += a_lhs + " = " + a_rhs + "; " + b_lhs + " = " + new_b_rhs;
                        }
                        ++i; // consumed pb
                    } else if (static_cast<int>(i) > pb) {
                        const std::string st = trim(stmts[i].text);
                        const size_t eq = find_assign_eq(st);
                        if (eq != std::string::npos) {
                            built += st.substr(0, eq + 1) +
                                     replace_parallel_sum_expr(st.substr(eq + 1), a_low, b_low, tail_id);
                        } else {
                            built += replace_parallel_sum_expr(st, a_low, b_low, tail_id);
                        }
                    } else {
                        built += trim(stmts[i].text);
                    }
                }
                out_formula = built;
                if (out_new_stmt) {
                    if (sel_is_b) *out_new_stmt = put_b_first ? pa : pb;
                    else          *out_new_stmt = put_b_first ? pb : pa;
                }
                if (out_mode_label) {
                    *out_mode_label = (delta < 0)
                        ? ("SERIAL (EARLIER): " + nd.title)
                        : ("SERIAL (LATER): " + nd.title);
                }
                return true;
            }
        }

        // --------------------------------------------------------------------
        // CASE 2: Standard Adjacent Serial Pair `(A, B)`!
        //   - If both A & B are intermediate processing stages -> enter TRUE DUAL PARALLEL `A || B`!
        //   - If B is the final DSP `out` bus -> direct serial swap (preserving `out` & `* env`!)
        // --------------------------------------------------------------------
        const int stmt_a = (delta < 0) ? (nd.source_stmt - 1) : nd.source_stmt;
        const int stmt_b = stmt_a + 1;
        if (stmt_a < 0 || stmt_b >= static_cast<int>(stmts.size())) {
            out_err = (delta < 0) ? "ALREADY FIRST STAGE" : "ALREADY LAST STAGE";
            return false;
        }

        const FlowModule *mod_a = find_node_by_stmt(stmt_a);
        const FlowModule *mod_b = find_node_by_stmt(stmt_b);
        if (!mod_a || !mod_b || mod_a->bypassed || mod_b->bypassed) {
            out_err = "UNBYPASS STAGE FIRST TO REORDER";
            return false;
        }
        if (!is_movable_role(mod_a->role) || !is_movable_role(mod_b->role)) {
            out_err = "CAN ONLY REORDER PROCESSING STAGES";
            return false;
        }
        if (!mod_a->merge_badge.empty() || !mod_b->merge_badge.empty()) {
            out_err = "PARALLEL MERGE LOCKED";
            return false;
        }

        const std::string in_a = primary_audio_input(g, *mod_a);
        const std::string in_b = primary_audio_input(g, *mod_b);
        const std::string a_id_low = to_lower(mod_a->id);
        const std::string b_id_low = to_lower(mod_b->id);
        const std::string in_a_low = to_lower(in_a);
        if (in_a.empty() || to_lower(in_b) != a_id_low) {
            out_err = "NON-SERIAL WIRING PREVENTS REORDER";
            return false;
        }

        std::string a_lhs, a_rhs, b_lhs, b_rhs;
        if (!split_lhs_rhs(trim(stmts[static_cast<size_t>(stmt_a)].text), a_lhs, a_rhs) ||
            !split_lhs_rhs(trim(stmts[static_cast<size_t>(stmt_b)].text), b_lhs, b_rhs)) {
            out_err = "CANNOT REORDER UNNAMED EXPRESSION";
            return false;
        }

        if (!rhs_uses_ident(a_rhs, in_a_low) || !rhs_uses_ident(b_rhs, a_id_low)) {
            out_err = "STAGE WIRE NOT DIRECTLY REORDERABLE";
            return false;
        }
        if (rhs_uses_ident(b_rhs, in_a_low)) {
            out_err = "PARALLEL DRY TAP PREVENTS REORDER";
            return false;
        }

        // Refuse if any later statement directly taps `mod_a` (protects existing parallel branches!)
        for (size_t k = static_cast<size_t>(stmt_b + 1); k < stmts.size(); ++k) {
            std::string kl, kr;
            const std::string rhs_check = split_lhs_rhs(trim(stmts[k].text), kl, kr) ? kr : trim(stmts[k].text);
            if (rhs_uses_ident(rhs_check, a_id_low)) {
                out_err = "DOWNSTREAM PARALLEL TAP PREVENTS REORDER";
                return false;
            }
        }

        const bool b_is_out = is_output_ident(b_id_low);
        if (b_is_out && !has_dsp_processing_call(b_rhs)) {
            out_err = "CANNOT MOVE STAGE AFTER VCA OUTPUT";
            return false;
        }

        std::string built;
        if (!b_is_out) {
            // Intermediate serial pair -> step into TRUE DUAL-BRANCH PARALLEL `A || B`!
            const std::string par_sum = "((" + mod_a->id + " + " + mod_b->id + ") * 0.5)";
            const std::string new_b_rhs = replace_whole_ident_static(b_rhs, a_id_low, in_a);
            for (size_t i = 0; i < stmts.size(); ++i) {
                if (!built.empty()) built += "; ";
                if (static_cast<int>(i) == stmt_a) {
                    built += a_lhs + " = " + a_rhs + "; " + b_lhs + " = " + new_b_rhs;
                    ++i; // consumed stmt_b
                } else if (static_cast<int>(i) > stmt_b) {
                    const std::string st = trim(stmts[i].text);
                    const size_t eq = find_assign_eq(st);
                    if (eq != std::string::npos) {
                        built += st.substr(0, eq + 1) + replace_whole_ident_static(st.substr(eq + 1), b_id_low, par_sum);
                    } else {
                        built += replace_whole_ident_static(st, b_id_low, par_sum);
                    }
                } else {
                    built += trim(stmts[i].text);
                }
            }
            if (built.size() > 780) { out_err = "FORMULA TOO LONG FOR PARALLEL"; return false; }
            out_formula = built;
            if (out_new_stmt) *out_new_stmt = nd.source_stmt; // Keep selection glued to clicked tile!
            if (out_mode_label) *out_mode_label = "PARALLEL: " + mod_a->title + " || " + mod_b->title;
            return true;
        }

        // Swapping with final DSP `out` bus -> direct serial swap (keeping `out` & trailing `* env` anchored!)
        for (size_t i = 0; i < stmts.size(); ++i) {
            if (!built.empty()) built += "; ";
            if (static_cast<int>(i) == stmt_a) {
                std::string b_core = b_rhs;
                bool had_env = strip_trailing_env_mul(b_core);
                const std::string new_a_rhs = replace_whole_ident_static(b_core, a_id_low, in_a);
                const std::string new_b_core = replace_whole_ident_static(a_rhs, in_a_low, mod_a->id);
                const std::string new_b_rhs = had_env ? ("(" + new_b_core + ") * env") : new_b_core;
                built += a_lhs + " = " + new_a_rhs + "; " + b_lhs + " = " + new_b_rhs;
                ++i;
            } else {
                built += trim(stmts[i].text);
            }
        }
        out_formula = built;
        if (out_new_stmt) *out_new_stmt = (nd.source_stmt == stmt_a) ? stmt_b : stmt_a;
        if (out_mode_label) {
            *out_mode_label = (delta < 0) ? ("MOVED EARLIER: " + nd.title) : ("MOVED LATER: " + nd.title);
        }
        return true;
    }

    static bool can_move_stage(const std::string &formula,
                               const SignalFlowGraph &g,
                               const FlowModule &nd,
                               int delta) {
        std::string tmp, err;
        return move_stage(formula, g, nd, delta, tmp, err);
    }

    // Safe Clean Stage Removal (`[RM]`): deletes a processing stage and splices its predecessor
    // (or surviving parallel sibling!) cleanly into every downstream consumer!
    static bool remove_stage(const std::string &formula,
                             const SignalFlowGraph &g,
                             const FlowModule &nd,
                             std::string &out_formula,
                             std::string &out_err) {
        if (nd.source_stmt < 0 || nd.bypassed) { out_err = "CANNOT REMOVE THIS STAGE"; return false; }
        if (nd.role == ModuleRole::Input || nd.role == ModuleRole::Source) {
            out_err = "CANNOT REMOVE SIGNAL SOURCE";
            return false;
        }
        auto stmts = split_statements_with_spans(formula);
        if (stmts.size() < 2) { out_err = "CANNOT REMOVE ONLY STAGE"; return false; }

        const std::string prev_sig = primary_audio_input(g, nd);
        if (prev_sig.empty()) { out_err = "NO UPSTREAM WIRE TO BRIDGE"; return false; }

        const int rm_stmt = nd.source_stmt;
        const std::string rm_id_low = to_lower(nd.id);
        const bool is_out = is_output_ident(rm_id_low);

        // Removing the final output stage (e.g. undoing `+ ADD` after `out`): promote its upstream local -> `out`!
        if (is_out) {
            if (!has_dsp_processing_call(nd.raw_rhs)) {
                out_err = "CANNOT REMOVE VCA OUTPUT BUS";
                return false;
            }
            const std::string prev_low = to_lower(prev_sig);
            int prev_stmt = -1;
            for (const auto &m : g.nodes) {
                if (m.source_stmt >= 0 && m.source_stmt < rm_stmt && to_lower(m.id) == prev_low) {
                    prev_stmt = m.source_stmt;
                    break;
                }
            }
            if (prev_stmt < 0) {
                out_err = "CANNOT REMOVE FINAL STAGE";
                return false;
            }
            for (size_t i = 0; i < stmts.size(); ++i) {
                if (static_cast<int>(i) == rm_stmt || static_cast<int>(i) == prev_stmt) continue;
                const std::string st = trim(stmts[i].text);
                const size_t eq = find_assign_eq(st);
                const std::string rhs = (eq != std::string::npos) ? st.substr(eq + 1) : st;
                if (rhs_uses_ident(rhs, prev_low)) {
                    out_err = "UPSTREAM STAGE SHARED / USE BYPASS";
                    return false;
                }
            }
            std::string built;
            for (size_t i = 0; i < stmts.size(); ++i) {
                if (static_cast<int>(i) == rm_stmt) continue;
                if (!built.empty()) built += "; ";
                const std::string st = trim(stmts[i].text);
                if (static_cast<int>(i) == prev_stmt) {
                    const size_t eq = find_assign_eq(st);
                    const std::string rhs = (eq != std::string::npos) ? trim(st.substr(eq + 1)) : st;
                    built += nd.id + " = " + rhs;
                } else {
                    built += st;
                }
            }
            out_formula = built;
            return !built.empty();
        }

        // Check if `nd` is half of a parallel pair `((A + B) * 0.5)`: removing `nd` cleanly collapses sum to surviving sibling!
        std::string par_sibling_id;
        for (const auto &m : g.nodes) {
            if (m.source_stmt >= 0 && std::abs(m.source_stmt - rm_stmt) == 1) {
                const std::string sib_low = to_lower(m.id);
                for (size_t k = static_cast<size_t>(std::max(rm_stmt, m.source_stmt) + 1); k < stmts.size(); ++k) {
                    if (has_parallel_sum_expr(stmts[k].text, rm_id_low, sib_low)) {
                        par_sibling_id = m.id;
                        break;
                    }
                }
                if (!par_sibling_id.empty()) break;
            }
        }

        std::string built;
        for (size_t i = 0; i < stmts.size(); ++i) {
            if (static_cast<int>(i) == rm_stmt) continue;
            if (!built.empty()) built += "; ";
            const std::string st = trim(stmts[i].text);
            if (static_cast<int>(i) > rm_stmt) {
                const size_t eq = find_assign_eq(st);
                const std::string rhs_s = (eq != std::string::npos) ? st.substr(eq + 1) : st;
                std::string new_rhs = rhs_s;
                if (!par_sibling_id.empty()) {
                    new_rhs = replace_parallel_sum_expr(new_rhs, rm_id_low, to_lower(par_sibling_id), par_sibling_id);
                }
                new_rhs = replace_whole_ident_static(new_rhs, rm_id_low, prev_sig);
                built += (eq != std::string::npos) ? (st.substr(0, eq + 1) + new_rhs) : new_rhs;
            } else {
                built += st;
            }
        }
        out_formula = built;
        return !built.empty();
    }

    static bool can_remove_stage(const std::string &formula,
                                 const SignalFlowGraph &g,
                                 const FlowModule &nd) {
        std::string tmp, err;
        return remove_stage(formula, g, nd, tmp, err);
    }

private:
    // Match & replace canonical parallel pair sum `((A + B) * 0.5)` (whitespace-tolerant, either operand order!)
    static bool find_parallel_sum_span(const std::string &s, const std::string &a_low, const std::string &b_low,
                                       size_t &out_pos, size_t &out_len) {
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != '(') continue;
            int d = 0;
            size_t end_p = std::string::npos;
            for (size_t j = i; j < s.size(); ++j) {
                if (s[j] == '(') ++d;
                else if (s[j] == ')' && --d == 0) { end_p = j + 1; break; }
            }
            if (end_p == std::string::npos) continue;
            std::string compact;
            for (size_t k = i; k < end_p; ++k) {
                if (!std::isspace(static_cast<unsigned char>(s[k]))) {
                    compact.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(s[k]))));
                }
            }
            const std::string pat1 = "((" + a_low + "+" + b_low + ")*0.5)";
            const std::string pat2 = "((" + b_low + "+" + a_low + ")*0.5)";
            if (compact == pat1 || compact == pat2) {
                out_pos = i;
                out_len = end_p - i;
                return true;
            }
        }
        return false;
    }

    static bool has_parallel_sum_expr(const std::string &s, const std::string &a_low, const std::string &b_low) {
        size_t p = 0, l = 0;
        return find_parallel_sum_span(s, a_low, b_low, p, l);
    }

    static std::string replace_parallel_sum_expr(std::string s, const std::string &a_low,
                                                 const std::string &b_low, const std::string &rep) {
        size_t p = 0, l = 0;
        while (find_parallel_sum_span(s, a_low, b_low, p, l)) {
            s.replace(p, l, rep);
        }
        return s;
    }
    static bool is_output_ident(const std::string &id_low) {
        return id_low == "out" || id_low == "y" ||
               id_low == "out_l" || id_low == "out_r" ||
               id_low == "yl" || id_low == "yr";
    }

    static std::string primary_audio_input(const SignalFlowGraph &g, const FlowModule &nd) {
        if (!nd.bypass_fallback.empty() && nd.bypass_fallback != "0") return nd.bypass_fallback;
        for (int src_i : nd.inputs) {
            if (src_i >= 0 && static_cast<size_t>(src_i) < g.nodes.size()) {
                const auto &src_nd = g.nodes[static_cast<size_t>(src_i)];
                if (!src_nd.is_mod_source) return src_nd.id;
            }
        }
        return "";
    }

    static bool has_dsp_processing_call(const std::string &rhs) {
        FoundCall fc{};
        return find_first_call(rhs, {"ladder", "moog", "lp", "bp", "hp", "notch",
                                     "peak", "shelf_lo", "shelf_hi",
                                     "adaa_tanh", "tanh", "adaa_fold", "fold",
                                     "adaa_atan", "adaa_clip", "softclip", "clip",
                                     "crush", "slew", "delay", "comb", "apf", "envf"}, fc);
    }

    static bool rhs_uses_ident(const std::string &rhs, const std::string &id_low) {
        size_t i = 0;
        while (i < rhs.size()) {
            if (std::isalpha(static_cast<unsigned char>(rhs[i])) || rhs[i] == '_') {
                size_t j = i + 1;
                while (j < rhs.size() && (std::isalnum(static_cast<unsigned char>(rhs[j])) || rhs[j] == '_')) ++j;
                size_t k = j;
                while (k < rhs.size() && std::isspace(static_cast<unsigned char>(rhs[k]))) ++k;
                const bool is_fn = (k < rhs.size() && rhs[k] == '(');
                if (!is_fn && to_lower(rhs.substr(i, j - i)) == id_low) return true;
                i = j;
            } else {
                ++i;
            }
        }
        return false;
    }

    static std::string replace_whole_ident_static(const std::string &s, const std::string &from_low, const std::string &to) {
        std::string o;
        size_t i = 0;
        while (i < s.size()) {
            if (std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_') {
                size_t j = i + 1;
                while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_')) ++j;
                const std::string tok = s.substr(i, j - i);
                size_t k = j;
                while (k < s.size() && std::isspace(static_cast<unsigned char>(s[k]))) ++k;
                const bool is_fn = (k < s.size() && s[k] == '(');
                if (!is_fn && to_lower(tok) == from_low) o += to;
                else o += tok;
                i = j;
            } else {
                o.push_back(s[i++]);
            }
        }
        return o;
    }

    static bool strip_trailing_env_mul(std::string &expr) {
        std::string t = trim(expr);
        const std::string tl = to_lower(t);
        if (tl.size() > 5 && tl.substr(tl.size() - 5) == "* env") {
            expr = strip_outer_parens(t.substr(0, t.size() - 5));
            return true;
        }
        if (tl.size() > 4 && tl.substr(tl.size() - 4) == "*env") {
            expr = strip_outer_parens(t.substr(0, t.size() - 4));
            return true;
        }
        return false;
    }
    static std::string trim(const std::string &s) {
        size_t a = 0;
        while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
        size_t b = s.size();
        while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
        return s.substr(a, b - a);
    }

    static std::string to_lower(const std::string &s) {
        std::string o = s;
        for (char &ch : o) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return o;
    }

    static std::string to_upper(const std::string &s) {
        std::string o = s;
        for (char &ch : o) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        return o;
    }

    static std::string compact_expr(const std::string &s, size_t max_len) {
        std::string o;
        for (char ch : s) {
            if (ch == '\r' || ch == '\n' || ch == '\t') continue;
            if (ch == ' ' && (o.empty() || o.back() == ' ')) continue;
            o.push_back(ch);
            if (o.size() >= max_len) break;
        }
        return o;
    }

    struct StmtSpan {
        size_t start{0};
        size_t end{0};
        std::string text;
    };

    static std::vector<StmtSpan> split_statements_with_spans(const std::string &src) {
        std::vector<StmtSpan> out;
        int depth = 0;
        size_t seg_start = 0;
        auto push_seg = [&](size_t a, size_t b) {
            while (a < b && std::isspace(static_cast<unsigned char>(src[a]))) ++a;
            while (b > a && std::isspace(static_cast<unsigned char>(src[b - 1]))) --b;
            if (b > a) out.push_back({a, b, src.substr(a, b - a)});
        };
        for (size_t i = 0; i < src.size(); ++i) {
            const char ch = src[i];
            if (ch == '(') ++depth;
            else if (ch == ')') depth = std::max(0, depth - 1);
            if (depth == 0 && (ch == ';' || ch == '\n')) {
                push_seg(seg_start, i);
                seg_start = i + 1;
            }
        }
        push_seg(seg_start, src.size());
        return out;
    }

    // Preserve exact variable declarations (`var[min..max=def]` or `var`) from a bypassed RHS
    // so P1..P6 slider indices, ranges, and current DAW automation never shift during BYP!
    static std::string extract_var_decls_from_rhs(const std::string &rhs,
                                                  const std::array<std::string, 6> &var_names) {
        std::string out;
        std::array<bool, 6> seen{};
        size_t i = 0;
        while (i < rhs.size()) {
            if (std::isalpha(static_cast<unsigned char>(rhs[i])) || rhs[i] == '_') {
                size_t j = i + 1;
                while (j < rhs.size() && (std::isalnum(static_cast<unsigned char>(rhs[j])) || rhs[j] == '_')) ++j;
                const std::string tok = rhs.substr(i, j - i);
                const std::string tl = to_lower(tok);
                int match_vi = -1;
                for (int vi = 0; vi < 6; ++vi) {
                    if (!var_names[static_cast<size_t>(vi)].empty() &&
                        to_lower(var_names[static_cast<size_t>(vi)]) == tl) {
                        match_vi = vi;
                        break;
                    }
                }
                size_t end_decl = j;
                if (j < rhs.size() && rhs[j] == '[') {
                    size_t rb = rhs.find(']', j + 1);
                    if (rb != std::string::npos) end_decl = rb + 1;
                }
                if (match_vi >= 0 && !seen[static_cast<size_t>(match_vi)]) {
                    seen[static_cast<size_t>(match_vi)] = true;
                    if (!out.empty()) out += " + ";
                    out += rhs.substr(i, end_decl - i);
                }
                i = end_decl;
            } else {
                ++i;
            }
        }
        return out;
    }

    // Find first matching function call `fn(args...)` inside `rhs` with balanced parentheses
    struct FoundCall {
        std::string fn;
        size_t start{0};
        size_t end{0};
        std::vector<std::string> args;
    };

    static std::vector<std::string> split_call_args(const std::string &s) {
        std::vector<std::string> out;
        std::string cur;
        int depth = 0;
        for (char ch : s) {
            if (ch == '(' || ch == '[') ++depth;
            else if (ch == ')' || ch == ']') depth = std::max(0, depth - 1);
            if (depth == 0 && ch == ',') {
                out.push_back(trim(cur));
                cur.clear();
            } else {
                cur.push_back(ch);
            }
        }
        if (!trim(cur).empty()) out.push_back(trim(cur));
        return out;
    }

    static bool find_first_call(const std::string &rhs, const std::vector<const char *> &names, FoundCall &out) {
        const std::string low = to_lower(rhs);
        size_t i = 0;
        while (i < low.size()) {
            if (std::isalpha(static_cast<unsigned char>(low[i])) || low[i] == '_') {
                size_t j = i + 1;
                while (j < low.size() && (std::isalnum(static_cast<unsigned char>(low[j])) || low[j] == '_')) ++j;
                const std::string id = low.substr(i, j - i);
                size_t k = j;
                while (k < low.size() && std::isspace(static_cast<unsigned char>(low[k]))) ++k;
                if (k < low.size() && low[k] == '(') {
                    bool match = false;
                    for (const char *nm : names) {
                        if (id == nm) { match = true; break; }
                    }
                    if (match) {
                        int d = 0;
                        size_t end_p = k;
                        for (size_t p = k; p < rhs.size(); ++p) {
                            if (rhs[p] == '(') ++d;
                            else if (rhs[p] == ')' && --d == 0) { end_p = p + 1; break; }
                        }
                        if (end_p > k + 1) {
                            out.fn = id;
                            out.start = i;
                            out.end = end_p;
                            out.args = split_call_args(rhs.substr(k + 1, end_p - k - 2));
                            return true;
                        }
                    }
                }
                i = j;
            } else {
                ++i;
            }
        }
        return false;
    }

    static bool has_swappable_call(const std::string &rhs, ModuleRole role) {
        FoundCall fc{};
        if (role == ModuleRole::Filter) {
            return find_first_call(rhs, {"ladder", "moog", "diode", "tb303", "sallen_key", "korg35", "ms20",
                                         "lp", "bp", "hp", "notch"}, fc);
        }
        if (role == ModuleRole::Shaper) {
            return find_first_call(rhs, {"adaa_tanh", "tanh", "hyst", "tape_hyst", "adaa_fold", "fold", "softclip", "clip", "crush", "slew"}, fc);
        }
        if (role == ModuleRole::TimeFx) {
            return find_first_call(rhs, {"delay", "comb", "apf", "fdn4", "tank", "pitch", "pitchshift"}, fc);
        }
        if (role == ModuleRole::Source) {
            return find_first_call(rhs, {"adaa_fold", "saw", "pulse", "tri", "sin", "sine", "cos"}, fc);
        }
        if (role == ModuleRole::Bus) {
            return find_first_call(rhs, {"ladder", "moog", "diode", "tb303", "sallen_key", "korg35", "ms20",
                                         "lp", "bp", "hp", "notch",
                                         "adaa_tanh", "tanh", "hyst", "tape_hyst", "adaa_fold", "fold", "softclip",
                                         "delay", "comb", "apf", "fdn4", "tank", "pitch", "pitchshift"}, fc);
        }
        return false;
    }

    static std::string strip_outer_parens(std::string s) {
        s = trim(s);
        while (s.size() >= 2 && s.front() == '(' && s.back() == ')') {
            int d = 0;
            bool wraps = true;
            for (size_t i = 0; i + 1 < s.size(); ++i) {
                if (s[i] == '(') ++d;
                else if (s[i] == ')' && --d == 0) { wraps = false; break; }
            }
            if (!wraps) break;
            s = trim(s.substr(1, s.size() - 2));
        }
        return s;
    }

    static bool swap_rhs_by_role(const std::string &rhs, ModuleRole role,
                                 const std::array<std::string, 6> &var_names,
                                 std::string &out_rhs, std::string &out_label) {
        FoundCall fc{};

        // 1. FILTER FAMILY: 24DB LADDER -> 18DB DIODE -> MS-20 SALLEN -> SVF LP -> SVF BP -> SVF HP -> SVF NOTCH -> 24DB LADDER
        if ((role == ModuleRole::Filter || role == ModuleRole::Bus) &&
            find_first_call(rhs, {"ladder", "moog", "diode", "tb303", "sallen_key", "korg35", "ms20",
                                  "lp", "bp", "hp", "notch"}, fc) &&
            fc.args.size() >= 2) {
            const std::string x_in = fc.args[0];
            const std::string cut  = fc.args[1];
            std::string q = (fc.args.size() >= 3) ? fc.args[2] : "1.2";
            const char *next_fn = "lp";
            if (fc.fn == "ladder" || fc.fn == "moog") {
                next_fn = "diode";      out_label = "18DB TB-303 DIODE";
                q = "clamp((" + q + ")*0.28, 0, 0.94)";
            } else if (fc.fn == "diode" || fc.fn == "tb303") {
                next_fn = "sallen_key"; out_label = "KORG35 MS-20 SALLEN";
                q = "clamp((" + q + ")*1.9, 0, 1.92)";
            } else if (fc.fn == "sallen_key" || fc.fn == "korg35" || fc.fn == "ms20") {
                next_fn = "lp";         out_label = "SVF LOWPASS";
            } else if (fc.fn == "lp")   { next_fn = "bp";     out_label = "SVF BANDPASS"; }
            else if (fc.fn == "bp")     { next_fn = "hp";     out_label = "SVF HIGHPASS"; }
            else if (fc.fn == "hp")     { next_fn = "notch";  out_label = "SVF NOTCH"; }
            else                        { next_fn = "ladder"; out_label = "24DB MOOG LADDER"; }
            const std::string rep = std::string(next_fn) + "(" + x_in + ", " + cut + ", " + q + ")";
            out_rhs = rhs.substr(0, fc.start) + rep + rhs.substr(fc.end);
            return true;
        }

        // 2. NONLINEAR SHAPER FAMILY: ADAA TANH -> J-A TAPE HYST -> BUCHLA FOLD -> SOFTCLIP -> BIT CRUSH -> SLEW -> ADAA TANH
        if ((role == ModuleRole::Shaper || role == ModuleRole::Bus) &&
            find_first_call(rhs, {"adaa_tanh", "tanh", "hyst", "tape_hyst", "adaa_fold", "fold", "softclip", "clip", "crush", "slew"}, fc) &&
            !fc.args.empty()) {
            std::string x_in = fc.args[0];
            std::string keep_decls;
            for (size_t a = 1; a < fc.args.size(); ++a) {
                const std::string d = extract_var_decls_from_rhs(fc.args[a], var_names);
                if (!d.empty()) keep_decls += (keep_decls.empty() ? "" : " + ") + d;
            }
            if (!keep_decls.empty()) x_in = "(" + x_in + ") + 0*(" + keep_decls + ")";

            std::string rep;
            if (fc.fn == "adaa_tanh" || fc.fn == "tanh")      { rep = "hyst(" + x_in + ", 2.6, 0.72, 0.45)"; out_label = "J-A TAPE HYSTERESIS"; }
            else if (fc.fn == "hyst" || fc.fn == "tape_hyst") { rep = "adaa_fold(" + x_in + ")";             out_label = "BUCHLA WAVEFOLD"; }
            else if (fc.fn == "adaa_fold" || fc.fn == "fold") { rep = "softclip(" + x_in + ")";              out_label = "WARM SOFTCLIP"; }
            else if (fc.fn == "softclip" || fc.fn == "clip")  { rep = "crush(" + x_in + ", 5.5)";            out_label = "LOFI BIT CRUSH"; }
            else if (fc.fn == "crush")                        { rep = "slew(" + x_in + ", 14)";              out_label = "ANALOG SLEW"; }
            else                                              { rep = "adaa_tanh(" + x_in + ")";             out_label = "ADAA TUBE TANH"; }
            out_rhs = rhs.substr(0, fc.start) + rep + rhs.substr(fc.end);
            return true;
        }

        // 3. TIME / DELAY / FDN FAMILY: DELAY -> COMB -> ALLPASS -> HADAMARD FDN -> PITCH -> DELAY
        if ((role == ModuleRole::TimeFx || role == ModuleRole::Bus) &&
            find_first_call(rhs, {"delay", "comb", "apf", "fdn4", "tank", "pitch", "pitchshift"}, fc) &&
            fc.args.size() >= 2) {
            std::string x_in = fc.args[0];
            const std::string ms = fc.args[1];
            std::string fb = (fc.args.size() >= 3) ? fc.args[2] : "0.70";
            std::string damp = (fc.args.size() >= 4) ? fc.args[3] : "4200";
            std::string keep_all;
            for (size_t a = 1; a < fc.args.size(); ++a) {
                const std::string d = extract_var_decls_from_rhs(fc.args[a], var_names);
                if (!d.empty()) keep_all += (keep_all.empty() ? "" : " + ") + d;
            }
            std::string rep;
            if (fc.fn == "delay") {
                rep = "comb(" + x_in + ", " + ms + ", 0.72, 4200)";
                out_label = "COMB RESONATOR";
            } else if (fc.fn == "comb") {
                const std::string d_keep = (fc.args.size() >= 4) ? extract_var_decls_from_rhs(damp, var_names) : "";
                if (!d_keep.empty()) x_in = "(" + x_in + ") + 0*(" + d_keep + ")";
                rep = "apf(" + x_in + ", " + ms + ", clamp(" + fb + ", 0.05, 0.90))";
                out_label = "ALLPASS DIFFUSER";
            } else if (fc.fn == "apf") {
                if (!keep_all.empty()) x_in = "(" + x_in + ") + 0*(" + keep_all + ")";
                rep = "fdn4(" + x_in + ", 1.15, 2.6, 4800, 0.55)";
                out_label = "4X4 HADAMARD FDN";
            } else if (fc.fn == "fdn4" || fc.fn == "tank") {
                if (!keep_all.empty()) x_in = "(" + x_in + ") + 0*(" + keep_all + ")";
                rep = "pitch(" + x_in + ", 0.14, 34)";
                out_label = "EVENTIDE MICRO-PITCH";
            } else {
                if (!keep_all.empty()) x_in = "(" + x_in + ") + 0*(" + keep_all + ")";
                rep = "delay(" + x_in + ", 42)";
                out_label = "DELAY LINE";
            }
            out_rhs = rhs.substr(0, fc.start) + rep + rhs.substr(fc.end);
            return true;
        }

        // 4. OSCILLATOR FAMILY: SAW -> PWM PULSE -> NARROW PULSE -> TRI -> SINE -> FOLD-TRI -> SAW
        if (role == ModuleRole::Source) {
            FoundCall fold_c{};
            if (find_first_call(rhs, {"adaa_fold"}, fold_c) && !fold_c.args.empty()) {
                FoundCall tri_c{};
                if (find_first_call(fold_c.args[0], {"tri"}, tri_c) && !tri_c.args.empty()) {
                    out_rhs = rhs.substr(0, fold_c.start) + "saw(" + tri_c.args[0] + ")" + rhs.substr(fold_c.end);
                    out_label = "SAW OSC";
                    return true;
                }
            }
            if (find_first_call(rhs, {"saw", "pulse", "tri", "sin", "sine", "cos"}, fc) && !fc.args.empty()) {
                std::string p_expr = fc.args[0];
                std::string rep;
                if (fc.fn == "saw") {
                    rep = "pulse(" + p_expr + ", 0.35)";
                    out_label = "PWM PULSE (35%)";
                } else if (fc.fn == "pulse") {
                    const std::string pw_arg = (fc.args.size() >= 2) ? trim(fc.args[1]) : "0.5";
                    const std::string pw_keep = (fc.args.size() >= 2) ? extract_var_decls_from_rhs(pw_arg, var_names) : "";
                    if (pw_arg == "0.35") {
                        rep = "pulse(" + p_expr + ", 0.14)";
                        out_label = "NARROW PULSE (14%)";
                    } else {
                        if (!pw_keep.empty()) p_expr = "(" + p_expr + ") + 0*(" + pw_keep + ")";
                        rep = "tri(" + p_expr + ")";
                        out_label = "TRIANGLE OSC";
                    }
                } else if (fc.fn == "tri") {
                    rep = "sin(tau*(" + p_expr + "))";
                    out_label = "PURE SINE OSC";
                } else {
                    std::string inner = strip_outer_parens(p_expr);
                    const std::string il = to_lower(inner);
                    if (fc.fn == "sine") {
                        // `sine(phase)` already takes normalized 0..1 phase directly!
                    } else if (il.rfind("tau*", 0) == 0) {
                        inner = strip_outer_parens(inner.substr(4));
                    } else if (il.rfind("tau *", 0) == 0) {
                        inner = strip_outer_parens(inner.substr(5));
                    } else if (il == "w") {
                        inner = "phase";
                    } else {
                        inner = "(" + inner + ")/tau";
                    }
                    rep = "adaa_fold(tri(" + inner + ")*2.4)";
                    out_label = "WEST-COAST FOLD-TRI";
                }
                out_rhs = rhs.substr(0, fc.start) + rep + rhs.substr(fc.end);
                return true;
            }
        }
        return false;
    }

    // Inspect enclosing DSP call & argument index to emit crisp port labels (FM, FC, Q, TIME, FB, TRIG, DRY, MOD, IN)
    static std::string classify_input_port(const std::string &rhs, const std::string &sym_lower,
                                           ModuleRole src_role, ModuleRole dst_role, bool is_fx_root) {
        const std::string r = to_lower(rhs);
        struct CallFrame { std::string fn; int arg_idx{0}; };
        std::vector<CallFrame> stack;

        size_t i = 0;
        while (i < r.size()) {
            const char ch = r[i];
            if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
                size_t j = i + 1;
                while (j < r.size() && (std::isalnum(static_cast<unsigned char>(r[j])) || r[j] == '_')) ++j;
                const std::string ident = r.substr(i, j - i);
                // Function call?
                size_t k = j;
                while (k < r.size() && std::isspace(static_cast<unsigned char>(r[k]))) ++k;
                if (k < r.size() && r[k] == '(') {
                    stack.push_back({ident, 0});
                    i = k + 1;
                    continue;
                }
                if (ident == sym_lower) {
                    // Inspect innermost DSP function call on stack
                    for (int s = static_cast<int>(stack.size()) - 1; s >= 0; --s) {
                        const std::string &fn = stack[static_cast<size_t>(s)].fn;
                        const int arg = stack[static_cast<size_t>(s)].arg_idx;
                        if (fn == "ph") return "FM";
                        if (fn == "sin" || fn == "saw" || fn == "pulse" || fn == "tri") {
                            if (arg == 0 && (dst_role == ModuleRole::Source || src_role == ModuleRole::Source)) return "FM";
                            if (arg == 1 && fn == "pulse") return "PWM";
                        }
                        if (fn == "ladder" || fn == "moog" || fn == "diode" || fn == "tb303" ||
                            fn == "sallen_key" || fn == "korg35" || fn == "ms20" ||
                            fn == "lp" || fn == "hp" || fn == "bp" || fn == "notch") {
                            if (arg == 0) return "IN";
                            if (arg == 1) return "FC";
                            return "Q";
                        }
                        if (fn == "peak" || fn == "shelf_lo" || fn == "shelf_hi") {
                            if (arg == 0) return "IN";
                            if (arg == 1) return "FC";
                            return "GAIN";
                        }
                        if (fn == "delay" || fn == "comb" || fn == "apf") {
                            if (arg == 0) return "IN";
                            if (arg == 1) return "TIME";
                            return "FB";
                        }
                        if (fn == "fdn4" || fn == "tank") {
                            if (arg == 0) return "IN";
                            if (arg == 1) return "SIZE";
                            if (arg == 2) return "RT60";
                            return "DAMP";
                        }
                        if (fn == "pitch" || fn == "pitchshift") {
                            if (arg == 0) return "IN";
                            return (arg == 1) ? "SEMI" : "WIN";
                        }
                        if (fn == "comp_gr" || fn == "comp") {
                            if (arg == 0) return "SC";
                            return (arg == 1) ? "THR" : "RAT";
                        }
                        if (fn == "sah" || fn == "latch") {
                            return (arg == 0) ? "IN" : "TRIG";
                        }
                        if (fn == "mix" || fn == "lerp") {
                            if (arg == 2) return "MIX";
                            if (arg == 0 && is_fx_root) return "DRY";
                            return "IN";
                        }
                        if (fn == "adaa_fold" || fn == "fold" || fn == "adaa_tanh" || fn == "tanh" ||
                            fn == "hyst" || fn == "tape_hyst" ||
                            fn == "softclip" || fn == "clip" || fn == "crush") {
                            return (src_role == ModuleRole::Modulator) ? "DRV" : "IN";
                        }
                    }
                    if (src_role == ModuleRole::Modulator) return "MOD";
                    return "IN";
                }
                i = j;
                continue;
            }
            if (ch == '(') {
                stack.push_back({"", 0});
            } else if (ch == ',') {
                if (!stack.empty()) ++stack.back().arg_idx;
            } else if (ch == ')') {
                if (!stack.empty()) stack.pop_back();
            }
            ++i;
        }
        return (src_role == ModuleRole::Modulator) ? "MOD" : "IN";
    }

    // Annotate parallel skip-column DRY paths & converging MIX/DRY+WET/SUM/AM badges
    static void annotate_parallel_branches(SignalFlowGraph &g, int fx_in_idx) {
        const int N = static_cast<int>(g.nodes.size());
        if (N == 0) return;

        // Compute provisional topological columns so we know which edges skip intermediate stages
        std::vector<int> col(static_cast<size_t>(N), 0);
        for (int pass = 0; pass < N; ++pass) {
            for (int i = 0; i < N; ++i) {
                for (int src : g.nodes[static_cast<size_t>(i)].inputs) {
                    if (src >= 0 && src < i) col[static_cast<size_t>(i)] = std::max(col[static_cast<size_t>(i)], col[static_cast<size_t>(src)] + 1);
                }
            }
        }

        for (int i = 0; i < N; ++i) {
            auto &nd = g.nodes[static_cast<size_t>(i)];
            if (nd.input_ports.size() < nd.inputs.size()) nd.input_ports.resize(nd.inputs.size(), "IN");

            int audio_inputs = 0;
            bool has_parallel_dry = false;
            for (size_t k = 0; k < nd.inputs.size(); ++k) {
                const int src_i = nd.inputs[k];
                if (src_i < 0 || src_i >= N) continue;
                const auto &src = g.nodes[static_cast<size_t>(src_i)];
                if (!src.is_mod_source) ++audio_inputs;
                // A signal skipping >=1 intermediate stage (or feeding FX AUDIO IN directly alongside a wet stage) is a DRY parallel branch!
                if (!src.is_mod_source && nd.inputs.size() >= 2 &&
                    (col[static_cast<size_t>(i)] - col[static_cast<size_t>(src_i)] > 1 || src_i == fx_in_idx)) {
                    if (nd.input_ports[k] == "IN") nd.input_ports[k] = "DRY";
                    has_parallel_dry = true;
                }
            }

            if (audio_inputs >= 2) {
                const std::string rl = to_lower(nd.raw_rhs);
                if (rl.find("mix(") != std::string::npos || rl.find("lerp(") != std::string::npos) {
                    nd.merge_badge = has_parallel_dry ? "DRY+WET" : "MIX";
                } else if (has_parallel_dry) {
                    nd.merge_badge = "DRY+WET";
                } else if (rl.find('+') == std::string::npos && rl.find('-') == std::string::npos &&
                           rl.find('*') != std::string::npos) {
                    nd.merge_badge = "AM";
                } else {
                    nd.merge_badge = "SUM";
                }
            }
        }
    }

    static size_t find_assign_eq(const std::string &s) {
        int depth = 0;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '(') ++depth;
            else if (s[i] == ')') depth = std::max(0, depth - 1);
            else if (depth == 0 && s[i] == '=') {
                const bool prev_op = (i > 0 && (s[i - 1] == '=' || s[i - 1] == '!' || s[i - 1] == '<' || s[i - 1] == '>'));
                const bool next_eq = (i + 1 < s.size() && s[i + 1] == '=');
                if (!prev_op && !next_eq) return i;
            }
        }
        return std::string::npos;
    }

    static std::vector<std::string> extract_idents(const std::string &s) {
        std::vector<std::string> out;
        size_t i = 0;
        while (i < s.size()) {
            if (std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_') {
                size_t j = i + 1;
                while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_')) ++j;
                out.push_back(s.substr(i, j - i));
                i = j;
            } else {
                ++i;
            }
        }
        return out;
    }

    static void classify_expression(const std::string &lhs, const std::string &rhs,
                                    bool is_last, FlowModule &mod) {
        const std::string l = to_lower(lhs);
        const std::string r = to_lower(rhs);
        auto has = [&](const char *sub) { return r.find(sub) != std::string::npos; };

        if (is_last) {
            mod.role = ModuleRole::Bus;
            if (has("diode(") || has("tb303(")) mod.title = "DIODE -> OUT";
            else if (has("sallen_key(") || has("korg35(") || has("ms20(")) mod.title = "SALLEN -> OUT";
            else if (has("ladder(") || has("moog(")) mod.title = "LADDER -> OUT";
            else if (has("hyst(") || has("tape_hyst(")) mod.title = "TAPE -> OUT";
            else if (has("fdn4(") || has("tank(")) mod.title = "FDN -> OUT";
            else if (has("pitch(") || has("pitchshift(")) mod.title = "PITCH -> OUT";
            else if (has("comp_gr(") || has("comp(")) mod.title = "COMP -> OUT";
            else if (has("adaa_fold") || has("fold(")) mod.title = "FOLD -> OUT";
            else if (has("adaa_tanh") || has("tanh(")) mod.title = "SAT -> OUT";
            else if (has("comb(") || has("delay(")) mod.title = "DELAY -> OUT";
            else mod.title = "OUT BUS";
            return;
        }
        if (has("diode(") || has("tb303(")) {
            mod.role = ModuleRole::Filter;
            mod.title = "18DB DIODE";
        } else if (has("sallen_key(") || has("korg35(") || has("ms20(")) {
            mod.role = ModuleRole::Filter;
            mod.title = "MS-20 SALLEN";
        } else if (has("ladder(") || has("moog(")) {
            mod.role = ModuleRole::Filter;
            mod.title = "24DB LADDER";
        } else if (has("peak(") || has("shelf_lo(") || has("shelf_hi(")) {
            mod.role = ModuleRole::Filter;
            mod.title = "PARAMETRIC EQ";
        } else if (has("lp(") || has("hp(") || has("bp(") || has("notch(")) {
            mod.role = ModuleRole::Filter;
            mod.title = has("hp(") ? "HP FILTER" : (has("bp(") ? "BP RESONATOR" : "SVF FILTER");
        } else if (has("fdn4(") || has("tank(")) {
            mod.role = ModuleRole::TimeFx;
            mod.title = "HADAMARD FDN";
        } else if (has("pitch(") || has("pitchshift(")) {
            mod.role = ModuleRole::TimeFx;
            mod.title = "PITCH SHIFT";
        } else if (has("comb(") || has("apf(") || has("delay(")) {
            mod.role = ModuleRole::TimeFx;
            mod.title = has("comb(") ? "COMB RESONATOR" : (has("apf(") ? "ALLPASS" : "DELAY LINE");
        } else if (has("comp_gr(") || has("comp(")) {
            mod.role = ModuleRole::Modulator;
            mod.is_mod_source = true;
            mod.title = "JAES DB COMP";
        } else if (has("hyst(") || has("tape_hyst(")) {
            mod.role = ModuleRole::Shaper;
            mod.title = "TAPE HYST";
        } else if (has("adaa_fold(tri(")) {
            mod.role = ModuleRole::Source;
            mod.title = "FOLD-TRI OSC";
        } else if (has("adaa_fold") || has("fold(")) {
            mod.role = ModuleRole::Shaper;
            mod.title = "ADAA FOLDER";
        } else if (has("adaa_tanh") || has("tanh(") || has("clip(") || has("crush(") || has("slew(")) {
            mod.role = ModuleRole::Shaper;
            mod.title = has("crush(") ? "BIT CRUSHER" : (has("slew(") ? "SLEW LIMITER" : "ADAA SHAPER");
        } else if (!has("envf(") && (rhs_uses_ident(rhs, "x") || rhs_uses_ident(rhs, "l") || rhs_uses_ident(rhs, "mid") ||
                                     has("drive") || has("asym") || has("bias"))) {
            // Audio-path pre-drive / gain / polynomial stage (e.g. `a = x*drive + asym*x*x` or `fx1*drive + ...`) -> Shaper!
            mod.role = ModuleRole::Shaper;
            mod.title = (has("drive") || has("fold") || has("asym") || has("bias")) ? "PRE-DRIVE" : "AUDIO STAGE";
        } else if (has("envf(") || l == "nf" || l == "d" || l.find("lfo") != std::string::npos ||
                   l.find("mod") != std::string::npos || l.find("env") != std::string::npos ||
                   l.find("fc") != std::string::npos || l.find("f_") != std::string::npos ||
                   (!has("saw(") && !has("pulse(") && !has("tri(") && !has("noise") &&
                    !has("phase") && !has("freq") &&
                    (has("ph(") || r.find('[') != std::string::npos))) {
            mod.role = ModuleRole::Modulator;
            mod.is_mod_source = true;
            if (has("ph(") || has("sin(")) mod.title = "LFO / MOD";
            else if (has("envf(")) mod.title = "ENV FOLLOW";
            else mod.title = "PARAM / MOD";
        } else if (has("saw(") || has("pulse(") || has("tri(") || has("sin(") || has("ph(") || has("noise")) {
            mod.role = ModuleRole::Source;
            if (has("saw(") && has("pulse(")) mod.title = "SAW/PWM OSC";
            else if (has("saw(")) mod.title = "SAW OSC";
            else if (has("pulse(")) mod.title = "PWM OSC";
            else if (has("noise")) mod.title = "NOISE EXCITE";
            else if (has("ph(")) mod.title = "PHASE OSC";
            else mod.title = "SIN / FM OSC";
        } else {
            mod.role = ModuleRole::Source;
            mod.title = to_upper(lhs);
        }
    }

    static void decompose_single_expression(SignalFlowGraph &g, const std::string &rhs,
                                            bool is_fx, int fx_in_idx,
                                            const std::array<std::string, 6> &var_names,
                                            size_t c_start, size_t c_end) {
        const std::string rl = to_lower(rhs);
        auto has = [&](const char *sub) { return rl.find(sub) != std::string::npos; };
        auto bind_all_vars = [&](FlowModule &m) {
            auto toks = extract_idents(rhs);
            for (const auto &tok : toks) {
                const std::string tl = to_lower(tok);
                for (int vi = 0; vi < 6; ++vi) {
                    if (!var_names[static_cast<size_t>(vi)].empty() &&
                        to_lower(var_names[static_cast<size_t>(vi)]) == tl) {
                        if (std::find(m.param_ids.begin(), m.param_ids.end(), vi) == m.param_ids.end()) {
                            m.param_ids.push_back(vi);
                            m.param_labels.push_back(to_upper(var_names[static_cast<size_t>(vi)]));
                        }
                    }
                }
            }
        };

        int prev_idx = fx_in_idx;
        if (!is_fx) {
            FlowModule osc{};
            osc.id = "osc";
            osc.role = ModuleRole::Source;
            osc.title = has("saw(") ? "SAW CORE" : (has("pulse(") ? "PWM CORE" : (has("noise") ? "NOISE CORE" : "OSC CORE"));
            osc.expr_preview = compact_expr(rhs, 22);
            osc.source_stmt = 0;
            osc.source_char_start = c_start;
            osc.source_char_end = c_end;
            osc.swappable = has_swappable_call(rhs, osc.role);
            prev_idx = static_cast<int>(g.nodes.size());
            g.nodes.push_back(std::move(osc));
        }

        auto push_stage = [&](ModuleRole role, const char *title, bool fb) {
            FlowModule m{};
            m.id = title;
            m.role = role;
            m.title = title;
            m.expr_preview = compact_expr(rhs, 20);
            m.has_feedback = fb;
            if (fb) g.has_global_feedback = true;
            if (prev_idx >= 0) { m.inputs.push_back(prev_idx); m.input_ports.push_back("IN"); }
            m.source_stmt = 0;
            m.source_char_start = c_start;
            m.source_char_end = c_end;
            m.swappable = has_swappable_call(rhs, role);
            prev_idx = static_cast<int>(g.nodes.size());
            g.nodes.push_back(std::move(m));
        };

        if (has("diode(") || has("tb303(")) push_stage(ModuleRole::Filter, "18DB DIODE", false);
        else if (has("sallen_key(") || has("korg35(") || has("ms20(")) push_stage(ModuleRole::Filter, "MS-20 SALLEN", false);
        else if (has("ladder(") || has("moog(")) push_stage(ModuleRole::Filter, "24DB LADDER", false);
        else if (has("lp(") || has("hp(") || has("bp(") || has("peak(") || has("shelf_")) {
            push_stage(ModuleRole::Filter, has("peak(") || has("shelf_") ? "EQ STAGE" : "SVF FILTER", false);
        }
        if (has("hyst(") || has("tape_hyst(")) push_stage(ModuleRole::Shaper, "TAPE HYST", false);
        else if (has("adaa_fold") || has("fold(")) push_stage(ModuleRole::Shaper, "ADAA FOLDER", false);
        else if (has("adaa_tanh") || has("tanh(") || has("clip(") || has("crush(")) {
            push_stage(ModuleRole::Shaper, has("crush(") ? "BIT CRUSH" : "ADAA SHAPER", false);
        }
        if (has("fdn4(") || has("tank(")) push_stage(ModuleRole::TimeFx, "HADAMARD FDN", true);
        else if (has("pitch(") || has("pitchshift(")) push_stage(ModuleRole::TimeFx, "PITCH SHIFT", false);
        else if (has("comb(") || has("apf(") || has("delay(")) {
            push_stage(ModuleRole::TimeFx, has("comb(") ? "COMB DLY" : "DELAY LINE", has("comb(") || has("apf("));
        }

        // Attach variables to the core processing tile (or first tile)
        const int target_var_node = std::max(0, prev_idx);
        if (target_var_node < static_cast<int>(g.nodes.size())) {
            bind_all_vars(g.nodes[static_cast<size_t>(target_var_node)]);
            if (rl.find("prev") != std::string::npos) {
                g.nodes[static_cast<size_t>(target_var_node)].has_feedback = true;
                g.has_global_feedback = true;
            }
        }

        FlowModule out{};
        out.id = "out";
        out.role = ModuleRole::Bus;
        out.title = "OUT BUS";
        out.expr_preview = is_fx ? "SAFE -1DB" : "ENV -> -1DB";
        if (prev_idx >= 0) { out.inputs.push_back(prev_idx); out.input_ports.push_back("IN"); }
        out.source_stmt = 0;
        out.source_char_start = c_start;
        out.source_char_end = c_end;
        g.nodes.push_back(std::move(out));
    }

    static void merge_and_remove_node(SignalFlowGraph &g, int drop_idx) {
        if (drop_idx < 0 || static_cast<size_t>(drop_idx) >= g.nodes.size()) return;
        const auto dropped_inputs = g.nodes[static_cast<size_t>(drop_idx)].inputs;
        const auto dropped_ports  = g.nodes[static_cast<size_t>(drop_idx)].input_ports;
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            if (static_cast<int>(i) == drop_idx) continue;
            auto &in = g.nodes[i].inputs;
            auto &pt = g.nodes[i].input_ports;
            if (pt.size() < in.size()) pt.resize(in.size(), "IN");
            std::vector<int> next_in;
            std::vector<std::string> next_pt;
            for (size_t k = 0; k < in.size(); ++k) {
                const int v = in[k];
                const std::string p_lbl = pt[k];
                if (v == drop_idx) {
                    for (size_t dk = 0; dk < dropped_inputs.size(); ++dk) {
                        const int di = dropped_inputs[dk];
                        const int remapped = (di > drop_idx) ? (di - 1) : di;
                        if (std::find(next_in.begin(), next_in.end(), remapped) == next_in.end()) {
                            next_in.push_back(remapped);
                            next_pt.push_back((dk < dropped_ports.size()) ? dropped_ports[dk] : p_lbl);
                        }
                    }
                } else {
                    const int remapped = (v > drop_idx) ? (v - 1) : v;
                    if (std::find(next_in.begin(), next_in.end(), remapped) == next_in.end()) {
                        next_in.push_back(remapped);
                        next_pt.push_back(p_lbl);
                    }
                }
            }
            in = std::move(next_in);
            pt = std::move(next_pt);
        }
        g.nodes.erase(g.nodes.begin() + drop_idx);
    }
};

// ============================================================================
// ModularXyPadWidget — Calibrated 2D Vector Morph Pad with Phosphor Trail
// ============================================================================
class ModularXyPadWidget {
public:
    static constexpr int kTrailLen = 18;

    int param_x{0};
    int param_y{1};
    bool dragging{false};
    float drag_anchor_x{0.0f}, drag_anchor_y{0.0f};
    double drag_val_x{0.5}, drag_val_y{0.5};

    Rect box_rect{};
    Rect plot_rect{};
    Rect btn_x_axis{};
    Rect btn_y_axis{};

    void clear_trail() noexcept {
        m_trail_count = 0;
        m_trail_head = 0;
    }

    void push_trail(float nx, float ny) noexcept {
        m_trail_x[m_trail_head] = std::clamp(nx, 0.0f, 1.0f);
        m_trail_y[m_trail_head] = std::clamp(ny, 0.0f, 1.0f);
        m_trail_head = (m_trail_head + 1) % kTrailLen;
        if (m_trail_count < kTrailLen) ++m_trail_count;
    }

    void draw(CadCanvas &c, Rect r, const Palette &p,
              float nx, float ny,
              const char *x_lbl, const char *y_lbl,
              const char *x_val_txt, const char *y_val_txt,
              float hover_x, float hover_y,
              float title_x_offset = 8.0f) {
        box_rect = r;
        c.fill_rect(r.x, r.y, r.w, r.h, p.bg);
        c.stroke_rect_sharp(r, dragging ? p.accent : p.border);

        const float hdr_h = 18.0f;
        c.draw_hline(r.x, r.right(), r.y + hdr_h, p.border);
        c.draw_text(r.x + title_x_offset, r.y + 6.0f,
                    (title_x_offset > 40.0f) ? "2D VECTOR MORPH" : "2D VECTOR MORPH PAD",
                    5.8f, p.text_sec, CadCanvas::Align::Left, 1.1f);

        // Clickable X / Y axis selector pills on header right
        const float pill_w = 68.0f;
        btn_y_axis = {r.right() - pill_w - 4.0f, r.y + 2.0f, pill_w, hdr_h - 4.0f};
        btn_x_axis = {btn_y_axis.x - pill_w - 4.0f, r.y + 2.0f, pill_w, hdr_h - 4.0f};

        auto draw_axis_pill = [&](Rect pr, const char *prefix, const char *lbl, Color col) {
            const bool hov = pr.contains(hover_x, hover_y);
            c.fill_rect(pr.x, pr.y, pr.w, pr.h, hov ? p.panel_hov : p.panel);
            c.stroke_rect_sharp(pr, hov ? p.accent : p.border);
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%s:%s", prefix, (lbl && *lbl) ? lbl : "--");
            c.draw_text(pr.cx(), pr.y + 4.0f, buf, 5.0f, col, CadCanvas::Align::Center, 1.0f);
        };
        draw_axis_pill(btn_x_axis, "X", x_lbl, p.accent);
        draw_axis_pill(btn_y_axis, "Y", y_lbl, p.accent2);

        plot_rect = {r.x + 12.0f, r.y + hdr_h + 8.0f, r.w - 24.0f, std::max(36.0f, r.h - hdr_h - 24.0f)};
        c.fill_rect(plot_rect.x, plot_rect.y, plot_rect.w, plot_rect.h, p.stage_bg);

        // Calibrated 4x4 vector reticle grid
        for (int g = 1; g < 4; ++g) {
            const float gx = plot_rect.x + plot_rect.w * (static_cast<float>(g) * 0.25f);
            const float gy = plot_rect.y + plot_rect.h * (static_cast<float>(g) * 0.25f);
            c.draw_vline(gx, plot_rect.y, plot_rect.bottom(), (g == 2) ? p.border : p.grid);
            c.draw_hline(plot_rect.x, plot_rect.right(), gy, (g == 2) ? p.border : p.grid);
        }

        // Fading vector motion trail
        if (m_trail_count > 1) {
            float prev_x = 0.0f, prev_y = 0.0f;
            const int start = (m_trail_head - m_trail_count + kTrailLen) % kTrailLen;
            for (int i = 0; i < m_trail_count; ++i) {
                const int idx = (start + i) % kTrailLen;
                const float px = plot_rect.x + m_trail_x[idx] * plot_rect.w;
                const float py = plot_rect.y + (1.0f - m_trail_y[idx]) * plot_rect.h;
                if (i > 0) {
                    const uint8_t al = static_cast<uint8_t>(25 + (i * 155) / m_trail_count);
                    c.draw_line_aa(prev_x, prev_y, px, py, 0.72f, p.accent2.with_alpha(al));
                }
                prev_x = px;
                prev_y = py;
            }
        }

        // Active reticle crosshair & concentric target ring
        const float px = plot_rect.x + std::clamp(nx, 0.0f, 1.0f) * plot_rect.w;
        const float py = plot_rect.y + (1.0f - std::clamp(ny, 0.0f, 1.0f)) * plot_rect.h;
        const bool hot = dragging || plot_rect.contains(hover_x, hover_y);
        c.draw_dashed_vline(px, plot_rect.y + 1.0f, plot_rect.bottom() - 1.0f, 3.0f, 3.0f,
                            (hot ? p.accent : p.border_hi).with_alpha(120));
        c.draw_dashed_hline(plot_rect.x + 1.0f, plot_rect.right() - 1.0f, py, 3.0f, 3.0f,
                            (hot ? p.accent : p.border_hi).with_alpha(120));
        c.draw_circle_aa(px, py, dragging ? 9.5f : 7.5f, 0.75f, hot ? p.accent : p.text_pri);
        c.fill_circle_aa(px, py, 2.5f, p.accent);
        c.draw_reticle(px, py, 13.0f, 9.5f, hot ? p.accent : p.text_sec);

        c.stroke_rect_sharp(plot_rect, p.border);

        // Calibrated bottom live coordinate readout
        char foot[96]{};
        std::snprintf(foot, sizeof(foot), "X: %s (%s)    /    Y: %s (%s)",
                      x_lbl ? x_lbl : "P1", x_val_txt ? x_val_txt : "--",
                      y_lbl ? y_lbl : "P2", y_val_txt ? y_val_txt : "--");
        c.draw_text(plot_rect.x, plot_rect.bottom() + 4.5f, foot, 5.4f, p.text_sec, CadCanvas::Align::Left, 0.95f);
        c.draw_text(plot_rect.right(), plot_rect.bottom() + 4.5f, "DRAG / SHIFT FINE", 5.2f,
                    p.text_dim, CadCanvas::Align::Right, 0.9f);
    }

private:
    float m_trail_x[kTrailLen]{};
    float m_trail_y[kTrailLen]{};
    int m_trail_head{0};
    int m_trail_count{0};
};

} // namespace aethel_ui::modules
