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
    ModuleRole role{ModuleRole::Source};
    std::vector<int> inputs;           // Upstream FlowModule indices
    std::vector<int> param_ids;        // Bound parameter IDs (0..5)
    std::vector<std::string> param_labels;
    bool has_feedback{false};          // Uses prev / recursive state / comb feedback
    bool is_mod_source{false};         // Control/modulation generator
    int col{0};                        // Computed topological Outside-In stage column
    int row{0};                        // Computed vertical slot within column
    int source_stmt{-1};               // Statement index in source formula
    Rect rect{};                       // Computed layout rectangle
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

        const float pad_x = 12.0f;
        const float pad_top = has_global_feedback ? 16.0f : 10.0f;
        const float pad_bot = 10.0f;
        const float col_gap = (num_cols >= 5) ? 16.0f : 22.0f;
        const float row_gap = 8.0f;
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
            }
        }
    }

    [[nodiscard]] int hit_test(float x, float y) const noexcept {
        for (size_t i = 0; i < nodes.size(); ++i) {
            if (nodes[i].rect.contains(x, y)) return static_cast<int>(i);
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
                const bool is_mod = src.is_mod_source;

                const Color wire_c = hot
                    ? (is_mod ? p.accent2 : p.accent)
                    : (is_mod ? p.accent2.with_alpha(135) : p.border_hi.with_alpha(200));

                const float sx = src.rect.right();
                const float sy = src.rect.cy();
                const float dx = dst.rect.x;
                const float dy = dst.rect.cy() + (dst.inputs.size() > 1
                    ? ((static_cast<float>(k) / static_cast<float>(dst.inputs.size() - 1)) - 0.5f) *
                      std::min(18.0f, dst.rect.h * 0.36f)
                    : 0.0f);

                if (src.col < dst.col) {
                    const bool skips_col = (dst.col - src.col) > 1;
                    if (skips_col) {
                        // Detour cleanly along bottom/top bus rail so wires NEVER cross behind intermediate tiles!
                        const bool go_bot = (src.rect.cy() >= area.cy());
                        const float rail_y = go_bot
                            ? std::min(area.bottom() - 4.5f, std::max(src.rect.bottom(), dst.rect.bottom()) + 6.0f)
                            : std::max(area.y + 4.5f, std::min(src.rect.y, dst.rect.y) - 6.0f);
                        const float x_exit = sx + 7.0f;
                        const float x_ent  = dx - 8.0f;
                        const float lw = hot ? 0.85f : 0.58f;
                        if (is_mod) {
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
                    } else {
                        const float mid_x = std::round((sx + dx) * 0.5f);
                        if (std::abs(sy - dy) < 2.0f) {
                            if (is_mod) {
                                c.draw_dashed_hline(sx, dx - 5.0f, sy, 4.0f, 3.0f, wire_c);
                                c.draw_arrow_aa(dx - 6.0f, sy, dx - 1.0f, sy, hot ? 0.85f : 0.60f, 4.5f, wire_c);
                            } else {
                                c.draw_arrow_aa(sx, sy, dx - 1.0f, dy, hot ? 0.90f : 0.62f, 4.8f, wire_c);
                            }
                        } else {
                            if (is_mod) {
                                c.draw_dashed_hline(sx, mid_x, sy, 3.5f, 2.5f, wire_c);
                                c.draw_dashed_vline(mid_x, sy, dy, 3.5f, 2.5f, wire_c);
                                c.draw_dashed_hline(mid_x, dx - 5.0f, dy, 3.5f, 2.5f, wire_c);
                                c.draw_arrow_aa(dx - 6.0f, dy, dx - 1.0f, dy, hot ? 0.85f : 0.60f, 4.5f, wire_c);
                            } else {
                                c.draw_line_aa(sx, sy, mid_x, sy, hot ? 0.85f : 0.58f, wire_c);
                                c.draw_line_aa(mid_x, sy, mid_x, dy, hot ? 0.85f : 0.58f, wire_c);
                                c.draw_arrow_aa(mid_x, dy, dx - 1.0f, dy, hot ? 0.85f : 0.58f, 4.8f, wire_c);
                            }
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
                }
            }

            // Self-feedback architectural top bracket (prev / comb / delay feedback!)
            if (dst.has_feedback) {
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
            c.fill_rect(r.x, r.y, r.w, r.h, is_hov ? p.panel_hov : p.panel);

            // Header strip (15px): role tag + title
            const float hdr_h = 15.0f;
            c.fill_rect(r.x, r.y, r.w, hdr_h, hot ? p.inv_bg : p.bg);
            c.fill_rect(r.x, r.y, 26.0f, hdr_h, hot ? p.accent : rc.with_alpha((nd.role == ModuleRole::Source) ? 210 : 235));
            const Color badge_fg = (nd.role == ModuleRole::Source && !hot)
                ? p.bg
                : Color::hex(0xF6F7F9);
            c.draw_text(r.x + 13.0f, r.y + 4.5f, role_badge(nd.role), 5.1f, badge_fg, CadCanvas::Align::Center, 1.15f);

            // Truncate title cleanly to fit tile width
            std::string t = nd.title;
            const float max_tw = std::max(28.0f, r.w - 32.0f);
            while (t.size() > 4 && CadCanvas::measure_text(t.c_str(), 5.4f) > max_tw) t.pop_back();
            c.draw_text(r.x + 30.0f, r.y + 4.5f, t.c_str(), 5.4f,
                        hot ? p.inv_fg : p.text_pri, CadCanvas::Align::Left, 1.1f);
            c.draw_hline(r.x, r.right(), r.y + hdr_h, hot ? p.accent : p.border);

            // Body: compact formula signature + attached parameter chips
            const float body_y = r.y + hdr_h + 4.0f;
            if (!nd.expr_preview.empty() && r.h >= 46.0f) {
                std::string ep = nd.expr_preview;
                const float max_ew = std::max(24.0f, r.w - 14.0f);
                while (ep.size() > 4 && CadCanvas::measure_text_mono(ep.c_str(), 5.4f) > max_ew) ep.pop_back();
                c.draw_text_mono(r.x + 6.0f, body_y, ep.c_str(), 5.4f, p.text_dim, 0.95f);
            }

            // Attached Parameter Pills (glow in Vermilion when that dial/fader is active!)
            if (!nd.param_ids.empty()) {
                const float py = r.bottom() - 15.0f;
                float px = r.x + 5.0f;
                for (size_t pi = 0; pi < nd.param_ids.size() && px < r.right() - 22.0f; ++pi) {
                    const int pid = nd.param_ids[pi];
                    const bool p_active = (pid == active_param_id);
                    const std::string &pl = (pi < nd.param_labels.size() && !nd.param_labels[pi].empty())
                        ? nd.param_labels[pi]
                        : ("P" + std::to_string(pid + 1));
                    std::string short_lbl = pl.substr(0, 6);
                    const float pw = std::min(r.right() - 5.0f - px,
                                              CadCanvas::measure_text(short_lbl.c_str(), 4.9f) + 9.0f);
                    if (pw < 16.0f) break;
                    const Rect chip{px, py, pw, 11.0f};
                    c.fill_rect(chip.x, chip.y, chip.w, chip.h, p_active ? p.accent : p.stage_bg);
                    c.stroke_rect_sharp(chip, p_active ? p.accent : p.border);
                    c.draw_text(chip.cx(), chip.y + 3.0f, short_lbl.c_str(), 4.9f,
                                p_active ? Color::hex(0xF6F7F9) : p.accent2, CadCanvas::Align::Center, 1.0f);
                    px += pw + 3.0f;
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
            c.stroke_rect_sharp(r, hot ? p.accent : (is_hov ? p.border_hi : p.border));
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
        auto stmts = split_statements(formula);
        if (stmts.empty()) return g;

        // Parse each statement into (lhs, rhs)
        struct Stmt {
            std::string lhs;
            std::string rhs;
            int idx{0};
        };
        std::vector<Stmt> parsed;
        for (size_t i = 0; i < stmts.size(); ++i) {
            const std::string s = trim(stmts[i]);
            if (s.empty()) continue;
            size_t eq = find_assign_eq(s);
            if (eq != std::string::npos) {
                parsed.push_back({trim(s.substr(0, eq)), trim(s.substr(eq + 1)), static_cast<int>(i)});
            } else {
                parsed.push_back({"out", s, static_cast<int>(i)});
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
            decompose_single_expression(g, parsed[0].rhs, is_fx, fx_in_idx, var_names);
            return g;
        }

        // Multi-statement SSA formula: each assignment becomes an architectural Module Tile!
        std::vector<std::string> sym_names;
        std::vector<int> sym_node_idx;
        if (fx_in_idx >= 0) {
            sym_names.push_back("x");  sym_node_idx.push_back(fx_in_idx);
            sym_names.push_back("l");  sym_node_idx.push_back(fx_in_idx);
            sym_names.push_back("r");  sym_node_idx.push_back(fx_in_idx);
            sym_names.push_back("mid"); sym_node_idx.push_back(fx_in_idx);
            sym_names.push_back("side"); sym_node_idx.push_back(fx_in_idx);
        }

        for (size_t i = 0; i < parsed.size(); ++i) {
            const auto &st = parsed[i];
            const bool is_last = (i + 1 == parsed.size()) || (to_lower(st.lhs) == "out");

            FlowModule mod{};
            mod.id = st.lhs;
            mod.expr_preview = compact_expr(st.rhs, 22);
            mod.source_stmt = st.idx;
            classify_expression(st.lhs, st.rhs, is_last, mod);

            // Detect upstream module references by identifier token scan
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

            // If this is a delay/comb feedback call, flag feedback arc cleanly
            const std::string rl = to_lower(st.rhs);
            if (rl.find("comb(") != std::string::npos || rl.find("apf(") != std::string::npos) {
                mod.has_feedback = true;
                g.has_global_feedback = true;
            }

            const int cur_idx = static_cast<int>(g.nodes.size());
            // Ensure final Bus connects to any dangling leaf branches so no tile floats orphaned!
            if (is_last && mod.inputs.empty() && cur_idx > 0) {
                mod.inputs.push_back(cur_idx - 1);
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

        return g;
    }

private:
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

    static std::vector<std::string> split_statements(const std::string &src) {
        std::vector<std::string> out;
        std::string cur;
        int depth = 0;
        for (char ch : src) {
            if (ch == '(') ++depth;
            else if (ch == ')') depth = std::max(0, depth - 1);
            if (depth == 0 && (ch == ';' || ch == '\n')) {
                if (!trim(cur).empty()) out.push_back(cur);
                cur.clear();
            } else {
                cur.push_back(ch);
            }
        }
        if (!trim(cur).empty()) out.push_back(cur);
        return out;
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
            if (has("ladder(") || has("moog(")) mod.title = "LADDER -> OUT";
            else if (has("adaa_fold") || has("fold(")) mod.title = "FOLD -> OUT";
            else if (has("adaa_tanh") || has("tanh(")) mod.title = "SAT -> OUT";
            else if (has("comb(") || has("delay(")) mod.title = "DELAY -> OUT";
            else mod.title = "OUT BUS";
            return;
        }
        if (has("ladder(") || has("moog(")) {
            mod.role = ModuleRole::Filter;
            mod.title = "24DB LADDER";
        } else if (has("peak(") || has("shelf_lo(") || has("shelf_hi(")) {
            mod.role = ModuleRole::Filter;
            mod.title = "PARAMETRIC EQ";
        } else if (has("lp(") || has("hp(") || has("bp(") || has("notch(")) {
            mod.role = ModuleRole::Filter;
            mod.title = has("hp(") ? "HP FILTER" : (has("bp(") ? "BP RESONATOR" : "SVF FILTER");
        } else if (has("comb(") || has("apf(") || has("delay(")) {
            mod.role = ModuleRole::TimeFx;
            mod.title = has("comb(") ? "COMB RESONATOR" : (has("apf(") ? "ALLPASS" : "DELAY LINE");
        } else if (has("adaa_fold") || has("fold(")) {
            mod.role = ModuleRole::Shaper;
            mod.title = "ADAA FOLDER";
        } else if (has("adaa_tanh") || has("tanh(") || has("clip(") || has("crush(") || has("slew(")) {
            mod.role = ModuleRole::Shaper;
            mod.title = has("crush(") ? "BIT CRUSHER" : (has("slew(") ? "SLEW LIMITER" : "ADAA SHAPER");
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
                                            const std::array<std::string, 6> &var_names) {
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
            if (prev_idx >= 0) m.inputs.push_back(prev_idx);
            m.source_stmt = 0;
            prev_idx = static_cast<int>(g.nodes.size());
            g.nodes.push_back(std::move(m));
        };

        if (has("ladder(") || has("moog(")) push_stage(ModuleRole::Filter, "24DB LADDER", false);
        else if (has("lp(") || has("hp(") || has("bp(") || has("peak(") || has("shelf_")) {
            push_stage(ModuleRole::Filter, has("peak(") || has("shelf_") ? "EQ STAGE" : "SVF FILTER", false);
        }
        if (has("adaa_fold") || has("fold(")) push_stage(ModuleRole::Shaper, "ADAA FOLDER", false);
        else if (has("adaa_tanh") || has("tanh(") || has("clip(") || has("crush(")) {
            push_stage(ModuleRole::Shaper, has("crush(") ? "BIT CRUSH" : "ADAA SHAPER", false);
        }
        if (has("comb(") || has("apf(") || has("delay(")) {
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
        if (prev_idx >= 0) out.inputs.push_back(prev_idx);
        out.source_stmt = 0;
        g.nodes.push_back(std::move(out));
    }

    static void merge_and_remove_node(SignalFlowGraph &g, int drop_idx) {
        if (drop_idx < 0 || static_cast<size_t>(drop_idx) >= g.nodes.size()) return;
        const auto dropped_inputs = g.nodes[static_cast<size_t>(drop_idx)].inputs;
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            if (static_cast<int>(i) == drop_idx) continue;
            auto &in = g.nodes[i].inputs;
            std::vector<int> next_in;
            for (int v : in) {
                if (v == drop_idx) {
                    for (int di : dropped_inputs) {
                        const int remapped = (di > drop_idx) ? (di - 1) : di;
                        if (std::find(next_in.begin(), next_in.end(), remapped) == next_in.end()) {
                            next_in.push_back(remapped);
                        }
                    }
                } else {
                    const int remapped = (v > drop_idx) ? (v - 1) : v;
                    if (std::find(next_in.begin(), next_in.end(), remapped) == next_in.end()) {
                        next_in.push_back(remapped);
                    }
                }
            }
            in = std::move(next_in);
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
