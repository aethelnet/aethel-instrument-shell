#include "aethel_formel_dsp.hpp"
#include "audio_core/platform/platform_detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <vector>

extern "C" {
typedef void *LV2_Handle;
typedef struct LV2_Feature { const char *URI; void *data; } LV2_Feature;
typedef struct LV2_Descriptor {
    const char *URI;
    LV2_Handle (*instantiate)(const struct LV2_Descriptor *, double, const char *, const LV2_Feature *const *);
    void (*connect_port)(LV2_Handle, uint32_t, void *);
    void (*activate)(LV2_Handle);
    void (*run)(LV2_Handle, uint32_t);
    void (*deactivate)(LV2_Handle);
    void (*cleanup)(LV2_Handle);
    const void *(*extension_data)(const char *);
} LV2_Descriptor;
}

namespace {

static constexpr const char *kFormelFxLv2Uri = "https://aethelburg.network/lv2/aethel-formel-fx";

enum Lv2Port : uint32_t {
    PORT_IN_L = 0, PORT_IN_R = 1, PORT_OUT_L = 2, PORT_OUT_R = 3,
    PORT_P1 = 4, PORT_P2 = 5, PORT_P3 = 6, PORT_P4 = 7, PORT_P5 = 8, PORT_P6 = 9,
    PORT_IN_DB = 10, PORT_MIX = 11, PORT_OUT_DB = 12, PORT_FORMULA = 13, PORT_OS = 14
};

struct AethelFormelFxLv2 {
    double sr{48000.0};
    const float *in_l{nullptr}, *in_r{nullptr};
    float *out_l{nullptr}, *out_r{nullptr};
    const float *p_v[6]{};
    const float *p_in{nullptr}, *p_mix{nullptr}, *p_out{nullptr}, *p_formula{nullptr}, *p_os{nullptr};

    int active_formula_idx{-1};
    std::vector<aethel_formel::FormelEntry> formulas;
    aethel_formel::CompiledFormula compiled;
    aethel_formel::AethelFormelDsp dsp{true};
};

LV2_Handle lv2_instantiate(const LV2_Descriptor *d, double sr, const char *, const LV2_Feature *const *) {
    if (!d || !d->URI || std::strcmp(d->URI, kFormelFxLv2Uri) != 0) return nullptr;
    auto *s = new (std::nothrow) AethelFormelFxLv2();
    if (!s) return nullptr;
    s->sr = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    s->formulas = aethel_formel::build_factory_formulas(true);
    s->compiled = aethel_formel::FormulaCompiler::compile(s->formulas[0].formula);
    s->active_formula_idx = 0;
    s->dsp.set_sample_rate(s->sr);
    s->dsp.reset();
    return s;
}

void lv2_connect_port(LV2_Handle h, uint32_t port, void *loc) {
    auto *s = static_cast<AethelFormelFxLv2 *>(h);
    if (!s) return;
    if (port >= PORT_P1 && port <= PORT_P6) { s->p_v[port - PORT_P1] = static_cast<const float *>(loc); return; }
    switch (port) {
        case PORT_IN_L:    s->in_l      = static_cast<const float *>(loc); break;
        case PORT_IN_R:    s->in_r      = static_cast<const float *>(loc); break;
        case PORT_OUT_L:   s->out_l     = static_cast<float *>(loc); break;
        case PORT_OUT_R:   s->out_r     = static_cast<float *>(loc); break;
        case PORT_IN_DB:   s->p_in      = static_cast<const float *>(loc); break;
        case PORT_MIX:     s->p_mix     = static_cast<const float *>(loc); break;
        case PORT_OUT_DB:  s->p_out     = static_cast<const float *>(loc); break;
        case PORT_FORMULA: s->p_formula = static_cast<const float *>(loc); break;
        case PORT_OS:      s->p_os      = static_cast<const float *>(loc); break;
        default: break;
    }
}

void lv2_activate(LV2_Handle h) { if (auto *s = static_cast<AethelFormelFxLv2 *>(h)) s->dsp.reset(); }

void lv2_run(LV2_Handle h, uint32_t n) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    auto *s = static_cast<AethelFormelFxLv2 *>(h);
    if (!s || !s->in_l || !s->out_l || n == 0) return;

    const int fidx = std::clamp(static_cast<int>(std::round(s->p_formula ? *s->p_formula : 0.0f)),
                                0, static_cast<int>(s->formulas.size()) - 1);
    if (fidx != s->active_formula_idx) {
        s->active_formula_idx = fidx;
        s->compiled = aethel_formel::FormulaCompiler::compile(s->formulas[static_cast<size_t>(fidx)].formula);
        s->dsp.sync_program(static_cast<uint32_t>(fidx + 1));
    }

    const float *in_r = s->in_r ? s->in_r : s->in_l;
    float pv[6]{};
    for (int i = 0; i < 6; ++i) pv[i] = std::clamp((s->p_v[i] ? *s->p_v[i] : 50.0f) * 0.01f, 0.0f, 1.0f);
    const float idb = std::clamp(s->p_in ? *s->p_in : 0.0f, -24.0f, 24.0f);
    const float mix = std::clamp((s->p_mix ? *s->p_mix : 100.0f) * 0.01f, 0.0f, 1.0f);
    const float odb = std::clamp(s->p_out ? *s->p_out : 0.0f, -24.0f, 12.0f);
    const int osm   = std::clamp(static_cast<int>(std::round(s->p_os ? *s->p_os : 2.0f)), 0, 3);

    for (uint32_t i = 0; i < n; ++i) {
        float ol = 0.0f, or_ = 0.0f, gr = 0.0f;
        s->dsp.process_fx_sample(s->compiled, s->in_l[i], in_r[i], pv, idb, mix, odb, osm, ol, or_, gr);
        s->out_l[i] = ol;
        if (s->out_r && s->out_r != s->out_l) s->out_r[i] = or_;
    }
}

void lv2_deactivate(LV2_Handle) {}
void lv2_cleanup(LV2_Handle h) { delete static_cast<AethelFormelFxLv2 *>(h); }
const void *lv2_extension_data(const char *) { return nullptr; }

static const LV2_Descriptor s_desc = {
    kFormelFxLv2Uri, lv2_instantiate, lv2_connect_port, lv2_activate,
    lv2_run, lv2_deactivate, lv2_cleanup, lv2_extension_data
};
} // namespace

extern "C" {
#if defined(_WIN32)
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const LV2_Descriptor *lv2_descriptor(uint32_t index) { return (index == 0) ? &s_desc : nullptr; }
}
