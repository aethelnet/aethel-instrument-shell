#include "aethel_glassfm_entry.h"
#include "aethel_glassfm_dsp.hpp"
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

using namespace aethel_glassfm;
using namespace aethel_ui;
using namespace aethel_ui::widgets;

namespace {

static const char *s_gf_features[] = {
    CLAP_PLUGIN_FEATURE_INSTRUMENT,
    CLAP_PLUGIN_FEATURE_SYNTHESIZER,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_glassfm_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.glassfm",
    "Aethel GLASS FM",
    "Aethel Audio",
    "https://odyssey.aethelburg.network",
    "https://github.com/aethelnet/aethel-instrument-shell",
    "https://aethelnet.gumroad.com/",
    "1.0.0",
    "8-Voice Through-Zero Linear FM & Phase-Distortion Synthesizer — Glass Bell, TZFM Bass, Phase Fold & Metallic Drone Topologies.",
    s_gf_features
};

struct AethelGlassFmPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};
    bool active_2x{false};

    std::atomic<float> p_index{static_cast<float>(kParamRanges[pid_INDEX].def_v)};
    std::atomic<float> p_ratio{static_cast<float>(kParamRanges[pid_RATIO].def_v)};
    std::atomic<float> p_decay{static_cast<float>(kParamRanges[pid_DECAY].def_v)};
    std::atomic<float> p_fold{static_cast<float>(kParamRanges[pid_FOLD].def_v)};
    std::atomic<float> p_tone{static_cast<float>(kParamRanges[pid_TONE].def_v)};
    std::atomic<float> p_drift{static_cast<float>(kParamRanges[pid_DRIFT].def_v)};
    std::atomic<int32_t> p_topology{static_cast<int32_t>(kParamRanges[pid_TOPOLOGY].def_v)};
    std::atomic<bool> state_dirty{false};
    std::atomic<bool> test_chord_req{false};
    std::atomic<bool> panic_req{false};

    float mod[6]{};
    float sm_index{0.54f}, sm_ratio{0.43f}, sm_decay{0.52f};
    float sm_fold{0.28f}, sm_tone{0.66f}, sm_drift{0.44f};
    float sm_coeff{0.0014f};

    AethelGlassFmDsp dsp;
    aethel_dsp::PolyphaseHalfband2x hb_l, hb_r;
    GlassFmTelemetry telemetry;
    FftSpectrumWidget<1024> fft_widget;

    aethel_dsp::ShellParams shell_params;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    void update_smooth_coeff() noexcept {
        const float sr = static_cast<float>(sample_rate > 1.0 ? sample_rate : 48000.0);
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * sr));
    }

    void snap_smoothed() noexcept {
        sm_index = p_index.load(std::memory_order_relaxed);
        sm_ratio = p_ratio.load(std::memory_order_relaxed);
        sm_decay = p_decay.load(std::memory_order_relaxed);
        sm_fold  = p_fold.load(std::memory_order_relaxed);
        sm_tone  = p_tone.load(std::memory_order_relaxed);
        sm_drift = p_drift.load(std::memory_order_relaxed);
    }

    double get_param_val(uint32_t id) const noexcept {
        switch (id) {
            case pid_INDEX:    return p_index.load(std::memory_order_relaxed);
            case pid_RATIO:    return p_ratio.load(std::memory_order_relaxed);
            case pid_DECAY:    return p_decay.load(std::memory_order_relaxed);
            case pid_FOLD:     return p_fold.load(std::memory_order_relaxed);
            case pid_TONE:     return p_tone.load(std::memory_order_relaxed);
            case pid_DRIFT:    return p_drift.load(std::memory_order_relaxed);
            case pid_TOPOLOGY: return static_cast<double>(p_topology.load(std::memory_order_relaxed));
            default: return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float v = clamp_param(id, val);
        switch (id) {
            case pid_INDEX:    p_index.store(v, std::memory_order_relaxed); break;
            case pid_RATIO:    p_ratio.store(v, std::memory_order_relaxed); break;
            case pid_DECAY:    p_decay.store(v, std::memory_order_relaxed); break;
            case pid_FOLD:     p_fold.store(v, std::memory_order_relaxed); break;
            case pid_TONE:     p_tone.store(v, std::memory_order_relaxed); break;
            case pid_DRIFT:    p_drift.store(v, std::memory_order_relaxed); break;
            case pid_TOPOLOGY: p_topology.store(static_cast<int32_t>(std::round(v)), std::memory_order_relaxed); break;
            default: break;
        }
    }
};

// ============================================================================
// CLAP Parameters
// ============================================================================

uint32_t gf_param_count(const clap_plugin_t *) { return kParamCount; }

bool gf_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = idx;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;
    switch (idx) {
        case pid_INDEX:
            std::strncpy(info->name, "FM Index", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Modulator", CLAP_PATH_SIZE - 1);
            break;
        case pid_RATIO:
            std::strncpy(info->name, "Harmonic Ratio", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Modulator", CLAP_PATH_SIZE - 1);
            break;
        case pid_DECAY:
            std::strncpy(info->name, "Env Decay", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Envelope", CLAP_PATH_SIZE - 1);
            break;
        case pid_FOLD:
            std::strncpy(info->name, "Feedback / Fold", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Shaper", CLAP_PATH_SIZE - 1);
            break;
        case pid_TONE:
            std::strncpy(info->name, "Tone / Body", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Filter", CLAP_PATH_SIZE - 1);
            break;
        case pid_DRIFT:
            std::strncpy(info->name, "Drift / Stereo", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Output", CLAP_PATH_SIZE - 1);
            break;
        case pid_TOPOLOGY:
            info->flags |= CLAP_PARAM_IS_STEPPED;
            std::strncpy(info->name, "FM Topology", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Engine", CLAP_PATH_SIZE - 1);
            break;
        default: return false;
    }
    return true;
}

bool gf_param_get_value(const clap_plugin_t *plugin, clap_id id, double *out_val) {
    if (!plugin || !out_val || id >= kParamCount) return false;
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    *out_val = plug->get_param_val(id);
    return true;
}

bool gf_param_value_to_text(const clap_plugin_t *plugin, clap_id id, double v, char *buf, uint32_t sz) {
    if (!buf || sz == 0) return false;
    const int32_t topo = (plugin && plugin->plugin_data)
        ? static_cast<AethelGlassFmPlug *>(plugin->plugin_data)->p_topology.load(std::memory_order_relaxed)
        : 0;
    switch (id) {
        case pid_INDEX:
            std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            return true;
        case pid_RATIO: {
            const float r = compute_fm_ratio(static_cast<float>(v), topo);
            std::snprintf(buf, sz, "%.2f:1", r);
            return true;
        }
        case pid_DECAY: {
            const float ms = 35.0f * std::pow(160.0f, static_cast<float>(std::clamp(v, 0.0, 1.0)));
            if (ms >= 1000.0f) std::snprintf(buf, sz, "%.2f S", ms * 0.001f);
            else std::snprintf(buf, sz, "%d MS", static_cast<int>(std::lround(ms)));
            return true;
        }
        case pid_FOLD:
            std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            return true;
        case pid_TONE:
            std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            return true;
        case pid_DRIFT:
            std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            return true;
        case pid_TOPOLOGY: {
            const int idx = std::clamp(static_cast<int>(std::lround(v)), 0, 3);
            std::snprintf(buf, sz, "%s", kTopologyLabels[idx]);
            return true;
        }
        default: return false;
    }
}

bool gf_param_text_to_value(const clap_plugin_t *, clap_id id, const char *txt, double *out_val) {
    if (!txt || !out_val || id >= kParamCount) return false;
    char *end = nullptr;
    double v = std::strtod(txt, &end);
    if (end == txt) return false;
    if (id != pid_TOPOLOGY && v > 1.01) v *= 0.01;
    *out_val = clamp_param(id, v);
    return true;
}

void gf_process_event(AethelGlassFmPlug *plug, const clap_event_header_t *hdr) {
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
        if (ev->param_id < 6) plug->mod[ev->param_id] = static_cast<float>(ev->amount);
    }
}

void gf_drain_ui_events(AethelGlassFmPlug *plug, const clap_output_events_t *out) {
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

void gf_param_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    if (!plug) return;
    gf_drain_ui_events(plug, out);
    if (in) {
        const uint32_t n = in->size(in);
        for (uint32_t i = 0; i < n; ++i) gf_process_event(plug, in->get(in, i));
    }
}

static const clap_plugin_params_t s_gf_params = {
    gf_param_count, gf_param_get_info, gf_param_get_value,
    gf_param_value_to_text, gf_param_text_to_value, gf_param_flush
};

// ============================================================================
// CLAP Audio & Note Ports + Binary State
// ============================================================================

uint32_t gf_audio_ports_count(const clap_plugin_t *, bool is_input) { return is_input ? 0u : 1u; }
bool gf_audio_ports_get(const clap_plugin_t *, uint32_t idx, bool is_input, clap_audio_port_info_t *info) {
    if (is_input || !info || idx > 0) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    std::strncpy(info->name, "Stereo Out", CLAP_NAME_SIZE - 1);
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}
static const clap_plugin_audio_ports_t s_gf_audio_ports = {gf_audio_ports_count, gf_audio_ports_get};

uint32_t gf_note_ports_count(const clap_plugin_t *, bool is_input) { return is_input ? 1u : 0u; }
bool gf_note_ports_get(const clap_plugin_t *, uint32_t idx, bool is_input, clap_note_port_info_t *info) {
    if (!is_input || !info || idx > 0) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::strncpy(info->name, "MIDI / Note In", CLAP_NAME_SIZE - 1);
    return true;
}
static const clap_plugin_note_ports_t s_gf_note_ports = {gf_note_ports_count, gf_note_ports_get};

struct GlassFmStateV1 {
    uint32_t magic{0x4147464Du}; // 'AGFM'
    uint32_t version{1};
    float index, ratio, decay, fold, tone, drift;
    int32_t topology;
    int32_t voice_mode;
    uint8_t hq_2x, pad0{0}, pad1{0}, pad2{0};
};

bool gf_state_save(const clap_plugin_t *plugin, const clap_ostream_t *s) {
    if (!plugin || !s) return false;
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    GlassFmStateV1 st{};
    st.index      = plug->p_index.load(std::memory_order_relaxed);
    st.ratio      = plug->p_ratio.load(std::memory_order_relaxed);
    st.decay      = plug->p_decay.load(std::memory_order_relaxed);
    st.fold       = plug->p_fold.load(std::memory_order_relaxed);
    st.tone       = plug->p_tone.load(std::memory_order_relaxed);
    st.drift      = plug->p_drift.load(std::memory_order_relaxed);
    st.topology   = plug->p_topology.load(std::memory_order_relaxed);
    st.voice_mode = plug->shell_params.routing.load(std::memory_order_relaxed);
    st.hq_2x      = plug->shell_params.hq_2x.load(std::memory_order_relaxed) ? 1u : 0u;
    return s->write(s, &st, sizeof(st)) == static_cast<int64_t>(sizeof(st));
}

bool gf_state_load(const clap_plugin_t *plugin, const clap_istream_t *s) {
    if (!plugin || !s) return false;
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    GlassFmStateV1 st{};
    uint8_t *dst = reinterpret_cast<uint8_t *>(&st);
    size_t got = 0;
    while (got < sizeof(st)) {
        const int64_t r = s->read(s, dst + got, sizeof(st) - got);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    if (st.magic != 0x4147464Du || st.version != 1) return false;
    plug->store_param_val(pid_INDEX,    st.index);
    plug->store_param_val(pid_RATIO,    st.ratio);
    plug->store_param_val(pid_DECAY,    st.decay);
    plug->store_param_val(pid_FOLD,     st.fold);
    plug->store_param_val(pid_TONE,     st.tone);
    plug->store_param_val(pid_DRIFT,    st.drift);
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

static const clap_plugin_state_t s_gf_state = {gf_state_save, gf_state_load};
uint32_t gf_latency_get(const clap_plugin_t *) { return 0; }
static const clap_plugin_latency_t s_gf_latency = {gf_latency_get};
uint32_t gf_tail_get(const clap_plugin_t *) { return UINT32_MAX; }
static const clap_plugin_tail_t s_gf_tail = {gf_tail_get};

// ============================================================================
// Anti-Skeuomorphic Laboratory CAD Synth UI — Phase-Locked FM Scope + Sideband FFT
// ============================================================================

static std::unique_ptr<AethelCadUi> create_glassfm_ui(AethelGlassFmPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "GLASS FM";
    spec.catalog_id = "S02";
    spec.subtitle = "8-VOICE THROUGH-ZERO LINEAR FM  /  WAVEFOLDER + PHASE SCOPE";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);   // Braun Signal Vermilion
    spec.accent2 = Color::hex(0x3B7A8C);  // Cold Glass Cyan-Steel
    spec.default_light = true;            // Braun Atelier Light default (matches S01!)
    spec.is_instrument = true;            // Synth Shell: POLY8/MONO/UNI2 | HQ | TEST | PANIC | L/R

    spec.presets = {
        {"BERLIN GLASS BELL", {0.54, 0.43, 0.52, 0.28, 0.66, 0.44, 0.0}},
        {"H8RED TZFM BASS",   {0.72, 0.14, 0.34, 0.62, 0.42, 0.26, 1.0}},
        {"CRYSTAL DUB CHORD", {0.46, 0.57, 0.48, 0.34, 0.54, 0.68, 0.0}},
        {"BUCHLA PHASE REED", {0.66, 0.29, 0.44, 0.74, 0.60, 0.38, 2.0}},
        {"SHIMMERING CATHED", {0.58, 0.64, 0.88, 0.46, 0.76, 0.78, 3.0}},
        {"IDM METAL PERC",    {0.84, 0.82, 0.14, 0.68, 0.82, 0.30, 3.0}}
    };

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_TOPOLOGY;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kTopologyLabels[i];

    // Direct 2D XY Reticle sweeps RATIO (X) x FM INDEX (Y) on the left FM scope!
    spec.xy_pad.enabled = true;
    spec.xy_pad.param_x = pid_RATIO;
    spec.xy_pad.param_y = pid_INDEX;
    spec.xy_pad.x_min = 0.0; spec.xy_pad.x_max = 1.0; spec.xy_pad.x_def = kParamRanges[pid_RATIO].def_v;
    spec.xy_pad.y_min = 0.0; spec.xy_pad.y_max = 1.0; spec.xy_pad.y_def = kParamRanges[pid_INDEX].def_v;
    spec.xy_pad.x_label = "RATIO";
    spec.xy_pad.y_label = "INDEX";
    spec.xy_pad.plot_bottom_inset = 36.0f;
    spec.xy_pad.plot_width_ratio = 0.60f;

    spec.sliders = {
        {pid_INDEX, "FM INDEX",        0.0, 1.0, kParamRanges[pid_INDEX].def_v, false,
         "P1 FM INDEX  /  THROUGH-ZERO MODULATION DEPTH & BESSEL SIDEBAND WIDTH"},
        {pid_RATIO, "HARMONIC RATIO",  0.0, 1.0, kParamRanges[pid_RATIO].def_v, false,
         "P2 RATIO  /  MODULATOR:CARRIER RATIO WITH MUSICAL HARMONIC DETENTS"},
        {pid_DECAY, "ENV DECAY",       0.0, 1.0, kParamRanges[pid_DECAY].def_v, false,
         "P3 DECAY  /  MACRO ENVELOPE: PERC PLUCK -> GLASS KEYS -> SWELL PAD"},
        {pid_FOLD,  "FEEDBACK / FOLD", 0.0, 1.0, kParamRanges[pid_FOLD].def_v,  false,
         "P4 FOLD  /  STABILIZED OPERATOR SELF-FEEDBACK + BUCHLA WAVEFOLDER"},
        {pid_TONE,  "TONE / BODY",     0.0, 1.0, kParamRanges[pid_TONE].def_v,  false,
         "P5 TONE  /  KEY-TRACKED 2-POLE LIQUID LP + GLASS BRILLIANCE SHELF"},
        {pid_DRIFT, "DRIFT / STEREO",  0.0, 1.0, kParamRanges[pid_DRIFT].def_v, false,
         "P6 DRIFT  /  ANALOG MICRO-DRIFT, STEREO CARRIER PHASE & CONSOLE SAT"}
    };

    PluginUiCallbacks cb{};
    cb.shell_params = &plug->shell_params;
    cb.get_param = [plug](uint32_t id) { return plug->get_param_val(id); };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double v) {
        plug->ui_queue.push({t, id, v});
        if (t == UiParamEvent::Change) plug->store_param_val(id, v);
    };
    cb.format_param = [plug](uint32_t id, double v, char *buf, size_t sz) {
        gf_param_value_to_text(&plug->plugin, id, v, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.out_l_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_r_peak.load(std::memory_order_relaxed)};
    };
    cb.on_test_trigger = [plug]() { plug->test_chord_req.store(true, std::memory_order_release); };
    cb.on_panic = [plug]() { plug->panic_req.store(true, std::memory_order_release); };

    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float) {
        const int topo   = std::clamp(static_cast<int>(std::round(plug->get_param_val(pid_TOPOLOGY))), 0, 3);
        const float idx  = static_cast<float>(plug->get_param_val(pid_INDEX));
        const float ratp = static_cast<float>(plug->get_param_val(pid_RATIO));
        const float fold = static_cast<float>(plug->get_param_val(pid_FOLD));
        const float ratio = compute_fm_ratio(ratp, topo);
        const int voices = plug->telemetry.active_voices.load(std::memory_order_relaxed);

        char hdr[112]{};
        std::snprintf(hdr, sizeof(hdr), "TZFM // %s // RATIO:%.2F:1 // VOICES:%d/8",
                      kTopologyLabels[topo], ratio, voices);
        c.draw_text(s.x + 12.0f, s.y + 7.5f, hdr, 6.1f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        const float pad_l = 22.0f;
        const float pad_r = 12.0f;
        const float top_y = s.y + 22.0f;
        const float bot_h = std::max(72.0f, s.h - 46.0f);
        const float avail_w = std::max(260.0f, s.w - pad_l - pad_r);
        const float gap = 24.0f;
        const float osc_w = std::floor((avail_w - gap) * 0.64f);
        const float fft_w = std::max(116.0f, avail_w - gap - osc_w);

        const Rect osc_r{s.x + pad_l, top_y, osc_w, bot_h};
        const Rect fft_r{osc_r.right() + gap, top_y, fft_w, bot_h};

        // ------------------------------------------------------------------
        // 1. Left Frame: Phase-Locked FM Carrier Oscilloscope + Ideal Preview
        // ------------------------------------------------------------------
        c.stroke_rect_sharp(osc_r, p.border);
        const float hdr_h = 16.0f;
        const float y_body = osc_r.y + hdr_h;
        const float h_body = std::max(24.0f, osc_r.bottom() - y_body - 1.0f);
        const float cy = y_body + h_body * 0.5f;

        c.fill_rect(osc_r.x + 1.0f, osc_r.y + 1.0f, osc_r.w - 2.0f, hdr_h - 1.0f, p.bg.with_alpha(220));
        c.draw_hline(osc_r.x + 1.0f, osc_r.right() - 1.0f, y_body - 1.0f, p.border);
        c.draw_text(osc_r.x + 6.0f, osc_r.y + 5.0f, "FM CARRIER PHASE SCOPE", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);

        // Active MIDI note pills in header bar
        float nx = osc_r.right() - 6.0f;
        for (int vi = std::min(voices, 6) - 1; vi >= 0; --vi) {
            const int mk = plug->telemetry.active_notes[vi].load(std::memory_order_relaxed);
            if (mk < 0) continue;
            char nbuf[12]{};
            format_midi_note(mk, nbuf, sizeof(nbuf));
            const float pw = 24.0f;
            nx -= pw;
            if (nx > osc_r.x + 118.0f) {
                c.fill_rect(nx, osc_r.y + 3.0f, pw - 2.0f, 10.0f, p.inv_bg);
                c.draw_text(nx + (pw - 2.0f) * 0.5f, osc_r.y + 5.0f, nbuf, 5.1f, p.inv_fg, CadCanvas::Align::Center, 1.0f);
            }
        }

        // Calibrated phase reticle grid (0 .. PI .. 2PI)
        for (int g = 1; g < 4; ++g) {
            c.draw_vline(osc_r.x + osc_r.w * (g * 0.25f), y_body, osc_r.bottom() - 1.0f, p.grid_sub);
        }
        c.draw_hline(osc_r.x + 1.0f, osc_r.right() - 1.0f, cy, p.grid);
        c.draw_text(osc_r.x + 4.0f, osc_r.bottom() - 10.0f, "0 RAD", 4.8f, p.text_dim, CadCanvas::Align::Left, 0.85f);
        c.draw_text(osc_r.cx(), osc_r.bottom() - 10.0f, "2*PI", 4.8f, p.text_dim, CadCanvas::Align::Center, 0.85f);
        c.draw_text(osc_r.right() - 4.0f, osc_r.bottom() - 10.0f, "4*PI", 4.8f, p.text_dim, CadCanvas::Align::Right, 0.85f);

        const float amp_h = h_body * 0.40f;

        // Always draw subtle analytic operator wave ghost (instant visual feedback even before MIDI!)
        float gx0 = 0.0f, gy0 = cy;
        for (int i = 0; i < 128; ++i) {
            const float u = static_cast<float>(i) / 127.0f;
            const float ph = u * 2.0f; // 2 carrier cycles
            float s_ref = 0.0f;
            if (topo == 2) {
                const float cph = ph - std::floor(ph);
                const float knee = std::clamp(0.50f - idx * 0.42f, 0.06f, 0.50f);
                const float pd = (cph < knee) ? (0.5f * cph / knee) : (0.5f + 0.5f * (cph - knee) / (1.0f - knee));
                const float base = -std::cos(kTwoPi * pd);
                s_ref = std::sin(base * (1.0f + fold * 3.2f));
            } else {
                const float mod_s = std::sin(kTwoPi * ph * ratio + fold * 1.1f * std::sin(kTwoPi * ph * ratio));
                s_ref = std::sin(kTwoPi * ph + (idx * 4.2f) * mod_s);
            }
            const float px = osc_r.x + 2.0f + u * (osc_r.w - 4.0f);
            const float py = cy - s_ref * amp_h * 0.85f;
            if (i > 0) {
                const Color gc = (voices > 0) ? p.accent2.with_alpha(95) : p.accent.with_alpha(190);
                c.draw_line_aa(gx0, gy0, px, py, (voices > 0) ? 0.60f : 0.90f, gc);
            }
            gx0 = px; gy0 = py;
        }

        // Live phase-locked synthesized waveform overlay when voices are sounding!
        if (voices > 0) {
            float px0 = 0.0f, py0 = cy;
            for (int i = 0; i < 128; ++i) {
                const float u = static_cast<float>(i) / 127.0f;
                const float v = std::clamp(plug->telemetry.wave[i].load(std::memory_order_relaxed), -1.0f, 1.0f);
                const float px = osc_r.x + 2.0f + u * (osc_r.w - 4.0f);
                const float py = cy - v * amp_h * 0.94f;
                if ((i % 2) == 0 && std::abs(py - cy) > 1.2f) {
                    c.draw_vline(px, std::min(cy, py), std::max(cy, py), p.accent.with_alpha(36));
                }
                if (i > 0) {
                    c.draw_line_aa(px0, py0, px, py, 1.0f, p.accent);
                }
                px0 = px; py0 = py;
            }
        }

        // ------------------------------------------------------------------
        // 2. Right Frame: Live Bessel Sidebands FFT Spectrum
        // ------------------------------------------------------------------
        plug->fft_widget.update_and_draw(c, fft_r, p, static_cast<float>(plug->sample_rate), true, true, 3.0f, 0.35f);
        c.draw_text(fft_r.x + 6.0f, fft_r.y + 4.5f, "SIDEBANDS", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

// ============================================================================
// CLAP GUI / Timer / Posix FD Bridge
// ============================================================================

bool gf_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
bool gf_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool gf_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_glassfm_ui(plug));
    return plug->gui != nullptr;
}
void gf_gui_destroy(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data)) plug->gui.reset();
}
bool gf_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool gf_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    if (!w || !h) return false;
    if (plug && plug->gui) return plug->gui->get_size(w, h);
    *w = AethelCadUi::kLogicalWidth;
    *h = AethelCadUi::kLogicalHeight;
    return true;
}
bool gf_gui_can_resize(const clap_plugin_t *) { return true; }
bool gf_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = AethelCadUi::kLogicalHeight;
    return true;
}
bool gf_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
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
bool gf_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool gf_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_parent(window);
}
bool gf_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void gf_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool gf_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->show();
}
bool gf_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_gf_gui = {
    gf_gui_is_api_supported, gf_gui_get_preferred_api, gf_gui_create, gf_gui_destroy,
    gf_gui_set_scale, gf_gui_get_size, gf_gui_can_resize, gf_gui_get_resize_hints,
    gf_gui_adjust_size, gf_gui_set_size, gf_gui_set_parent, gf_gui_set_transient,
    gf_gui_suggest_title, gf_gui_show, gf_gui_hide
};

void gf_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_gf_timer = {gf_on_timer};

void gf_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_gf_fd = {gf_on_posix_fd};

// ============================================================================
// Lifecycle & Sample-Accurate Audio Processing
// ============================================================================

bool gf_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}
void gf_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}
bool gf_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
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
void gf_deactivate(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data)) plug->active = false;
}
bool gf_start_processing(const clap_plugin_t *) { return true; }
void gf_stop_processing(const clap_plugin_t *) {}
void gf_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->hb_l.reset();
    plug->hb_r.reset();
    plug->fft_widget.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->snap_smoothed();
}

clap_process_status gf_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelGlassFmPlug *>(plugin->plugin_data);

    gf_drain_ui_events(plug, process->out_events);
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) plug->snap_smoothed();
    if (plug->panic_req.exchange(false, std::memory_order_acq_rel)) plug->dsp.all_notes_off();
    if (plug->test_chord_req.exchange(false, std::memory_order_acq_rel)) plug->dsp.trigger_test_chord();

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
        for (uint32_t i = 0; i < nev; ++i) gf_process_event(plug, process->in_events->get(process->in_events, i));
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
        while (ev_idx < nev) {
            const auto *hdr = process->in_events->get(process->in_events, ev_idx);
            if (hdr && hdr->time > i) break;
            gf_process_event(plug, hdr);
            ++ev_idx;
        }

        const float t_idx  = std::clamp(plug->p_index.load(std::memory_order_relaxed) + plug->mod[0], 0.0f, 1.0f);
        const float t_rat  = std::clamp(plug->p_ratio.load(std::memory_order_relaxed) + plug->mod[1], 0.0f, 1.0f);
        const float t_dec  = std::clamp(plug->p_decay.load(std::memory_order_relaxed) + plug->mod[2], 0.0f, 1.0f);
        const float t_fold = std::clamp(plug->p_fold.load(std::memory_order_relaxed)  + plug->mod[3], 0.0f, 1.0f);
        const float t_tone = std::clamp(plug->p_tone.load(std::memory_order_relaxed)  + plug->mod[4], 0.0f, 1.0f);
        const float t_drft = std::clamp(plug->p_drift.load(std::memory_order_relaxed) + plug->mod[5], 0.0f, 1.0f);
        const int32_t topo = plug->p_topology.load(std::memory_order_relaxed);

        plug->sm_index += c * (t_idx  - plug->sm_index);
        plug->sm_ratio += c * (t_rat  - plug->sm_ratio);
        plug->sm_decay += c * (t_dec  - plug->sm_decay);
        plug->sm_fold  += c * (t_fold - plug->sm_fold);
        plug->sm_tone  += c * (t_tone - plug->sm_tone);
        plug->sm_drift += c * (t_drft - plug->sm_drift);

        float ol = 0.0f, or_ = 0.0f;
        if (plug->active_2x) {
            float l0 = 0.0f, r0 = 0.0f, l1 = 0.0f, r1 = 0.0f;
            plug->dsp.process_sample(plug->sm_index, plug->sm_ratio, plug->sm_decay,
                                     plug->sm_fold, plug->sm_tone, plug->sm_drift, topo, alloc, l0, r0);
            plug->dsp.process_sample(plug->sm_index, plug->sm_ratio, plug->sm_decay,
                                     plug->sm_fold, plug->sm_tone, plug->sm_drift, topo, alloc, l1, r1);
            ol  = plug->hb_l.downsample(l0, l1);
            or_ = plug->hb_r.downsample(r0, r1);
        } else {
            plug->dsp.process_sample(plug->sm_index, plug->sm_ratio, plug->sm_decay,
                                     plug->sm_fold, plug->sm_tone, plug->sm_drift, topo, alloc, ol, or_);
        }

        pk_l = std::max(pk_l, std::abs(ol));
        pk_r = std::max(pk_r, std::abs(or_));
        out_l[i] = ol;
        if (out_ch > 1 && out_r != out_l) out_r[i] = or_;
        plug->fft_widget.push_stereo(ol, or_);
    }

    while (ev_idx < nev) gf_process_event(plug, process->in_events->get(process->in_events, ev_idx++));

    plug->dsp.publish_telemetry(plug->telemetry, pk_l, pk_r);
    return CLAP_PROCESS_CONTINUE;
}

const void *gf_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_gf_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))       return &s_gf_note_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_gf_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_gf_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_gf_latency;
    if (!std::strcmp(id, CLAP_EXT_TAIL))             return &s_gf_tail;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_gf_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_gf_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_gf_fd;
    return nullptr;
}
void gf_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_glassfm_plugin(const clap_host_t *host) {
    auto *plug = new AethelGlassFmPlug();
    plug->shell_params.hq_2x.store(true, std::memory_order_relaxed); // Default 2x Polyphase HQ (0 latency, silky anti-aliased TZ-FM & fold)
    plug->host = host;
    plug->plugin.desc = &s_aethel_glassfm_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = gf_init;
    plug->plugin.destroy = gf_destroy;
    plug->plugin.activate = gf_activate;
    plug->plugin.deactivate = gf_deactivate;
    plug->plugin.start_processing = gf_start_processing;
    plug->plugin.stop_processing = gf_stop_processing;
    plug->plugin.reset = gf_reset;
    plug->plugin.process = gf_process;
    plug->plugin.get_extension = gf_get_extension;
    plug->plugin.on_main_thread = gf_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_glassfm_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_glassfm_desc.id) ? create_glassfm_plugin(host) : nullptr;
}
static const clap_plugin_factory_t s_gf_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};
#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_gf_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_glassfm_init(const char *) { return true; }
void aethel_glassfm_deinit(void) {}
const void *aethel_glassfm_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_gf_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_gf_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_gf_factory_as_vst3;
#endif
    return nullptr;
}
