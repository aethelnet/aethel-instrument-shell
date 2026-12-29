#include "aethel_ode_comp_dsp.hpp"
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

static constexpr const char *kOdeCompLv2Uri = "https://aethelburg.network/lv2/aethel-ode-comp";

enum Lv2Port : uint32_t {
    PORT_IN_L = 0, PORT_IN_R = 1, PORT_OUT_L = 2, PORT_OUT_R = 3,
    PORT_THRESHOLD = 4, PORT_RATIO = 5, PORT_BALLISTIC = 6,
    PORT_COUPLING = 7, PORT_TILT = 8, PORT_MIX = 9, PORT_PROFILE = 10
};

struct AethelOdeCompLv2 {
    double sr{48000.0};
    const float *in_l{nullptr}, *in_r{nullptr};
    float *out_l{nullptr}, *out_r{nullptr};
    const float *p_thresh{nullptr}, *p_ratio{nullptr}, *p_ballistic{nullptr};
    const float *p_coupling{nullptr}, *p_tilt{nullptr}, *p_mix{nullptr}, *p_profile{nullptr};

    float sm[6]{-18.0f, 3.2f, 0.42f, 0.32f, 0.0f, 1.0f};
    float sm_coeff{0.0014f};
    bool need_snap{true};
    aethel_ode_comp::AethelOdeCompDsp dsp;
};

LV2_Handle lv2_instantiate(const LV2_Descriptor *d, double sr, const char *, const LV2_Feature *const *) {
    if (!d || !d->URI || std::strcmp(d->URI, kOdeCompLv2Uri) != 0) return nullptr;
    auto *s = new (std::nothrow) AethelOdeCompLv2();
    if (!s) return nullptr;
    s->sr = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    s->dsp.set_sample_rate(s->sr);
    s->dsp.reset();
    s->sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * static_cast<float>(s->sr)));
    s->need_snap = true;
    return s;
}

void lv2_connect_port(LV2_Handle h, uint32_t port, void *loc) {
    auto *s = static_cast<AethelOdeCompLv2 *>(h);
    if (!s) return;
    switch (port) {
        case PORT_IN_L:      s->in_l = static_cast<const float *>(loc); break;
        case PORT_IN_R:      s->in_r = static_cast<const float *>(loc); break;
        case PORT_OUT_L:     s->out_l = static_cast<float *>(loc); break;
        case PORT_OUT_R:     s->out_r = static_cast<float *>(loc); break;
        case PORT_THRESHOLD: s->p_thresh = static_cast<const float *>(loc); break;
        case PORT_RATIO:     s->p_ratio = static_cast<const float *>(loc); break;
        case PORT_BALLISTIC: s->p_ballistic = static_cast<const float *>(loc); break;
        case PORT_COUPLING:  s->p_coupling = static_cast<const float *>(loc); break;
        case PORT_TILT:      s->p_tilt = static_cast<const float *>(loc); break;
        case PORT_MIX:       s->p_mix = static_cast<const float *>(loc); break;
        case PORT_PROFILE:   s->p_profile = static_cast<const float *>(loc); break;
        default: break;
    }
}

void lv2_activate(LV2_Handle h) {
    auto *s = static_cast<AethelOdeCompLv2 *>(h);
    if (s) { s->dsp.reset(); s->need_snap = true; }
}

void lv2_run(LV2_Handle h, uint32_t n) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    auto *s = static_cast<AethelOdeCompLv2 *>(h);
    if (!s || n == 0 || (!s->out_l && !s->out_r)) return;
    const float *in_l = s->in_l ? s->in_l : s->in_r;
    const float *in_r = s->in_r ? s->in_r : in_l;
    if (!in_l) {
        if (s->out_l) std::memset(s->out_l, 0, sizeof(float) * n);
        if (s->out_r && s->out_r != s->out_l) std::memset(s->out_r, 0, sizeof(float) * n);
        return;
    }

    const float tgt[6] = {
        std::clamp(s->p_thresh ? *s->p_thresh : -18.0f, -36.0f, 0.0f),
        std::clamp(s->p_ratio ? *s->p_ratio : 3.2f, 1.0f, 12.0f),
        std::clamp((s->p_ballistic ? *s->p_ballistic : 42.0f) * 0.01f, 0.0f, 1.0f),
        std::clamp((s->p_coupling ? *s->p_coupling : 32.0f) * 0.01f, 0.0f, 1.0f),
        std::clamp((s->p_tilt ? *s->p_tilt : 0.0f) * 0.01f, -1.0f, 1.0f),
        std::clamp((s->p_mix ? *s->p_mix : 100.0f) * 0.01f, 0.0f, 1.0f)
    };
    const int32_t profile = std::clamp(static_cast<int32_t>(std::round(s->p_profile ? *s->p_profile : 0.0f)), 0, 3);

    if (s->need_snap) {
        for (int k = 0; k < 6; ++k) s->sm[k] = tgt[k];
        s->need_snap = false;
    }

    const float c = s->sm_coeff;
    for (uint32_t i = 0; i < n; ++i) {
        for (int k = 0; k < 6; ++k) s->sm[k] += c * (tgt[k] - s->sm[k]);
        float ol = 0.0f, or_ = 0.0f;
        s->dsp.process_sample(in_l[i], in_r[i],
                              s->sm[0], s->sm[1], s->sm[2],
                              s->sm[3], s->sm[4], s->sm[5],
                              profile, ol, or_);
        if (s->out_l) s->out_l[i] = ol;
        if (s->out_r && s->out_r != s->out_l) s->out_r[i] = or_;
    }
}

void lv2_deactivate(LV2_Handle) {}
void lv2_cleanup(LV2_Handle h) { delete static_cast<AethelOdeCompLv2 *>(h); }
const void *lv2_extension_data(const char *) { return nullptr; }

static const LV2_Descriptor s_desc = {
    kOdeCompLv2Uri, lv2_instantiate, lv2_connect_port, lv2_activate,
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
