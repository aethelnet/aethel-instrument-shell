#include "plugins/aethel_cad_ui/aethel_cad_ui.hpp"
#include "plugins/aethel_cad_ui/aethel_cad_widgets.hpp"
#include "plugins/aethel_cad_ui/aethel_cad_modules.hpp"

#include <cassert>
#include <cmath>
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
#if !defined(_WIN32)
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

        // Smart widget suggestion heuristic
        assert(aethel_ui::modules::suggest_control_kind("cutoff") == ControlKind::PrecisionDial);
        assert(aethel_ui::modules::suggest_control_kind("wet_mix") == ControlKind::VernierFader);
        assert(aethel_ui::modules::suggest_control_kind("env_decay") == ControlKind::VernierFader);

        // Modular XY pad render
        aethel_ui::modules::ModularXyPadWidget xy;
        xy.push_trail(0.3f, 0.4f);
        xy.push_trail(0.62f, 0.71f);
        xy.draw(cv, {16.0f, 16.0f, 340.0f, 180.0f}, pal, 0.62f, 0.71f, "CUTOFF", "RES", "1.4KHZ", "71%", -10.0f, -10.0f);
    }

    std::filesystem::remove_all(tmp_cfg);
    std::printf("[PASS] Aethel CAD Baukasten v3 (Dials, Faders, SignalFlowGraph, TopologyExtractor, XY Pad, FFT, GR, Vectorscope) verified.\n");
    return 0;
}
