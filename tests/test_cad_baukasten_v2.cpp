#include "plugins/aethel_cad_ui/aethel_cad_ui.hpp"
#include "plugins/aethel_cad_ui/aethel_cad_widgets.hpp"
#include "plugins/aethel_cad_ui/aethel_cad_modules.hpp"
#include "plugins/aethel_formel/aethel_formel_dsp.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <vector>

using namespace aethel_ui;
using namespace aethel_ui::widgets;

int main() {
    // Isolate preset/prefs directory into a temp dir so real user config stays untouched
    const auto tmp_cfg = std::filesystem::temp_directory_path() / "aethel_baukasten_v2_test_cfg";
    std::filesystem::remove_all(tmp_cfg);
#if defined(__APPLE__)
    setenv("HOME", tmp_cfg.c_str(), 1);
#elif !defined(_WIN32)
    setenv("XDG_CONFIG_HOME", tmp_cfg.c_str(), 1);
#endif

    // 1. Test PresetStore round-trip + theme preference persistence
    PresetStore::save_theme_pref("P99", true);
    assert(PresetStore::load_theme_pref("P99", false) == true);
    PresetStore::save_theme_pref("P99", false);
    assert(PresetStore::load_theme_pref("P99", true) == false);

    UserPresetEntry saved{};
    assert(PresetStore::save_user_preset("P99", "TEST BERLIN", {0.25, 0.75, 0.50, 2.0}, 1, true, &saved));
    auto loaded = PresetStore::load_user_presets("P99");
    assert(loaded.size() == 1);
    assert(loaded[0].name == "TEST BERLIN");
    assert(loaded[0].routing == 1 && loaded[0].hq_2x == true);
    assert(std::abs(loaded[0].values[1] - 0.75) < 1e-5);
    assert(PresetStore::delete_user_preset(loaded[0].file_path));
    assert(PresetStore::load_user_presets("P99").empty());

    // 2. Test AethelCadUi Preset Dropdown + Save/Load/Delete User Preset via mouse clicks
    double params[4] = {0.20, 0.40, 0.60, 0.0};
    aethel_dsp::ShellParams sp{};
    PluginUiSpec spec{};
    spec.catalog_id = "P99";
    spec.param_count = 4;
    spec.presets = {
        {"FACTORY ONE", {0.20, 0.40, 0.60, 0.0}},
        {"FACTORY TWO", {0.80, 0.15, 0.90, 1.0}}
    };
    spec.sliders = {
        {0, "DRIVE", 0, 1, 0.2, false, nullptr},
        {1, "TONE",  0, 1, 0.4, false, nullptr},
        {2, "MIX",   0, 1, 0.6, false, nullptr}
    };
    PluginUiCallbacks cb{};
    cb.shell_params = &sp;
    cb.get_param = [&](uint32_t id) { return params[id]; };
    cb.send_param = [&](UiParamEvent::Type t, uint32_t id, double v) { if (t == UiParamEvent::Change) params[id] = v; };
    cb.format_param = [](uint32_t, double v, char *b, size_t s) { std::snprintf(b, s, "%.0f%%", v * 100.0); };

    AethelCadUi ui(spec, cb);
    ui.set_viewport_size(640, 464);

    // Mutate state & shell, open dropdown (click x=100, y=49), click Row 0 [+ SAVE CURRENT AS USER PRESET]
    params[0] = 0.91; params[1] = 0.12; sp.routing.store(2); sp.hq_2x.store(true);
    ui.on_mouse_down(100.0f, 49.0f, false, false);
    assert(ui.preset_menu_open());
    ui.on_mouse_down(80.0f, 72.0f, false, false); // Row 0 inside dropdown (y=61..83)
    assert(!ui.preset_menu_open());
    assert(ui.user_preset_count() == 1);

    // Switch to Factory One (click '<' or open menu and click row 1)
    ui.on_mouse_down(100.0f, 49.0f, false, false);
    ui.on_mouse_down(80.0f, 94.0f, false, false); // Factory 01
    assert(std::abs(params[0] - 0.20) < 1e-4);
    sp.routing.store(0); sp.hq_2x.store(false);

    // Re-open menu and load saved User Preset (row 3: y=62+22*3 = 128..150)
    ui.on_mouse_down(100.0f, 49.0f, false, false);
    ui.on_mouse_down(80.0f, 138.0f, false, false);
    assert(std::abs(params[0] - 0.91) < 1e-4);
    assert(sp.routing.load() == 2 && sp.hq_2x.load() == true);

    // Re-open menu and click inline [X] delete button on right edge of user preset row (mr.w=300 -> x~286)
    ui.on_mouse_down(100.0f, 49.0f, false, false);
    ui.on_mouse_down(286.0f, 138.0f, false, false);
    assert(ui.user_preset_count() == 0);

    // 3. Test Scientific CAD Widgets (FFT, GR History, Stereo Vectorscope, Interactive Nodes)
    CadCanvas cv;
    cv.resize(640, 260, 2.0f);
    Palette pal{};

    FftSpectrumWidget<1024> fft;
    for (int i = 0; i < 2048; ++i) {
        const float s = 0.7f * std::sin(6.2831853f * 1000.0f * static_cast<float>(i) / 48000.0f);
        fft.push_stereo(s, s);
    }
    fft.update_and_draw(cv, {32.0f, 16.0f, 280.0f, 120.0f}, pal, 48000.0f);

    GainReductionWidget<128> gr;
    for (int i = 0; i < 128; ++i) {
        gr.push_point(-12.0f, -18.0f, 6.0f * (0.5f + 0.5f * std::sin(i * 0.2f)));
    }
    gr.draw(cv, {340.0f, 16.0f, 140.0f, 120.0f}, pal, 24.0f);

    // Vectorscope phase correlation verification (+1.0 mono vs -1.0 inverted)
    StereoVectorscopeWidget<256> vs;
    for (int i = 0; i < 16000; ++i) {
        const float s = 0.5f * std::sin(6.2831853f * 220.0f * static_cast<float>(i) / 48000.0f);
        vs.push_stereo(s, s);
    }
    assert(vs.correlation() > 0.98f);
    vs.reset();
    for (int i = 0; i < 16000; ++i) {
        const float s = 0.5f * std::sin(6.2831853f * 220.0f * static_cast<float>(i) / 48000.0f);
        vs.push_stereo(s, -s);
    }
    assert(vs.correlation() < -0.98f);
    vs.draw(cv, {492.0f, 16.0f, 136.0f, 120.0f}, pal);

    // Interactive Node Plot coordinate & hit-test round-trip
    InteractiveNodePlot np;
    const Rect plot{32.0f, 16.0f, 360.0f, 140.0f};
    std::vector<PlotNode> nodes = {
        {"1", 120.0f,  +3.5f, 1.2f, 20.0f, 20000.0f, -18.0f, 18.0f, true, false},
        {"2", 2400.0f, -4.2f, 2.4f, 20.0f, 20000.0f, -18.0f, 18.0f, true, true}
    };
    const float n1x = InteractiveNodePlot::hz_to_x(plot, 2400.0f);
    const float n1y = InteractiveNodePlot::db_to_y(plot, -4.2f);
    assert(std::abs(InteractiveNodePlot::x_to_hz(plot, n1x) - 2400.0f) < 1.0f);
    assert(std::abs(InteractiveNodePlot::y_to_db(plot, n1y) - (-4.2f)) < 0.05f);
    assert(np.hit_test(plot, nodes, n1x + 2.0f, n1y - 1.0f) == 1);
    np.draw_nodes(cv, plot, pal, nodes, 1, -1);

    // 4. Test CAD Baukasten v3: PrecisionDial drag, VerticalFader, SignalFlowGraph, FormulaTopologyExtractor & XY Pad
    {
        double dp[3] = {0.5, 0.5, 0.5};
        PluginUiSpec dspec{};
        dspec.catalog_id = "X99";
        dspec.param_count = 3;
        dspec.sliders = {
            {0, "CUTOFF", 0.0, 1.0, 0.5, false, nullptr, ControlKind::PrecisionDial},
            {1, "LEVEL",  0.0, 1.0, 0.5, false, nullptr, ControlKind::VerticalFader},
            {2, "STEPS",  0.0, 1.0, 0.5, false, nullptr, ControlKind::SteppedSwitch, 4}
        };
        PluginUiCallbacks dcb{};
        dcb.get_param = [&](uint32_t id) { return dp[id]; };
        dcb.send_param = [&](UiParamEvent::Type t, uint32_t id, double v) { if (t == UiParamEvent::Change) dp[id] = v; };
        dcb.format_param = [](uint32_t, double v, char *b, size_t s) { std::snprintf(b, s, "%.0f%%", v * 100.0); };
        AethelCadUi dui(dspec, dcb);
        dui.set_viewport_size(640, 464);
        dui.render(0.033f);
        // Drag PrecisionDial (cell 0 at bottom-left, y ~ 365) upward -> value increases smoothly without jump!
        dui.on_mouse_down(80.0f, 370.0f, false, false);
        assert(std::abs(dp[0] - 0.5) < 1e-4); // No abrupt jump on mousedown
        dui.on_mouse_move(80.0f, 330.0f, false);
        assert(dp[0] > 0.75);
        dui.on_mouse_up();

        // Extract modular signal-flow graph from a complex multi-stage synth formula with feedback
        std::array<std::string, 6> vnames = {"cutoff", "res", "drive", "fb", "", ""};
        auto fg = aethel_ui::modules::FormulaTopologyExtractor::extract(
            "s = saw(phase) + 0.5*pulse(phase*0.5); f = ladder(s, cutoff, res); d = adaa_tanh(f * drive); out = comb(d, 12, fb)",
            false, vnames);
        assert(fg.nodes.size() == 4);
        assert(fg.nodes[0].role == aethel_ui::modules::ModuleRole::Source);
        assert(fg.nodes[1].role == aethel_ui::modules::ModuleRole::Filter);
        assert(fg.nodes[2].role == aethel_ui::modules::ModuleRole::Shaper);
        assert(fg.nodes[3].role == aethel_ui::modules::ModuleRole::Bus);
        assert(fg.has_global_feedback);
        assert(fg.module_contains_param(1, 0) && fg.module_contains_param(1, 1)); // cutoff & res inside ladder!
        fg.draw(cv, {16.0f, 16.0f, 520.0f, 160.0f}, pal, 1, -1, 0, 0.65f);
        assert(fg.hit_test(fg.nodes[1].rect.cx(), fg.nodes[1].rect.cy()) == 1);

        // Extract FX 1-liner decomposition
        auto fxg = aethel_ui::modules::FormulaTopologyExtractor::extract("adaa_tanh(drive * lp(x, cutoff))", true, vnames);
        assert(fxg.nodes.size() >= 3);
        assert(fxg.nodes[0].role == aethel_ui::modules::ModuleRole::Input);
        assert(fxg.nodes.back().role == aethel_ui::modules::ModuleRole::Bus);

        // Verify FLOW v3.1: FM port target, Parallel DRY rail + DRY+WET badge, exact statement spans & zero-click BYP rewrite!
        {
            const std::string fm_src =
                "osc1 = sin(tau*ph(freq * ratio[0.5..8=2])); "
                "osc2 = sin(tau*ph((osc1 * index[0.1..10=2.4]) + freq)); "
                "fld3 = adaa_fold(osc2 * fold_amt[0.5..8=2.8]); "
                "out = lp(fld3, cutoff[180..12000=2600], 0.707) * env";
            std::array<std::string, 6> fm_v = {"ratio", "index", "fold_amt", "cutoff", "", ""};
            auto fmg = aethel_ui::modules::FormulaTopologyExtractor::extract(fm_src, false, fm_v);
            assert(fmg.nodes.size() == 4);
            // osc1 -> osc2 is classified as FM!
            assert(!fmg.nodes[1].input_ports.empty() && fmg.nodes[1].input_ports[0] == "FM");
            // fld3 is bypassable with fallback osc2 and exact statement char span inside fm_src!
            assert(fmg.nodes[2].bypassable && fmg.nodes[2].bypass_fallback == "osc2");
            assert(fm_src.substr(fmg.nodes[2].source_char_start,
                                 fmg.nodes[2].source_char_end - fmg.nodes[2].source_char_start)
                       .find("fld3 = adaa_fold") == 0);
            // Bypassing fld3 preserves fold_amt[0.5..8=2.8] declaration so P1..P6 slots never shift!
            const std::string byp_src = aethel_ui::modules::FormulaTopologyExtractor::build_bypassed_formula(
                fm_src, fmg, {fmg.nodes[2].source_stmt}, fm_v);
            assert(byp_src.find("fold_amt[0.5..8=2.8]") != std::string::npos);
            assert(byp_src.find("adaa_fold") == std::string::npos);
            assert(byp_src.find("(osc2)") != std::string::npos);

            // Parallel DRY+WET FX graph (SuperCollider dub resonator pattern)
            const std::string dub_src =
                "filt = bp(adaa_tanh(x * drive[0.5..8=2.2]), cutoff[80..11000=1400], 4.0); "
                "echo = comb(filt, 140, 0.65, 4500); "
                "out = softclip((x * 0.55) + (echo * 0.65))";
            std::array<std::string, 6> dub_v = {"drive", "cutoff", "", "", "", ""};
            auto dbg = aethel_ui::modules::FormulaTopologyExtractor::extract(dub_src, true, dub_v);
            const auto &bus = dbg.nodes.back();
            assert(bus.merge_badge == "DRY+WET");
            bool found_dry_port = false;
            for (const auto &pl : bus.input_ports) if (pl == "DRY") found_dry_port = true;
            assert(found_dry_port);
            dbg.nodes[1].bypassed = true;
            dbg.draw(cv, {16.0f, 16.0f, 520.0f, 160.0f}, pal, 1, -1, 0, 0.55f);
            assert(dbg.hit_test_bypass(dbg.nodes[1].bypass_btn_rect.cx(), dbg.nodes[1].bypass_btn_rect.cy()) == 1);

            // Verify 1-Click Component Swapper full closed-loop cycles across Filter, Shaper, Osc & Delay!
            std::string cur = "osc = saw(ph(freq)); flt = ladder(osc, cutoff[80..11000=1200], res[0.2..3.6=1.4]); sat = adaa_tanh(flt * drive[0.5..6=2]); dly = delay(sat, ms[10..200=65]); out = dly * env";
            std::array<std::string, 6> sw_v = {"cutoff", "res", "drive", "ms", "", ""};
            // 1. Cycle Filter 7 times (v2.0: ladder->diode->sallen_key->lp->bp->hp->notch->ladder) with ranges preserved!
            for (int step = 0; step < 7; ++step) {
                auto g = aethel_ui::modules::FormulaTopologyExtractor::extract(cur, false, sw_v);
                assert(g.nodes[1].swappable);
                std::string nxt, lbl;
                assert(aethel_ui::modules::FormulaTopologyExtractor::cycle_stage_component(cur, g.nodes[1], sw_v, nxt, lbl));
                assert(!lbl.empty() && nxt != cur);
                assert(nxt.find("cutoff[80..11000=1200]") != std::string::npos);
                cur = nxt;
            }
            assert(cur.find("ladder(osc, cutoff[80..11000=1200], ") != std::string::npos);
            assert(cur.find("res[0.2..3.6=1.4]") != std::string::npos);
            // 2. Cycle Shaper 6 times (v2.0: adaa_tanh->hyst->adaa_fold->softclip->crush->slew->adaa_tanh)!
            for (int step = 0; step < 6; ++step) {
                auto g = aethel_ui::modules::FormulaTopologyExtractor::extract(cur, false, sw_v);
                assert(g.nodes[2].swappable);
                std::string nxt, lbl;
                assert(aethel_ui::modules::FormulaTopologyExtractor::cycle_stage_component(cur, g.nodes[2], sw_v, nxt, lbl));
                cur = nxt;
            }
            assert(cur.find("adaa_tanh(") != std::string::npos);
            // 3. Cycle TimeFx 5 times (v2.0: delay->comb->apf->fdn4->pitch->delay)!
            for (int step = 0; step < 5; ++step) {
                auto g = aethel_ui::modules::FormulaTopologyExtractor::extract(cur, false, sw_v);
                assert(g.nodes[3].swappable);
                std::string nxt, lbl;
                assert(aethel_ui::modules::FormulaTopologyExtractor::cycle_stage_component(cur, g.nodes[3], sw_v, nxt, lbl));
                cur = nxt;
            }
            assert(cur.find("delay(") != std::string::npos);
            // 4. Cycle Oscillator 6 times -> saw -> pulse(0.35) -> pulse(0.14) -> tri -> sin -> fold-tri -> saw!
            for (int step = 0; step < 6; ++step) {
                auto g = aethel_ui::modules::FormulaTopologyExtractor::extract(cur, false, sw_v);
                assert(g.nodes[0].swappable);
                std::string nxt, lbl;
                assert(aethel_ui::modules::FormulaTopologyExtractor::cycle_stage_component(cur, g.nodes[0], sw_v, nxt, lbl));
                cur = nxt;
            }
            // 5. Verify WEST-COAST FOLD `sine(phase)` keeps normalized `phase` (never divides by tau!)
            {
                const std::string wcf = "s = sine(phase) + sub[0..1=0.35]*tri(phase*0.5); out = lp(adaa_fold(s*fold[1..9=3.2]), cutoff[120..16000=4800], res[0.6..6=1.4])*env";
                std::array<std::string, 6> wv = {"sub", "fold", "cutoff", "res", "", ""};
                auto wg = aethel_ui::modules::FormulaTopologyExtractor::extract(wcf, false, wv);
                assert(wg.nodes[0].swappable);
                std::string nxt, lbl;
                assert(aethel_ui::modules::FormulaTopologyExtractor::cycle_stage_component(wcf, wg.nodes[0], wv, nxt, lbl));
                assert(nxt.find("tri(phase)") != std::string::npos);
                assert(nxt.find("/tau") == std::string::npos);
            }

            // 6. Verify Unified Contextual Picker & Flat 1-Stage Formula Splicer (SWAP + +ADD + 6-dial cap + 7-stage guardrail)!
            {
                using aethel_formel::FormulaCompiler;
                using aethel_ui::modules::FormulaTopologyExtractor;

                // 6a. Targeted 1:1 quick swap (`replace_stage_with_quick`) across Filter, Shaper & Osc
                const std::string base_synth =
                    "osc = saw(phase); "
                    "flt = ladder(osc, cutoff[100..12000=1800], res[0.2..3.5=1.4]); "
                    "out = flt * env";
                std::array<std::string, 6> bv = {"cutoff", "res", "", "", "", ""};
                auto bg = FormulaTopologyExtractor::extract(base_synth, false, bv);
                std::string q_bp, q_osc;
                assert(FormulaTopologyExtractor::replace_stage_with_quick(base_synth, bg.nodes[1], "bp", bv, q_bp));
                assert(q_bp.find("bp(osc, cutoff[100..12000=1800], res[0.2..3.5=1.4])") != std::string::npos);
                assert(FormulaCompiler::compile(q_bp).valid);
                assert(FormulaTopologyExtractor::replace_stage_with_quick(base_synth, bg.nodes[0], "pwm35", bv, q_osc));
                assert(q_osc.find("pulse(phase, 0.35)") != std::string::npos);
                assert(FormulaCompiler::compile(q_osc).valid);

                // 6b. Flat 1-stage SWAP with a multi-statement FX library formula (ADAA TUBE SAT)
                const std::string tube_fx =
                    "a = x*drive[0.5..18=4.2] + asym[-0.6..0.6=0.14]*x*x; "
                    "out = lp(adaa_tanh(a)/tanh(max(drive,0.5)), tone[800..18000=12000], 0.7)";
                std::string swapped, err;
                assert(FormulaTopologyExtractor::splice_formula_into_stage(
                    base_synth, bg, bg.nodes[1], tube_fx, false, false, bv, swapped, err));
                assert(swapped.find("flt = ") != std::string::npos);
                assert(swapped.find("adaa_tanh") != std::string::npos);
                auto cf_sw = FormulaCompiler::compile(swapped);
                assert(cf_sw.valid && cf_sw.num_vars <= 6);

                // 6c. +ADD after intermediate stage (`flt`) -> inserts `fx1` and rewires `out = fx1 * env`!
                std::string added_mid;
                assert(FormulaTopologyExtractor::splice_formula_into_stage(
                    base_synth, bg, bg.nodes[1], "adaa_fold(x*fold[1..7=2.4])", true, false, bv, added_mid, err));
                assert(added_mid.find("fx1 = adaa_fold((flt)*fold[1..7=2.4])") != std::string::npos);
                assert(added_mid.find("out = fx1 * env") != std::string::npos);
                auto cf_mid = FormulaCompiler::compile(added_mid);
                assert(cf_mid.valid && cf_mid.num_vars == 3);

                // 6d. +ADD after final `out` Bus -> demotes old `out` to `fx1` and writes `out = <flat(fx1)>`!
                std::string added_out;
                assert(FormulaTopologyExtractor::splice_formula_into_stage(
                    base_synth, bg, bg.nodes[2], tube_fx, true, false, bv, added_out, err));
                assert(added_out.find("fx1 = flt * env; out = ") != std::string::npos);
                auto cf_out = FormulaCompiler::compile(added_out);
                assert(cf_out.valid && cf_out.num_vars == 5);

                // 6e. +ADD after FX virtual AUDIO IN root (`source_stmt < 0`) -> prepends `fx1` and rewires `x`!
                const std::string fx_src = "s = adaa_tanh(x*drive[1..6=2]); out = lp(s, tone[400..12000=4000], 0.7)";
                std::array<std::string, 6> fv = {"drive", "tone", "", "", "", ""};
                auto fx_g = FormulaTopologyExtractor::extract(fx_src, true, fv);
                assert(fx_g.nodes[0].source_stmt < 0);
                std::string added_in;
                assert(FormulaTopologyExtractor::splice_formula_into_stage(
                    fx_src, fx_g, fx_g.nodes[0], "hp(x, hpf[30..1200=120], 0.7)", true, false, fv, added_in, err));
                assert(added_in.find("fx1 = hp((x), hpf[30..1200=120], 0.7); s = adaa_tanh(fx1*drive") != std::string::npos);
                assert(FormulaCompiler::compile(added_in).valid);

                // 6f. 6-Dial Overflow Freezing: 6 existing dials + spliced formula with 3 new dials -> total stays strictly <= 6!
                const std::string six_vars =
                    "s = saw(phase) * g1[0.2..1=0.6] + tri(phase*0.5) * g2[0..1=0.3]; "
                    "f = ladder(s, fc[100..9000=1200], res[0.2..3.5=1.4]); "
                    "d = adaa_tanh(f * drv[1..6=2]); "
                    "out = lp(d, hi[800..14000=6000], 0.7) * env";
                std::array<std::string, 6> v6 = {"g1", "g2", "fc", "res", "drv", "hi"};
                auto g6 = FormulaTopologyExtractor::extract(six_vars, false, v6);
                std::string capped;
                assert(FormulaTopologyExtractor::splice_formula_into_stage(
                    six_vars, g6, g6.nodes[2], tube_fx, true, false, v6, capped, err));
                auto cf_cap = FormulaCompiler::compile(capped);
                assert(cf_cap.valid && cf_cap.num_vars == 6); // All 3 excess dials frozen cleanly to defaults!

                // 6g. 7-Stage Guardrail: refuses to grow past 7 stages with clean ASCII toast message!
                const std::string seven_st = "a=x; b=a; c=b; d=c; e=d; f=e; out=f";
                std::array<std::string, 6> empty_v{};
                auto g7 = FormulaTopologyExtractor::extract(seven_st, true, empty_v);
                std::string blocked;
                assert(!FormulaTopologyExtractor::splice_formula_into_stage(
                    seven_st, g7, g7.nodes[1], "adaa_tanh(x*2)", true, false, empty_v, blocked, err));
                assert(err.find("CHAIN FULL") != std::string::npos);

                // 6h. Reusable AethelCadUi::open_picker_menu() renders cleanly, filters tabs, picks & closes on ESC!
                std::string picked_payload;
                std::vector<PickerItem> pitems = {
                    {"QUICK", "SVF BANDPASS", "1:1 SWAP", "Q:bp"},
                    {"CORE",  "ADAA TUBE SAT", "SPLICE FX", "F:tube"},
                    {"DYN",   "VCA COMP", "SPLICE FX", "F:comp"}
                };
                ui.open_picker_menu("SWAP STAGE 'FLT' / PICK MODULE", pitems, "QUICK",
                                    [&](int, const PickerItem &it) { picked_payload = it.payload; },
                                    {180.0f, 80.0f, 58.0f, 18.0f});
                assert(ui.picker_menu_open());
                ui.render(0.016f);
                assert(ui.on_key_down(Key_Escape, 0, false, false));
                assert(!ui.picker_menu_open());

                // 6i. 3-State Spatial Slide ([<] / [>]): A -> B  <-->  A || B (true parallel!)  <-->  B -> A!
                const std::string chain4 =
                    "osc = saw(phase); "
                    "flt = ladder(osc, cutoff[100..12000=1800], res[0.2..3.5=1.4]); "
                    "sat = adaa_tanh(flt * drive[0.5..8=2.4]); "
                    "out = sat * env";
                std::array<std::string, 6> cv4 = {"cutoff", "res", "drive", "", "", ""};
                auto g4 = FormulaTopologyExtractor::extract(chain4, false, cv4);
                assert(g4.nodes.size() == 4);
                assert(FormulaTopologyExtractor::can_move_stage(chain4, g4, g4.nodes[2], -1));
                assert(!FormulaTopologyExtractor::can_move_stage(chain4, g4, g4.nodes[2], +1));
                assert(!FormulaTopologyExtractor::can_move_stage(chain4, g4, g4.nodes[0], +1));

                // Click 1 (< on sat): Serial `flt -> sat`  ==>  TRUE DUAL PARALLEL `flt || sat`!
                std::string step1_par, step2_ser, step3_par, step4_back, mode_lbl;
                int new_stmt = -1;
                assert(FormulaTopologyExtractor::move_stage(chain4, g4, g4.nodes[2], -1, step1_par, err, &new_stmt, &mode_lbl));
                assert(new_stmt == 2); // Selection stays glued to `sat`!
                assert(step1_par.find("flt = ladder(osc, cutoff") != std::string::npos);
                assert(step1_par.find("sat = adaa_tanh(osc * drive") != std::string::npos);
                assert(step1_par.find("((flt + sat) * 0.5)") != std::string::npos);
                assert(FormulaCompiler::compile(step1_par).valid);

                // Click [RM] on `sat` while inside `flt || sat` -> cleanly collapses sum back to `out = flt * env`!
                auto g4p = FormulaTopologyExtractor::extract(step1_par, false, cv4);
                assert(g4p.nodes[3].merge_badge == "SUM");
                std::string rm_from_par;
                assert(FormulaTopologyExtractor::remove_stage(step1_par, g4p, g4p.nodes[2], rm_from_par, err));
                assert(rm_from_par.find("sat =") == std::string::npos);
                assert(rm_from_par.find("out = flt * env") != std::string::npos);
                assert(FormulaCompiler::compile(rm_from_par).valid);

                // Click 2 (< on sat): Parallel `flt || sat`  ==>  Serial `sat -> flt`!
                assert(FormulaTopologyExtractor::move_stage(step1_par, g4p, g4p.nodes[2], -1, step2_ser, err, &new_stmt, &mode_lbl));
                assert(new_stmt == 1); // Selection rides `sat` to stmt 1!
                assert(step2_ser.find("sat = adaa_tanh(osc * drive") != std::string::npos);
                assert(step2_ser.find("flt = ladder(sat, cutoff") != std::string::npos);
                assert(step2_ser.find("out = flt * env") != std::string::npos);
                assert(FormulaCompiler::compile(step2_ser).valid);

                // Click 3 (> on sat): Serial `sat -> flt`  ==>  Parallel `sat || flt`!
                auto g4m = FormulaTopologyExtractor::extract(step2_ser, false, cv4);
                assert(FormulaTopologyExtractor::move_stage(step2_ser, g4m, g4m.nodes[1], +1, step3_par, err, &new_stmt, &mode_lbl));
                assert(new_stmt == 1);
                assert(step3_par.find("((sat + flt) * 0.5)") != std::string::npos);
                assert(FormulaCompiler::compile(step3_par).valid);

                // Click 4 (> on sat): Parallel `sat || flt`  ==>  Back to original Serial `flt -> sat`!
                auto g4p2 = FormulaTopologyExtractor::extract(step3_par, false, cv4);
                assert(FormulaTopologyExtractor::move_stage(step3_par, g4p2, g4p2.nodes[1], +1, step4_back, err, &new_stmt, &mode_lbl));
                assert(new_stmt == 2);
                assert(step4_back.find("flt = ladder(osc, cutoff") != std::string::npos);
                assert(step4_back.find("sat = adaa_tanh(flt * drive") != std::string::npos);
                assert(step4_back.find("out = sat * env") != std::string::npos);
                assert(FormulaCompiler::compile(step4_back).valid);

                // FX 2-stage swap with `out` (ADAA Shaper <-> SVF Lowpass)
                const std::string fx2 = "s = adaa_tanh(x * drive[1..6=2]); out = lp(s, tone[400..12000=4000], 0.7)";
                auto gfx2 = FormulaTopologyExtractor::extract(fx2, true, fv);
                std::string fx2_sw;
                assert(FormulaTopologyExtractor::move_stage(fx2, gfx2, gfx2.nodes[1], +1, fx2_sw, err));
                assert(fx2_sw.find("s = lp(x, tone") != std::string::npos);
                assert(fx2_sw.find("out = adaa_tanh(s * drive") != std::string::npos);
                assert(FormulaCompiler::compile(fx2_sw).valid);

                // Synth swap with `out = lp(...) * env` keeps `* env` VCA anchored at output!
                const std::string syn_env = "osc = saw(phase); sat = adaa_tanh(osc * drive[1..6=2]); out = lp(sat, fc[200..9000=1800], 0.8) * env";
                std::array<std::string, 6> sev = {"drive", "fc", "", "", "", ""};
                auto gse = FormulaTopologyExtractor::extract(syn_env, false, sev);
                std::string syn_sw;
                assert(FormulaTopologyExtractor::move_stage(syn_env, gse, gse.nodes[1], +1, syn_sw, err));
                assert(syn_sw.find("sat = lp(osc, fc") != std::string::npos);
                assert(syn_sw.find("* env") != std::string::npos);
                assert(FormulaCompiler::compile(syn_sw).valid);

                // Parallel DRY+WET guard: refuses swapping `echo` past parallel bus!
                assert(!FormulaTopologyExtractor::can_move_stage(dub_src, dbg, dbg.nodes[2], +1));

                // Clean Stage Remove (`[RM]`): remove `sat` from 4-stage chain -> bridges `flt -> out`!
                std::string rm_mid;
                assert(FormulaTopologyExtractor::can_remove_stage(chain4, g4, g4.nodes[2]));
                assert(!FormulaTopologyExtractor::can_remove_stage(chain4, g4, g4.nodes[0])); // Source locked!
                assert(FormulaTopologyExtractor::remove_stage(chain4, g4, g4.nodes[2], rm_mid, err));
                assert(rm_mid.find("sat =") == std::string::npos);
                assert(rm_mid.find("out = flt * env") != std::string::npos);
                assert(FormulaCompiler::compile(rm_mid).valid);

                // Clean Stage Remove on final DSP `out` (exact inverse of `+ ADD` after `out`!)
                auto g_add_out = FormulaTopologyExtractor::extract(added_out, false, bv);
                std::string rm_out;
                assert(FormulaTopologyExtractor::remove_stage(added_out, g_add_out, g_add_out.nodes.back(), rm_out, err));
                assert(rm_out.find("out = flt * env") != std::string::npos);
                assert(FormulaCompiler::compile(rm_out).valid);
            }
        }

        // Smart widget suggestion heuristic
        assert(aethel_ui::modules::suggest_control_kind("cutoff") == ControlKind::PrecisionDial);
        assert(aethel_ui::modules::suggest_control_kind("wet_mix") == ControlKind::VernierFader);
        assert(aethel_ui::modules::suggest_control_kind("env_decay") == ControlKind::VernierFader);

        // Modular XY pad render
        aethel_ui::modules::ModularXyPadWidget xy;
        xy.push_trail(0.3f, 0.4f);
        xy.push_trail(0.62f, 0.71f);
        xy.draw(cv, {16.0f, 16.0f, 340.0f, 180.0f}, pal, 0.62f, 0.71f, "CUTOFF", "RES", "1.4KHZ", "71%", -10.0f, -10.0f);

        // Live Search Bar in Preset Dropdown & Component Picker (token + compact hyphen-agnostic match + keyboard nav)
        {
            PluginUiSpec sspec{};
            sspec.catalog_id = "TEST_SEARCH";
            sspec.brand = "AETHEL";
            sspec.title = "FORMEL";
            sspec.subtitle = "LIVE SEARCH TEST";
            sspec.param_count = 1;
            sspec.sliders = {{0, "CUTOFF", 0.0, 1.0, 0.5, false, nullptr, ControlKind::PrecisionDial, 0}};
            sspec.presets = {
                {"00 CORE / ADAA TUBE SAT",          {0.10}},
                {"01 SUB / MINIMOOG 3-OSC LADDER",   {0.20}},
                {"01 SUB / TB-303 ACID SQUELCH",     {0.30}},
                {"01 SUB / MS-20 SCREAM SALLEN",     {0.40}},
                {"01 SUB / SH-101 MONO BASS",        {0.50}},
                {"04 EQ / PULTEC EQP-1A TRICK",      {0.55}},
                {"05 DYN / 1176 FET PEAK LIMITER",   {0.60}},
                {"05 DYN / LA-2A OPTICAL LEVELER",   {0.65}},
                {"05 DYN / STUDER A800 TAPE HYST",   {0.70}},
                {"06 SPACE / LEXICON HADAMARD FDN",  {0.80}},
                {"06 SPACE / EMT-140 PLATE",         {0.85}},
                {"06 SPACE / EVENTIDE H3000 PITCH",  {0.90}},
            };
            double p0 = 0.1;
            int loaded_idx = -1;
            PluginUiCallbacks scb{};
            scb.get_param = [&](uint32_t) { return p0; };
            scb.send_param = [&](UiParamEvent::Type, uint32_t, double v) { p0 = v; };
            scb.on_preset_loaded = [&](int idx) { loaded_idx = idx; };

            AethelCadUi sui(sspec, scb);
            sui.set_viewport_size(900, 560);
            sui.set_preset_menu_open(true);
            // Type "ms 20" (space-separated tokens must match "MS-20 SCREAM SALLEN")
            for (char ch : std::string("ms 20")) {
                assert(sui.on_key_down(Key_None, ch, false, false));
            }
            assert(sui.preset_search_query() == "ms 20");
            sui.render(0.016f); // must render cleanly with active search query
            assert(sui.on_key_down(Key_Return, 0, false, false));
            assert(!sui.preset_menu_open());
            assert(loaded_idx == 3);

            // Compact hyphen-free query "tb303" must match "TB-303 ACID SQUELCH"
            sui.set_preset_menu_open(true);
            for (char ch : std::string("tb303")) assert(sui.on_key_down(Key_None, ch, false, false));
            assert(sui.on_key_down(Key_Return, 0, false, false));
            assert(loaded_idx == 2);

            // First Esc clears query (keeps menu open); second Esc closes menu
            sui.set_preset_menu_open(true);
            for (char ch : std::string("la2a")) assert(sui.on_key_down(Key_None, ch, false, false));
            assert(sui.on_key_down(Key_Escape, 0, false, false));
            assert(sui.preset_menu_open() && sui.preset_search_query().empty());
            assert(sui.on_key_down(Key_Escape, 0, false, false));
            assert(!sui.preset_menu_open());

            // Component Picker Live Search (type "fdn" + Enter)
            std::vector<PickerItem> pitems;
            for (int i = 0; i < 12; ++i) {
                pitems.push_back({i < 4 ? "QUICK" : "SPACE",
                                  i == 9 ? "4X4 HADAMARD FDN" : ("MODULE " + std::to_string(i)),
                                  i == 9 ? "REVERB" : "DSP",
                                  "k" + std::to_string(i)});
            }
            int picked_orig = -1;
            sui.open_picker_menu("SWAP STAGE", pitems, "QUICK",
                                 [&](int idx, const PickerItem &) { picked_orig = idx; });
            // Typing "fdn" while on QUICK tab must auto-fallback to ALL and match item 9!
            for (char ch : std::string("fdn")) assert(sui.on_key_down(Key_None, ch, false, false));
            sui.render(0.016f);
            assert(sui.on_key_down(Key_Return, 0, false, false));
            assert(!sui.picker_menu_open());
            assert(picked_orig == 9);
            std::printf("[PASS] Live Preset & Component Picker Search (token/compact/Esc/Enter/auto-ALL) verified.\n");
        }
    }

    std::filesystem::remove_all(tmp_cfg);
    std::printf("[PASS] Aethel CAD Baukasten v3 (Dials, Faders, SignalFlowGraph, TopologyExtractor, XY Pad, FFT, GR, Vectorscope) verified.\n");
    return 0;
}
