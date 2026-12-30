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
typedef uint32_t LV2_URID;
typedef void *LV2_URID_Map_Handle;
typedef struct LV2_Feature { const char *URI; void *data; } LV2_Feature;
typedef struct { LV2_URID_Map_Handle handle; LV2_URID (*map)(LV2_URID_Map_Handle, const char *); } LV2_URID_Map;
typedef struct { uint32_t size; uint32_t type; } LV2_Atom;
typedef struct { uint32_t unit; uint32_t pad; } LV2_Atom_Sequence_Body;
typedef struct { LV2_Atom atom; LV2_Atom_Sequence_Body body; } LV2_Atom_Sequence;
typedef struct { union { int64_t frames; double beats; } time; LV2_Atom body; } LV2_Atom_Event;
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

static constexpr const char *kFormelLv2Uri = "https://aethelburg.network/lv2/aethel-formel";
static constexpr const char *kUridMapUri   = "http://lv2plug.in/ns/ext/urid#map";
static constexpr const char *kMidiEventUri = "http://lv2plug.in/ns/ext/midi#MidiEvent";

enum Lv2Port : uint32_t {
    PORT_MIDI_IN = 0, PORT_OUT_L = 1, PORT_OUT_R = 2,
    PORT_P1 = 3, PORT_P2 = 4, PORT_P3 = 5, PORT_P4 = 6, PORT_P5 = 7, PORT_P6 = 8,
    PORT_ATTACK = 9, PORT_DECAY = 10, PORT_OUT_DB = 11, PORT_FORMULA = 12, PORT_OS = 13
};

struct AethelFormelLv2 {
    double sr{48000.0};
    LV2_URID midi_event_urid{0};
    const LV2_Atom_Sequence *midi_in{nullptr};
    float *out_l{nullptr}, *out_r{nullptr};
    const float *p_v[6]{};
    const float *p_att{nullptr}, *p_dec{nullptr}, *p_out{nullptr}, *p_formula{nullptr}, *p_os{nullptr};

    int active_formula_idx{-1};
    std::vector<aethel_formel::FormelEntry> formulas;
    aethel_formel::CompiledFormula compiled;
    aethel_formel::AethelFormelDsp dsp{false};
};

static inline uint32_t atom_pad_size(uint32_t sz) noexcept { return (sz + 7u) & (~7u); }

LV2_Handle lv2_instantiate(const LV2_Descriptor *d, double sr, const char *, const LV2_Feature *const *features) {
    if (!d || !d->URI || std::strcmp(d->URI, kFormelLv2Uri) != 0) return nullptr;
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
    auto *s = new (std::nothrow) AethelFormelLv2();
    if (!s) return nullptr;
    s->sr = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    s->midi_event_urid = map->map(map->handle, kMidiEventUri);
    s->formulas = aethel_formel::build_factory_formulas(false);
    s->compiled = aethel_formel::FormulaCompiler::compile(s->formulas[0].formula);
    s->active_formula_idx = 0;
    s->dsp.set_sample_rate(s->sr);
    s->dsp.reset();
    return s;
}

void lv2_connect_port(LV2_Handle h, uint32_t port, void *loc) {
    auto *s = static_cast<AethelFormelLv2 *>(h);
    if (!s) return;
    if (port >= PORT_P1 && port <= PORT_P6) { s->p_v[port - PORT_P1] = static_cast<const float *>(loc); return; }
    switch (port) {
        case PORT_MIDI_IN: s->midi_in   = static_cast<const LV2_Atom_Sequence *>(loc); break;
        case PORT_OUT_L:   s->out_l     = static_cast<float *>(loc); break;
        case PORT_OUT_R:   s->out_r     = static_cast<float *>(loc); break;
        case PORT_ATTACK:  s->p_att     = static_cast<const float *>(loc); break;
        case PORT_DECAY:   s->p_dec     = static_cast<const float *>(loc); break;
        case PORT_OUT_DB:  s->p_out     = static_cast<const float *>(loc); break;
        case PORT_FORMULA: s->p_formula = static_cast<const float *>(loc); break;
        case PORT_OS:      s->p_os      = static_cast<const float *>(loc); break;
        default: break;
    }
}

void lv2_activate(LV2_Handle h) { if (auto *s = static_cast<AethelFormelLv2 *>(h)) s->dsp.reset(); }

void lv2_run(LV2_Handle h, uint32_t n) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    auto *s = static_cast<AethelFormelLv2 *>(h);
    if (!s || n == 0 || (!s->out_l && !s->out_r)) return;

    const int fidx = std::clamp(static_cast<int>(std::round(s->p_formula ? *s->p_formula : 0.0f)),
                                0, static_cast<int>(s->formulas.size()) - 1);
    if (fidx != s->active_formula_idx) {
        s->active_formula_idx = fidx;
        s->compiled = aethel_formel::FormulaCompiler::compile(s->formulas[static_cast<size_t>(fidx)].formula);
        s->dsp.sync_program(static_cast<uint32_t>(fidx + 1));
    }

    float pv[6]{};
    for (int i = 0; i < 6; ++i) pv[i] = std::clamp((s->p_v[i] ? *s->p_v[i] : 50.0f) * 0.01f, 0.0f, 1.0f);
    const float att = std::clamp((s->p_att ? *s->p_att : 8.0f) * 0.01f, 0.0f, 1.0f);
    const float dec = std::clamp((s->p_dec ? *s->p_dec : 46.0f) * 0.01f, 0.0f, 1.0f);
    const float odb = std::clamp(s->p_out ? *s->p_out : 0.0f, -24.0f, 12.0f);
    const int osm   = std::clamp(static_cast<int>(std::round(s->p_os ? *s->p_os : 2.0f)), 0, 3);

    const uint8_t *ev_cur = nullptr, *ev_end = nullptr;
    if (s->midi_in && s->midi_in->atom.size >= sizeof(LV2_Atom_Sequence_Body)) {
        ev_cur = reinterpret_cast<const uint8_t *>(&s->midi_in->body) + sizeof(LV2_Atom_Sequence_Body);
        ev_end = reinterpret_cast<const uint8_t *>(&s->midi_in->body) + s->midi_in->atom.size;
    }

    for (uint32_t i = 0; i < n; ++i) {
        while (ev_cur && (ev_cur + sizeof(LV2_Atom_Event) <= ev_end)) {
            const auto *ev = reinterpret_cast<const LV2_Atom_Event *>(ev_cur);
            if (ev->time.frames > static_cast<int64_t>(i)) break;
            if (ev->body.type == s->midi_event_urid && ev->body.size >= 2u) {
                const uint8_t *msg = reinterpret_cast<const uint8_t *>(ev + 1);
                const uint8_t st = msg[0] & 0xF0u, d1 = msg[1], d2 = (ev->body.size >= 3u) ? msg[2] : 0u;
                if (st == 0x90u && d2 > 0u) s->dsp.note_on(static_cast<int>(d1), d2 / 127.0f, -1, aethel_formel::VoiceAllocMode::Poly8);
                else if (st == 0x80u || (st == 0x90u && d2 == 0u)) s->dsp.note_off(static_cast<int>(d1), -1);
            }
            ev_cur += sizeof(LV2_Atom_Event) + atom_pad_size(ev->body.size);
        }
        float ol = 0.0f, or_ = 0.0f, gr = 0.0f;
        s->dsp.process_synth_sample(s->compiled, pv, att, dec, odb, osm, ol, or_, gr);
        if (s->out_l) s->out_l[i] = ol;
        if (s->out_r && s->out_r != s->out_l) s->out_r[i] = or_;
    }
}

void lv2_deactivate(LV2_Handle) {}
void lv2_cleanup(LV2_Handle h) { delete static_cast<AethelFormelLv2 *>(h); }
const void *lv2_extension_data(const char *) { return nullptr; }

static const LV2_Descriptor s_desc = {
    kFormelLv2Uri, lv2_instantiate, lv2_connect_port, lv2_activate,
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
