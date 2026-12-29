#include "aethel_karplus_entry.h"
#include "aethel_karplus_dsp.hpp"
#include "plugins/aethel_cad_ui/aethel_cad_widgets.hpp"
#include "plugins/aethel_cad_ui/aethel_gui_host.hpp"
#include "audio_core/platform/platform_detect.hpp"

#include <clap/clap.h>
#ifdef AETHEL_HAS_CLAP_WRAPPER
#include <clapwrapper/vst3.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

using namespace aethel_karplus;
using namespace aethel_ui;
using namespace aethel_ui::widgets;

namespace {

static const char *s_kp_features[] = {
    CLAP_PLUGIN_FEATURE_INSTRUMENT,
    CLAP_PLUGIN_FEATURE_SYNTHESIZER,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_karplus_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.karplus",
    "Aethel KARPLUS",
    "Aethel Audio",
    "https://odyssey.aethelburg.network",
    "https://github.com/aethelnet/aethel-instrument-shell",
    "https://aethelnet.gumroad.com/",
    "1.0.0",
    "8-Voice Physical-Modeling Waveguide String Synthesizer — Plucked, Mallet, Metallic Dispersion & Helmholtz Bowed Topologies + Modal Body.",
    s_kp_features
};

struct AethelKarplusPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};
    bool active_2x{false};

    std::atomic<float> p_exciter{kParamRanges[pid_EXCITER].def_v};
    std::atomic<float> p_decay{kParamRanges[pid_DECAY].def_v};
    std::atomic<float> p_pick{kParamRanges[pid_PICK_POS].def_v};
    std::atomic<float> p_damping{kParamRanges[pid_DAMPING].def_v};
    std::atomic<float> p_body{kParamRanges[pid_BODY].def_v};
    std::atomic<float> p_tape{kParamRanges[pid_TAPE].def_v};
    std::atomic<int32_t> p_topology{static_cast<int32_t>(kParamRanges[pid_TOPOLOGY].def_v)};
    std::atomic<bool> state_dirty{false};
    std::atomic<bool> test_chord_req{false};
    std::atomic<bool> panic_req{false};

    float mod[6]{};
    float sm_exciter{0.68f}, sm_decay{0.72f}, sm_pick{0.28f};
    float sm_damping{0.32f}, sm_body{0.42f}, sm_tape{0.48f};
    float sm_coeff{0.0014f};

    AethelKarplusDsp dsp;
    aethel_dsp::PolyphaseHalfband2x hb_l, hb_r;
    KarplusTelemetry telemetry;
    FftSpectrumWidget<1024> fft_widget;

    aethel_dsp::ShellParams shell_params;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    void update_smooth_coeff() noexcept {
        const float sr = static_cast<float>(sample_rate > 1.0 ? sample_rate : 48000.0);
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * sr));
    }

    void snap_smoothed() noexcept {
        sm_exciter = p_exciter.load(std::memory_order_relaxed);
        sm_decay   = p_decay.load(std::memory_order_relaxed);
        sm_pick    = p_pick.load(std::memory_order_relaxed);
        sm_damping = p_damping.load(std::memory_order_relaxed);
        sm_body    = p_body.load(std::memory_order_relaxed);
        sm_tape    = p_tape.load(std::memory_order_relaxed);
    }

    double get_param_val(uint32_t id) const noexcept {
        switch (id) {
            case pid_EXCITER:  return p_exciter.load(std::memory_order_relaxed);
            case pid_DECAY:    return p_decay.load(std::memory_order_relaxed);
            case pid_PICK_POS: return p_pick.load(std::memory_order_relaxed);
            case pid_DAMPING:  return p_damping.load(std::memory_order_relaxed);
            case pid_BODY:     return p_body.load(std::memory_order_relaxed);
            case pid_TAPE:     return p_tape.load(std::memory_order_relaxed);
            case pid_TOPOLOGY: return static_cast<double>(p_topology.load(std::memory_order_relaxed));
            default: return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float v = clamp_param(id, val);
        switch (id) {
            case pid_EXCITER:  p_exciter.store(v, std::memory_order_relaxed); break;
            case pid_DECAY:    p_decay.store(v, std::memory_order_relaxed); break;
            case pid_PICK_POS: p_pick.store(v, std::memory_order_relaxed); break;
            case pid_DAMPING:  p_damping.store(v, std::memory_order_relaxed); break;
            case pid_BODY:     p_body.store(v, std::memory_order_relaxed); break;
            case pid_TAPE:     p_tape.store(v, std::memory_order_relaxed); break;
            case pid_TOPOLOGY: p_topology.store(static_cast<int32_t>(std::round(v)), std::memory_order_relaxed); break;
            default: break;
        }
    }
};

// ============================================================================
// CLAP Parameters
// ============================================================================

uint32_t kp_param_count(const clap_plugin_t *) { return kParamCount; }

bool kp_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = idx;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;
    switch (idx) {
        case pid_EXCITER:
            std::strncpy(info->name, "Exciter Tone", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Exciter", CLAP_PATH_SIZE - 1);
            break;
        case pid_DECAY:
            std::strncpy(info->name, "Decay / Sustain", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "String", CLAP_PATH_SIZE - 1);
            break;
        case pid_PICK_POS:
            std::strncpy(info->name, "Pick Position", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Exciter", CLAP_PATH_SIZE - 1);
            break;
        case pid_DAMPING:
            std::strncpy(info->name, "Loop Damping", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "String", CLAP_PATH_SIZE - 1);
            break;
        case pid_BODY:
            std::strncpy(info->name, "Modal Body", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Resonator", CLAP_PATH_SIZE - 1);
            break;
        case pid_TAPE:
            std::strncpy(info->name, "Tape / Stereo", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Output", CLAP_PATH_SIZE - 1);
            break;
        case pid_TOPOLOGY:
            std::strncpy(info->name, "Exciter Topology", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Exciter", CLAP_PATH_SIZE - 1);
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM;
            break;
    }
    return true;
}

bool kp_param_get_value(const clap_plugin_t *plugin, clap_id param_id, double *value) {
    if (!plugin || !value || param_id >= kParamCount) return false;
    *value = static_cast<AethelKarplusPlug *>(plugin->plugin_data)->get_param_val(param_id);
    return true;
}

bool kp_param_value_to_text(const clap_plugin_t *, clap_id param_id, double value, char *buf, uint32_t sz) {
    if (!buf || sz == 0 || param_id >= kParamCount) return false;
    const float v = clamp_param(param_id, value);
    if (param_id == pid_TOPOLOGY) {
        std::snprintf(buf, sz, "%s", kTopologyLabels[std::clamp(static_cast<int>(std::round(v)), 0, 3)]);
    } else if (param_id == pid_PICK_POS) {
        std::snprintf(buf, sz, "%.0f %%", (6.0f + v * 44.0f));
    } else {
        std::snprintf(buf, sz, "%.0f %%", v * 100.0f);
    }
    return true;
}

bool kp_param_text_to_value(const clap_plugin_t *, clap_id param_id, const char *display, double *value) {
    if (!display || !value || param_id >= kParamCount) return false;
    char *endptr = nullptr;
    const double raw = std::strtod(display, &endptr);
    if (endptr == display || !std::isfinite(raw)) return false;
    if (param_id == pid_TOPOLOGY) {
        *value = clamp_param(param_id, raw);
    } else if (param_id == pid_PICK_POS) {
        *value = clamp_param(param_id, (raw > 1.0) ? ((raw - 6.0) / 44.0) : raw);
    } else {
        *value = clamp_param(param_id, (raw > 1.0) ? (raw * 0.01) : raw);
    }
    return true;
}

static void kp_drain_ui_events(AethelKarplusPlug *plug, const clap_output_events_t *out) noexcept {
    UiParamEvent uev{};
    while (plug->ui_queue.pop(uev)) {
        if (uev.type == UiParamEvent::Change) plug->store_param_val(uev.param_id, uev.value);
        if (!out || !out->try_push) continue;
        if (uev.type == UiParamEvent::Begin || uev.type == UiParamEvent::End) {
            clap_event_param_gesture_t g{};
            g.header.size = sizeof(g);
            g.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            g.header.type = (uev.type == UiParamEvent::Begin) ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END;
            g.param_id = uev.param_id;
            out->try_push(out, &g.header);
        } else {
            clap_event_param_value_t pv{};
            pv.header.size = sizeof(pv);
            pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            pv.header.type = CLAP_EVENT_PARAM_VALUE;
            pv.param_id = uev.param_id;
            pv.note_id = -1; pv.port_index = -1; pv.channel = -1; pv.key = -1;
            pv.value = uev.value;
            out->try_push(out, &pv.header);
        }
    }
}

static void kp_process_event(AethelKarplusPlug *plug, const clap_event_header_t *hdr) noexcept {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
    const auto alloc = static_cast<VoiceAllocMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const int32_t topo = plug->p_topology.load(std::memory_order_relaxed);
    const float exc = std::clamp(plug->p_exciter.load(std::memory_order_relaxed) + plug->mod[0], 0.0f, 1.0f);
    const float pick = std::clamp(plug->p_pick.load(std::memory_order_relaxed) + plug->mod[2], 0.0f, 1.0f);
    const float tape = std::clamp(plug->p_tape.load(std::memory_order_relaxed) + plug->mod[5], 0.0f, 1.0f);

    if (hdr->type == CLAP_EVENT_PARAM_VALUE) {
        const auto *ev = reinterpret_cast<const clap_event_param_value_t *>(hdr);
        plug->store_param_val(ev->param_id, ev->value);
    } else if (hdr->type == CLAP_EVENT_PARAM_MOD) {
        const auto *ev = reinterpret_cast<const clap_event_param_mod_t *>(hdr);
        if (ev->param_id < 6 && std::isfinite(ev->amount)) {
            plug->mod[ev->param_id] = static_cast<float>(ev->amount);
        }
    } else if (hdr->type == CLAP_EVENT_NOTE_ON) {
        const auto *nev = reinterpret_cast<const clap_event_note_t *>(hdr);
        plug->dsp.note_on(nev->key, static_cast<float>(nev->velocity), nev->note_id, exc, pick, tape, topo, alloc);
    } else if (hdr->type == CLAP_EVENT_NOTE_OFF) {
        const auto *nev = reinterpret_cast<const clap_event_note_t *>(hdr);
        plug->dsp.note_off(nev->key, nev->note_id);
    } else if (hdr->type == CLAP_EVENT_NOTE_CHOKE) {
        plug->dsp.all_notes_off();
    } else if (hdr->type == CLAP_EVENT_NOTE_EXPRESSION) {
        const auto *eev = reinterpret_cast<const clap_event_note_expression_t *>(hdr);
        if (eev->expression_id == CLAP_NOTE_EXPRESSION_TUNING) {
            plug->dsp.set_note_tuning(eev->note_id, eev->key, static_cast<float>(eev->value));
        }
    } else if (hdr->type == CLAP_EVENT_MIDI) {
        const auto *mev = reinterpret_cast<const clap_event_midi_t *>(hdr);
        const uint8_t st = mev->data[0] & 0xF0u;
        const uint8_t d1 = mev->data[1];
        const uint8_t d2 = mev->data[2];
        if (st == 0x90u && d2 > 0u) {
            plug->dsp.note_on(static_cast<int>(d1), static_cast<float>(d2) / 127.0f, -1, exc, pick, tape, topo, alloc);
        } else if (st == 0x80u || (st == 0x90u && d2 == 0u)) {
            plug->dsp.note_off(static_cast<int>(d1), -1);
        } else if (st == 0xE0u) {
            const int bend14 = (static_cast<int>(d2) << 7) | static_cast<int>(d1);
            plug->dsp.set_pitch_bend((static_cast<float>(bend14 - 8192) / 8192.0f) * 2.0f);
        } else if (st == 0xB0u) {
            if (d1 == 1u) plug->dsp.set_mod_wheel(static_cast<float>(d2) / 127.0f);
            else if (d1 == 64u) plug->dsp.set_sustain_pedal(d2 >= 64u);
            else if (d1 == 120u || d1 == 123u) plug->dsp.all_notes_off();
        }
    }
}

void kp_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    if (!plugin) return;
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    kp_drain_ui_events(plug, out);
    if (in) {
        const uint32_t sz = in->size(in);
        for (uint32_t i = 0; i < sz; ++i) kp_process_event(plug, in->get(in, i));
    }
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel) || !plug->active) {
        plug->snap_smoothed();
    }
}

static const clap_plugin_params_t s_kp_params = {
    kp_param_count, kp_param_get_info, kp_param_get_value,
    kp_param_value_to_text, kp_param_text_to_value, kp_flush
};

// ============================================================================
// Instrument Audio Output Port (0 In, 1 Stereo Out) & MIDI/CLAP Note Input Port
// ============================================================================

uint32_t kp_audio_ports_count(const clap_plugin_t *, bool is_input) { return is_input ? 0u : 1u; }
bool kp_audio_ports_get(const clap_plugin_t *, uint32_t index, bool is_input, clap_audio_port_info_t *info) {
    if (is_input || index > 0 || !info) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    std::strncpy(info->name, "Stereo Out", sizeof(info->name) - 1);
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}
static const clap_plugin_audio_ports_t s_kp_audio_ports = {kp_audio_ports_count, kp_audio_ports_get};

uint32_t kp_note_ports_count(const clap_plugin_t *, bool is_input) { return is_input ? 1u : 0u; }
bool kp_note_ports_get(const clap_plugin_t *, uint32_t index, bool is_input, clap_note_port_info_t *info) {
    if (!is_input || index > 0 || !info) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::strncpy(info->name, "MIDI / CLAP Notes", sizeof(info->name) - 1);
    return true;
}
static const clap_plugin_note_ports_t s_kp_note_ports = {kp_note_ports_count, kp_note_ports_get};

// ============================================================================
// State-v2, Latency & Tail
// ============================================================================

#pragma pack(push, 1)
struct KarplusState {
    uint32_t magic;   // 'AKRP'
    uint32_t version; // 2
    float exciter, decay, pick, damping, body, tape;
    int32_t topology;
    int32_t voice_mode; // 0=POLY8, 1=MONO, 2=UNI2
    uint8_t hq_2x;
    uint8_t reserved[3];
};
#pragma pack(pop)

bool kp_state_save(const clap_plugin_t *plugin, const clap_ostream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    KarplusState st{};
    st.magic      = 0x414B5250u; // 'AKRP'
    st.version    = 2;
    st.exciter    = plug->p_exciter.load(std::memory_order_acquire);
    st.decay      = plug->p_decay.load(std::memory_order_acquire);
    st.pick       = plug->p_pick.load(std::memory_order_acquire);
    st.damping    = plug->p_damping.load(std::memory_order_acquire);
    st.body       = plug->p_body.load(std::memory_order_acquire);
    st.tape       = plug->p_tape.load(std::memory_order_acquire);
    st.topology   = plug->p_topology.load(std::memory_order_acquire);
    st.voice_mode = plug->shell_params.routing.load(std::memory_order_acquire);
    st.hq_2x      = plug->shell_params.hq_2x.load(std::memory_order_acquire) ? 1u : 0u;
    const char *ptr = reinterpret_cast<const char *>(&st);
    int64_t rem = static_cast<int64_t>(sizeof(st));
    while (rem > 0) {
        const int64_t w = stream->write(stream, ptr, rem);
        if (w <= 0) return false;
        ptr += w; rem -= w;
    }
    return true;
}

bool kp_state_load(const clap_plugin_t *plugin, const clap_istream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    KarplusState st{};
    char *ptr = reinterpret_cast<char *>(&st);
    int64_t rem = static_cast<int64_t>(sizeof(st));
    while (rem > 0) {
        const int64_t r = stream->read(stream, ptr, rem);
        if (r <= 0) return false;
        ptr += r; rem -= r;
    }
    if (st.magic != 0x414B5250u || st.version != 2) return false;
    plug->store_param_val(pid_EXCITER,  st.exciter);
    plug->store_param_val(pid_DECAY,    st.decay);
    plug->store_param_val(pid_PICK_POS, st.pick);
    plug->store_param_val(pid_DAMPING,  st.damping);
    plug->store_param_val(pid_BODY,     st.body);
    plug->store_param_val(pid_TAPE,     st.tape);
    plug->store_param_val(pid_TOPOLOGY, st.topology);
    plug->shell_params.routing.store(std::clamp(st.voice_mode, 0, 2), std::memory_order_relaxed);
    plug->shell_params.hq_2x.store(st.hq_2x != 0u, std::memory_order_relaxed);
    plug->state_dirty.store(true, std::memory_order_release);
    if (plug->host && plug->host_params) {
        plug->host_params->rescan(plug->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT);
        plug->host_params->request_flush(plug->host);
    }
    return true;
}

static const clap_plugin_state_t s_kp_state = {kp_state_save, kp_state_load};
uint32_t kp_latency_get(const clap_plugin_t *) { return 0; }
static const clap_plugin_latency_t s_kp_latency = {kp_latency_get};
uint32_t kp_tail_get(const clap_plugin_t *) { return UINT32_MAX; }
static const clap_plugin_tail_t s_kp_tail = {kp_tail_get};

// ============================================================================
// Anti-Skeuomorphic Laboratory CAD Synth UI — Live String Waveguide + Modal FFT
// ============================================================================

static std::unique_ptr<AethelCadUi> create_karplus_ui(AethelKarplusPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "KARPLUS";
    spec.catalog_id = "S01";
    spec.subtitle = "8-VOICE PHYSICAL-MODELING WAVEGUIDE SYNTH  /  MODAL BODY + TAPE";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);   // Braun Signal Vermilion
    spec.accent2 = Color::hex(0x5A7E96);  // Precision Instrument Slate-Blue
    spec.default_light = true;            // Braun Atelier Light default!
    spec.is_instrument = true;            // Synth Shell: POLY8/MONO/UNI2 | HQ | TEST | PANIC | L/R

    spec.presets = {
        {"BERLIN PLUCK",    {0.68, 0.72, 0.28, 0.32, 0.42, 0.48, 0.0}},
        {"DUB CHORD HARP",  {0.54, 0.86, 0.44, 0.46, 0.58, 0.62, 0.0}},
        {"KALIMBA MALLET",  {0.62, 0.58, 0.34, 0.38, 0.68, 0.36, 1.0}},
        {"INDUSTRIAL WIRE", {0.88, 0.80, 0.14, 0.18, 0.74, 0.66, 2.0}},
        {"DARK CELLO BOW",  {0.72, 0.90, 0.38, 0.44, 0.60, 0.54, 3.0}},
        {"SUB BASS STRING", {0.42, 0.64, 0.52, 0.68, 0.36, 0.58, 1.0}}
    };

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_TOPOLOGY;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kTopologyLabels[i];

    spec.xy_pad.enabled = true;
    spec.xy_pad.param_x = pid_PICK_POS;
    spec.xy_pad.param_y = pid_EXCITER;
    spec.xy_pad.x_min = 0.0; spec.xy_pad.x_max = 1.0; spec.xy_pad.x_def = kParamRanges[pid_PICK_POS].def_v;
    spec.xy_pad.y_min = 0.0; spec.xy_pad.y_max = 1.0; spec.xy_pad.y_def = kParamRanges[pid_EXCITER].def_v;
    spec.xy_pad.x_label = "PICK";
    spec.xy_pad.y_label = "TONE";
    spec.xy_pad.plot_bottom_inset = 36.0f;
    spec.xy_pad.plot_width_ratio = 0.60f;

    spec.sliders = {
        {pid_EXCITER,  "EXCITER TONE",    0.0, 1.0, kParamRanges[pid_EXCITER].def_v,  false,
         "P1 EXCITER TONE  /  PLECTRUM BRIGHTNESS, MALLET HARDNESS OR BOW FORCE"},
        {pid_DECAY,    "DECAY / SUSTAIN", 0.0, 1.0, kParamRanges[pid_DECAY].def_v,    false,
         "P2 DECAY  /  PITCH-COMPENSATED WAVEGUIDE T60 RING TIME (0.14S..7.7S)"},
        {pid_PICK_POS, "PICK POSITION",   0.0, 1.0, kParamRanges[pid_PICK_POS].def_v, false,
         "P3 PICK POSITION  /  STRIKE POINT COMB NOTCH (6% BRIDGE TO 50% CENTER)"},
        {pid_DAMPING,  "LOOP DAMPING",    0.0, 1.0, kParamRanges[pid_DAMPING].def_v,  false,
         "P4 LOOP DAMPING  /  HIGH-FREQUENCY STRING LOSS (STEEL TO FELT/NYLON)"},
        {pid_BODY,     "MODAL BODY",      0.0, 1.0, kParamRanges[pid_BODY].def_v,     false,
         "P5 MODAL BODY  /  3-MODE STEREO ACOUSTIC CAVITY + STIFFNESS DISPERSION"},
        {pid_TAPE,     "TAPE / STEREO",   0.0, 1.0, kParamRanges[pid_TAPE].def_v,     false,
         "P6 TAPE / STEREO  /  STEREO STRING DETUNE + WARM ANALOG TAPE CONSOLE"}
    };

    PluginUiCallbacks cb{};
    cb.shell_params = &plug->shell_params;
    cb.get_param = [plug](uint32_t id) { return plug->get_param_val(id); };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double v) {
        plug->ui_queue.push({t, id, v});
        if (t == UiParamEvent::Change) plug->store_param_val(id, v);
    };
    cb.format_param = [](uint32_t id, double v, char *buf, size_t sz) {
        kp_param_value_to_text(nullptr, id, v, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.out_l_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_r_peak.load(std::memory_order_relaxed)};
    };
    cb.on_test_trigger = [plug]() { plug->test_chord_req.store(true, std::memory_order_release); };
    cb.on_panic = [plug]() { plug->panic_req.store(true, std::memory_order_release); };

    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float) {
        const int topo = std::clamp(static_cast<int>(std::round(plug->get_param_val(pid_TOPOLOGY))), 0, 3);
        const float pick = static_cast<float>(plug->get_param_val(pid_PICK_POS));
        const int voices = plug->telemetry.active_voices.load(std::memory_order_relaxed);

        char hdr[96]{};
        std::snprintf(hdr, sizeof(hdr), "WAVEGUIDE // %s // VOICES:%d/8", kTopologyLabels[topo], voices);
        c.draw_text(s.x + 12.0f, s.y + 7.5f, hdr, 6.2f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        const float pad_l = 22.0f;
        const float pad_r = 12.0f;
        const float top_y = s.y + 22.0f;
        const float bot_h = std::max(72.0f, s.h - 46.0f);
        const float avail_w = std::max(260.0f, s.w - pad_l - pad_r);
        const float gap = 24.0f;
        const float str_w = std::floor((avail_w - gap) * 0.64f);
        const float fft_w = std::max(116.0f, avail_w - gap - str_w);

        const Rect str_r{s.x + pad_l, top_y, str_w, bot_h};
        const Rect fft_r{str_r.right() + gap, top_y, fft_w, bot_h};

        // 1. Left CAD Frame: Physical Waveguide String Oscilloscope + Active Note Pills
        c.stroke_rect_sharp(str_r, p.border);
        const float hdr_h = 16.0f;
        const float y_body = str_r.y + hdr_h;
        const float h_body = std::max(24.0f, str_r.bottom() - y_body - 1.0f);
        const float cy = y_body + h_body * 0.5f;

        c.fill_rect(str_r.x + 1.0f, str_r.y + 1.0f, str_r.w - 2.0f, hdr_h - 1.0f, p.bg.with_alpha(220));
        c.draw_hline(str_r.x + 1.0f, str_r.right() - 1.0f, y_body - 1.0f, p.border);
        c.draw_text(str_r.x + 6.0f, str_r.y + 5.0f, "STRING DISPLACEMENT", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);

        // Draw active MIDI note badges in top-right of string viewport!
        float nx = str_r.right() - 6.0f;
        for (int vi = std::min(voices, 6) - 1; vi >= 0; --vi) {
            const int mk = plug->telemetry.active_notes[vi].load(std::memory_order_relaxed);
            if (mk < 0) continue;
            char nbuf[12]{};
            format_midi_note(mk, nbuf, sizeof(nbuf));
            const float pw = 24.0f;
            nx -= pw;
            if (nx > str_r.x + 106.0f) {
                c.fill_rect(nx, str_r.y + 3.0f, pw - 2.0f, 10.0f, p.inv_bg);
                c.draw_text(nx + (pw - 2.0f) * 0.5f, str_r.y + 5.0f, nbuf, 5.1f, p.inv_fg, CadCanvas::Align::Center, 1.0f);
            }
        }

        // Calibrated string length grid (Nut 0% .. Mid 50% .. Bridge 100%)
        for (int g = 1; g < 4; ++g) {
            c.draw_vline(str_r.x + str_r.w * (g * 0.25f), y_body, str_r.bottom() - 1.0f, p.grid_sub);
        }
        c.draw_hline(str_r.x + 1.0f, str_r.right() - 1.0f, cy, p.grid);
        c.draw_text(str_r.x + 4.0f, str_r.bottom() - 10.0f, "BRIDGE", 4.9f, p.text_dim, CadCanvas::Align::Left, 0.85f);
        c.draw_text(str_r.cx(), str_r.bottom() - 10.0f, "NODE 1/2", 4.9f, p.text_dim, CadCanvas::Align::Center, 0.85f);
        c.draw_text(str_r.right() - 4.0f, str_r.bottom() - 10.0f, "NUT", 4.9f, p.text_dim, CadCanvas::Align::Right, 0.85f);

        // Pick strike vertical marker
        const float pick_x = str_r.x + 6.0f + pick * (str_r.w - 12.0f);
        c.draw_dashed_vline(pick_x, y_body + 1.0f, str_r.bottom() - 1.0f, 3.0f, 3.0f, p.accent.with_alpha(150));

        // Live standing-wave displacement trace clamped cleanly at nut & bridge boundary nodes
        float px0 = 0.0f, py0 = 0.0f;
        const float amp_h = h_body * 0.40f;
        for (int i = 0; i < 128; ++i) {
            const float u = static_cast<float>(i) / 127.0f;
            const float w_end = std::sin(3.14159265f * u); // Zero displacement at fixed string endpoints!
            const float s_val = std::clamp(plug->telemetry.wave[i].load(std::memory_order_relaxed), -1.0f, 1.0f);
            const float px = str_r.x + 2.0f + u * (str_r.w - 4.0f);
            const float py = cy - s_val * w_end * amp_h * 1.45f;
            if ((i % 2) == 0 && std::abs(py - cy) > 1.2f) {
                c.draw_vline(px, std::min(cy, py), std::max(cy, py), p.accent.with_alpha(38));
            }
            if (i > 0) {
                c.draw_line_aa(px0, py0, px, py, 0.90f, p.accent);
                // Secondary harmonic ghost shadow
                c.draw_line_aa(px0, cy + (cy - py0) * 0.45f, px, cy + (cy - py) * 0.45f, 0.45f, p.accent2.with_alpha(125));
            }
            px0 = px; py0 = py;
        }
        // Fixed nut & bridge pins
        c.fill_rect(str_r.x + 1.0f, cy - 3.0f, 4.0f, 6.0f, p.text_pri);
        c.fill_rect(str_r.right() - 5.0f, cy - 3.0f, 4.0f, 6.0f, p.text_pri);

        // 2. Right CAD Frame: Live Harmonics / Modal Overtones FFT Spectrum
        plug->fft_widget.update_and_draw(c, fft_r, p, static_cast<float>(plug->sample_rate), true, true, 3.0f, 0.35f);
        c.draw_text(fft_r.x + 6.0f, fft_r.y + 4.5f, "HARMONICS", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

// ============================================================================
// CLAP GUI / Timer / Posix FD Bridge
// ============================================================================

bool kp_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
bool kp_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool kp_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_karplus_ui(plug));
    return plug->gui != nullptr;
}
void kp_gui_destroy(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data)) plug->gui.reset();
}
bool kp_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool kp_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    if (!w || !h) return false;
    if (plug && plug->gui) return plug->gui->get_size(w, h);
    *w = AethelCadUi::kLogicalWidth;
    *h = AethelCadUi::kLogicalHeight;
    return true;
}
bool kp_gui_can_resize(const clap_plugin_t *) { return true; }
bool kp_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = AethelCadUi::kLogicalHeight;
    return true;
}
bool kp_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
    if (!w || !h) return false;
    if (*w == 0 || *h == 0) {
        *w = AethelCadUi::kLogicalWidth;
        *h = AethelCadUi::kLogicalHeight;
        return true;
    }
    *w = std::clamp<uint32_t>(*w, 480u, 2240u);
    *h = std::clamp<uint32_t>(*h, 348u, 1624u);
    return true;
}
bool kp_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool kp_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_parent(window);
}
bool kp_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void kp_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool kp_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->show();
}
bool kp_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_kp_gui = {
    kp_gui_is_api_supported, kp_gui_get_preferred_api, kp_gui_create, kp_gui_destroy,
    kp_gui_set_scale, kp_gui_get_size, kp_gui_can_resize, kp_gui_get_resize_hints,
    kp_gui_adjust_size, kp_gui_set_size, kp_gui_set_parent, kp_gui_set_transient,
    kp_gui_suggest_title, kp_gui_show, kp_gui_hide
};

void kp_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_kp_timer = {kp_on_timer};

void kp_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_kp_fd = {kp_on_posix_fd};

// ============================================================================
// Lifecycle & Sample-Accurate Audio Processing
// ============================================================================

bool kp_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}
void kp_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}
bool kp_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    plug->sample_rate = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    plug->active_2x = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    plug->dsp.set_sample_rate(plug->active_2x ? (plug->sample_rate * 2.0) : plug->sample_rate);
    plug->dsp.reset();
    plug->hb_l.reset();
    plug->hb_r.reset();
    plug->fft_widget.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->update_smooth_coeff();
    plug->snap_smoothed();
    plug->state_dirty.store(false, std::memory_order_release);
    plug->active = true;
    return true;
}
void kp_deactivate(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data)) plug->active = false;
}
bool kp_start_processing(const clap_plugin_t *) { return true; }
void kp_stop_processing(const clap_plugin_t *) {}
void kp_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->hb_l.reset();
    plug->hb_r.reset();
    plug->fft_widget.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->snap_smoothed();
}

clap_process_status kp_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelKarplusPlug *>(plugin->plugin_data);

    kp_drain_ui_events(plug, process->out_events);
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) plug->snap_smoothed();
    if (plug->panic_req.exchange(false, std::memory_order_acq_rel)) plug->dsp.all_notes_off();
    if (plug->test_chord_req.exchange(false, std::memory_order_acq_rel)) plug->dsp.trigger_test_chord();

    // Sync 1x / 2x Oversampling cleanly
    const bool want_2x = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    if (want_2x != plug->active_2x) {
        plug->active_2x = want_2x;
        plug->hb_l.reset();
        plug->hb_r.reset();
        plug->dsp.set_sample_rate(want_2x ? (plug->sample_rate * 2.0) : plug->sample_rate);
    }

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;
    if (nframes == 0) {
        for (uint32_t i = 0; i < nev; ++i) kp_process_event(plug, process->in_events->get(process->in_events, i));
        return CLAP_PROCESS_CONTINUE;
    }
    if (process->audio_outputs_count == 0 || !process->audio_outputs) return CLAP_PROCESS_CONTINUE;
    const uint32_t out_ch = process->audio_outputs[0].channel_count;
    if (out_ch == 0 || !process->audio_outputs[0].data32) return CLAP_PROCESS_CONTINUE;

    float *out_l = process->audio_outputs[0].data32[0];
    float *out_r = (out_ch > 1 && process->audio_outputs[0].data32[1]) ? process->audio_outputs[0].data32[1] : out_l;
    if (!out_l) return CLAP_PROCESS_CONTINUE;

    const auto alloc = static_cast<VoiceAllocMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const float c = plug->sm_coeff;
    uint32_t ev_idx = 0;
    float pk_l = 0.0f, pk_r = 0.0f;

    for (uint32_t i = 0; i < nframes; ++i) {
        // Sample-accurate MIDI / CLAP event dispatch!
        while (ev_idx < nev) {
            const auto *hdr = process->in_events->get(process->in_events, ev_idx);
            if (hdr && hdr->time > i) break;
            kp_process_event(plug, hdr);
            ++ev_idx;
        }

        const float t_exc  = std::clamp(plug->p_exciter.load(std::memory_order_relaxed) + plug->mod[0], 0.0f, 1.0f);
        const float t_dec  = std::clamp(plug->p_decay.load(std::memory_order_relaxed)   + plug->mod[1], 0.0f, 1.0f);
        const float t_pick = std::clamp(plug->p_pick.load(std::memory_order_relaxed)    + plug->mod[2], 0.0f, 1.0f);
        const float t_damp = std::clamp(plug->p_damping.load(std::memory_order_relaxed) + plug->mod[3], 0.0f, 1.0f);
        const float t_body = std::clamp(plug->p_body.load(std::memory_order_relaxed)    + plug->mod[4], 0.0f, 1.0f);
        const float t_tape = std::clamp(plug->p_tape.load(std::memory_order_relaxed)    + plug->mod[5], 0.0f, 1.0f);
        const int32_t topo = plug->p_topology.load(std::memory_order_relaxed);

        plug->sm_exciter += c * (t_exc  - plug->sm_exciter);
        plug->sm_decay   += c * (t_dec  - plug->sm_decay);
        plug->sm_pick    += c * (t_pick - plug->sm_pick);
        plug->sm_damping += c * (t_damp - plug->sm_damping);
        plug->sm_body    += c * (t_body - plug->sm_body);
        plug->sm_tape    += c * (t_tape - plug->sm_tape);

        float ol = 0.0f, or_ = 0.0f;
        if (plug->active_2x) {
            float l0 = 0.0f, r0 = 0.0f, l1 = 0.0f, r1 = 0.0f;
            plug->dsp.process_sample(plug->sm_exciter, plug->sm_decay, plug->sm_pick,
                                     plug->sm_damping, plug->sm_body, plug->sm_tape, topo, alloc, l0, r0);
            plug->dsp.process_sample(plug->sm_exciter, plug->sm_decay, plug->sm_pick,
                                     plug->sm_damping, plug->sm_body, plug->sm_tape, topo, alloc, l1, r1);
            ol  = plug->hb_l.downsample(l0, l1);
            or_ = plug->hb_r.downsample(r0, r1);
        } else {
            plug->dsp.process_sample(plug->sm_exciter, plug->sm_decay, plug->sm_pick,
                                     plug->sm_damping, plug->sm_body, plug->sm_tape, topo, alloc, ol, or_);
        }

        pk_l = std::max(pk_l, std::abs(ol));
        pk_r = std::max(pk_r, std::abs(or_));
        out_l[i] = ol;
        if (out_ch > 1 && out_r != out_l) out_r[i] = or_;
        plug->fft_widget.push_stereo(ol, or_);
    }

    // Drain any trailing events timestamped >= nframes
    while (ev_idx < nev) kp_process_event(plug, process->in_events->get(process->in_events, ev_idx++));

    plug->dsp.publish_telemetry(plug->telemetry, pk_l, pk_r, plug->p_topology.load(std::memory_order_relaxed));
    return CLAP_PROCESS_CONTINUE;
}

const void *kp_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_kp_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))       return &s_kp_note_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_kp_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_kp_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_kp_latency;
    if (!std::strcmp(id, CLAP_EXT_TAIL))             return &s_kp_tail;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_kp_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_kp_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_kp_fd;
    return nullptr;
}
void kp_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_karplus_plugin(const clap_host_t *host) {
    auto *plug = new AethelKarplusPlug();
    plug->host = host;
    plug->plugin.desc = &s_aethel_karplus_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = kp_init;
    plug->plugin.destroy = kp_destroy;
    plug->plugin.activate = kp_activate;
    plug->plugin.deactivate = kp_deactivate;
    plug->plugin.start_processing = kp_start_processing;
    plug->plugin.stop_processing = kp_stop_processing;
    plug->plugin.reset = kp_reset;
    plug->plugin.process = kp_process;
    plug->plugin.get_extension = kp_get_extension;
    plug->plugin.on_main_thread = kp_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_karplus_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_karplus_desc.id) ? create_karplus_plugin(host) : nullptr;
}
static const clap_plugin_factory_t s_kp_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};
#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_kp_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_karplus_init(const char *) { return true; }
void aethel_karplus_deinit(void) {}
const void *aethel_karplus_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_kp_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_kp_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_kp_factory_as_vst3;
#endif
    return nullptr;
}
