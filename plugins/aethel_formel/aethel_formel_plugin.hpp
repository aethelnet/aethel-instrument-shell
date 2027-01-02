#pragma once

#include "aethel_formel_dsp.hpp"
#include "plugins/aethel_cad_ui/aethel_cad_modules.hpp"
#include "plugins/aethel_cad_ui/aethel_cad_widgets.hpp"
#include "plugins/aethel_cad_ui/aethel_gui_host.hpp"
#include "audio_core/platform/platform_detect.hpp"

#include <clap/clap.h>
#ifdef AETHEL_HAS_CLAP_WRAPPER
#include <clapwrapper/vst3.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#ifndef AETHEL_FORMEL_IS_FX
#define AETHEL_FORMEL_IS_FX 0
#endif

namespace aethel_formel_plug {

using namespace aethel_formel;
using namespace aethel_ui;
using namespace aethel_ui::widgets;
using namespace aethel_ui::modules;

static constexpr bool kIsFx = (AETHEL_FORMEL_IS_FX != 0);

static const char *s_formel_features[] = {
#if AETHEL_FORMEL_IS_FX
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_DISTORTION,
    CLAP_PLUGIN_FEATURE_FILTER,
    CLAP_PLUGIN_FEATURE_STEREO,
#else
    CLAP_PLUGIN_FEATURE_INSTRUMENT,
    CLAP_PLUGIN_FEATURE_SYNTHESIZER,
    CLAP_PLUGIN_FEATURE_STEREO,
#endif
    nullptr
};

static const clap_plugin_descriptor_t s_formel_desc = {
    CLAP_VERSION_INIT,
#if AETHEL_FORMEL_IS_FX
    "org.aethel.audio.formel.fx",
    "Aethel FORMEL FX",
#else
    "org.aethel.audio.formel",
    "Aethel FORMEL",
#endif
    "Aethel Audio",
    "https://audio.aethelburg.network",
    "https://github.com/aethelnet/aethel-instrument-shell",
    "https://aethelnet.gumroad.com/",
    "2.0.0",
#if AETHEL_FORMEL_IS_FX
    "Real-Time Mathematical DSP Effect — Type or paste equations, auto-mapped to 6 calibrated sliders with ADAA & 8x Polyphase Anti-Aliasing.",
#else
    "Real-Time Mathematical DSP Synthesizer — 8-Voice Polyphonic Formula Engine with auto-mapped sliders, PolyBLEP, ADAA & 8x Polyphase Anti-Aliasing.",
#endif
    s_formel_features
};

struct AethelFormelPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};

    std::atomic<float> p_var[6]{};
    std::atomic<float> p_aux1{static_cast<float>(kIsFx ? kFxParamRanges[pid_AUX1].def_v : kSynthParamRanges[pid_AUX1].def_v)};
    std::atomic<float> p_aux2{static_cast<float>(kIsFx ? kFxParamRanges[pid_AUX2].def_v : kSynthParamRanges[pid_AUX2].def_v)};
    std::atomic<float> p_out{0.0f};
    std::atomic<int32_t> p_os_mode{2}; // default 4X POLY
    std::atomic<bool> state_dirty{false};
    std::atomic<bool> test_chord_req{false};
    std::atomic<bool> panic_req{false};

    float mod[9]{};
    float sm_var[6]{0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    float sm_aux1{0.0f}, sm_aux2{0.5f}, sm_out{0.0f};
    float sm_coeff{0.0014f};

    FormulaProgramStore store;
    AethelFormelDsp dsp{kIsFx};
    aethel_dsp::StereoDspShell fx_shell;
    FormelTelemetry telemetry;
    FftSpectrumWidget<1024> fft_widget;

    aethel_dsp::ShellParams shell_params;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    // UI-thread Formula Editor & Preset Library state
    std::vector<FormelEntry> library;
    std::vector<FormelEntry> fx_library;
    std::string editor_text;
    size_t cursor_pos{0};
    bool editor_focused{false};
    bool last_compile_ok{true};
    std::string last_compile_status;
    std::string active_name;
    std::string active_notes;
    std::string toast_msg;
    float toast_sec{0.0f};
    int user_save_counter{1};

    // Zero-restart Live Pair-Programming File Watcher (~/.config/aethel-audio/formulas/live*.aethel)
    bool live_watch{true};
    float live_poll_accum{0.0f};
    std::filesystem::file_time_type last_live_shared_mtime{};
    std::filesystem::file_time_type last_live_role_mtime{};
    bool has_live_shared_mtime{false};
    bool has_live_role_mtime{false};

    // Cached layout rects inside stage for crisp hit-testing
    Rect r_editor_box{};
    Rect r_btn_paste{};
    Rect r_btn_copy{};
    Rect r_btn_apply{};
    Rect r_btn_clr{};
    Rect r_btn_save{};
    Rect r_btn_scan{};
    Rect r_btn_live{};

    // Modular CAD Baukasten v3: Signal-Flow Topology Rack & 2D XY Vector Morph Pad
    enum class StageView : uint8_t { Flow = 0, Scope = 1, XyPad = 2 };
    StageView stage_view{StageView::Flow};
    SignalFlowGraph flow_graph;
    std::string flow_source_text;
    std::vector<int> bypassed_stmts;
    uint32_t flow_gen{0};
    int flow_sel_idx{-1};
    int flow_hover_idx{-1};
    float stage_hover_x{-100.0f};
    float stage_hover_y{-100.0f};
    ModularXyPadWidget xy_pad;
    Rect r_tab_flow{};
    Rect r_tab_scope{};
    Rect r_tab_xy{};
    Rect r_btn_flow_left{};
    Rect r_btn_flow_right{};
    Rect r_btn_flow_swap{};
    Rect r_btn_flow_add{};
    Rect r_btn_flow_byp{};
    Rect r_btn_flow_rm{};
    AethelCadUi *ui_raw{nullptr};

    void sync_bypass_flags() {
        for (auto &nd : flow_graph.nodes) {
            nd.bypassed = (nd.source_stmt >= 0 &&
                           std::find(bypassed_stmts.begin(), bypassed_stmts.end(), nd.source_stmt) != bypassed_stmts.end());
        }
    }

    bool toggle_stage_bypass(int tile_idx) {
        if (tile_idx < 0 || static_cast<size_t>(tile_idx) >= flow_graph.nodes.size()) return false;
        const auto &nd = flow_graph.nodes[static_cast<size_t>(tile_idx)];
        if (!nd.bypassable || nd.source_stmt < 0) return false;

        const int stmt_i = nd.source_stmt;
        auto it = std::find(bypassed_stmts.begin(), bypassed_stmts.end(), stmt_i);
        bool now_byp = false;
        if (it != bypassed_stmts.end()) {
            bypassed_stmts.erase(it);
            now_byp = false;
        } else {
            bypassed_stmts.push_back(stmt_i);
            now_byp = true;
        }
        sync_bypass_flags();

        const auto &prog = store.active();
        std::array<std::string, 6> vnames{};
        for (int i = 0; i < 6; ++i) {
            if (prog.vars[i].active) vnames[static_cast<size_t>(i)] = prog.vars[i].name;
        }
        const std::string eff = FormulaTopologyExtractor::build_bypassed_formula(
            editor_text, flow_graph, bypassed_stmts, vnames);
        const CompiledFormula cf = store.publish(eff);
        if (!cf.valid) {
            // Roll back gracefully if an edge-case expression couldn't be bypassed cleanly
            if (now_byp) {
                bypassed_stmts.erase(std::remove(bypassed_stmts.begin(), bypassed_stmts.end(), stmt_i),
                                     bypassed_stmts.end());
            } else {
                bypassed_stmts.push_back(stmt_i);
            }
            sync_bypass_flags();
            set_toast("CANNOT BYPASS THIS STAGE");
            return false;
        }
        flow_gen = store.generation();
        scope_gen = 0; // Update transfer/waveform preview live!
        char msg[112]{};
        if (now_byp) {
            std::snprintf(msg, sizeof(msg), "BYPASSED: %s (%s -> %s)",
                          nd.title.c_str(), nd.id.c_str(), nd.bypass_fallback.c_str());
        } else {
            std::snprintf(msg, sizeof(msg), "ENGAGED: %s", nd.title.c_str());
        }
        set_toast(msg, 1.8f);
        return true;
    }

    // 1-Click Live Modular Component Swapper (cycles OSC / FLT / NL / DLY in-place, keeps knobs & selection!)
    bool swap_stage_component(int tile_idx) {
        if (tile_idx < 0 || static_cast<size_t>(tile_idx) >= flow_graph.nodes.size()) return false;
        const auto nd = flow_graph.nodes[static_cast<size_t>(tile_idx)];
        if (!nd.swappable) return false;

        const auto &prog = store.active();
        std::array<std::string, 6> vnames{};
        for (int i = 0; i < 6; ++i) {
            if (prog.vars[i].active) vnames[static_cast<size_t>(i)] = prog.vars[i].name;
        }

        std::string next_formula;
        std::string swap_label;
        if (!FormulaTopologyExtractor::cycle_stage_component(editor_text, nd, vnames, next_formula, swap_label)) {
            set_toast("NO SWAP VARIANT FOR THIS STAGE");
            return false;
        }

        const int prev_sel = tile_idx;
        editor_text = next_formula;
        cursor_pos = editor_text.size();
        if (compile_and_apply(editor_text, false, false)) {
            sync_topology_graph();
            if (prev_sel >= 0 && static_cast<size_t>(prev_sel) < flow_graph.nodes.size()) {
                flow_sel_idx = prev_sel;
            }
            char msg[112]{};
            std::snprintf(msg, sizeof(msg), "SWAPPED -> %s  (CLICK <> OR DBL-CLICK AGAIN)", swap_label.c_str());
            set_toast(msg, 2.0f);
            return true;
        }
        set_toast("SWAP FAILED COMPILE AUDIT");
        return false;
    }

    const std::vector<FormelEntry> &splice_fx_library() const noexcept {
        return kIsFx ? library : fx_library;
    }

    static void split_entry_cat_title(const std::string &full_name, std::string &out_cat, std::string &out_title) {
        const auto pos = full_name.find(" / ");
        if (pos == std::string::npos) {
            out_cat = "CORE";
            out_title = full_name;
            return;
        }
        std::string cat = full_name.substr(0, pos);
        if (cat.size() > 3 && std::isdigit(static_cast<unsigned char>(cat[0])) &&
            std::isdigit(static_cast<unsigned char>(cat[1])) && cat[2] == ' ') {
            cat = cat.substr(3);
        }
        out_cat = cat.empty() ? "CORE" : cat;
        out_title = full_name.substr(pos + 3);
    }

    // Compile & hot-swap formula while preserving existing user knob positions for kept variable names
    // and calibrating any brand-new spliced dials cleanly to their defaults (ZERO sweep!).
    bool compile_and_apply_preserving_knobs(const std::string &src) {
        std::vector<std::pair<std::string, float>> prev_vals;
        {
            const auto &old_prog = store.active();
            for (int i = 0; i < 6; ++i) {
                if (old_prog.vars[i].active) {
                    std::string nl = old_prog.vars[i].name;
                    for (char &ch : nl) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    prev_vals.push_back({std::move(nl), p_var[i].load(std::memory_order_relaxed)});
                }
            }
        }
        if (!compile_and_apply(src, false, false)) return false;
        const auto &new_prog = store.active();
        for (int i = 0; i < 6; ++i) {
            float target_nv = 0.5f;
            if (new_prog.vars[i].active) {
                std::string nl = new_prog.vars[i].name;
                for (char &ch : nl) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                bool kept = false;
                for (const auto &pv : prev_vals) {
                    if (pv.first == nl) { target_nv = pv.second; kept = true; break; }
                }
                if (!kept) {
                    target_nv = static_cast<float>(new_prog.vars[i].unmap(new_prog.vars[i].def_v));
                }
            }
            p_var[i].store(target_nv, std::memory_order_relaxed);
            ui_queue.push({UiParamEvent::Begin, static_cast<uint32_t>(i), target_nv});
            ui_queue.push({UiParamEvent::Change, static_cast<uint32_t>(i), target_nv});
            ui_queue.push({UiParamEvent::End, static_cast<uint32_t>(i), target_nv});
        }
        state_dirty.store(true, std::memory_order_release);
        if (host && host_params && host_params->rescan) {
            host_params->rescan(host, CLAP_PARAM_RESCAN_INFO | CLAP_PARAM_RESCAN_TEXT | CLAP_PARAM_RESCAN_VALUES);
        }
        return true;
    }

    // Unified Contextual [SWAP V] Dropdown: reuses AethelCadUi Category-Tab Picker!
    bool open_stage_swap_picker(int tile_idx) {
        if (!ui_raw || tile_idx < 0 || static_cast<size_t>(tile_idx) >= flow_graph.nodes.size()) return false;
        const auto nd = flow_graph.nodes[static_cast<size_t>(tile_idx)];
        if (nd.source_stmt < 0 || nd.bypassed) return false;

        std::vector<PickerItem> items;
        if (nd.swappable) {
            for (const auto &qo : FormulaTopologyExtractor::quick_swap_options_for_role(nd.role)) {
                items.push_back({"QUICK", qo.label, "1:1 SWAP", std::string("Q:") + qo.key});
            }
        }

        const bool as_synth_core = (!kIsFx && nd.role == ModuleRole::Source);
        const auto &src_lib = as_synth_core ? library : splice_fx_library();
        for (const auto &e : src_lib) {
            std::string test_flat;
            if (!FormulaTopologyExtractor::flatten_library_expr(e.formula, "x", as_synth_core, test_flat)) continue;
            std::string cat, title;
            split_entry_cat_title(e.name, cat, title);
            items.push_back({cat, title, as_synth_core ? "SYNTH CORE" : "SPLICE FX", std::string("F:") + e.formula});
        }
        if (items.empty()) {
            set_toast("NO COMPATIBLE SWAP MODULES FOUND");
            return false;
        }

        const std::string init_cat = nd.swappable ? "QUICK" : items.front().category;
        const std::string hdr = std::string("SWAP STAGE '") + nd.title + "'  /  PICK MODULE OR FORMULA";
        ui_raw->open_picker_menu(
            hdr, std::move(items), init_cat,
            [this, tile_idx, nd, as_synth_core](int, const PickerItem &picked) {
                const auto &prog = store.active();
                std::array<std::string, 6> vnames{};
                for (int i = 0; i < 6; ++i) {
                    if (prog.vars[i].active) vnames[static_cast<size_t>(i)] = prog.vars[i].name;
                }
                std::string next_formula;
                std::string err;
                bool ok = false;
                if (picked.payload.rfind("Q:", 0) == 0) {
                    ok = FormulaTopologyExtractor::replace_stage_with_quick(
                        editor_text, nd, picked.payload.substr(2), vnames, next_formula);
                    if (!ok) err = "CANNOT APPLY QUICK SWAP HERE";
                } else if (picked.payload.rfind("F:", 0) == 0) {
                    ok = FormulaTopologyExtractor::splice_formula_into_stage(
                        editor_text, flow_graph, nd, picked.payload.substr(2),
                        false, as_synth_core, vnames, next_formula, err);
                }
                if (!ok) {
                    set_toast(err.empty() ? "SWAP REJECTED" : err.c_str(), 2.4f);
                    return;
                }
                if (!FormulaCompiler::compile(next_formula).valid) {
                    set_toast("SPLICED FORMULA FAILED AUDIT / KEPT PREV", 2.4f);
                    return;
                }
                editor_text = next_formula;
                cursor_pos = editor_text.size();
                if (compile_and_apply_preserving_knobs(editor_text)) {
                    sync_topology_graph();
                    if (tile_idx >= 0 && static_cast<size_t>(tile_idx) < flow_graph.nodes.size()) {
                        flow_sel_idx = tile_idx;
                    }
                    char msg[112]{};
                    std::snprintf(msg, sizeof(msg), "SWAPPED -> %s", picked.label.c_str());
                    set_toast(msg, 2.0f);
                }
            },
            r_btn_flow_swap);
        return true;
    }

    // Unified Contextual [+ ADD] Dropdown: inserts 1 flat FX stage right after selected tile (max 7 stages!)
    bool open_stage_add_picker(int tile_idx) {
        if (!ui_raw || tile_idx < 0 || static_cast<size_t>(tile_idx) >= flow_graph.nodes.size()) return false;
        const auto nd = flow_graph.nodes[static_cast<size_t>(tile_idx)];
        if (nd.bypassed) return false;

        std::vector<PickerItem> items = {
            {"QUICK", "ADAA TUBE SATURATOR",    "INSERT FX", "adaa_tanh(x*drive[0.5..8=2.4])"},
            {"QUICK", "JILES-ATHERTON TAPE",    "INSERT FX", "hyst(x, drive[0.5..7=2.8], sat[0.1..0.95=0.72], 0.48)"},
            {"QUICK", "BUCHLA WAVEFOLDER",      "INSERT FX", "adaa_fold(x*fold[1..7=2.4])"},
            {"QUICK", "24DB MOOG LADDER",       "INSERT FX", "ladder(x, fc[100..12000=1800], res[0.2..3.4=1.3])"},
            {"QUICK", "18DB TB-303 DIODE",      "INSERT FX", "diode(x, fc[100..12000=1200], res[0.1..0.92=0.68])"},
            {"QUICK", "KORG35 MS-20 SALLEN",    "INSERT FX", "sallen_key(x, fc[100..12000=1400], res[0.1..1.90=1.35])"},
            {"QUICK", "JAES DB STEREO COMP",    "INSERT FX", "x*comp_gr(x, thr[-36..-2=-18], rat[1.5..12=4], 5, 80, 4)"},
            {"QUICK", "4X4 HADAMARD FDN HALL",  "INSERT FX", "mix(x, fdn4(x, 1.15, rt60[0.4..8=2.6], 4800, 0.55), wet[0..1=0.35])"},
            {"QUICK", "EVENTIDE MICRO-PITCH",   "INSERT FX", "mix(x, pitch(x, semi[-12..12=0.14], 34), wet[0..1=0.45])"},
            {"QUICK", "SVF BANDPASS RESONATOR", "INSERT FX", "bp(x, fc[160..9000=1400], q[0.6..8=2.2])"},
            {"QUICK", "SVF HIGHPASS CLEANER",   "INSERT FX", "hp(x, hpf[30..2400=140], 0.7)"},
            {"QUICK", "COMB RESONATOR (FB)",    "INSERT FX", "comb(x, ms[6..160=36], fb[0.1..0.85=0.62], 4800)"},
            {"QUICK", "LOFI BIT CRUSHER",       "INSERT FX", "crush(x, rate[600..18000=4800])"}
        };

        for (const auto &e : splice_fx_library()) {
            std::string test_flat;
            if (!FormulaTopologyExtractor::flatten_library_expr(e.formula, "x", false, test_flat)) continue;
            std::string cat, title;
            split_entry_cat_title(e.name, cat, title);
            items.push_back({cat, title, "FLAT STAGE", e.formula});
        }

        const std::string hdr = std::string("INSERT FX AFTER '") + nd.title + "'  /  MAX 7 STAGES";
        ui_raw->open_picker_menu(
            hdr, std::move(items), "QUICK",
            [this, tile_idx, nd](int, const PickerItem &picked) {
                const auto &prog = store.active();
                std::array<std::string, 6> vnames{};
                for (int i = 0; i < 6; ++i) {
                    if (prog.vars[i].active) vnames[static_cast<size_t>(i)] = prog.vars[i].name;
                }
                std::string next_formula;
                std::string err;
                if (!FormulaTopologyExtractor::splice_formula_into_stage(
                        editor_text, flow_graph, nd, picked.payload,
                        true, false, vnames, next_formula, err)) {
                    set_toast(err.empty() ? "CANNOT INSERT HERE" : err.c_str(), 2.6f);
                    return;
                }
                if (!FormulaCompiler::compile(next_formula).valid) {
                    set_toast("INSERTED STAGE FAILED AUDIT / KEPT PREV", 2.4f);
                    return;
                }
                editor_text = next_formula;
                cursor_pos = editor_text.size();
                if (compile_and_apply_preserving_knobs(editor_text)) {
                    sync_topology_graph();
                    const int next_sel = std::min(tile_idx + 1, static_cast<int>(flow_graph.nodes.size()) - 1);
                    if (next_sel >= 0) flow_sel_idx = next_sel;
                    char msg[112]{};
                    std::snprintf(msg, sizeof(msg), "INSERTED -> %s  (%zu STAGES)",
                                  picked.label.c_str(), flow_graph.nodes.size());
                    set_toast(msg, 2.2f);
                }
            },
            r_btn_flow_add);
        return true;
    }

    // 3-State Spatial Slide ([<] / [>]): A -> B  <-->  A || B (true parallel!)  <-->  B -> A!
    bool reorder_stage(int tile_idx, int delta) {
        if (tile_idx < 0 || static_cast<size_t>(tile_idx) >= flow_graph.nodes.size()) return false;
        const auto nd = flow_graph.nodes[static_cast<size_t>(tile_idx)];
        std::string next_formula, err, mode_lbl;
        int new_stmt = nd.source_stmt;
        if (!FormulaTopologyExtractor::move_stage(editor_text, flow_graph, nd, delta,
                                                  next_formula, err, &new_stmt, &mode_lbl)) {
            set_toast(err.empty() ? "CANNOT REORDER STAGE" : err.c_str(), 1.8f);
            return false;
        }
        if (!FormulaCompiler::compile(next_formula).valid) {
            set_toast("REORDER FAILED COMPILE AUDIT / KEPT PREV", 2.0f);
            return false;
        }
        editor_text = next_formula;
        cursor_pos = editor_text.size();
        if (compile_and_apply_preserving_knobs(editor_text)) {
            sync_topology_graph();
            int next_sel = std::clamp(tile_idx, 0, static_cast<int>(flow_graph.nodes.size()) - 1);
            for (size_t i = 0; i < flow_graph.nodes.size(); ++i) {
                if (flow_graph.nodes[i].source_stmt == new_stmt) { next_sel = static_cast<int>(i); break; }
            }
            flow_sel_idx = next_sel;
            set_toast(mode_lbl.empty() ? "REORDERED" : mode_lbl.c_str(), 1.9f);
            return true;
        }
        return false;
    }

    // Safe Clean Stage Removal ([RM]): deletes processing stage & splices predecessor cleanly downstream!
    bool remove_selected_stage(int tile_idx) {
        if (tile_idx < 0 || static_cast<size_t>(tile_idx) >= flow_graph.nodes.size()) return false;
        const auto nd = flow_graph.nodes[static_cast<size_t>(tile_idx)];
        std::string next_formula, err;
        if (!FormulaTopologyExtractor::remove_stage(editor_text, flow_graph, nd, next_formula, err)) {
            set_toast(err.empty() ? "CANNOT REMOVE STAGE" : err.c_str(), 1.8f);
            return false;
        }
        if (!FormulaCompiler::compile(next_formula).valid) {
            set_toast("REMOVE FAILED COMPILE AUDIT / KEPT PREV", 2.0f);
            return false;
        }
        editor_text = next_formula;
        cursor_pos = editor_text.size();
        if (compile_and_apply_preserving_knobs(editor_text)) {
            sync_topology_graph();
            const int n_nodes = static_cast<int>(flow_graph.nodes.size());
            flow_sel_idx = (n_nodes > 0) ? std::clamp(tile_idx - 1, 0, n_nodes - 1) : -1;
            char msg[112]{};
            std::snprintf(msg, sizeof(msg), "REMOVED STAGE: %s  (%d STAGES)", nd.title.c_str(), n_nodes);
            set_toast(msg, 2.0f);
            return true;
        }
        return false;
    }

    void sync_topology_graph() {
        const uint32_t gen = store.generation();
        if (flow_gen == gen && flow_source_text == editor_text && !flow_graph.empty()) {
            sync_bypass_flags();
            return;
        }
        flow_gen = gen;
        const bool source_changed = (flow_source_text != editor_text) || flow_graph.empty();
        if (!source_changed) {
            sync_bypass_flags();
            return;
        }
        flow_source_text = editor_text;
        const auto &prog = store.active();
        std::array<std::string, 6> vnames{};
        std::vector<int> active_vars;
        for (int i = 0; i < 6; ++i) {
            if (prog.vars[i].active) {
                vnames[static_cast<size_t>(i)] = prog.vars[i].name;
                active_vars.push_back(i);
            }
        }
        flow_graph = FormulaTopologyExtractor::extract(editor_text, kIsFx, vnames);
        sync_bypass_flags();
        flow_sel_idx = -1;
        flow_hover_idx = -1;
        xy_pad.clear_trail();
        // Auto-pair most expressive X/Y axes (e.g. cutoff/freq x res/q, or first two active vars)
        if (active_vars.size() >= 2) {
            xy_pad.param_x = active_vars[0];
            xy_pad.param_y = active_vars[1];
            auto find_var = [&](const char *sub) -> int {
                for (int vi : active_vars) {
                    std::string low = vnames[static_cast<size_t>(vi)];
                    for (char &ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (low.find(sub) != std::string::npos) return vi;
                }
                return -1;
            };
            const int vx = find_var("cut") >= 0 ? find_var("cut") : (find_var("fc") >= 0 ? find_var("fc") : find_var("drive"));
            const int vy = find_var("res") >= 0 ? find_var("res") : (find_var("q") >= 0 ? find_var("q") : find_var("fb"));
            if (vx >= 0 && vy >= 0 && vx != vy) {
                xy_pad.param_x = vx;
                xy_pad.param_y = vy;
            }
        } else if (active_vars.size() == 1) {
            xy_pad.param_x = active_vars[0];
            xy_pad.param_y = static_cast<int>(pid_AUX2);
        } else {
            xy_pad.param_x = static_cast<int>(pid_AUX1);
            xy_pad.param_y = static_cast<int>(pid_AUX2);
        }
    }

    int cycle_xy_param(int current, int other) const {
        const auto &prog = store.active();
        std::vector<int> pool;
        for (int i = 0; i < 6; ++i) {
            if (prog.vars[i].active) pool.push_back(i);
        }
        pool.push_back(static_cast<int>(pid_AUX1));
        pool.push_back(static_cast<int>(pid_AUX2));
        if (pool.empty()) return current;
        size_t pos = 0;
        for (size_t i = 0; i < pool.size(); ++i) {
            if (pool[i] == current) { pos = i; break; }
        }
        for (size_t step = 1; step <= pool.size(); ++step) {
            const int cand = pool[(pos + step) % pool.size()];
            if (cand != other || pool.size() == 1) return cand;
        }
        return current;
    }

    const char *short_param_name(int pid) const {
        if (pid >= 0 && pid < 6) {
            const auto &prog = store.active();
            if (prog.vars[pid].active) return prog.vars[pid].name;
            return "VAR";
        }
        if (pid == static_cast<int>(pid_AUX1)) return kIsFx ? "DRIVE" : "ATTACK";
        if (pid == static_cast<int>(pid_AUX2)) return kIsFx ? "MIX" : "DECAY";
        return "OUT";
    }

    double param_min(int pid) const {
        if (pid >= 0 && pid < static_cast<int>(kParamCount)) {
            return (kIsFx ? kFxParamRanges[pid] : kSynthParamRanges[pid]).min_v;
        }
        return 0.0;
    }
    double param_max(int pid) const {
        if (pid >= 0 && pid < static_cast<int>(kParamCount)) {
            return (kIsFx ? kFxParamRanges[pid] : kSynthParamRanges[pid]).max_v;
        }
        return 1.0;
    }
    double param_def(int pid) const {
        if (pid >= 0 && pid < 6) {
            const auto &prog = store.active();
            if (prog.vars[pid].active) return prog.vars[pid].unmap(prog.vars[pid].def_v);
            return 0.5;
        }
        if (pid >= 0 && pid < static_cast<int>(kParamCount)) {
            return (kIsFx ? kFxParamRanges[pid] : kSynthParamRanges[pid]).def_v;
        }
        return 0.5;
    }

    // Cached static scope curve
    float scope_curve[128]{};
    uint32_t scope_gen{0};
    float scope_param_hash{0.0f};

    AethelFormelPlug() {
        plugin.plugin_data = this;
        for (int i = 0; i < 6; ++i) p_var[i].store(0.5f, std::memory_order_relaxed);
        reload_library();
        init_live_watch_mtimes();
        if (!library.empty()) {
            load_formula_entry(library[0], true);
        }
    }

    static std::filesystem::path formulas_dir() {
        return aethel_ui::PresetStore::base_config_dir() / "formulas";
    }

    void init_live_watch_mtimes() {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path p_shared = formulas_dir() / "live.aethel";
        const fs::path p_role   = formulas_dir() / (kIsFx ? "live_fx.aethel" : "live_synth.aethel");
        if (fs::exists(p_shared, ec)) { last_live_shared_mtime = fs::last_write_time(p_shared, ec); has_live_shared_mtime = !ec; }
        if (fs::exists(p_role, ec))   { last_live_role_mtime   = fs::last_write_time(p_role, ec);   has_live_role_mtime = !ec; }
    }

    void poll_live_watch(float dt_sec) {
        if (!live_watch) return;
        live_poll_accum += dt_sec;
        if (live_poll_accum < 0.22f) return;
        live_poll_accum = 0.0f;

        namespace fs = std::filesystem;
        std::error_code ec;
        auto check_file = [&](const fs::path &fp, fs::file_time_type &last_mt, bool &has_mt) -> bool {
            if (!fs::exists(fp, ec)) return false;
            const auto mt = fs::last_write_time(fp, ec);
            if (ec) return false;
            if (!has_mt || mt != last_mt) {
                last_mt = mt;
                has_mt = true;
                FormelEntry entry{};
                if (load_single_formula_file(fp, kIsFx, entry)) {
                    apply_live_entry(entry);
                    return true;
                }
            }
            return false;
        };
        if (!check_file(formulas_dir() / (kIsFx ? "live_fx.aethel" : "live_synth.aethel"),
                        last_live_role_mtime, has_live_role_mtime)) {
            check_file(formulas_dir() / "live.aethel", last_live_shared_mtime, has_live_shared_mtime);
        }
    }

    void apply_live_entry(const FormelEntry &e) {
        editor_text = e.formula;
        cursor_pos = editor_text.size();
        active_name = e.name;
        active_notes = e.notes;
        const bool ok = compile_and_apply(editor_text, true, true);
        auto push_aux = [&](uint32_t id, double val) {
            store_param_val(id, val);
            ui_queue.push({UiParamEvent::Begin, id, val});
            ui_queue.push({UiParamEvent::Change, id, val});
            ui_queue.push({UiParamEvent::End, id, val});
        };
        push_aux(pid_AUX1, e.aux1);
        push_aux(pid_AUX2, e.aux2);
        push_aux(pid_OUT, e.out_db);
        push_aux(pid_OS_MODE, e.os_mode);
        state_dirty.store(true, std::memory_order_release);
        if (host && host_params && host_params->rescan) {
            host_params->rescan(host, CLAP_PARAM_RESCAN_INFO | CLAP_PARAM_RESCAN_VALUES);
        }
        if (ok) {
            char msg[96]{};
            std::snprintf(msg, sizeof(msg), "LIVE HOT-SWAP: %s", e.name.c_str());
            set_toast(msg, 2.2f);
        } else {
            set_toast("LIVE COMPILE ERROR (KEPT PREV)", 2.5f);
        }
    }

    std::vector<FactoryPreset> build_preset_list() const {
        std::vector<FactoryPreset> out;
        out.reserve(library.size());
        for (const auto &entry : library) {
            CompiledFormula cf = FormulaCompiler::compile(entry.formula);
            std::vector<double> vals(kParamCount, 0.5);
            for (int i = 0; i < 6; ++i) {
                vals[static_cast<size_t>(i)] = cf.vars[static_cast<size_t>(i)].active
                    ? cf.vars[static_cast<size_t>(i)].unmap(cf.vars[static_cast<size_t>(i)].def_v)
                    : 0.5;
            }
            vals[pid_AUX1]    = entry.aux1;
            vals[pid_AUX2]    = entry.aux2;
            vals[pid_OUT]     = entry.out_db;
            vals[pid_OS_MODE] = static_cast<double>(entry.os_mode);
            out.push_back({entry.name, std::move(vals)});
        }
        return out;
    }

    void refresh_ui_presets() {
        reload_library();
        if (gui && gui->ui()) {
            gui->ui()->set_factory_presets(build_preset_list());
        }
    }

    void reload_library() {
        auto merge_unique = [](std::vector<FormelEntry> &dst, std::vector<FormelEntry> &&src) {
            for (auto &e : src) {
                bool exists = false;
                for (const auto &cur : dst) {
                    if (cur.name == e.name) { exists = true; break; }
                }
                if (!exists) dst.push_back(std::move(e));
            }
        };
        library = build_factory_formulas(kIsFx);
        merge_unique(library, load_disk_formula_packs(kIsFx));
        if (!kIsFx) {
            fx_library = build_factory_formulas(true);
            merge_unique(fx_library, load_disk_formula_packs(true));
        }
    }

    void update_smooth_coeff() noexcept {
        const float sr = static_cast<float>(sample_rate > 1.0 ? sample_rate : 48000.0);
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.012f * sr));
    }

    void snap_smoothed() noexcept {
        for (int i = 0; i < 6; ++i) sm_var[i] = p_var[i].load(std::memory_order_relaxed);
        sm_aux1 = p_aux1.load(std::memory_order_relaxed);
        sm_aux2 = p_aux2.load(std::memory_order_relaxed);
        sm_out  = p_out.load(std::memory_order_relaxed);
    }

    double get_param_val(uint32_t id) const noexcept {
        if (id < 6) return p_var[id].load(std::memory_order_relaxed);
        switch (id) {
            case pid_AUX1:    return p_aux1.load(std::memory_order_relaxed);
            case pid_AUX2:    return p_aux2.load(std::memory_order_relaxed);
            case pid_OUT:     return p_out.load(std::memory_order_relaxed);
            case pid_OS_MODE: return static_cast<double>(p_os_mode.load(std::memory_order_relaxed));
            default: return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float v = clamp_param(id, val, kIsFx);
        if (id < 6) { p_var[id].store(v, std::memory_order_relaxed); return; }
        switch (id) {
            case pid_AUX1:    p_aux1.store(v, std::memory_order_relaxed); break;
            case pid_AUX2:    p_aux2.store(v, std::memory_order_relaxed); break;
            case pid_OUT:     p_out.store(v, std::memory_order_relaxed); break;
            case pid_OS_MODE: p_os_mode.store(static_cast<int32_t>(std::round(v)), std::memory_order_relaxed); break;
            default: break;
        }
    }

    // Compile editor_text; if valid, hot-swap into audio engine & optionally snap newly bound defaults
    bool compile_and_apply(const std::string &src, bool snap_var_defaults, bool notify_host = false) {
        bypassed_stmts.clear();
        flow_source_text.clear();
        const CompiledFormula cf = store.publish(src);
        last_compile_ok = cf.valid;
        if (cf.valid) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "OK  /  %d OPS  /  %d VARS  /  %d STATE",
                          cf.num_ops, cf.num_vars, cf.num_state_slots + cf.num_delay_slots);
            last_compile_status = buf;
            if (snap_var_defaults) {
                for (int i = 0; i < 6; ++i) {
                    const double nv = cf.vars[static_cast<size_t>(i)].active
                        ? cf.vars[static_cast<size_t>(i)].unmap(cf.vars[static_cast<size_t>(i)].def_v)
                        : 0.5;
                    p_var[i].store(static_cast<float>(nv), std::memory_order_relaxed);
                    if (notify_host) {
                        ui_queue.push({UiParamEvent::Begin, static_cast<uint32_t>(i), nv});
                        ui_queue.push({UiParamEvent::Change, static_cast<uint32_t>(i), nv});
                        ui_queue.push({UiParamEvent::End, static_cast<uint32_t>(i), nv});
                    }
                }
            }
            scope_gen = 0; // force curve refresh
            if (snap_var_defaults) state_dirty.store(true, std::memory_order_release);
            // Notify DAW host (Renoise/Bitwig/Reaper) so P1..P6 automation & LFO labels rename live!
            if (host && host_params && host_params->rescan) {
                host_params->rescan(host, CLAP_PARAM_RESCAN_INFO | CLAP_PARAM_RESCAN_TEXT |
                                          (snap_var_defaults ? CLAP_PARAM_RESCAN_VALUES : 0u));
            }
            return true;
        }
        last_compile_status = std::string("ERR / ") + cf.error_msg;
        return false;
    }

    void load_formula_entry(const FormelEntry &e, bool snap_all) {
        editor_text = e.formula;
        cursor_pos = editor_text.size();
        active_name = e.name;
        active_notes = e.notes;
        compile_and_apply(editor_text, snap_all, !snap_all);
        if (snap_all) {
            store_param_val(pid_AUX1, e.aux1);
            store_param_val(pid_AUX2, e.aux2);
            store_param_val(pid_OUT, e.out_db);
            store_param_val(pid_OS_MODE, e.os_mode);
            snap_smoothed();
        }
        state_dirty.store(true, std::memory_order_release); // Snap smoothers inside 18ms xfade -> ZERO preset sweep!
    }

    void set_toast(const char *msg, float dur = 1.6f) {
        toast_msg = msg ? msg : "";
        toast_sec = dur;
    }
};

// ============================================================================
// CLAP Parameters
// ============================================================================

inline uint32_t fm_param_count(const clap_plugin_t *) { return kParamCount; }

inline bool fm_param_get_info(const clap_plugin_t *plugin, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    const auto &r = kIsFx ? kFxParamRanges[idx] : kSynthParamRanges[idx];
    info->id = idx;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
    info->min_value = r.min_v;
    info->max_value = r.max_v;
    info->default_value = r.def_v;

    if (idx < 6) {
        const char *vname = nullptr;
        if (plugin && plugin->plugin_data) {
            const auto &prog = static_cast<AethelFormelPlug *>(plugin->plugin_data)->store.active();
            if (prog.vars[idx].active) vname = prog.vars[idx].name;
        }
        if (vname && *vname) {
            std::snprintf(info->name, CLAP_NAME_SIZE, "P%u %s", idx + 1, vname);
        } else {
            std::snprintf(info->name, CLAP_NAME_SIZE, "Formula Var %u", idx + 1);
        }
        std::strncpy(info->module, "Formula", CLAP_PATH_SIZE - 1);
        return true;
    }
    switch (idx) {
        case pid_AUX1:
            std::strncpy(info->name, kIsFx ? "Input Drive" : "Env Attack", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, kIsFx ? "Stage" : "Envelope", CLAP_PATH_SIZE - 1);
            break;
        case pid_AUX2:
            std::strncpy(info->name, kIsFx ? "Dry / Wet Mix" : "Env Decay", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, kIsFx ? "Stage" : "Envelope", CLAP_PATH_SIZE - 1);
            break;
        case pid_OUT:
            std::strncpy(info->name, "Output Gain", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Output", CLAP_PATH_SIZE - 1);
            break;
        case pid_OS_MODE:
            info->flags |= CLAP_PARAM_IS_STEPPED;
            std::strncpy(info->name, "Oversampling", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Anti-Aliasing", CLAP_PATH_SIZE - 1);
            break;
        default: return false;
    }
    return true;
}

inline bool fm_param_get_value(const clap_plugin_t *plugin, clap_id id, double *out_val) {
    if (!plugin || !out_val || id >= kParamCount) return false;
    *out_val = static_cast<AethelFormelPlug *>(plugin->plugin_data)->get_param_val(id);
    return true;
}

inline bool fm_param_value_to_text(const clap_plugin_t *plugin, clap_id id, double v, char *buf, uint32_t sz) {
    if (!buf || sz == 0) return false;
    if (id < 6) {
        if (plugin && plugin->plugin_data) {
            const auto &prog = static_cast<AethelFormelPlug *>(plugin->plugin_data)->store.active();
            if (prog.vars[id].active) {
                prog.vars[id].format_value(v, buf, sz);
                return true;
            }
        }
        std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
        return true;
    }
    switch (id) {
        case pid_AUX1:
            if (kIsFx) {
                std::snprintf(buf, sz, "%+.1f DB", v);
            } else {
                const double ms = 0.5 * std::pow(3000.0, std::clamp(v, 0.0, 1.0));
                if (ms >= 1000.0) std::snprintf(buf, sz, "%.2f S", ms * 0.001);
                else std::snprintf(buf, sz, "%.1f MS", ms);
            }
            return true;
        case pid_AUX2:
            if (kIsFx) {
                std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            } else {
                const double ms = 15.0 * std::pow(533.33, std::clamp(v, 0.0, 1.0));
                if (ms >= 1000.0) std::snprintf(buf, sz, "%.2f S", ms * 0.001);
                else std::snprintf(buf, sz, "%.0f MS", ms);
            }
            return true;
        case pid_OUT:
            std::snprintf(buf, sz, "%+.1f DB", v);
            return true;
        case pid_OS_MODE: {
            const int idx = std::clamp(static_cast<int>(std::lround(v)), 0, 3);
            std::snprintf(buf, sz, "%s", kOsModeLabels[idx]);
            return true;
        }
        default: return false;
    }
}

inline bool fm_param_text_to_value(const clap_plugin_t *, clap_id id, const char *txt, double *out_val) {
    if (!txt || !out_val || id >= kParamCount) return false;
    char *end = nullptr;
    double v = std::strtod(txt, &end);
    if (end == txt) return false;
    if (id < 6 && v > 1.01) v *= 0.01;
    *out_val = clamp_param(id, v, kIsFx);
    return true;
}

inline void fm_process_event(AethelFormelPlug *plug, const clap_event_header_t *hdr) {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
    const auto alloc = static_cast<VoiceAllocMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));

    if (hdr->type == CLAP_EVENT_NOTE_ON) {
        const auto *ev = reinterpret_cast<const clap_event_note_t *>(hdr);
        plug->dsp.note_on(ev->key, static_cast<float>(ev->velocity), ev->note_id, alloc);
    } else if (hdr->type == CLAP_EVENT_NOTE_OFF || hdr->type == CLAP_EVENT_NOTE_CHOKE) {
        const auto *ev = reinterpret_cast<const clap_event_note_t *>(hdr);
        plug->dsp.note_off(ev->key, ev->note_id);
    } else if (hdr->type == CLAP_EVENT_MIDI) {
        const auto *ev = reinterpret_cast<const clap_event_midi_t *>(hdr);
        const uint8_t st = ev->data[0] & 0xF0u;
        const uint8_t d1 = ev->data[1];
        const uint8_t d2 = ev->data[2];
        if (st == 0x90u && d2 > 0u) {
            plug->dsp.note_on(static_cast<int>(d1), static_cast<float>(d2) / 127.0f, -1, alloc);
        } else if (st == 0x80u || (st == 0x90u && d2 == 0u)) {
            plug->dsp.note_off(static_cast<int>(d1), -1);
        } else if (st == 0xE0u) {
            const int b14 = (static_cast<int>(d2) << 7) | static_cast<int>(d1);
            plug->dsp.set_pitch_bend((static_cast<float>(b14 - 8192) / 8192.0f) * 2.0f);
        } else if (st == 0xB0u) {
            if (d1 == 1u) plug->dsp.set_mod_wheel(static_cast<float>(d2) / 127.0f);
            else if (d1 == 64u) plug->dsp.set_sustain_pedal(d2 >= 64u);
            else if (d1 == 120u || d1 == 123u) plug->dsp.all_notes_off();
        }
    } else if (hdr->type == CLAP_EVENT_PARAM_VALUE) {
        const auto *ev = reinterpret_cast<const clap_event_param_value_t *>(hdr);
        plug->store_param_val(ev->param_id, ev->value);
    } else if (hdr->type == CLAP_EVENT_PARAM_MOD) {
        const auto *ev = reinterpret_cast<const clap_event_param_mod_t *>(hdr);
        if (ev->param_id < 9) plug->mod[ev->param_id] = static_cast<float>(ev->amount);
    }
}

inline void fm_drain_ui_events(AethelFormelPlug *plug, const clap_output_events_t *out) {
    UiParamEvent ev;
    while (plug->ui_queue.pop(ev)) {
        if (ev.type == UiParamEvent::Change) plug->store_param_val(ev.param_id, ev.value);
        if (!out) continue;
        if (ev.type == UiParamEvent::Begin || ev.type == UiParamEvent::End) {
            clap_event_param_gesture_t g{};
            g.header.size = sizeof(g);
            g.header.time = 0;
            g.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            g.header.type = (ev.type == UiParamEvent::Begin) ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END;
            g.param_id = ev.param_id;
            out->try_push(out, &g.header);
        } else {
            clap_event_param_value_t p{};
            p.header.size = sizeof(p);
            p.header.time = 0;
            p.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            p.header.type = CLAP_EVENT_PARAM_VALUE;
            p.param_id = ev.param_id;
            p.note_id = -1; p.port_index = -1; p.channel = -1; p.key = -1;
            p.value = plug->get_param_val(ev.param_id);
            out->try_push(out, &p.header);
        }
    }
}

inline void fm_param_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    if (!plug) return;
    fm_drain_ui_events(plug, out);
    if (in) {
        const uint32_t n = in->size(in);
        for (uint32_t i = 0; i < n; ++i) fm_process_event(plug, in->get(in, i));
    }
}

static const clap_plugin_params_t s_fm_params = {
    fm_param_count, fm_param_get_info, fm_param_get_value,
    fm_param_value_to_text, fm_param_text_to_value, fm_param_flush
};

// ============================================================================
// CLAP Ports & Binary State (Preserves Exact Custom User Formula String!)
// ============================================================================

inline uint32_t fm_audio_ports_count(const clap_plugin_t *, bool is_input) {
    if (is_input) return kIsFx ? 1u : 0u;
    return 1u;
}
inline bool fm_audio_ports_get(const clap_plugin_t *, uint32_t idx, bool is_input, clap_audio_port_info_t *info) {
    if (!info || idx > 0) return false;
    if (is_input && !kIsFx) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    std::strncpy(info->name, is_input ? "Stereo In" : "Stereo Out", CLAP_NAME_SIZE - 1);
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = kIsFx ? 0u : CLAP_INVALID_ID;
    return true;
}
static const clap_plugin_audio_ports_t s_fm_audio_ports = {fm_audio_ports_count, fm_audio_ports_get};

inline uint32_t fm_note_ports_count(const clap_plugin_t *, bool is_input) { return is_input ? 1u : 0u; }
inline bool fm_note_ports_get(const clap_plugin_t *, uint32_t idx, bool is_input, clap_note_port_info_t *info) {
    if (!is_input || !info || idx > 0) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::strncpy(info->name, kIsFx ? "MIDI Sidechain In" : "MIDI / Note In", CLAP_NAME_SIZE - 1);
    return true;
}
static const clap_plugin_note_ports_t s_fm_note_ports = {fm_note_ports_count, fm_note_ports_get};

struct FormelStateV1 {
    uint32_t magic{0x41464D4Cu}; // 'AFML'
    uint32_t version{1};
    float p_var[6]{};
    float aux1{0.0f}, aux2{0.5f}, out_db{0.0f};
    int32_t os_mode{2};
    int32_t routing{0};
    uint8_t is_fx{0}, hq_2x{0}, pad1{0}, pad2{0};
    char formula[512]{};
};

struct FormelStateV2 {
    uint32_t magic{0x41464D4Cu}; // 'AFML'
    uint32_t version{2};
    float p_var[6]{};
    float aux1{0.0f}, aux2{0.5f}, out_db{0.0f};
    int32_t os_mode{2};
    int32_t routing{0};
    uint8_t is_fx{0}, hq_2x{0}, pad1{0}, pad2{0};
    char formula[1024]{};
};

inline bool fm_state_save(const clap_plugin_t *plugin, const clap_ostream_t *s) {
    if (!plugin || !s) return false;
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    FormelStateV2 st{};
    for (int i = 0; i < 6; ++i) st.p_var[i] = plug->p_var[i].load(std::memory_order_relaxed);
    st.aux1    = plug->p_aux1.load(std::memory_order_relaxed);
    st.aux2    = plug->p_aux2.load(std::memory_order_relaxed);
    st.out_db  = plug->p_out.load(std::memory_order_relaxed);
    st.os_mode = plug->p_os_mode.load(std::memory_order_relaxed);
    st.routing = plug->shell_params.routing.load(std::memory_order_relaxed);
    st.is_fx   = kIsFx ? 1u : 0u;
    st.hq_2x   = plug->shell_params.hq_2x.load(std::memory_order_relaxed) ? 1u : 0u;
    const char *save_src = !plug->editor_text.empty() ? plug->editor_text.c_str() : plug->store.active().source;
    std::snprintf(st.formula, sizeof(st.formula), "%s", save_src);
    return s->write(s, &st, sizeof(st)) == static_cast<int64_t>(sizeof(st));
}

inline bool fm_state_load(const clap_plugin_t *plugin, const clap_istream_t *s) {
    if (!plugin || !s) return false;
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    uint8_t raw[sizeof(FormelStateV2)]{};
    size_t got = 0;
    while (got < sizeof(raw)) {
        const int64_t n = s->read(s, raw + got, sizeof(raw) - got);
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }
    if (got < sizeof(FormelStateV1)) return false;
    FormelStateV2 st{};
    if (got >= sizeof(FormelStateV2)) {
        std::memcpy(&st, raw, sizeof(FormelStateV2));
        if (st.magic != 0x41464D4Cu || st.version != 2u) return false;
    } else {
        FormelStateV1 v1{};
        std::memcpy(&v1, raw, sizeof(FormelStateV1));
        if (v1.magic != 0x41464D4Cu || v1.version != 1u) return false;
        for (int i = 0; i < 6; ++i) st.p_var[i] = v1.p_var[i];
        st.aux1 = v1.aux1; st.aux2 = v1.aux2; st.out_db = v1.out_db;
        st.os_mode = v1.os_mode; st.routing = v1.routing;
        st.is_fx = v1.is_fx; st.hq_2x = v1.hq_2x;
        std::memcpy(st.formula, v1.formula, sizeof(v1.formula));
    }
    st.formula[sizeof(st.formula) - 1] = '\0';
    if (st.formula[0] != '\0') {
        plug->editor_text = st.formula;
        plug->cursor_pos = plug->editor_text.size();
        plug->compile_and_apply(plug->editor_text, false, false);
    }
    for (int i = 0; i < 6; ++i) plug->store_param_val(static_cast<uint32_t>(i), st.p_var[i]);
    plug->store_param_val(pid_AUX1, st.aux1);
    plug->store_param_val(pid_AUX2, st.aux2);
    plug->store_param_val(pid_OUT, st.out_db);
    plug->store_param_val(pid_OS_MODE, st.os_mode);
    plug->shell_params.routing.store(std::clamp(st.routing, 0, 2), std::memory_order_relaxed);
    plug->shell_params.hq_2x.store(st.hq_2x != 0, std::memory_order_relaxed);
    plug->state_dirty.store(true, std::memory_order_release);
    if (plug->host_params && plug->host_params->rescan) {
        plug->host_params->rescan(plug->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_INFO | CLAP_PARAM_RESCAN_TEXT);
    }
    return true;
}

static const clap_plugin_state_t s_fm_state = {fm_state_save, fm_state_load};

inline uint32_t fm_latency_get(const clap_plugin_t *) { return 0u; }
static const clap_plugin_latency_t s_fm_latency = {fm_latency_get};

inline uint32_t fm_tail_get(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    const double sr = (plug && plug->sample_rate > 1.0) ? plug->sample_rate : 48000.0;
    return static_cast<uint32_t>(sr * (kIsFx ? 0.5 : 4.0));
}
static const clap_plugin_tail_t s_fm_tail = {fm_tail_get};

// ============================================================================
// Flagship 860 x 560 Braun / R&S Mathematical Signal Computer CAD UI
// ============================================================================

inline void draw_formel_stage(AethelFormelPlug *plug, CadCanvas &c, Rect stage, const Palette &p, float time_sec) {
    plug->sync_topology_graph();

    const float pad = 12.0f;
    const float top_h = std::max(114.0f, stage.h * 0.55f);
    const float gap = 10.0f;
    const float inner_w = stage.w - pad * 2.0f;

    float left_w = (inner_w - gap) * 0.50f;
    if (plug->stage_view == AethelFormelPlug::StageView::Flow) left_w = (inner_w - gap) * 0.64f;
    else if (plug->stage_view == AethelFormelPlug::StageView::XyPad) left_w = (inner_w - gap) * 0.54f;
    const float right_w = inner_w - gap - left_w;

    const Rect left_box {stage.x + pad, stage.y + 8.0f, left_w, top_h - 10.0f};
    const Rect right_box{left_box.right() + gap, stage.y + 8.0f, right_w, top_h - 10.0f};
    const Rect term_box {stage.x + pad, left_box.bottom() + 8.0f, inner_w,
                         std::max(80.0f, stage.bottom() - (left_box.bottom() + 14.0f))};

    const auto &prog = plug->store.active();
    const uint32_t gen = plug->store.generation();
    const int active_param = plug->ui_raw ? plug->ui_raw->hovered_or_dragged_param_id() : -1;

    // Recompute static preview curve only when formula or params change
    float p_now[6]{};
    float phash = static_cast<float>(plug->p_aux1.load(std::memory_order_relaxed)) * 13.7f;
    for (int i = 0; i < 6; ++i) {
        p_now[i] = plug->p_var[i].load(std::memory_order_relaxed);
        phash += p_now[i] * static_cast<float>(i + 1) * 7.31f;
    }
    if (plug->scope_gen != gen || std::abs(phash - plug->scope_param_hash) > 1e-4f) {
        plug->scope_gen = gen;
        plug->scope_param_hash = phash;
        if (kIsFx) {
            AethelFormelDsp::sample_transfer_curve(prog, p_now, plug->p_aux1.load(std::memory_order_relaxed),
                                                   plug->scope_curve, 128);
        } else {
            AethelFormelDsp::sample_synth_waveform(prog, p_now, plug->scope_curve, 128);
        }
    }

    // Helper: crisp inline Stage View Switcher ([FLOW | SCOPE | XY]) on top-left header
    auto draw_view_tabs = [&](float x0, float y0, float h) {
        const float tw = 42.0f;
        plug->r_tab_flow  = {x0,            y0, tw, h};
        plug->r_tab_scope = {x0 + tw,       y0, tw, h};
        plug->r_tab_xy    = {x0 + tw * 2.0f, y0, 34.0f, h};
        auto draw_t = [&](Rect tr, const char *lbl, AethelFormelPlug::StageView v) {
            const bool act = (plug->stage_view == v);
            const bool hov = tr.contains(plug->stage_hover_x, plug->stage_hover_y);
            c.fill_rect(tr.x, tr.y, tr.w, tr.h, act ? p.inv_bg : (hov ? p.panel_hov : p.panel));
            if (act) c.fill_rect(tr.x, tr.y, tr.w, 2.0f, p.accent);
            c.draw_vline(tr.right(), tr.y, tr.bottom(), p.border);
            c.draw_text(tr.cx(), tr.y + 6.0f, lbl, 5.4f,
                        act ? p.inv_fg : (hov ? p.text_pri : p.text_sec),
                        CadCanvas::Align::Center, act ? 1.15f : 1.0f);
        };
        draw_t(plug->r_tab_flow,  "FLOW",  AethelFormelPlug::StageView::Flow);
        draw_t(plug->r_tab_scope, "SCOPE", AethelFormelPlug::StageView::Scope);
        draw_t(plug->r_tab_xy,    "XY",    AethelFormelPlug::StageView::XyPad);
    };

    // Helper: draw calibrated Transfer Function (FX) or Oscilloscope (Synth) inside any plot Rect
    auto draw_wave_or_transfer = [&](Rect plot, bool draw_axes) {
        if (draw_axes) {
            for (int g = 1; g < 4; ++g) {
                const float gx = plot.x + plot.w * (static_cast<float>(g) * 0.25f);
                const float gy = plot.y + plot.h * (static_cast<float>(g) * 0.25f);
                c.draw_vline(gx, plot.y, plot.bottom(), (g == 2) ? p.border : p.grid);
                c.draw_hline(plot.x, plot.right(), gy, (g == 2) ? p.border : p.grid);
            }
            c.draw_text(plot.x - 4.0f, plot.y + 1.0f, "+1", 5.2f, p.text_dim, CadCanvas::Align::Right, 0.9f);
            c.draw_text(plot.x - 4.0f, plot.cy() - 3.0f, "0", 5.2f, p.text_dim, CadCanvas::Align::Right, 0.9f);
            c.draw_text(plot.x - 4.0f, plot.bottom() - 6.0f, "-1", 5.2f, p.text_dim, CadCanvas::Align::Right, 0.9f);
        }
        if (kIsFx) {
            if (draw_axes) {
                for (int s = 0; s < 24; s += 2) {
                    const float u0 = static_cast<float>(s) / 24.0f;
                    const float u1 = static_cast<float>(s + 1) / 24.0f;
                    c.draw_line_aa(plot.x + u0 * plot.w, plot.bottom() - u0 * plot.h,
                                   plot.x + u1 * plot.w, plot.bottom() - u1 * plot.h,
                                   0.42f, p.border_hi.with_alpha(120));
                }
            }
            float px0 = 0.0f, py0 = 0.0f;
            for (int i = 0; i < 128; ++i) {
                const float u = static_cast<float>(i) / 127.0f;
                const float px = plot.x + u * plot.w;
                const float ny = std::clamp(plug->scope_curve[i], -1.15f, 1.15f) / 1.15f;
                const float py = plot.cy() - ny * (plot.h * 0.44f);
                if (i > 0) c.draw_line_aa(px0, py0, px, py, draw_axes ? 1.1f : 0.95f, p.accent);
                px0 = px; py0 = py;
            }
            const float in_pk = std::clamp(plug->telemetry.in_peak.load(std::memory_order_relaxed), 0.0f, 1.0f);
            if (in_pk > 0.01f) {
                const float span = in_pk * (plot.w * 0.5f);
                c.fill_rect(plot.cx() - span, plot.bottom() - 2.0f, span * 2.0f, 2.0f, p.accent2);
            }
            if (draw_axes) {
                c.draw_text(plot.x, plot.bottom() + 4.0f, "-1.0", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);
                c.draw_text(plot.cx(), plot.bottom() + 4.0f, "X = 0", 5.2f, p.text_dim, CadCanvas::Align::Center, 0.9f);
                c.draw_text(plot.right(), plot.bottom() + 4.0f, "+1.0", 5.2f, p.text_dim, CadCanvas::Align::Right, 0.9f);
            }
        } else {
            const int voices = plug->telemetry.active_voices.load(std::memory_order_relaxed);
            const float out_pk = plug->telemetry.out_peak.load(std::memory_order_relaxed);
            const bool live_wave = (voices > 0 && out_pk > 0.005f);
            float trace[128]{};
            if (live_wave) {
                const uint32_t wr = plug->telemetry.wave_wr.load(std::memory_order_relaxed);
                for (int i = 0; i < 128; ++i) {
                    trace[i] = plug->telemetry.wave[(wr - 128u + static_cast<uint32_t>(i)) & (FormelTelemetry::kWaveLen - 1u)]
                                   .load(std::memory_order_relaxed);
                }
            } else {
                std::memcpy(trace, plug->scope_curve, sizeof(trace));
            }
            float px0 = 0.0f, py0 = 0.0f;
            for (int i = 0; i < 128; ++i) {
                const float u = static_cast<float>(i) / 127.0f;
                const float px = plot.x + u * plot.w;
                const float ny = std::clamp(trace[i], -1.15f, 1.15f) / 1.15f;
                const float py = plot.cy() - ny * (plot.h * 0.44f);
                if (i > 0) c.draw_line_aa(px0, py0, px, py, draw_axes ? 1.05f : 0.92f, live_wave ? p.accent : p.text_pri);
                px0 = px; py0 = py;
            }
            if (draw_axes) {
                c.draw_text(plot.x, plot.bottom() + 4.0f, "0", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);
                c.draw_text(plot.cx(), plot.bottom() + 4.0f, "2 CYCLES", 5.2f, p.text_dim, CadCanvas::Align::Center, 0.9f);
                c.draw_text(plot.right(), plot.bottom() + 4.0f, "2*TAU", 5.2f, p.text_dim, CadCanvas::Align::Right, 0.9f);
            }
        }
    };

    // ------------------------------------------------------------------------
    // 1. LEFT PANEL: Modular FLOW Topology | Classic SCOPE | 2D XY Morph Pad
    // ------------------------------------------------------------------------
    const float panel_hdr_h = 18.0f;
    if (plug->stage_view == AethelFormelPlug::StageView::Flow) {
        c.fill_rect(left_box.x, left_box.y, left_box.w, left_box.h, p.bg);
        draw_view_tabs(left_box.x, left_box.y, panel_hdr_h);
        c.draw_hline(left_box.x, left_box.right(), left_box.y + panel_hdr_h, p.border);

        const bool has_sel = (plug->flow_sel_idx >= 0 &&
                              static_cast<size_t>(plug->flow_sel_idx) < plug->flow_graph.nodes.size());
        c.draw_text(plug->r_tab_xy.right() + 9.0f, left_box.y + 6.0f,
                    has_sel ? "SIGNAL FLOW" : "MODULAR SIGNAL FLOW",
                    5.7f, p.text_sec, CadCanvas::Align::Left, 1.1f);

        // Clean Braun Atelier FLOW Header Action Keys: [<] [>] [SWAP V] [+ ADD] [BYP] [RM]
        // (< / > glides cleanly through Serial A->B <-> Parallel A||B <-> Serial B->A with ZERO extra buttons!)
        plug->r_btn_flow_left  = {};
        plug->r_btn_flow_right = {};
        plug->r_btn_flow_swap  = {};
        plug->r_btn_flow_add   = {};
        plug->r_btn_flow_byp   = {};
        plug->r_btn_flow_rm    = {};
        float fhdr_right = left_box.right();
        if (has_sel) {
            const auto &snd = plug->flow_graph.nodes[static_cast<size_t>(plug->flow_sel_idx)];
            const bool can_rm = !snd.bypassed &&
                FormulaTopologyExtractor::can_remove_stage(plug->editor_text, plug->flow_graph, snd);
            const bool can_l = !snd.bypassed &&
                FormulaTopologyExtractor::can_move_stage(plug->editor_text, plug->flow_graph, snd, -1);
            const bool can_r = !snd.bypassed &&
                FormulaTopologyExtractor::can_move_stage(plug->editor_text, plug->flow_graph, snd, +1);
            const bool can_byp = snd.bypassable;
            const bool can_add = !snd.bypassed;
            const bool can_swap = (snd.source_stmt >= 0 && !snd.bypassed);

            {
                const float rw = 28.0f;
                fhdr_right -= rw;
                plug->r_btn_flow_rm = {fhdr_right, left_box.y, rw, panel_hdr_h};
                const bool hov = can_rm && plug->r_btn_flow_rm.contains(plug->stage_hover_x, plug->stage_hover_y);
                c.fill_rect(plug->r_btn_flow_rm.x, plug->r_btn_flow_rm.y + 1.0f, rw, panel_hdr_h - 1.0f,
                            hov ? p.warn : p.panel);
                c.draw_vline(plug->r_btn_flow_rm.x, left_box.y, left_box.y + panel_hdr_h, p.border);
                c.draw_text(plug->r_btn_flow_rm.cx(), left_box.y + 6.0f, "RM", 5.3f,
                            hov ? Color::hex(0xF6F7F9) : (can_rm ? p.text_pri : p.text_dim.with_alpha(95)),
                            CadCanvas::Align::Center, 1.12f);
            }
            {
                const float bw = snd.bypassed ? 48.0f : 36.0f;
                fhdr_right -= bw;
                plug->r_btn_flow_byp = {fhdr_right, left_box.y, bw, panel_hdr_h};
                const bool hov = can_byp && plug->r_btn_flow_byp.contains(plug->stage_hover_x, plug->stage_hover_y);
                const Color bbg = snd.bypassed ? p.warn : (hov ? p.panel_hov : p.panel);
                const Color bfg = snd.bypassed ? Color::hex(0xF6F7F9)
                                               : (can_byp ? p.text_pri : p.text_dim.with_alpha(95));
                c.fill_rect(plug->r_btn_flow_byp.x, plug->r_btn_flow_byp.y + 1.0f, bw, panel_hdr_h - 1.0f, bbg);
                c.draw_vline(plug->r_btn_flow_byp.x, left_box.y, left_box.y + panel_hdr_h, p.border);
                c.draw_text(plug->r_btn_flow_byp.cx(), left_box.y + 6.0f,
                            snd.bypassed ? "BYP ON" : "BYP", 5.3f, bfg, CadCanvas::Align::Center, 1.12f);
            }
            {
                const float aw = 44.0f;
                fhdr_right -= aw;
                plug->r_btn_flow_add = {fhdr_right, left_box.y, aw, panel_hdr_h};
                const bool hov = can_add && plug->r_btn_flow_add.contains(plug->stage_hover_x, plug->stage_hover_y);
                const Color abg = hov ? p.accent : p.panel;
                const Color afg = hov ? Color::hex(0xF6F7F9) : (can_add ? p.text_pri : p.text_dim.with_alpha(95));
                c.fill_rect(plug->r_btn_flow_add.x, plug->r_btn_flow_add.y + 1.0f, aw, panel_hdr_h - 1.0f, abg);
                c.draw_vline(plug->r_btn_flow_add.x, left_box.y, left_box.y + panel_hdr_h, p.border);
                c.draw_text(plug->r_btn_flow_add.cx(), left_box.y + 6.0f,
                            "+ ADD", 5.3f, afg, CadCanvas::Align::Center, 1.15f);
            }
            {
                const float sw = 52.0f;
                fhdr_right -= sw;
                plug->r_btn_flow_swap = {fhdr_right, left_box.y, sw, panel_hdr_h};
                const bool hov = can_swap && plug->r_btn_flow_swap.contains(plug->stage_hover_x, plug->stage_hover_y);
                const Color sbg = can_swap ? (hov ? p.accent : p.accent2) : p.panel;
                const Color sfg = can_swap
                    ? ((p.bg.r > 128) ? Color::hex(0xF6F7F9) : Color::hex(0x0B0C0E))
                    : p.text_dim.with_alpha(95);
                c.fill_rect(plug->r_btn_flow_swap.x, plug->r_btn_flow_swap.y + 1.0f, sw, panel_hdr_h - 1.0f, sbg);
                c.draw_vline(plug->r_btn_flow_swap.x, left_box.y, left_box.y + panel_hdr_h, p.border);
                c.draw_text(plug->r_btn_flow_swap.cx(), left_box.y + 6.0f,
                            "SWAP V", 5.3f, sfg, CadCanvas::Align::Center, 1.15f);
            }
            {
                const float nw = 18.0f;
                fhdr_right -= nw;
                plug->r_btn_flow_right = {fhdr_right, left_box.y, nw, panel_hdr_h};
                const bool hov_r = can_r && plug->r_btn_flow_right.contains(plug->stage_hover_x, plug->stage_hover_y);
                c.fill_rect(plug->r_btn_flow_right.x, plug->r_btn_flow_right.y + 1.0f, nw, panel_hdr_h - 1.0f,
                            hov_r ? p.accent : p.panel);
                c.draw_vline(plug->r_btn_flow_right.x, left_box.y, left_box.y + panel_hdr_h, p.border);
                c.draw_text(plug->r_btn_flow_right.cx(), left_box.y + 6.0f, ">", 5.5f,
                            hov_r ? Color::hex(0xF6F7F9) : (can_r ? p.text_pri : p.text_dim.with_alpha(95)),
                            CadCanvas::Align::Center, 1.15f);

                fhdr_right -= nw;
                plug->r_btn_flow_left = {fhdr_right, left_box.y, nw, panel_hdr_h};
                const bool hov_l = can_l && plug->r_btn_flow_left.contains(plug->stage_hover_x, plug->stage_hover_y);
                c.fill_rect(plug->r_btn_flow_left.x, plug->r_btn_flow_left.y + 1.0f, nw, panel_hdr_h - 1.0f,
                            hov_l ? p.accent : p.panel);
                c.draw_vline(plug->r_btn_flow_left.x, left_box.y, left_box.y + panel_hdr_h, p.border);
                c.draw_text(plug->r_btn_flow_left.cx(), left_box.y + 6.0f, "<", 5.5f,
                            hov_l ? Color::hex(0xF6F7F9) : (can_l ? p.text_pri : p.text_dim.with_alpha(95)),
                            CadCanvas::Align::Center, 1.15f);
            }
        }

        char mcnt[64]{};
        if (!plug->bypassed_stmts.empty()) {
            std::snprintf(mcnt, sizeof(mcnt), "%zu STAGES / %zu BYP",
                          plug->flow_graph.nodes.size(), plug->bypassed_stmts.size());
        } else {
            std::snprintf(mcnt, sizeof(mcnt), "%zu STAGES / %d VARS",
                          plug->flow_graph.nodes.size(), prog.num_vars);
        }
        const float title_end = plug->r_tab_xy.right() + (has_sel ? 76.0f : 126.0f);
        if (fhdr_right - title_end > 82.0f) {
            c.draw_text(fhdr_right - 8.0f, left_box.y + 6.0f, mcnt, 5.2f,
                        plug->bypassed_stmts.empty() ? p.text_dim : p.warn, CadCanvas::Align::Right, 1.0f);
        }

        const Rect flow_area{left_box.x + 1.0f, left_box.y + panel_hdr_h + 1.0f,
                             left_box.w - 2.0f, std::max(40.0f, left_box.h - panel_hdr_h - 2.0f)};
        c.fill_rect(flow_area.x, flow_area.y, flow_area.w, flow_area.h, p.stage_bg);
        plug->flow_graph.draw(c, flow_area, p, plug->flow_sel_idx, plug->flow_hover_idx, active_param,
                              plug->telemetry.out_peak.load(std::memory_order_relaxed));
        c.stroke_rect_sharp(left_box, p.border);
    } else if (plug->stage_view == AethelFormelPlug::StageView::XyPad) {
        const int px_id = plug->xy_pad.param_x;
        const int py_id = plug->xy_pad.param_y;
        const double vx = plug->get_param_val(static_cast<uint32_t>(px_id));
        const double vy = plug->get_param_val(static_cast<uint32_t>(py_id));
        const float nx = static_cast<float>((vx - plug->param_min(px_id)) / std::max(1e-9, plug->param_max(px_id) - plug->param_min(px_id)));
        const float ny = static_cast<float>((vy - plug->param_min(py_id)) / std::max(1e-9, plug->param_max(py_id) - plug->param_min(py_id)));
        char xtxt[32]{}, ytxt[32]{};
        fm_param_value_to_text(&plug->plugin, static_cast<clap_id>(px_id), vx, xtxt, sizeof(xtxt));
        fm_param_value_to_text(&plug->plugin, static_cast<clap_id>(py_id), vy, ytxt, sizeof(ytxt));

        plug->xy_pad.draw(c, left_box, p, nx, ny,
                          plug->short_param_name(px_id), plug->short_param_name(py_id),
                          xtxt, ytxt, plug->stage_hover_x, plug->stage_hover_y, 128.0f);
        // Overlay [FLOW | SCOPE | XY] tabs cleanly in top-left of XY header
        draw_view_tabs(left_box.x, left_box.y, panel_hdr_h);
        c.stroke_rect_sharp(left_box, plug->xy_pad.dragging ? p.accent : p.border);
    } else {
        // Classic SCOPE view
        c.fill_rect(left_box.x, left_box.y, left_box.w, left_box.h, p.bg);
        draw_view_tabs(left_box.x, left_box.y, panel_hdr_h);
        c.draw_hline(left_box.x, left_box.right(), left_box.y + panel_hdr_h, p.border);
        c.draw_text(plug->r_tab_xy.right() + 10.0f, left_box.y + 6.0f,
                    kIsFx ? "TRANSFER  Y = F(X)" : "OSCILLOSCOPE  Y(T)",
                    5.8f, p.text_sec, CadCanvas::Align::Left, 1.1f);
        if (!kIsFx) {
            const int voices = plug->telemetry.active_voices.load(std::memory_order_relaxed);
            const float out_pk = plug->telemetry.out_peak.load(std::memory_order_relaxed);
            const bool live_wave = (voices > 0 && out_pk > 0.005f);
            char vbadge[40]{};
            std::snprintf(vbadge, sizeof(vbadge), live_wave ? "LIVE  %d VOICES" : "PREVIEW  220 HZ", voices);
            c.draw_text(left_box.right() - 8.0f, left_box.y + 6.0f, vbadge, 5.6f,
                        live_wave ? p.accent : p.text_dim, CadCanvas::Align::Right, 1.0f);
        }
        const Rect plot{left_box.x + 26.0f, left_box.y + panel_hdr_h + 4.0f,
                        left_box.w - 34.0f, left_box.h - panel_hdr_h - 18.0f};
        c.fill_rect(plot.x, plot.y, plot.w, plot.h, p.stage_bg);
        draw_wave_or_transfer(plot, true);
        c.stroke_rect_sharp(plot, p.border);
        c.stroke_rect_sharp(left_box, p.border);
    }

    // ------------------------------------------------------------------------
    // 2. RIGHT PANEL: Live 1024-pt Harmonic Spectrum + Overlaid Scope/Transfer
    // ------------------------------------------------------------------------
    c.fill_rect(right_box.x, right_box.y, right_box.w, right_box.h, p.bg);
    c.stroke_rect_sharp(right_box, p.border);
    c.draw_text(right_box.x + 8.0f, right_box.y + 6.0f,
                (plug->stage_view == AethelFormelPlug::StageView::Scope) ? "HARMONIC SPECTRUM" : "LIVE ANALYZER",
                5.8f, p.text_sec, CadCanvas::Align::Left, 1.1f);

    const int os_m = std::clamp(plug->p_os_mode.load(std::memory_order_relaxed), 0, 3);
    const float gr_db = plug->telemetry.safety_gr_db.load(std::memory_order_relaxed);
    const int gmode = plug->telemetry.guard_mode.load(std::memory_order_relaxed);
    char spec_badge[64]{};
    if (gmode == 1) {
        std::snprintf(spec_badge, sizeof(spec_badge), "OVERLOAD GUARD (%.0FDB)", gr_db);
    } else if (gmode == 2) {
        std::snprintf(spec_badge, sizeof(spec_badge), "TWEETER GUARD (%.0FDB)", gr_db);
    } else if (gr_db < -0.2f) {
        std::snprintf(spec_badge, sizeof(spec_badge), "%s / LIM %.1FDB", kOsModeLabels[os_m], gr_db);
    } else {
        std::snprintf(spec_badge, sizeof(spec_badge), "%s / -1DB SAFE", kOsModeLabels[os_m]);
    }
    c.draw_text(right_box.right() - 8.0f, right_box.y + 6.0f, spec_badge, 5.5f,
                (gmode > 0 || gr_db < -0.2f) ? p.warn : p.accent2, CadCanvas::Align::Right, 1.0f);

    const Rect fft_plot{right_box.x + 26.0f, right_box.y + panel_hdr_h + 4.0f,
                        right_box.w - 34.0f, right_box.h - panel_hdr_h - 18.0f};
    c.fill_rect(fft_plot.x, fft_plot.y, fft_plot.w, fft_plot.h, p.stage_bg);
    plug->fft_widget.update_and_draw(c, fft_plot, p, static_cast<float>(plug->sample_rate), true, true, 0.0f, 0.52f);
    // In FLOW or XY view, overlay the live transfer/waveform trace right over the analyzer!
    if (plug->stage_view != AethelFormelPlug::StageView::Scope) {
        draw_wave_or_transfer(fft_plot, false);
    }

    // ------------------------------------------------------------------------
    // 3. BOTTOM INTERACTIVE FORMULA TERMINAL (`f(x) = ...`)
    // ------------------------------------------------------------------------
    c.fill_rect(term_box.x, term_box.y, term_box.w, term_box.h, p.panel);
    c.stroke_rect_sharp(term_box, plug->editor_focused ? p.accent : p.border_hi);

    // Poll zero-restart live pair-programming file watcher on GUI timer
    plug->poll_live_watch(0.033f);

    // Terminal header strip (22px): Status + Notes + APPLY / PASTE / COPY / CLR / SAVE / SCAN / LIVE
    const float hdr_h = 22.0f;
    const Rect thdr{term_box.x, term_box.y, term_box.w, hdr_h};
    c.fill_rect(thdr.x + 1.0f, thdr.y + 1.0f, thdr.w - 2.0f, hdr_h - 1.0f, p.bg);
    c.draw_hline(thdr.x, thdr.right(), thdr.bottom(), p.border);

    // Action buttons flush right (compact 44px architectural keys)
    const float bw = 44.0f;
    float bx = thdr.right();
    auto place_btn = [&](Rect &r, const char *lbl, Color bg_col, Color fg_col) {
        bx -= bw;
        r = {bx, thdr.y, bw, hdr_h};
        c.fill_rect(r.x, r.y + 1.0f, r.w, r.h - 1.0f, bg_col);
        c.draw_vline(r.x, r.y, r.bottom(), p.border);
        c.draw_text(r.cx(), r.y + 7.5f, lbl, 5.9f, fg_col, CadCanvas::Align::Center, 1.1f);
    };
    const Color live_bg = plug->live_watch ? p.accent2 : p.panel;
    const Color live_fg = plug->live_watch ? ((p.bg.r > 128) ? Color::hex(0xF6F7F9) : Color::hex(0x0B0C0E)) : p.text_dim;
    place_btn(plug->r_btn_live,  "LIVE",  live_bg, live_fg);
    place_btn(plug->r_btn_scan,  "SCAN",  p.panel, p.text_pri);
    place_btn(plug->r_btn_save,  "SAVE",  p.panel, p.text_pri);
    place_btn(plug->r_btn_clr,   "CLR",   p.panel, p.text_pri);
    place_btn(plug->r_btn_copy,  "COPY",  p.panel, p.text_pri);
    place_btn(plug->r_btn_paste, "PASTE", p.panel, p.text_pri);
    place_btn(plug->r_btn_apply, "APPLY", plug->editor_focused ? p.accent : p.panel,
              plug->editor_focused ? Color::hex(0xF6F7F9) : p.text_pri);

    // Status pill + Selected Module Inspector or Archival notes cleanly clipped before buttons
    const Color st_col = plug->last_compile_ok ? p.accent2 : p.warn;
    c.fill_rect(thdr.x + 8.0f, thdr.y + 7.0f, 6.0f, 8.0f, st_col);
    std::string st_line;
    if (plug->toast_sec > 0.0f && !plug->toast_msg.empty()) {
        st_line = plug->toast_msg;
    } else if (plug->stage_view == AethelFormelPlug::StageView::Flow &&
               plug->flow_sel_idx >= 0 &&
               static_cast<size_t>(plug->flow_sel_idx) < plug->flow_graph.nodes.size()) {
        const auto &nd = plug->flow_graph.nodes[static_cast<size_t>(plug->flow_sel_idx)];
        std::string hint;
        if (nd.bypassed) hint = "  [BYP -> " + nd.bypass_fallback + "]";
        else if (nd.swappable && nd.bypassable) hint = "  [SWAP V / + ADD / BYP / DBL-CLICK]";
        else if (nd.source_stmt >= 0 && nd.bypassable) hint = "  [SWAP V / + ADD / BYP]";
        else if (nd.source_stmt >= 0) hint = "  [SWAP V / + ADD]";
        else hint = "  [+ ADD AFTER INPUT]";
        st_line = std::string("STAGE: ") + nd.title + hint + "  |  " + nd.expr_preview;
    } else {
        st_line = plug->last_compile_status.empty() ? "OK / READY" : plug->last_compile_status;
        if (plug->last_compile_ok && !plug->active_notes.empty()) {
            st_line += "   |   ";
            st_line += plug->active_notes;
        }
    }
    const float max_st_w = std::max(60.0f, bx - (thdr.x + 28.0f));
    bool st_clipped = false;
    while (st_line.size() > 8 && CadCanvas::measure_text(st_line.c_str(), 5.9f) > max_st_w) {
        st_line.pop_back();
        st_clipped = true;
    }
    if (st_clipped && st_line.size() > 4) {
        while (st_line.size() > 4 && (st_line.back() == ' ' || st_line.back() == '(')) st_line.pop_back();
        if (st_line.size() > 4) st_line.resize(st_line.size() - 2);
        st_line += "..";
    }
    c.draw_text(thdr.x + 20.0f, thdr.y + 7.5f, st_line.c_str(), 5.9f,
                (plug->toast_sec > 0.0f) ? p.accent : (plug->last_compile_ok ? p.text_pri : p.warn),
                CadCanvas::Align::Left, 1.1f);

    // Multi-line editable formula viewport
    const float foot_h = 20.0f;
    plug->r_editor_box = {term_box.x + 1.0f, thdr.bottom() + 1.0f, term_box.w - 2.0f,
                          std::max(38.0f, term_box.h - hdr_h - foot_h - 2.0f)};
    c.fill_rect(plug->r_editor_box.x, plug->r_editor_box.y, plug->r_editor_box.w, plug->r_editor_box.h, p.stage_bg);

    // Word-wrap editor_text cleanly across up to 4 crisp lines using true DIN MONO!
    const float font_h = 8.8f;
    const float line_step = 16.0f;
    const float tx0 = plug->r_editor_box.x + 10.0f;
    const float ty0 = plug->r_editor_box.y + 8.0f;
    const float max_line_w = plug->r_editor_box.w - 24.0f;
    const float mono_step = CadCanvas::mono_advance(font_h);

    struct WrapLine { size_t start, len; };
    std::vector<WrapLine> lines;
    const std::string &src = plug->editor_text;
    size_t pos = 0;
    while (pos <= src.size() && lines.size() < 4) {
        size_t nl = src.find('\n', pos);
        const size_t seg_end = (nl == std::string::npos) ? src.size() : nl;
        size_t cur = pos;
        do {
            float w = 0.0f;
            size_t take = 0;
            size_t last_break = 0;
            while (cur + take < seg_end) {
                const char ch = src[cur + take];
                if (w + mono_step > max_line_w && take > 0) break;
                w += mono_step;
                ++take;
                if (ch == ' ' || ch == ';' || ch == ',' || ch == '+' || ch == '-' || ch == '*') last_break = take;
            }
            if (cur + take < seg_end && last_break > 12) take = last_break;
            lines.push_back({cur, take});
            cur += take;
        } while (cur < seg_end && lines.size() < 4);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }

    if (src.empty()) {
        c.draw_text_mono(tx0, ty0, "CLICK TO TYPE OR PASTE FORMULA   E.G.  ADAA_TANH(DRIVE * X)",
                         font_h, p.text_dim, 1.0f);
    }

    // Highlight exact statement span in the DIN Mono terminal when hovering or clicking a FLOW tile!
    size_t hl_start = 0, hl_end = 0;
    bool hl_active = false;
    bool hl_is_sel = false;
    bool hl_is_byp = false;
    if (plug->stage_view == AethelFormelPlug::StageView::Flow && !plug->editor_focused) {
        const int hl_idx = (plug->flow_sel_idx >= 0) ? plug->flow_sel_idx : plug->flow_hover_idx;
        if (hl_idx >= 0 && static_cast<size_t>(hl_idx) < plug->flow_graph.nodes.size()) {
            const auto &nd = plug->flow_graph.nodes[static_cast<size_t>(hl_idx)];
            if (nd.source_char_end > nd.source_char_start && nd.source_char_end <= src.size()) {
                hl_start  = nd.source_char_start;
                hl_end    = nd.source_char_end;
                hl_active = true;
                hl_is_sel = (plug->flow_sel_idx == hl_idx);
                hl_is_byp = nd.bypassed;
            }
        }
    }

    const size_t cur_clamped = std::min(plug->cursor_pos, src.size());
    bool cursor_drawn = false;
    for (size_t li = 0; li < lines.size(); ++li) {
        const float ly = ty0 + static_cast<float>(li) * line_step;
        const size_t l_start = lines[li].start;
        const size_t l_end   = lines[li].start + lines[li].len;

        if (hl_active) {
            const size_t ov_a = std::max(l_start, hl_start);
            const size_t ov_b = std::min(l_end, hl_end);
            if (ov_a < ov_b) {
                const float hx0 = tx0 + static_cast<float>(ov_a - l_start) * mono_step - 2.0f;
                const float hw  = static_cast<float>(ov_b - ov_a) * mono_step + 4.0f;
                const Color hc  = hl_is_byp ? p.warn : p.accent;
                c.fill_rect(hx0, ly - 2.5f, hw, font_h + 5.0f, hc.with_alpha(hl_is_sel ? 44 : 24));
                c.fill_rect(hx0, ly + font_h + 1.5f, hw, 1.5f, hc.with_alpha(hl_is_sel ? 225 : 130));
                c.fill_rect(plug->r_editor_box.x + 2.0f, ly - 2.5f, 3.0f, font_h + 5.0f,
                            hc.with_alpha(hl_is_sel ? 235 : 140));
            }
        }

        const std::string sub = src.substr(l_start, lines[li].len);
        c.draw_text_mono(tx0, ly, sub.c_str(), font_h, p.text_pri, 1.15f);

        // Draw blinking vermilion caret when focused
        if (plug->editor_focused && !cursor_drawn &&
            cur_clamped >= l_start && cur_clamped <= l_end) {
            const bool blink_on = (std::fmod(time_sec, 0.9f) < 0.52f);
            if (blink_on) {
                const std::string prefix = src.substr(l_start, cur_clamped - l_start);
                const float cx = tx0 + CadCanvas::measure_text_mono(prefix.c_str(), font_h) + 0.5f;
                c.fill_rect(cx, ly - 1.5f, 1.8f, font_h + 3.0f, p.accent);
            }
            cursor_drawn = true;
        }
    }

    // Bottom syntax legend strip inside terminal
    const float leg_y = term_box.bottom() - foot_h;
    c.draw_hline(term_box.x, term_box.right(), leg_y, p.border);
    c.fill_rect(term_box.x + 1.0f, leg_y + 1.0f, term_box.w - 2.0f, foot_h - 2.0f, p.bg);
    const char *legend = kIsFx
        ? "SIG: X L R MID SIDE CH BPM BEAT  |  FLT: LADDER DIODE SALLEN_KEY LP HP BP PEAK  |  DSP: HYST COMP_GR FDN4 PITCH DELAY COMB APF ADAA_TANH ADAA_FOLD"
        : "SIG: PHASE FREQ ENV GATE VEL BPM CH  |  OSC: SAW PULSE TRI SINE PH NOISE  |  DSP: LADDER DIODE SALLEN_KEY LP HP HYST FDN4 PITCH COMB ADAA_FOLD ADAA_TANH";
    c.draw_text(term_box.x + 8.0f, leg_y + 7.0f, legend, 5.2f, p.text_dim, CadCanvas::Align::Left, 0.92f);

    if (plug->toast_sec > 0.0f) plug->toast_sec = std::max(0.0f, plug->toast_sec - 0.033f);
}

inline void apply_formel_xy_at(AethelFormelPlug *plug, float lx, float ly, bool shift) {
    auto &xy = plug->xy_pad;
    const Rect plot = xy.plot_rect;
    if (plot.w < 10.0f || plot.h < 10.0f) return;
    const int px_id = xy.param_x;
    const int py_id = xy.param_y;
    const double xmin = plug->param_min(px_id), xmax = plug->param_max(px_id);
    const double ymin = plug->param_min(py_id), ymax = plug->param_max(py_id);
    double vx = 0.0, vy = 0.0;
    if (shift) {
        const double dx = ((lx - xy.drag_anchor_x) / std::max(40.0f, plot.w)) * 0.20 * (xmax - xmin);
        const double dy = (-(ly - xy.drag_anchor_y) / std::max(40.0f, plot.h)) * 0.20 * (ymax - ymin);
        vx = std::clamp(xy.drag_val_x + dx, xmin, xmax);
        vy = std::clamp(xy.drag_val_y + dy, ymin, ymax);
    } else {
        const double nx = std::clamp(static_cast<double>((lx - plot.x) / plot.w), 0.0, 1.0);
        const double ny = std::clamp(static_cast<double>(1.0f - (ly - plot.y) / plot.h), 0.0, 1.0);
        vx = xmin + nx * (xmax - xmin);
        vy = ymin + ny * (ymax - ymin);
        xy.drag_anchor_x = lx;
        xy.drag_anchor_y = ly;
        xy.drag_val_x = vx;
        xy.drag_val_y = vy;
    }
    plug->store_param_val(static_cast<uint32_t>(px_id), vx);
    plug->store_param_val(static_cast<uint32_t>(py_id), vy);
    plug->ui_queue.push({UiParamEvent::Change, static_cast<uint32_t>(px_id), vx});
    plug->ui_queue.push({UiParamEvent::Change, static_cast<uint32_t>(py_id), vy});
    const float nnx = static_cast<float>((vx - xmin) / std::max(1e-9, xmax - xmin));
    const float nny = static_cast<float>((vy - ymin) / std::max(1e-9, ymax - ymin));
    xy.push_trail(nnx, nny);
}

inline bool apply_pasted_or_dropped_input(AethelFormelPlug *plug, const std::string &raw, bool insert_at_cursor) {
    if (!plug || raw.empty()) return false;
    const auto imp = import_from_text_or_file(raw, kIsFx);
    if (imp.handled) {
        if (imp.saved_to_user_dir) plug->refresh_ui_presets();
        if (imp.ok) {
            if (imp.is_native_aethel && !imp.aethel_entry.formula.empty()) {
                plug->load_formula_entry(imp.aethel_entry, false);
                plug->editor_focused = false;
                plug->stage_view = AethelFormelPlug::StageView::Flow;
                plug->flow_gen = 0;
                plug->set_toast(imp.summary.c_str(), 2.8f);
                return true;
            }
            plug->editor_text = imp.formula;
            plug->cursor_pos = plug->editor_text.size();
            plug->active_name = imp.title;
            plug->active_notes = imp.notes;
            plug->editor_focused = false;
            plug->stage_view = AethelFormelPlug::StageView::Flow; // Reveal clean structured modular rack!
            plug->flow_gen = 0;
            if (plug->compile_and_apply(plug->editor_text, true, true)) {
                plug->set_toast(imp.summary.c_str(), 2.8f);
            } else {
                plug->set_toast("IMPORT COMPILE ERROR — EDIT IN TERMINAL", 2.4f);
            }
            return true;
        }
        plug->set_toast(imp.summary.c_str(), 2.4f);
        return true;
    }
    if (insert_at_cursor) {
        plug->cursor_pos = std::min(plug->cursor_pos, plug->editor_text.size());
        plug->editor_text.insert(plug->cursor_pos, raw);
        plug->cursor_pos += raw.size();
        plug->flow_gen = 0;
        if (plug->compile_and_apply(plug->editor_text, true, true)) {
            plug->set_toast("PASTED & COMPILED");
        }
    } else {
        plug->editor_text = raw;
        plug->cursor_pos = plug->editor_text.size();
        plug->editor_focused = true;
        plug->flow_gen = 0;
        if (plug->compile_and_apply(plug->editor_text, true, true)) {
            plug->set_toast("PASTED & COMPILED FROM CLIPBOARD");
        }
    }
    return true;
}

inline bool handle_formel_stage_click(AethelFormelPlug *plug, float lx, float ly, Rect, bool shift, bool right_btn, bool dbl) {
    // 0. Stage View Switcher Tabs ([FLOW | SCOPE | XY])
    if (!right_btn) {
        if (plug->r_tab_flow.contains(lx, ly)) {
            plug->stage_view = AethelFormelPlug::StageView::Flow;
            plug->xy_pad.dragging = false;
            return true;
        }
        if (plug->r_tab_scope.contains(lx, ly)) {
            plug->stage_view = AethelFormelPlug::StageView::Scope;
            plug->xy_pad.dragging = false;
            return true;
        }
        if (plug->r_tab_xy.contains(lx, ly)) {
            plug->stage_view = AethelFormelPlug::StageView::XyPad;
            plug->xy_pad.dragging = false;
            return true;
        }
    }

    // 1. Modular 2D XY Vector Pad interaction
    if (plug->stage_view == AethelFormelPlug::StageView::XyPad) {
        auto &xy = plug->xy_pad;
        if (!right_btn && xy.btn_x_axis.contains(lx, ly)) {
            xy.param_x = plug->cycle_xy_param(xy.param_x, xy.param_y);
            xy.clear_trail();
            return true;
        }
        if (!right_btn && xy.btn_y_axis.contains(lx, ly)) {
            xy.param_y = plug->cycle_xy_param(xy.param_y, xy.param_x);
            xy.clear_trail();
            return true;
        }
        if (xy.plot_rect.contains(lx, ly)) {
            const uint32_t px = static_cast<uint32_t>(xy.param_x);
            const uint32_t py = static_cast<uint32_t>(xy.param_y);
            if (right_btn || dbl) {
                const double dx = plug->param_def(xy.param_x);
                const double dy = plug->param_def(xy.param_y);
                plug->store_param_val(px, dx);
                plug->store_param_val(py, dy);
                plug->ui_queue.push({UiParamEvent::Begin, px, dx});
                plug->ui_queue.push({UiParamEvent::Change, px, dx});
                plug->ui_queue.push({UiParamEvent::End, px, dx});
                plug->ui_queue.push({UiParamEvent::Begin, py, dy});
                plug->ui_queue.push({UiParamEvent::Change, py, dy});
                plug->ui_queue.push({UiParamEvent::End, py, dy});
                xy.clear_trail();
                return true;
            }
            xy.dragging = true;
            xy.drag_anchor_x = lx;
            xy.drag_anchor_y = ly;
            xy.drag_val_x = plug->get_param_val(px);
            xy.drag_val_y = plug->get_param_val(py);
            plug->ui_queue.push({UiParamEvent::Begin, px, xy.drag_val_x});
            plug->ui_queue.push({UiParamEvent::Begin, py, xy.drag_val_y});
            if (!shift) apply_formel_xy_at(plug, lx, ly, false);
            return true;
        }
    }

    // 2. Modular Signal-Flow Header Action Keys ([SWAP V] / [+ ADD] / [BYPASS]) & Tile Interaction:
    //    - Click [SWAP V] -> unified Category-Tab Dropdown (QUICK 1:1 swaps + spliceable Library formulas!)
    //    - Click [+ ADD]  -> unified Category-Tab Dropdown (insert 1 flat FX stage after selected tile!)
    //    - Double-Click swappable tile -> instant blind 1-click component cycle!
    //    - Click [BYPASS] (or Right-Click bypassable tile) -> live zero-click Stage Bypass!
    if (plug->stage_view == AethelFormelPlug::StageView::Flow) {
        if (!right_btn && plug->flow_sel_idx >= 0) {
            if (plug->r_btn_flow_left.w > 1.0f && plug->r_btn_flow_left.contains(lx, ly)) {
                plug->editor_focused = false;
                plug->reorder_stage(plug->flow_sel_idx, -1);
                return true;
            }
            if (plug->r_btn_flow_right.w > 1.0f && plug->r_btn_flow_right.contains(lx, ly)) {
                plug->editor_focused = false;
                plug->reorder_stage(plug->flow_sel_idx, +1);
                return true;
            }
            if (plug->r_btn_flow_swap.w > 1.0f && plug->r_btn_flow_swap.contains(lx, ly)) {
                plug->editor_focused = false;
                plug->open_stage_swap_picker(plug->flow_sel_idx);
                return true;
            }
            if (plug->r_btn_flow_add.w > 1.0f && plug->r_btn_flow_add.contains(lx, ly)) {
                plug->editor_focused = false;
                plug->open_stage_add_picker(plug->flow_sel_idx);
                return true;
            }
            if (plug->r_btn_flow_byp.w > 1.0f && plug->r_btn_flow_byp.contains(lx, ly)) {
                plug->editor_focused = false;
                plug->toggle_stage_bypass(plug->flow_sel_idx);
                return true;
            }
            if (plug->r_btn_flow_rm.w > 1.0f && plug->r_btn_flow_rm.contains(lx, ly)) {
                plug->editor_focused = false;
                plug->remove_selected_stage(plug->flow_sel_idx);
                return true;
            }
        }
        const int hit = plug->flow_graph.hit_test(lx, ly);
        if (hit >= 0) {
            plug->editor_focused = false;
            if (right_btn) {
                plug->flow_sel_idx = hit;
                plug->toggle_stage_bypass(hit);
                return true;
            }
            if (dbl && plug->flow_graph.nodes[static_cast<size_t>(hit)].swappable) {
                plug->flow_sel_idx = hit;
                plug->swap_stage_component(hit);
                return true;
            }
            plug->flow_sel_idx = (plug->flow_sel_idx == hit) ? -1 : hit;
            return true;
        }
    }

    if (right_btn) return false;
    if (plug->r_btn_paste.contains(lx, ly)) {
        std::string clip = read_clipboard_text();
        if (!clip.empty()) {
            apply_pasted_or_dropped_input(plug, clip, false);
        } else {
            plug->set_toast("CLIPBOARD EMPTY");
        }
        return true;
    }
    if (plug->r_btn_copy.contains(lx, ly)) {
        write_clipboard_text(plug->editor_text);
        plug->set_toast("FORMULA COPIED TO CLIPBOARD");
        return true;
    }
    if (plug->r_btn_apply.contains(lx, ly)) {
        if (plug->compile_and_apply(plug->editor_text, false, false)) {
            plug->set_toast("COMPILED & SWAPPED LOCK-FREE");
        }
        return true;
    }
    if (plug->r_btn_clr.contains(lx, ly)) {
        plug->editor_text.clear();
        plug->cursor_pos = 0;
        plug->editor_focused = true;
        plug->set_toast("CLEARED — TYPE FORMULA OR CLICK PASTE");
        return true;
    }
    if (plug->r_btn_live.contains(lx, ly)) {
        plug->live_watch = !plug->live_watch;
        if (plug->live_watch) plug->init_live_watch_mtimes();
        plug->set_toast(plug->live_watch ? "LIVE FILE WATCH: ON (LIVE.AETHEL)" : "LIVE FILE WATCH: OFF");
        return true;
    }
    if (plug->r_btn_save.contains(lx, ly)) {
        if (plug->editor_text.empty() || !plug->last_compile_ok) {
            plug->set_toast("CANNOT SAVE INVALID OR EMPTY FORMULA");
            return true;
        }
        FormelEntry entry{};
        int existing_user = 0;
        for (const auto &it : plug->library) {
            if (it.name.rfind("USER /", 0) == 0) ++existing_user;
        }
        char nm[64]{};
        std::snprintf(nm, sizeof(nm), "USER %02d", existing_user + 1);
        entry.name    = nm;
        entry.formula = plug->editor_text;
        entry.notes   = plug->active_notes.empty() ? "Saved from X01 Aethel FORMEL editor." : plug->active_notes;
        entry.os_mode = std::clamp(plug->p_os_mode.load(std::memory_order_relaxed), 0, 3);
        entry.aux1    = plug->p_aux1.load(std::memory_order_relaxed);
        entry.aux2    = plug->p_aux2.load(std::memory_order_relaxed);
        entry.out_db  = plug->p_out.load(std::memory_order_relaxed);
        entry.is_fx   = kIsFx;
        if (append_user_formula(entry)) {
            plug->refresh_ui_presets();
            char msg[80]{};
            std::snprintf(msg, sizeof(msg), "SAVED '%s' -> 99_USER_ARCHIVE.AETHEL", nm);
            plug->set_toast(msg, 2.0f);
        } else {
            plug->set_toast("SAVE FAILED (CHECK PERMISSIONS)");
        }
        return true;
    }
    if (plug->r_btn_scan.contains(lx, ly)) {
        plug->refresh_ui_presets();
        char msg[64]{};
        std::snprintf(msg, sizeof(msg), "FORMELSAMMLUNG SCANNED (%zu FORMULAS)", plug->library.size());
        plug->set_toast(msg);
        return true;
    }
    if (plug->r_editor_box.contains(lx, ly)) {
        plug->editor_focused = true;
        plug->cursor_pos = plug->editor_text.size();
        return true;
    }
    plug->editor_focused = false;
    return false;
}

inline bool handle_formel_key(AethelFormelPlug *plug, uint32_t kc, char ch, bool ctrl, bool) {
    if (!plug->editor_focused) return false;
    auto &s = plug->editor_text;
    plug->cursor_pos = std::min(plug->cursor_pos, s.size());

    if (ctrl) {
        if (ch == 'v') {
            std::string clip = read_clipboard_text();
            if (!clip.empty()) {
                apply_pasted_or_dropped_input(plug, clip, true);
            }
            return true;
        }
        if (ch == 'c') {
            write_clipboard_text(s);
            plug->set_toast("COPIED TO CLIPBOARD");
            return true;
        }
        if (ch == 'a') {
            s.clear();
            plug->cursor_pos = 0;
            return true;
        }
        return false;
    }

    switch (kc) {
        case Key_Escape:
            plug->editor_focused = false;
            return true;
        case Key_Return:
            if (plug->compile_and_apply(s, false, false)) plug->set_toast("APPLIED");
            return true;
        case Key_Backspace:
            if (plug->cursor_pos > 0) {
                s.erase(plug->cursor_pos - 1, 1);
                --plug->cursor_pos;
                plug->compile_and_apply(s, false, false);
            }
            return true;
        case Key_Delete:
            if (plug->cursor_pos < s.size()) {
                s.erase(plug->cursor_pos, 1);
                plug->compile_and_apply(s, false, false);
            }
            return true;
        case Key_Left:
            if (plug->cursor_pos > 0) --plug->cursor_pos;
            return true;
        case Key_Right:
            if (plug->cursor_pos < s.size()) ++plug->cursor_pos;
            return true;
        case Key_Home:
            plug->cursor_pos = 0;
            return true;
        case Key_End:
            plug->cursor_pos = s.size();
            return true;
        default:
            break;
    }

    if (ch >= 32 && ch <= 126 && s.size() < 960) {
        s.insert(plug->cursor_pos, 1, ch);
        ++plug->cursor_pos;
        plug->compile_and_apply(s, false, false);
        return true;
    }
    return false;
}

inline std::unique_ptr<AethelCadUi> build_formel_ui(AethelFormelPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = kIsFx ? "FORMEL FX" : "FORMEL";
    spec.catalog_id = "X01";
    spec.subtitle = kIsFx
        ? "REAL-TIME MATH DSP FX  /  AUTO-SLIDERS  /  ADAA + 8X POLYPHASE"
        : "8-VOICE MATH DSP SYNTH  /  AUTO-SLIDERS  /  ADAA + 8X POLYPHASE";
    spec.param_count = kParamCount;
    spec.accent  = Color::hex(0xE04A2E); // Braun Signal Vermilion
    spec.accent2 = Color::hex(0x52B6D6); // Oscilloscope Lab Cyan
    spec.is_instrument = !kIsFx;
    spec.default_width = 860;
    spec.default_height = 560;
    spec.preferred_slider_cols = 3;
    spec.col_headers[0] = "FORMULA VARIABLES I";
    spec.col_headers[1] = "FORMULA VARIABLES II";
    spec.col_headers[2] = kIsFx ? "STAGE & GAIN" : "ENVELOPE & GAIN";

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_OS_MODE;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kOsModeLabels[i];

    // 3x3 layout fills left-to-right per row:
    //   Row 0: P1 (col 0), P4 (col 1), P7 AUX1 (col 2)
    //   Row 1: P2 (col 0), P5 (col 1), P8 AUX2 (col 2)
    //   Row 2: P3 (col 0), P6 (col 1), P9 OUT  (col 2)
    const auto &r_aux1 = kIsFx ? kFxParamRanges[pid_AUX1] : kSynthParamRanges[pid_AUX1];
    const auto &r_aux2 = kIsFx ? kFxParamRanges[pid_AUX2] : kSynthParamRanges[pid_AUX2];
    const auto &r_out  = kIsFx ? kFxParamRanges[pid_OUT]  : kSynthParamRanges[pid_OUT];

    spec.sliders = {
        {pid_P1,   "VAR 1", 0.0, 1.0, 0.5, false, "AUTO-MAPPED FORMULA VARIABLE 1"},
        {pid_P4,   "VAR 4", 0.0, 1.0, 0.5, false, "AUTO-MAPPED FORMULA VARIABLE 4"},
        {pid_AUX1, kIsFx ? "IN DRIVE" : "ENV ATTACK", r_aux1.min_v, r_aux1.max_v, r_aux1.def_v, kIsFx,
                   kIsFx ? "PRE-FORMULA INPUT DRIVE (-24..+24 DB)" : "BUILT-IN ENV ATTACK (0.5MS..1.5S)"},

        {pid_P2,   "VAR 2", 0.0, 1.0, 0.5, false, "AUTO-MAPPED FORMULA VARIABLE 2"},
        {pid_P5,   "VAR 5", 0.0, 1.0, 0.5, false, "AUTO-MAPPED FORMULA VARIABLE 5"},
        {pid_AUX2, kIsFx ? "WET MIX" : "ENV DECAY", r_aux2.min_v, r_aux2.max_v, r_aux2.def_v, false,
                   kIsFx ? "PHASE-CLEAN WET / DRY BLEND" : "BUILT-IN ENV DECAY & RELEASE"},

        {pid_P3,   "VAR 3", 0.0, 1.0, 0.5, false, "AUTO-MAPPED FORMULA VARIABLE 3"},
        {pid_P6,   "VAR 6", 0.0, 1.0, 0.5, false, "AUTO-MAPPED FORMULA VARIABLE 6"},
        {pid_OUT,  "OUT GAIN", r_out.min_v, r_out.max_v, r_out.def_v, true, "MASTER OUTPUT CALIBRATION (-24..+12 DB)"}
    };

    // Populate factory presets from plug->library (defaults matched to each formula's ranges!)
    spec.presets = plug->build_preset_list();

    PluginUiCallbacks cb{};
    cb.shell_params = &plug->shell_params;
    cb.get_param = [plug](uint32_t id) { return plug->get_param_val(id); };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double val) {
        if (t == UiParamEvent::Change) plug->store_param_val(id, val);
        plug->ui_queue.push({t, id, val});
    };
    cb.format_param = [plug](uint32_t id, double val, char *buf, size_t sz) {
        fm_param_value_to_text(&plug->plugin, id, val, buf, static_cast<uint32_t>(sz));
    };
    cb.get_param_label = [plug](uint32_t id) -> const char * {
        if (id < 6) {
            const auto &prog = plug->store.active();
            return prog.vars[id].active ? prog.vars[id].name : "-";
        }
        return nullptr;
    };
    cb.get_control_kind = [plug](uint32_t id) -> ControlKind {
        if (id < 6) {
            const auto &prog = plug->store.active();
            if (prog.vars[id].active) return suggest_control_kind(prog.vars[id].name);
            return ControlKind::VernierFader;
        }
        if (id == pid_AUX1 && kIsFx) return ControlKind::PrecisionDial; // FX Input Drive dial
        return ControlKind::VernierFader;
    };
    cb.is_param_highlighted = [plug](uint32_t id) -> bool {
        if (plug->stage_view == AethelFormelPlug::StageView::XyPad && plug->xy_pad.dragging) {
            return static_cast<int>(id) == plug->xy_pad.param_x ||
                   static_cast<int>(id) == plug->xy_pad.param_y;
        }
        if (plug->stage_view == AethelFormelPlug::StageView::Flow) {
            const int active_mod = (plug->flow_hover_idx >= 0) ? plug->flow_hover_idx : plug->flow_sel_idx;
            return plug->flow_graph.module_contains_param(active_mod, static_cast<int>(id));
        }
        return false;
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {
            plug->telemetry.in_peak.load(std::memory_order_relaxed),
            plug->telemetry.out_peak.load(std::memory_order_relaxed)
        };
    };
    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float t) {
        draw_formel_stage(plug, c, s, p, t);
    };
    cb.on_stage_click = [plug](float lx, float ly, Rect s, bool sh, bool rb, bool dbl) {
        return handle_formel_stage_click(plug, lx, ly, s, sh, rb, dbl);
    };
    cb.on_stage_drag = [plug](float lx, float ly, Rect, bool sh) {
        plug->stage_hover_x = lx;
        plug->stage_hover_y = ly;
        if (plug->xy_pad.dragging) {
            apply_formel_xy_at(plug, lx, ly, sh);
        }
    };
    cb.on_stage_up = [plug]() {
        if (plug->xy_pad.dragging) {
            const uint32_t px = static_cast<uint32_t>(plug->xy_pad.param_x);
            const uint32_t py = static_cast<uint32_t>(plug->xy_pad.param_y);
            plug->ui_queue.push({UiParamEvent::End, px, plug->get_param_val(px)});
            plug->ui_queue.push({UiParamEvent::End, py, plug->get_param_val(py)});
            plug->xy_pad.dragging = false;
        }
    };
    cb.on_stage_hover = [plug](float lx, float ly, Rect) {
        plug->stage_hover_x = lx;
        plug->stage_hover_y = ly;
        if (plug->stage_view == AethelFormelPlug::StageView::Flow) {
            plug->flow_hover_idx = plug->flow_graph.hit_test(lx, ly);
        } else {
            plug->flow_hover_idx = -1;
        }
    };
    cb.on_key_down = [plug](uint32_t kc, char ch, bool ctrl, bool sh) {
        return handle_formel_key(plug, kc, ch, ctrl, sh);
    };
    cb.on_file_drop = [plug](const std::string &path) {
        return apply_pasted_or_dropped_input(plug, path, false);
    };
    cb.on_preset_loaded = [plug](int idx) {
        if (idx >= 0 && static_cast<size_t>(idx) < plug->library.size()) {
            plug->load_formula_entry(plug->library[static_cast<size_t>(idx)], false);
            plug->flow_gen = 0;
            plug->set_toast(plug->library[static_cast<size_t>(idx)].name.c_str(), 1.2f);
        }
    };
    if (!kIsFx) {
        cb.on_test_trigger = [plug]() { plug->test_chord_req.store(true, std::memory_order_release); };
        cb.on_panic = [plug]() { plug->panic_req.store(true, std::memory_order_release); };
    }
    auto ui = std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
    plug->ui_raw = ui.get();
    return ui;
}

// ============================================================================
// CLAP GUI / Timer / Posix FD Extensions
// ============================================================================

inline bool fm_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
inline bool fm_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
inline bool fm_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, build_formel_ui(plug));
    return true;
}
inline void fm_gui_destroy(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    if (plug) {
        plug->ui_raw = nullptr;
        plug->gui.reset();
    }
}
inline bool fm_gui_set_scale(const clap_plugin_t *plugin, double scale) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->set_dpi_scale(static_cast<float>(scale));
    return true;
}
inline bool fm_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    return (plug && plug->gui) ? plug->gui->get_size(w, h) : false;
}
inline bool fm_gui_can_resize(const clap_plugin_t *) { return true; }
inline bool fm_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = 860;
    hints->aspect_ratio_height = 560;
    return true;
}
inline bool fm_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
    if (!w || !h) return false;
    *w = std::clamp(*w, 640u, 2240u);
    *h = std::clamp(*h, 464u, 1624u);
    return true;
}
inline bool fm_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    return (plug && plug->gui) ? plug->gui->set_size(w, h) : false;
}
inline bool fm_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    return (plug && plug->gui) ? plug->gui->set_parent(window) : false;
}
inline bool fm_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
inline void fm_gui_suggest_title(const clap_plugin_t *, const char *) {}
inline bool fm_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    return (plug && plug->gui) ? plug->gui->show() : false;
}
inline bool fm_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    return (plug && plug->gui) ? plug->gui->hide() : false;
}

static const clap_plugin_gui_t s_fm_gui = {
    fm_gui_is_api_supported, fm_gui_get_preferred_api, fm_gui_create, fm_gui_destroy,
    fm_gui_set_scale, fm_gui_get_size, fm_gui_can_resize, fm_gui_get_resize_hints,
    fm_gui_adjust_size, fm_gui_set_size, fm_gui_set_parent, fm_gui_set_transient,
    fm_gui_suggest_title, fm_gui_show, fm_gui_hide
};

inline void fm_on_timer(const clap_plugin_t *plugin, clap_id tid) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(tid);
}
static const clap_plugin_timer_support_t s_fm_timer = {fm_on_timer};

inline void fm_on_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_fm_fd = {fm_on_fd};

// ============================================================================
// CLAP Lifecycle & Real-Time Audio Process
// ============================================================================

inline bool fm_init(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    if (plug->host) {
        plug->host_params = static_cast<const clap_host_params_t *>(
            plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    }
    return true;
}
inline void fm_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    fm_gui_destroy(plugin);
    delete static_cast<AethelFormelPlug *>(plugin->plugin_data);
}
inline bool fm_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    plug->sample_rate = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    plug->dsp.set_sample_rate(plug->sample_rate);
    plug->fx_shell.set_base_sample_rate(plug->sample_rate);
    plug->update_smooth_coeff();
    plug->snap_smoothed();
    plug->fft_widget.reset();
    plug->active = true;
    return true;
}
inline void fm_deactivate(const clap_plugin_t *plugin) {
    static_cast<AethelFormelPlug *>(plugin->plugin_data)->active = false;
}
inline bool fm_start_processing(const clap_plugin_t *) { return true; }
inline void fm_stop_processing(const clap_plugin_t *) {}
inline void fm_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->fx_shell.reset();
    plug->snap_smoothed();
    plug->fft_widget.reset();
}

inline clap_process_status fm_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    auto *plug = static_cast<AethelFormelPlug *>(plugin->plugin_data);
    if (!plug || !process) return CLAP_PROCESS_ERROR;

    fm_drain_ui_events(plug, process->out_events);
    if (plug->state_dirty.exchange(false, std::memory_order_acquire)) plug->snap_smoothed();

    if (!kIsFx) {
        if (plug->panic_req.exchange(false, std::memory_order_acquire)) plug->dsp.all_notes_off();
        if (plug->test_chord_req.exchange(false, std::memory_order_acquire)) {
            const auto alloc = static_cast<VoiceAllocMode>(
                std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
            plug->dsp.trigger_test_chord(alloc);
        }
    }

    const auto prog_guard = plug->store.acquire_rt();
    const CompiledFormula &prog = prog_guard.formula();
    if (plug->dsp.sync_program(plug->store.generation(), prog.num_delay_slots)) {
        // Snap parameter smoothers atomically inside the 18ms raised-cosine crossfade -> ZERO preset-switch sweep!
        plug->snap_smoothed();
    }

    // Feed DAW host transport tempo & beat timeline (CLAP transport -> BPM & BEAT built-ins!)
    if (process->transport) {
        const auto *tr = process->transport;
        const double bpm = (tr->flags & CLAP_TRANSPORT_HAS_TEMPO) ? tr->tempo : 120.0;
        const bool playing_beats = ((tr->flags & CLAP_TRANSPORT_IS_PLAYING) != 0) &&
                                   ((tr->flags & CLAP_TRANSPORT_HAS_BEATS_TIMELINE) != 0);
        const double beat = playing_beats
            ? (static_cast<double>(tr->song_pos_beats) / static_cast<double>(CLAP_BEATTIME_FACTOR))
            : 0.0;
        plug->dsp.set_transport(bpm, beat, playing_beats);
    } else {
        plug->dsp.set_transport(120.0, 0.0, false);
    }

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;
    if (nframes == 0) {
        for (uint32_t i = 0; i < nev; ++i) fm_process_event(plug, process->in_events->get(process->in_events, i));
        return CLAP_PROCESS_CONTINUE;
    }
    if (process->audio_outputs_count == 0 || !process->audio_outputs) return CLAP_PROCESS_CONTINUE;
    const uint32_t out_ch = process->audio_outputs[0].channel_count;
    if (out_ch == 0 || !process->audio_outputs[0].data32) return CLAP_PROCESS_CONTINUE;

    float *out_l = process->audio_outputs[0].data32[0];
    float *out_r = (out_ch > 1 && process->audio_outputs[0].data32[1]) ? process->audio_outputs[0].data32[1] : out_l;
    if (!out_l) return CLAP_PROCESS_CONTINUE;

    const float *in_l = nullptr;
    const float *in_r = nullptr;
    if (kIsFx && process->audio_inputs_count > 0 && process->audio_inputs && process->audio_inputs[0].data32) {
        const uint32_t in_ch = process->audio_inputs[0].channel_count;
        if (in_ch > 0) {
            in_l = process->audio_inputs[0].data32[0];
            in_r = (in_ch > 1 && process->audio_inputs[0].data32[1]) ? process->audio_inputs[0].data32[1] : in_l;
        }
    }

    const float c = plug->sm_coeff;
    const int32_t os_mode = std::clamp(plug->p_os_mode.load(std::memory_order_relaxed), 0, 3);
    const bool hq_boost = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    const int eff_os = std::min(3, os_mode + (hq_boost && os_mode < 3 ? 1 : 0));

    const auto routing = static_cast<aethel_dsp::RoutingMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const bool byp = plug->shell_params.bypass.load(std::memory_order_relaxed);
    const bool del = plug->shell_params.delta.load(std::memory_order_relaxed);

    uint32_t ev_idx = 0;
    float pk_in = 0.0f, pk_out = 0.0f, min_gr_db = 0.0f;

    for (uint32_t i = 0; i < nframes; ++i) {
        while (ev_idx < nev) {
            const auto *hdr = process->in_events->get(process->in_events, ev_idx);
            if (hdr && hdr->time > i) break;
            fm_process_event(plug, hdr);
            ++ev_idx;
        }

        for (int k = 0; k < 6; ++k) {
            const float tgt = std::clamp(plug->p_var[k].load(std::memory_order_relaxed) + plug->mod[k], 0.0f, 1.0f);
            plug->sm_var[k] += c * (tgt - plug->sm_var[k]);
        }
        const float t_a1 = clamp_param(pid_AUX1, plug->p_aux1.load(std::memory_order_relaxed) + plug->mod[6], kIsFx);
        const float t_a2 = clamp_param(pid_AUX2, plug->p_aux2.load(std::memory_order_relaxed) + plug->mod[7], kIsFx);
        const float t_ou = clamp_param(pid_OUT,  plug->p_out.load(std::memory_order_relaxed)  + plug->mod[8], kIsFx);
        plug->sm_aux1 += c * (t_a1 - plug->sm_aux1);
        plug->sm_aux2 += c * (t_a2 - plug->sm_aux2);
        plug->sm_out  += c * (t_ou - plug->sm_out);

        float ol = 0.0f, or_ = 0.0f, gr_db = 0.0f;
        if (kIsFx) {
            const float il = in_l ? in_l[i] : 0.0f;
            const float ir = in_r ? in_r[i] : il;
            pk_in = std::max(pk_in, std::max(std::abs(il), std::abs(ir)));
            plug->fx_shell.process_frame(il, ir, routing, byp, del,
                [&](float xl, float xr, float &yl, float &yr) noexcept {
                    plug->dsp.process_fx_sample(prog, xl, xr, plug->sm_var,
                                                plug->sm_aux1, plug->sm_aux2, plug->sm_out,
                                                eff_os, yl, yr, gr_db);
                }, ol, or_);
            pk_out = std::max(pk_out, std::max(std::abs(ol), std::abs(or_)));
        } else {
            plug->dsp.process_synth_sample(prog, plug->sm_var,
                                           plug->sm_aux1, plug->sm_aux2, plug->sm_out,
                                           eff_os, ol, or_, gr_db);
            pk_in  = std::max(pk_in,  std::abs(ol));
            pk_out = std::max(pk_out, std::abs(or_));
            plug->telemetry.push_wave(0.5f * (ol + or_));
        }

        min_gr_db = std::min(min_gr_db, gr_db);
        out_l[i] = ol;
        if (out_ch > 1 && out_r != out_l) out_r[i] = or_;
        plug->fft_widget.push_stereo(ol, or_);
    }

    while (ev_idx < nev) fm_process_event(plug, process->in_events->get(process->in_events, ev_idx++));

    plug->telemetry.in_peak.store(pk_in, std::memory_order_relaxed);
    plug->telemetry.out_peak.store(pk_out, std::memory_order_relaxed);
    plug->telemetry.safety_gr_db.store(min_gr_db, std::memory_order_relaxed);
    plug->telemetry.guard_mode.store(plug->dsp.guard_mode(), std::memory_order_relaxed);
    plug->telemetry.active_voices.store(kIsFx ? 0 : plug->dsp.active_voice_count(), std::memory_order_relaxed);
    plug->telemetry.os_factor.store(1 << eff_os, std::memory_order_relaxed);
    return CLAP_PROCESS_CONTINUE;
}

inline const void *fm_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_fm_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))       return &s_fm_note_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_fm_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_fm_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_fm_latency;
    if (!std::strcmp(id, CLAP_EXT_TAIL))             return &s_fm_tail;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_fm_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_fm_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_fm_fd;
    return nullptr;
}
inline void fm_on_main_thread(const clap_plugin_t *) {}

inline const clap_plugin_t *create_formel_plugin(const clap_host_t *host) {
    auto *plug = new AethelFormelPlug();
    plug->host = host;
    plug->plugin.desc = &s_formel_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = fm_init;
    plug->plugin.destroy = fm_destroy;
    plug->plugin.activate = fm_activate;
    plug->plugin.deactivate = fm_deactivate;
    plug->plugin.start_processing = fm_start_processing;
    plug->plugin.stop_processing = fm_stop_processing;
    plug->plugin.reset = fm_reset;
    plug->plugin.process = fm_process;
    plug->plugin.get_extension = fm_get_extension;
    plug->plugin.on_main_thread = fm_on_main_thread;
    return &plug->plugin;
}

inline uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
inline const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_formel_desc : nullptr;
}
inline const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_formel_desc.id) ? create_formel_plugin(host) : nullptr;
}

static const clap_plugin_factory_t s_fm_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};
#ifdef AETHEL_HAS_CLAP_WRAPPER
inline const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_fm_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // namespace aethel_formel_plug
