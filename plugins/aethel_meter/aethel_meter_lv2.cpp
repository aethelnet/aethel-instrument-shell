#include "aethel_meter_dsp.hpp"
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

static constexpr const char *kMeterLv2Uri = "https://aethelburg.network/lv2/aethel-meter";

enum Lv2Port : uint32_t {
    PORT_IN_L = 0, PORT_IN_R = 1, PORT_OUT_L = 2, PORT_OUT_R = 3,
    PORT_TRIM = 4, PORT_MONO = 5,
    PORT_OUT_INT_LUFS = 6, PORT_OUT_SHORT_LUFS = 7, PORT_OUT_MAX_TP = 8
};

struct AethelMeterLv2 {
    double sr{48000.0};
    const float *in_l{nullptr}, *in_r{nullptr};
    float *out_l{nullptr}, *out_r{nullptr};
    const float *p_trim{nullptr}, *p_mono{nullptr};
    float *o_int{nullptr}, *o_short{nullptr}, *o_tp{nullptr};
    aethel_meter::AethelMeterDsp dsp;
};

LV2_Handle lv2_instantiate(const LV2_Descriptor *d, double sr, const char *, const LV2_Feature *const *) {
    if (!d || !d->URI || std::strcmp(d->URI, kMeterLv2Uri) != 0) return nullptr;
    auto *s = new (std::nothrow) AethelMeterLv2();
    if (!s) return nullptr;
    s->sr = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    s->dsp.set_sample_rate(s->sr);
    s->dsp.reset();
    return s;
}

void lv2_connect_port(LV2_Handle h, uint32_t port, void *loc) {
    auto *s = static_cast<AethelMeterLv2 *>(h);
    if (!s) return;
    switch (port) {
        case PORT_IN_L:           s->in_l    = static_cast<const float *>(loc); break;
        case PORT_IN_R:           s->in_r    = static_cast<const float *>(loc); break;
        case PORT_OUT_L:          s->out_l   = static_cast<float *>(loc); break;
        case PORT_OUT_R:          s->out_r   = static_cast<float *>(loc); break;
        case PORT_TRIM:           s->p_trim  = static_cast<const float *>(loc); break;
        case PORT_MONO:           s->p_mono  = static_cast<const float *>(loc); break;
        case PORT_OUT_INT_LUFS:   s->o_int   = static_cast<float *>(loc); break;
        case PORT_OUT_SHORT_LUFS: s->o_short = static_cast<float *>(loc); break;
        case PORT_OUT_MAX_TP:     s->o_tp    = static_cast<float *>(loc); break;
        default: break;
    }
}

void lv2_activate(LV2_Handle h) {
    if (auto *s = static_cast<AethelMeterLv2 *>(h)) s->dsp.reset();
}

void lv2_run(LV2_Handle h, uint32_t nframes) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    auto *s = static_cast<AethelMeterLv2 *>(h);
    if (!s || !s->in_l || !s->out_l || nframes == 0) return;
    const float *in_r = s->in_r ? s->in_r : s->in_l;
    const float trim = s->p_trim ? std::clamp(*s->p_trim, -12.0f, 12.0f) : 0.0f;
    const float mono = s->p_mono ? std::clamp(*s->p_mono * 0.01f, 0.0f, 1.0f) : 0.0f;
    for (uint32_t i = 0; i < nframes; ++i) {
        float ol = 0.0f, or_ = 0.0f;
        s->dsp.process_sample(s->in_l[i], in_r[i], trim, mono, ol, or_);
        s->out_l[i] = ol;
        if (s->out_r && s->out_r != s->out_l) s->out_r[i] = or_;
    }
    if (s->o_int)   *s->o_int   = s->dsp.integrated_lufs();
    if (s->o_short) *s->o_short = s->dsp.short_term_lufs();
    if (s->o_tp)    *s->o_tp    = s->dsp.max_true_peak_db();
}

void lv2_deactivate(LV2_Handle) {}
void lv2_cleanup(LV2_Handle h) { delete static_cast<AethelMeterLv2 *>(h); }
const void *lv2_extension_data(const char *) { return nullptr; }

static const LV2_Descriptor s_desc = {
    kMeterLv2Uri, lv2_instantiate, lv2_connect_port, lv2_activate,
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
