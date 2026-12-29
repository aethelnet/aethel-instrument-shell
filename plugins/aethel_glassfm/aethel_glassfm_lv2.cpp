#include "aethel_glassfm_dsp.hpp"
#include "audio_core/platform/platform_detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>

extern "C" {
typedef void *LV2_Handle;
typedef uint32_t LV2_URID;
typedef void *LV2_URID_Map_Handle;

typedef struct LV2_Feature { const char *URI; void *data; } LV2_Feature;

typedef struct {
    LV2_URID_Map_Handle handle;
    LV2_URID (*map)(LV2_URID_Map_Handle handle, const char *uri);
} LV2_URID_Map;

typedef struct {
    uint32_t size;
    uint32_t type;
} LV2_Atom;

typedef struct {
    uint32_t unit;
    uint32_t pad;
} LV2_Atom_Sequence_Body;

typedef struct {
    LV2_Atom atom;
    LV2_Atom_Sequence_Body body;
} LV2_Atom_Sequence;

typedef struct {
    union {
        int64_t frames;
        double beats;
    } time;
    LV2_Atom body;
} LV2_Atom_Event;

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

static constexpr const char *kGlassFmLv2Uri = "https://aethelburg.network/lv2/aethel-glassfm";
static constexpr const char *kUridMapUri    = "http://lv2plug.in/ns/ext/urid#map";
static constexpr const char *kMidiEventUri  = "http://lv2plug.in/ns/ext/midi#MidiEvent";

enum Lv2Port : uint32_t {
    PORT_MIDI_IN = 0,
    PORT_OUT_L   = 1,
    PORT_OUT_R   = 2,
    PORT_INDEX   = 3,
    PORT_RATIO   = 4,
    PORT_DECAY   = 5,
    PORT_FOLD    = 6,
    PORT_TONE    = 7,
    PORT_DRIFT   = 8,
    PORT_TOPO    = 9
};

struct AethelGlassFmLv2 {
    double sr{48000.0};
    LV2_URID midi_event_urid{0};
    const LV2_Atom_Sequence *midi_in{nullptr};
    float *out_l{nullptr}, *out_r{nullptr};
    const float *p_index{nullptr}, *p_ratio{nullptr}, *p_decay{nullptr};
    const float *p_fold{nullptr}, *p_tone{nullptr}, *p_drift{nullptr}, *p_topo{nullptr};

    float sm[6]{0.54f, 0.43f, 0.52f, 0.28f, 0.66f, 0.44f};
    float sm_coeff{0.0014f};
    bool need_snap{true};
    aethel_glassfm::AethelGlassFmDsp dsp;
};

static inline uint32_t atom_pad_size(uint32_t sz) noexcept {
    return (sz + 7u) & (~7u);
}

LV2_Handle lv2_instantiate(const LV2_Descriptor *d, double sr, const char *, const LV2_Feature *const *features) {
    if (!d || !d->URI || std::strcmp(d->URI, kGlassFmLv2Uri) != 0) return nullptr;
    const LV2_URID_Map *map = nullptr;
    if (features) {
        for (int i = 0; features[i]; ++i) {
            if (features[i]->URI && std::strcmp(features[i]->URI, kUridMapUri) == 0) {
                map = static_cast<const LV2_URID_Map *>(features[i]->data);
                break;
            }
        }
    }
    if (!map || !map->map) return nullptr;

    auto *s = new (std::nothrow) AethelGlassFmLv2();
    if (!s) return nullptr;
    s->sr = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    s->midi_event_urid = map->map(map->handle, kMidiEventUri);
    s->dsp.set_sample_rate(s->sr);
    s->dsp.reset();
    s->sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * static_cast<float>(s->sr)));
    s->need_snap = true;
    return s;
}

void lv2_connect_port(LV2_Handle h, uint32_t port, void *loc) {
    auto *s = static_cast<AethelGlassFmLv2 *>(h);
    if (!s) return;
    switch (port) {
        case PORT_MIDI_IN: s->midi_in = static_cast<const LV2_Atom_Sequence *>(loc); break;
        case PORT_OUT_L:   s->out_l   = static_cast<float *>(loc); break;
        case PORT_OUT_R:   s->out_r   = static_cast<float *>(loc); break;
        case PORT_INDEX:   s->p_index = static_cast<const float *>(loc); break;
        case PORT_RATIO:   s->p_ratio = static_cast<const float *>(loc); break;
        case PORT_DECAY:   s->p_decay = static_cast<const float *>(loc); break;
        case PORT_FOLD:    s->p_fold  = static_cast<const float *>(loc); break;
        case PORT_TONE:    s->p_tone  = static_cast<const float *>(loc); break;
        case PORT_DRIFT:   s->p_drift = static_cast<const float *>(loc); break;
        case PORT_TOPO:    s->p_topo  = static_cast<const float *>(loc); break;
        default: break;
    }
}

void lv2_activate(LV2_Handle h) {
    auto *s = static_cast<AethelGlassFmLv2 *>(h);
    if (s) { s->dsp.reset(); s->need_snap = true; }
}

void lv2_run(LV2_Handle h, uint32_t n) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    auto *s = static_cast<AethelGlassFmLv2 *>(h);
    if (!s || n == 0 || (!s->out_l && !s->out_r)) return;

    const float tgt[6] = {
        std::clamp((s->p_index ? *s->p_index : 54.0f) * 0.01f, 0.0f, 1.0f),
        std::clamp((s->p_ratio ? *s->p_ratio : 43.0f) * 0.01f, 0.0f, 1.0f),
        std::clamp((s->p_decay ? *s->p_decay : 52.0f) * 0.01f, 0.0f, 1.0f),
        std::clamp((s->p_fold  ? *s->p_fold  : 28.0f) * 0.01f, 0.0f, 1.0f),
        std::clamp((s->p_tone  ? *s->p_tone  : 66.0f) * 0.01f, 0.0f, 1.0f),
        std::clamp((s->p_drift ? *s->p_drift : 44.0f) * 0.01f, 0.0f, 1.0f)
    };
    const int32_t topo = std::clamp(static_cast<int32_t>(std::round(s->p_topo ? *s->p_topo : 0.0f)), 0, 3);

    if (s->need_snap) {
        for (int k = 0; k < 6; ++k) s->sm[k] = tgt[k];
        s->need_snap = false;
    }

    const uint8_t *ev_cur = nullptr;
    const uint8_t *ev_end = nullptr;
    if (s->midi_in && s->midi_in->atom.size >= sizeof(LV2_Atom_Sequence_Body)) {
        ev_cur = reinterpret_cast<const uint8_t *>(&s->midi_in->body) + sizeof(LV2_Atom_Sequence_Body);
        ev_end = reinterpret_cast<const uint8_t *>(&s->midi_in->body) + s->midi_in->atom.size;
    }

    const float c = s->sm_coeff;
    for (uint32_t i = 0; i < n; ++i) {
        while (ev_cur && (ev_cur + sizeof(LV2_Atom_Event) <= ev_end)) {
            const auto *ev = reinterpret_cast<const LV2_Atom_Event *>(ev_cur);
            if (ev->time.frames > static_cast<int64_t>(i)) break;
            if (ev->body.type == s->midi_event_urid && ev->body.size >= 2u) {
                const uint8_t *msg = reinterpret_cast<const uint8_t *>(ev + 1);
                const uint8_t st = msg[0] & 0xF0u;
                const uint8_t d1 = msg[1];
                const uint8_t d2 = (ev->body.size >= 3u) ? msg[2] : 0u;
                if (st == 0x90u && d2 > 0u) {
                    s->dsp.note_on(static_cast<int>(d1), static_cast<float>(d2) / 127.0f, -1,
                                   aethel_glassfm::VoiceAllocMode::Poly8);
                } else if (st == 0x80u || (st == 0x90u && d2 == 0u)) {
                    s->dsp.note_off(static_cast<int>(d1), -1);
                } else if (st == 0xE0u) {
                    const int b14 = (static_cast<int>(d2) << 7) | static_cast<int>(d1);
                    s->dsp.set_pitch_bend((static_cast<float>(b14 - 8192) / 8192.0f) * 2.0f);
                } else if (st == 0xB0u) {
                    if (d1 == 1u) s->dsp.set_mod_wheel(static_cast<float>(d2) / 127.0f);
                    else if (d1 == 64u) s->dsp.set_sustain_pedal(d2 >= 64u);
                    else if (d1 == 120u || d1 == 123u) s->dsp.all_notes_off();
                }
            }
            ev_cur += sizeof(LV2_Atom_Event) + atom_pad_size(ev->body.size);
        }

        for (int k = 0; k < 6; ++k) s->sm[k] += c * (tgt[k] - s->sm[k]);
        float ol = 0.0f, or_ = 0.0f;
        s->dsp.process_sample(s->sm[0], s->sm[1], s->sm[2], s->sm[3], s->sm[4], s->sm[5],
                              topo, aethel_glassfm::VoiceAllocMode::Poly8, ol, or_);
        if (s->out_l) s->out_l[i] = ol;
        if (s->out_r && s->out_r != s->out_l) s->out_r[i] = or_;
    }
}

void lv2_deactivate(LV2_Handle) {}
void lv2_cleanup(LV2_Handle h) { delete static_cast<AethelGlassFmLv2 *>(h); }
const void *lv2_extension_data(const char *) { return nullptr; }

static const LV2_Descriptor s_desc = {
    kGlassFmLv2Uri, lv2_instantiate, lv2_connect_port, lv2_activate,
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
