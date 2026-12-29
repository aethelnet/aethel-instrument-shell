#include "aethel_transient_dsp.hpp"
#include "audio_core/platform/platform_detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>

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

static constexpr const char *kTransientLv2Uri = "https://aethelburg.network/lv2/aethel-transient";

enum Lv2Port : uint32_t {
    PORT_IN_L = 0, PORT_IN_R = 1, PORT_OUT_L = 2, PORT_OUT_R = 3,
    PORT_ATTACK = 4, PORT_SUSTAIN = 5, PORT_SPEED = 6,
    PORT_FOCUS = 7, PORT_SUB_ANCHOR = 8, PORT_CLIP = 9, PORT_MODE = 10
};

struct AethelTransientLv2 {
    double sr{48000.0};
    const float *in_l{nullptr}, *in_r{nullptr};
    float *out_l{nullptr}, *out_r{nullptr};
    const float *p_att{nullptr}, *p_sus{nullptr}, *p_spd{nullptr};
    const float *p_foc{nullptr}, *p_sub{nullptr}, *p_clp{nullptr}, *p_mode{nullptr};
    aethel_transient::AethelTransientDsp dsp;
};

LV2_Handle lv2_instantiate(const LV2_Descriptor *d, double sr, const char *, const LV2_Feature *const *) {
    if (!d || !d->URI || std::strcmp(d->URI, kTransientLv2Uri) != 0) return nullptr;
    auto *s = new (std::nothrow) AethelTransientLv2();
    if (!s) return nullptr;
    s->sr = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    s->dsp.set_sample_rate(s->sr);
    s->dsp.reset();
    return s;
}

void lv2_connect_port(LV2_Handle h, uint32_t port, void *loc) {
    auto *s = static_cast<AethelTransientLv2 *>(h);
    if (!s) return;
    switch (port) {
        case PORT_IN_L:       s->in_l   = static_cast<const float *>(loc); break;
        case PORT_IN_R:       s->in_r   = static_cast<const float *>(loc); break;
        case PORT_OUT_L:      s->out_l  = static_cast<float *>(loc); break;
        case PORT_OUT_R:      s->out_r  = static_cast<float *>(loc); break;
        case PORT_ATTACK:     s->p_att  = static_cast<const float *>(loc); break;
        case PORT_SUSTAIN:    s->p_sus  = static_cast<const float *>(loc); break;
        case PORT_SPEED:      s->p_spd  = static_cast<const float *>(loc); break;
        case PORT_FOCUS:      s->p_foc  = static_cast<const float *>(loc); break;
        case PORT_SUB_ANCHOR: s->p_sub  = static_cast<const float *>(loc); break;
        case PORT_CLIP:       s->p_clp  = static_cast<const float *>(loc); break;
        case PORT_MODE:       s->p_mode = static_cast<const float *>(loc); break;
        default: break;
    }
}

void lv2_activate(LV2_Handle h) {
    if (auto *s = static_cast<AethelTransientLv2 *>(h)) s->dsp.reset();
}

void lv2_run(LV2_Handle h, uint32_t nframes) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    auto *s = static_cast<AethelTransientLv2 *>(h);
    if (!s || !s->in_l || !s->out_l || nframes == 0) return;
    const float *in_r = s->in_r ? s->in_r : s->in_l;
    const float att  = s->p_att  ? std::clamp(*s->p_att * 0.01f, -1.0f, 1.0f) : 0.22f;
    const float sus  = s->p_sus  ? std::clamp(*s->p_sus * 0.01f, -1.0f, 1.0f) : -0.12f;
    const float spd  = s->p_spd  ? std::clamp(*s->p_spd * 0.01f, 0.0f, 1.0f)  : 0.40f;
    const float foc  = s->p_foc  ? std::clamp(*s->p_foc, 120.0f, 8000.0f)     : 1400.0f;
    const float sub  = s->p_sub  ? std::clamp(*s->p_sub * 0.01f, 0.0f, 1.0f)  : 0.45f;
    const float clp  = s->p_clp  ? std::clamp(*s->p_clp * 0.01f, 0.0f, 1.0f)  : 0.24f;
    const int32_t md = s->p_mode ? std::clamp(static_cast<int32_t>(std::round(*s->p_mode)), 0, 3) : 0;

    for (uint32_t i = 0; i < nframes; ++i) {
        float ol = 0.0f, or_ = 0.0f;
        s->dsp.process_sample(s->in_l[i], in_r[i], att, sus, spd, foc, sub, clp, md, ol, or_);
        s->out_l[i] = ol;
        if (s->out_r && s->out_r != s->out_l) s->out_r[i] = or_;
    }
}

void lv2_deactivate(LV2_Handle) {}
void lv2_cleanup(LV2_Handle h) { delete static_cast<AethelTransientLv2 *>(h); }
const void *lv2_extension_data(const char *) { return nullptr; }

static const LV2_Descriptor s_desc = {
    kTransientLv2Uri, lv2_instantiate, lv2_connect_port, lv2_activate,
    lv2_run, lv2_deactivate, lv2_cleanup, lv2_extension_data
};

} // anonymous namespace

extern "C" {
#if defined(_WIN32)
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const LV2_Descriptor *lv2_descriptor(uint32_t index) {
    return (index == 0) ? &s_desc : nullptr;
}
}
