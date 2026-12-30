#include "aethel_koerper_entry.h"
#include "aethel_koerper_dsp.hpp"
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

using namespace aethel_koerper;
using namespace aethel_ui;
using namespace aethel_ui::widgets;

namespace {

static constexpr int kFlagshipW = 860;
static constexpr int kFlagshipH = 560;

static const char *s_kr_features[] = {
    CLAP_PLUGIN_FEATURE_INSTRUMENT,
    CLAP_PLUGIN_FEATURE_SYNTHESIZER,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_koerper_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.koerper",
    "Aethel KOERPER",
    "Aethel Audio",
    "https://odyssey.aethelburg.network",
    "https://github.com/aethelnet/aethel-instrument-shell",
    "https://aethelnet.gumroad.com/",
    "1.0.0",
    "Flagship 8-Voice Berlin Hybrid Synth — 5-Osc PolyBLEP Analog Swarm & Hard-Sync into 8-Mode Physical Corpus (Wood/Concrete/Steel/Choir), 24dB/oct Saturating Liquid-ODE Ladder, 3D Lorenz Chaos & Warehouse Stage.",
    s_kr_features
};

struct AethelKoerperPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};
    bool active_2x{false};

    std::atomic<float> p[12];
    std::atomic<int32_t> p_topology{0};
    std::atomic<bool> state_dirty{false};
    std::atomic<bool> test_chord_req{false};
    std::atomic<bool> panic_req{false};

    float mod[12]{};
    float sm[12]{};
    float sm_coeff{0.0014f};

    AethelKoerperDsp dsp;
    aethel_dsp::PolyphaseHalfband2x hb_l, hb_r;
    KoerperTelemetry telemetry;
    FftSpectrumWidget<1024> fft_widget;

    aethel_dsp::ShellParams shell_params;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    AethelKoerperPlug() {
        for (int i = 0; i < 12; ++i) {
            const float dv = static_cast<float>(kParamRanges[i].def_v);
            p[i].store(dv, std::memory_order_relaxed);
            sm[i] = dv;
        }
    }

    void update_smooth_coeff() noexcept {
        const float sr = static_cast<float>(sample_rate > 1.0 ? sample_rate : 48000.0);
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * sr));
    }

    void snap_smoothed() noexcept {
        for (int i = 0; i < 12; ++i) sm[i] = p[i].load(std::memory_order_relaxed);
    }

    double get_param_val(uint32_t id) const noexcept {
        if (id < 12u) return p[id].load(std::memory_order_relaxed);
        if (id == pid_TOPOLOGY) return static_cast<double>(p_topology.load(std::memory_order_relaxed));
        return 0.0;
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float v = clamp_param(id, val);
        if (id < 12u) p[id].store(v, std::memory_order_relaxed);
        else if (id == pid_TOPOLOGY) p_topology.store(static_cast<int32_t>(std::round(v)), std::memory_order_relaxed);
    }
};

// ============================================================================
// CLAP Parameters (13 Flagship Parameters)
// ============================================================================

uint32_t kr_param_count(const clap_plugin_t *) { return kParamCount; }

bool kr_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = idx;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;

    static constexpr const char *kNames[kParamCount] = {
        "Swarm Detune", "Corpus Ring Q", "Vactrol Env",
        "Osc Morph", "Body Material", "Lorenz Chaos",
        "Sync / Fold", "ODE 24dB Cutoff", "Chaos Rate",
        "Corpus Mix", "ODE Drive / Res", "Warehouse Stage",
        "Hybrid Topology"
    };
    static constexpr const char *kMods[kParamCount] = {
        "Core A", "Core B", "Matrix",
        "Core A", "Core B", "Matrix",
        "Core A", "Core B", "Matrix",
        "Core A", "Core B", "Matrix",
        "Engine"
    };
    if (idx == pid_TOPOLOGY) info->flags |= CLAP_PARAM_IS_STEPPED;
    std::strncpy(info->name, kNames[idx], CLAP_NAME_SIZE - 1);
    std::strncpy(info->module, kMods[idx], CLAP_PATH_SIZE - 1);
    return true;
}

bool kr_param_get_value(const clap_plugin_t *plugin, clap_id id, double *out_val) {
    if (!plugin || !out_val || id >= kParamCount) return false;
    *out_val = static_cast<AethelKoerperPlug *>(plugin->plugin_data)->get_param_val(id);
    return true;
}

bool kr_param_value_to_text(const clap_plugin_t *, clap_id id, double v, char *buf, uint32_t sz) {
    if (!buf || sz == 0) return false;
    const float fv = static_cast<float>(std::clamp(v, 0.0, 1.0));
    switch (id) {
        case pid_MATERIAL:
            std::snprintf(buf, sz, "%s", material_zone_label(fv));
            return true;
        case pid_BODY_RING: {
            const float q = 3.2f * std::pow(10.5f, fv);
            std::snprintf(buf, sz, "Q %.1f", q);
            return true;
        }
        case pid_ODE_CUTOFF: {
            const float hz = cutoff_param_to_hz(fv);
            if (hz >= 1000.0f) std::snprintf(buf, sz, "%.2f KHZ", hz * 0.001f);
            else std::snprintf(buf, sz, "%d HZ", static_cast<int>(std::lround(hz)));
            return true;
        }
        case pid_CHAOS_RATE: {
            const float hz = 0.16f * std::pow(95.0f, fv);
            std::snprintf(buf, sz, "%.2f HZ", hz);
            return true;
        }
        case pid_OSC_MORPH: {
            if (fv < 0.34f) std::snprintf(buf, sz, "SAW %d%%", static_cast<int>(std::lround(fv * 100.0f)));
            else if (fv < 0.65f) std::snprintf(buf, sz, "PWM %d%%", static_cast<int>(std::lround(fv * 100.0f)));
            else std::snprintf(buf, sz, "5TH %d%%", static_cast<int>(std::lround(fv * 100.0f)));
            return true;
        }
        case pid_TOPOLOGY: {
            const int idx = std::clamp(static_cast<int>(std::lround(v)), 0, 3);
            std::snprintf(buf, sz, "%s", kTopologyLabels[idx]);
            return true;
        }
        default:
            std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            return true;
    }
}

bool kr_param_text_to_value(const clap_plugin_t *, clap_id id, const char *txt, double *out_val) {
    if (!txt || !out_val || id >= kParamCount) return false;
    char *end = nullptr;
    double v = std::strtod(txt, &end);
    if (end == txt) return false;
    if (id != pid_TOPOLOGY && v > 1.01) v *= 0.01;
    *out_val = clamp_param(id, v);
    return true;
}

void kr_process_event(AethelKoerperPlug *plug, const clap_event_header_t *hdr) {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
    const auto alloc = static_cast<VoiceAllocMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));

    if (hdr->type == CLAP_EVENT_NOTE_ON) {
        const auto *ev = reinterpret_cast<const clap_event_note_t *>(hdr);
        plug->dsp.note_on(ev->key, static_cast<float>(ev->velocity), ev->note_id, alloc);
    } else if (hdr->type == CLAP_EVENT_NOTE_OFF || hdr->type == CLAP_EVENT_NOTE_CHOKE) {
        const auto *ev = reinterpret_cast<const clap_event_note_t *>(hdr);
        plug->dsp.note_off(ev->key, ev->note_id);
    } else if (hdr->type == CLAP_EVENT_NOTE_EXPRESSION) {
        const auto *ev = reinterpret_cast<const clap_event_note_expression_t *>(hdr);
        if (ev->expression_id == CLAP_NOTE_EXPRESSION_PRESSURE) {
            plug->dsp.set_aftertouch(static_cast<float>(ev->value));
        }
    } else if (hdr->type == CLAP_EVENT_MIDI) {
        const auto *ev = reinterpret_cast<const clap_event_midi_t *>(hdr);
        const uint8_t st = ev->data[0] & 0xF0u;
        const uint8_t d1 = ev->data[1];
        const uint8_t d2 = ev->data[2];
        if (st == 0x90u && d2 > 0u) plug->dsp.note_on(static_cast<int>(d1), static_cast<float>(d2) / 127.0f, -1, alloc);
        else if (st == 0x80u || (st == 0x90u && d2 == 0u)) plug->dsp.note_off(static_cast<int>(d1), -1);
        else if (st == 0xD0u) plug->dsp.set_aftertouch(static_cast<float>(d1) / 127.0f);
        else if (st == 0xE0u) {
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
        if (ev->param_id < 12u) plug->mod[ev->param_id] = static_cast<float>(ev->amount);
    }
}

void kr_drain_ui_events(AethelKoerperPlug *plug, const clap_output_events_t *out) {
    UiParamEvent ev;
    while (plug->ui_queue.pop(ev)) {
        if (ev.type == UiParamEvent::Change) plug->store_param_val(ev.param_id, ev.value);
        if (!out) continue;
        if (ev.type == UiParamEvent::Begin || ev.type == UiParamEvent::End) {
            clap_event_param_gesture_t g{};
            g.header.size = sizeof(g); g.header.time = 0; g.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            g.header.type = (ev.type == UiParamEvent::Begin) ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END;
            g.param_id = ev.param_id;
            out->try_push(out, &g.header);
        } else {
            clap_event_param_value_t pv{};
            pv.header.size = sizeof(pv); pv.header.time = 0; pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            pv.header.type = CLAP_EVENT_PARAM_VALUE;
            pv.param_id = ev.param_id;
            pv.note_id = -1; pv.port_index = -1; pv.channel = -1; pv.key = -1;
            pv.value = plug->get_param_val(ev.param_id);
            out->try_push(out, &pv.header);
        }
    }
}

void kr_param_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    if (!plug) return;
    kr_drain_ui_events(plug, out);
    if (in) {
        const uint32_t n = in->size(in);
        for (uint32_t i = 0; i < n; ++i) kr_process_event(plug, in->get(in, i));
    }
}

static const clap_plugin_params_t s_kr_params = {
    kr_param_count, kr_param_get_info, kr_param_get_value,
    kr_param_value_to_text, kr_param_text_to_value, kr_param_flush
};

// ============================================================================
// CLAP Ports & Binary State
// ============================================================================

uint32_t kr_audio_ports_count(const clap_plugin_t *, bool is_input) { return is_input ? 0u : 1u; }
bool kr_audio_ports_get(const clap_plugin_t *, uint32_t idx, bool is_input, clap_audio_port_info_t *info) {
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
static const clap_plugin_audio_ports_t s_kr_audio_ports = {kr_audio_ports_count, kr_audio_ports_get};

uint32_t kr_note_ports_count(const clap_plugin_t *, bool is_input) { return is_input ? 1u : 0u; }
bool kr_note_ports_get(const clap_plugin_t *, uint32_t idx, bool is_input, clap_note_port_info_t *info) {
    if (!is_input || !info || idx > 0) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::strncpy(info->name, "MIDI / Note In", CLAP_NAME_SIZE - 1);
    return true;
}
static const clap_plugin_note_ports_t s_kr_note_ports = {kr_note_ports_count, kr_note_ports_get};

struct KoerperStateV2 {
    uint32_t magic{0x414B5250u}; // 'AKRP'
    uint32_t version{11};
    float p[12];
    int32_t topology;
    int32_t voice_mode;
    uint8_t hq_2x, pad0{0}, pad1{0}, pad2{0};
};

bool kr_state_save(const clap_plugin_t *plugin, const clap_ostream_t *s) {
    if (!plugin || !s) return false;
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    KoerperStateV2 st{};
    for (int i = 0; i < 12; ++i) st.p[i] = plug->p[i].load(std::memory_order_relaxed);
    st.topology   = plug->p_topology.load(std::memory_order_relaxed);
    st.voice_mode = plug->shell_params.routing.load(std::memory_order_relaxed);
    st.hq_2x      = plug->shell_params.hq_2x.load(std::memory_order_relaxed) ? 1u : 0u;
    return s->write(s, &st, sizeof(st)) == static_cast<int64_t>(sizeof(st));
}

bool kr_state_load(const clap_plugin_t *plugin, const clap_istream_t *s) {
    if (!plugin || !s) return false;
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    KoerperStateV2 st{};
    uint8_t *dst = reinterpret_cast<uint8_t *>(&st);
    size_t got = 0;
    while (got < sizeof(st)) {
        const int64_t r = s->read(s, dst + got, sizeof(st) - got);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    if (st.magic != 0x414B5250u || (st.version != 10 && st.version != 11)) return false;
    for (int i = 0; i < 12; ++i) plug->store_param_val(static_cast<uint32_t>(i), st.p[i]);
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

static const clap_plugin_state_t s_kr_state = {kr_state_save, kr_state_load};
uint32_t kr_latency_get(const clap_plugin_t *) { return 0; }
static const clap_plugin_latency_t s_kr_latency = {kr_latency_get};
uint32_t kr_tail_get(const clap_plugin_t *) { return UINT32_MAX; }
static const clap_plugin_tail_t s_kr_tail = {kr_tail_get};

// ============================================================================
// Flagship 860x560 Berlin Studio Console CAD UI:
//   [CORPUS WAVEFORM + SIGNAL FLOW] | [3D LORENZ CHAOS ATTRACTOR] | [24DB ODE LADDER + SPECTRUM]
//   [01 CORPUS EXCITE | 02 REESE / SWARM | 03 ACID / LPG | 04 CHAOS MONOLITH]
//   [CORE A: SWARM + SYNC] | [CORE B: 8-MODE KÖRPER + 24DB ODE] | [MATRIX: LORENZ + WAREHOUSE]
// ============================================================================

static std::unique_ptr<AethelCadUi> create_koerper_ui(AethelKoerperPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "K\xC3\x96RPER";
    spec.catalog_id = "S03";
    spec.subtitle = "FLAGSHIP BERLIN HYBRID SYNTH  /  ANALOG SWARM -> 8-MODE CORPUS + 24DB ODE LADDER";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);   // Braun Signal Vermilion
    spec.accent2 = Color::hex(0x6CA4BC);  // Oscilloscope Cold Steel-Cyan
    spec.default_light = false;           // Obsidian Dark Berlin Lab default!
    spec.is_instrument = true;
    spec.default_width = kFlagshipW;
    spec.default_height = kFlagshipH;
    spec.preferred_slider_cols = 3;
    spec.col_headers[0] = "CORE A  //  ANALOG SWARM + SYNC";
    spec.col_headers[1] = "CORE B  //  8-MODE K\xC3\x96RPER + 24DB ODE";
    spec.col_headers[2] = "MATRIX  //  LORENZ + WAREHOUSE";

    // 10 Unmistakable Mix-Ready Berlin/Berghain/Industrial/Acid/Choir Factory Presets
    // Order: [P1_SWARM, P2_RING, P3_VAC, P4_MORPH, P5_MAT, P6_CHAOS, P7_SYNC, P8_CUT, P9_RATE, P10_CMIX, P11_DRV, P12_STG, TOPO]
    spec.presets = {
        {"K\xC3\x96RPER MONOLITH", {0.52, 0.58, 0.46, 0.34, 0.42, 0.32, 0.18, 0.54, 0.44, 0.58, 0.34, 0.22, 0.0}},
        {"BERGHAIN REESE",         {0.78, 0.34, 0.58, 0.14, 0.35, 0.22, 0.20, 0.44, 0.26, 0.28, 0.62, 0.18, 1.0}},
        {"DARK CHOIR CORPUS",      {0.62, 0.74, 0.78, 0.28, 0.96, 0.34, 0.18, 0.72, 0.28, 0.86, 0.34, 0.54, 0.0}},
        {"HARD-SYNC ACID",         {0.16, 0.40, 0.26, 0.48, 0.62, 0.20, 0.84, 0.48, 0.58, 0.58, 0.80, 0.12, 2.0}},
        {"STEEL BUNKER STAB",      {0.42, 0.68, 0.22, 0.80, 0.68, 0.24, 0.40, 0.66, 0.50, 0.76, 0.52, 0.28, 0.0}},
        {"BUCHLA VACTROL BASS",    {0.20, 0.36, 0.32, 0.12, 0.20, 0.16, 0.64, 0.44, 0.35, 0.48, 0.64, 0.08, 2.0}},
        {"LORENZ DRONE WALL",      {0.72, 0.80, 0.90, 0.72, 0.86, 0.80, 0.48, 0.62, 0.32, 0.74, 0.54, 0.62, 3.0}},
        {"WAREHOUSE SUPERSAW",     {0.86, 0.28, 0.46, 0.20, 0.28, 0.16, 0.14, 0.78, 0.34, 0.18, 0.36, 0.38, 1.0}},
        {"CONCRETE SUB CELL",      {0.10, 0.48, 0.28, 0.08, 0.36, 0.12, 0.26, 0.36, 0.22, 0.42, 0.68, 0.08, 1.0}},
        {"HAUNTED FORMANT PAD",    {0.58, 0.84, 0.88, 0.52, 0.98, 0.52, 0.24, 0.68, 0.22, 0.82, 0.42, 0.64, 3.0}}
    };

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_TOPOLOGY;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kTopologyLabels[i];

    spec.xy_pad.enabled = false;

    spec.sliders = {
        // Row 0
        {pid_SWARM,        "SWARM DETUNE",    0.0, 1.0, kParamRanges[pid_SWARM].def_v,        false,
         "P1 SWARM  /  5-OSC POLYBLEP ANALOG SUPERSAW & BERGHAIN REESE STEREO DETUNE", ControlKind::PrecisionDial},
        {pid_BODY_RING,    "CORPUS RING Q",   0.0, 1.0, kParamRanges[pid_BODY_RING].def_v,    false,
         "P2 RING Q  /  8-MODE PHYSICAL CORPUS RESONANCE DECAY (CABINET TO CATHEDRAL)", ControlKind::PrecisionDial},
        {pid_VACTROL_ENV,  "VACTROL ENV",     0.0, 1.0, kParamRanges[pid_VACTROL_ENV].def_v,  false,
         "P3 VACTROL  /  PERC STAB -> BUCHLA 292 CDS OPTICAL RING -> WAREHOUSE PAD", ControlKind::VernierFader},
        // Row 1
        {pid_OSC_MORPH,    "OSC MORPH",       0.0, 1.0, kParamRanges[pid_OSC_MORPH].def_v,    false,
         "P4 MORPH  /  SUB-HEAVY SAW -> HOLLOW PWM SQUARE -> 5TH/OCT POWER CHORD STACK", ControlKind::PrecisionDial},
        {pid_MATERIAL,     "BODY MATERIAL",   0.0, 1.0, kParamRanges[pid_MATERIAL].def_v,     false,
         "P5 MATERIAL  /  WOOD CHEST -> CONCRETE BUNKER -> STEEL PLATE -> DARK CHOIR", ControlKind::PrecisionDial},
        {pid_CHAOS_DEPTH,  "LORENZ CHAOS",    0.0, 1.0, kParamRanges[pid_CHAOS_DEPTH].def_v,  false,
         "P6 CHAOS  /  3D LORENZ ATTRACTOR WARPING SWARM/SYNC (X), LADDER (Y) & BODY (Z)", ControlKind::PrecisionDial},
        // Row 2
        {pid_SYNC_FOLD,    "SYNC / FOLD",     0.0, 1.0, kParamRanges[pid_SYNC_FOLD].def_v,    false,
         "P7 SYNC/FOLD  /  POLYBLEP HARD-SYNC SCREAMER + ANALOG WAVEFOLDER GRIT", ControlKind::PrecisionDial},
        {pid_ODE_CUTOFF,   "ODE 24DB CUTOFF", 0.0, 1.0, kParamRanges[pid_ODE_CUTOFF].def_v,   false,
         "P8 ODE CUTOFF  /  PER-VOICE 4-POLE 24DB/OCT SATURATING LIQUID-ODE LADDER", ControlKind::PrecisionDial},
        {pid_CHAOS_RATE,   "CHAOS RATE",      0.0, 1.0, kParamRanges[pid_CHAOS_RATE].def_v,   false,
         "P9 CHAOS RATE  /  LORENZ DIFFERENTIAL EQUATION INTEGRATION SPEED", ControlKind::PrecisionDial},
        // Row 3
        {pid_CORPUS_MIX,   "CORPUS MIX",      0.0, 1.0, kParamRanges[pid_CORPUS_MIX].def_v,   false,
         "P10 CORPUS MIX  /  ANALOG SWARM DIRECT <-> 8-MODE PHYSICAL K\xC3\x96RPER BODY", ControlKind::VernierFader},
        {pid_ODE_DRIVE,    "ODE DRIVE / RES", 0.0, 1.0, kParamRanges[pid_ODE_DRIVE].def_v,    false,
         "P11 ODE DRIVE  /  4-POLE TRANSISTOR SATURATION + BASS-COMPENSATED RESONANCE", ControlKind::PrecisionDial},
        {pid_BERLIN_STAGE, "WAREHOUSE STAGE", 0.0, 1.0, kParamRanges[pid_BERLIN_STAGE].def_v, false,
         "P12 STAGE  /  BBD ENSEMBLE CHORUS + CONCRETE DIFFUSION + ZERFALL TAPE", ControlKind::VernierFader}
    };

    PluginUiCallbacks cb{};
    cb.shell_params = &plug->shell_params;
    cb.get_param = [plug](uint32_t id) { return plug->get_param_val(id); };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double v) {
        plug->ui_queue.push({t, id, v});
        if (t == UiParamEvent::Change) plug->store_param_val(id, v);
    };
    cb.format_param = [](uint32_t id, double v, char *buf, size_t sz) {
        kr_param_value_to_text(nullptr, id, v, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.out_l_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_r_peak.load(std::memory_order_relaxed)};
    };
    cb.on_test_trigger = [plug]() { plug->test_chord_req.store(true, std::memory_order_release); };
    cb.on_panic = [plug]() { plug->panic_req.store(true, std::memory_order_release); };

    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float) {
        const int topo   = std::clamp(static_cast<int>(std::round(plug->get_param_val(pid_TOPOLOGY))), 0, 3);
        const float mat  = static_cast<float>(plug->get_param_val(pid_MATERIAL));
        const float cut  = static_cast<float>(plug->get_param_val(pid_ODE_CUTOFF));
        const float drv  = static_cast<float>(plug->get_param_val(pid_ODE_DRIVE));
        const float ch_d = static_cast<float>(plug->get_param_val(pid_CHAOS_DEPTH));
        const float stg  = static_cast<float>(plug->get_param_val(pid_BERLIN_STAGE));
        const int voices = plug->telemetry.active_voices.load(std::memory_order_relaxed);
        const float cx_l = plug->telemetry.chaos_x_live.load(std::memory_order_relaxed);
        const float cy_l = plug->telemetry.chaos_y_live.load(std::memory_order_relaxed);
        const float cz_l = plug->telemetry.chaos_z_live.load(std::memory_order_relaxed);
        const float e_a  = plug->telemetry.env_core_a.load(std::memory_order_relaxed);
        const float e_b  = plug->telemetry.env_body.load(std::memory_order_relaxed);
        const float e_l  = plug->telemetry.env_lpg.load(std::memory_order_relaxed);

        char hdr[140]{};
        std::snprintf(hdr, sizeof(hdr), "HYBRID ARCHITECTURE // %s // BODY:%s // LADDER:%dHZ // VOICES:%d/8",
                      kTopologyLabels[topo], material_zone_label(mat),
                      static_cast<int>(std::lround(cutoff_param_to_hz(cut))), voices);
        c.draw_text(s.x + 12.0f, s.y + 7.5f, hdr, 6.0f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        const float pad_l = 12.0f, pad_r = 12.0f, gap = 12.0f;
        const float top_y = s.y + 22.0f;
        const float bot_h = std::max(84.0f, s.h - 32.0f);
        const float avail = std::max(400.0f, s.w - pad_l - pad_r - gap * 2.0f);
        const float w_left = std::floor(avail * 0.39f);
        const float w_mid  = std::floor(avail * 0.27f);
        const float w_rgt  = std::max(140.0f, avail - w_left - w_mid);

        const Rect r_left{s.x + pad_l, top_y, w_left, bot_h};
        const Rect r_mid {r_left.right() + gap, top_y, w_mid, bot_h};
        const Rect r_rgt {r_mid.right() + gap, top_y, w_rgt, std::max(72.0f, bot_h - 10.0f)};
        const float hdr_h = 16.0f;

        // ==================================================================
        // PANEL 1 (LEFT): CORPUS WAVEFORM + LIVE SIGNAL ROUTING BLOCKS
        // ==================================================================
        c.stroke_rect_sharp(r_left, p.border);
        const float ly0 = r_left.y + hdr_h;
        const float flow_h = 26.0f;
        const float wave_h = std::max(36.0f, r_left.bottom() - ly0 - flow_h - 1.0f);
        const float cy = ly0 + wave_h * 0.5f;

        c.fill_rect(r_left.x + 1.0f, r_left.y + 1.0f, r_left.w - 2.0f, hdr_h - 1.0f, p.bg.with_alpha(225));
        c.draw_hline(r_left.x + 1.0f, r_left.right() - 1.0f, ly0 - 1.0f, p.border);
        c.draw_text(r_left.x + 6.0f, r_left.y + 5.0f, "CORPUS WAVEFORM", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        float nx = r_left.right() - 5.0f;
        for (int vi = std::min(voices, 5) - 1; vi >= 0; --vi) {
            const int mk = plug->telemetry.active_notes[vi].load(std::memory_order_relaxed);
            if (mk < 0) continue;
            char nbuf[12]{};
            format_midi_note(mk, nbuf, sizeof(nbuf));
            const float pw = 24.0f;
            nx -= pw;
            if (nx > r_left.x + 92.0f) {
                c.fill_rect(nx, r_left.y + 3.0f, pw - 2.0f, 10.0f, p.inv_bg);
                c.draw_text(nx + (pw - 2.0f) * 0.5f, r_left.y + 5.0f, nbuf, 5.0f, p.inv_fg, CadCanvas::Align::Center, 1.0f);
            }
        }

        for (int g = 1; g < 4; ++g) c.draw_vline(r_left.x + r_left.w * (g * 0.25f), ly0, ly0 + wave_h, p.grid_sub);
        c.draw_hline(r_left.x + 1.0f, r_left.right() - 1.0f, cy, p.grid);

        float px0 = 0.0f, py0 = cy;
        const float amp_h = wave_h * 0.42f;
        for (int i = 0; i < 128; ++i) {
            const float u = static_cast<float>(i) / 127.0f;
            const float saw_ref = 0.45f * (2.0f * std::fmod(u * 3.0f, 1.0f) - 1.0f)
                                + 0.22f * std::sin(kTwoPi * u * 3.0f * (1.3f + mat * 2.4f));
            const float v = (voices > 0)
                ? std::clamp(plug->telemetry.wave[i].load(std::memory_order_relaxed), -1.0f, 1.0f)
                : saw_ref;
            const float px = r_left.x + 2.0f + u * (r_left.w - 4.0f);
            const float py = cy - v * amp_h;
            if ((i % 2) == 0 && std::abs(py - cy) > 1.2f) {
                c.draw_vline(px, std::min(cy, py), std::max(cy, py),
                             (voices > 0 ? p.accent : p.accent2).with_alpha(38));
            }
            if (i > 0) {
                c.draw_line_aa(px0, py0, px, py, voices > 0 ? 1.0f : 0.72f,
                               voices > 0 ? p.accent : p.accent2.with_alpha(170));
            }
            px0 = px; py0 = py;
        }

        // Bottom 26px Live Signal Flow Architecture Strip!
        const float fy = r_left.bottom() - flow_h;
        c.draw_hline(r_left.x + 1.0f, r_left.right() - 1.0f, fy, p.border);
        const char *blk_lbl[4] = {"SWARM+SYNC", "8-MODE BODY", "24DB ODE", "STAGE"};
        const float blk_e[4]   = {e_a, e_b, e_l, stg * std::max(e_l, 0.25f)};
        const float bw = (r_left.w - 30.0f) * 0.25f;
        for (int b = 0; b < 4; ++b) {
            const float bx = r_left.x + 5.0f + b * (bw + 6.5f);
            const Rect br{bx, fy + 5.0f, bw, 16.0f};
            const uint8_t alpha = static_cast<uint8_t>(std::clamp(25.0f + blk_e[b] * 145.0f, 25.0f, 170.0f));
            const Color bc = (b == 0) ? p.accent : ((b == 1 || b == 2) ? p.accent2 : p.text_pri);
            c.fill_rect(br.x, br.y, br.w, br.h, bc.with_alpha(alpha / 3));
            c.stroke_rect_sharp(br, (blk_e[b] > 0.08f) ? bc : p.border);
            c.draw_text(br.cx(), br.y + 5.5f, blk_lbl[b], 4.6f,
                        (blk_e[b] > 0.08f) ? p.text_pri : p.text_dim, CadCanvas::Align::Center, 1.0f);
            if (b < 3) c.draw_hline(br.right() + 1.0f, br.right() + 5.5f, br.cy(), p.text_dim);
        }

        // ==================================================================
        // PANEL 2 (CENTER): REAL-TIME 3D LORENZ STRANGE ATTRACTOR (X/Z)
        // ==================================================================
        c.stroke_rect_sharp(r_mid, p.border);
        const float my0 = r_mid.y + hdr_h;
        const float mbh = std::max(36.0f, r_mid.bottom() - my0 - 1.0f);
        c.fill_rect(r_mid.x + 1.0f, r_mid.y + 1.0f, r_mid.w - 2.0f, hdr_h - 1.0f, p.bg.with_alpha(225));
        c.draw_hline(r_mid.x + 1.0f, r_mid.right() - 1.0f, my0 - 1.0f, p.border);
        c.draw_text(r_mid.x + 6.0f, r_mid.y + 5.0f, "LORENZ ATTRACTOR", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        char cht[24]{};
        std::snprintf(cht, sizeof(cht), "%d%%", static_cast<int>(std::lround(ch_d * 100.0f)));
        c.draw_text(r_mid.right() - 6.0f, r_mid.y + 5.0f, cht, 5.2f,
                    (ch_d > 0.05f) ? p.accent : p.text_dim, CadCanvas::Align::Right, 0.95f);

        const float mcx = r_mid.cx();
        const float mcy = my0 + mbh * 0.50f;
        c.draw_vline(mcx, my0 + 1.0f, r_mid.bottom() - 1.0f, p.grid_sub);
        c.draw_hline(r_mid.x + 1.0f, r_mid.right() - 1.0f, mcy, p.grid_sub);

        constexpr int T = KoerperTelemetry::kChaosTrail;
        const int cw = plug->telemetry.chaos_write.load(std::memory_order_relaxed);
        const float rad_x = (r_mid.w - 18.0f) * 0.48f;
        const float rad_z = (mbh - 24.0f) * 0.48f;
        float lx0 = mcx, lz0 = mcy;
        bool has_prev = false;
        for (int i = 0; i < T; ++i) {
            const int idx = (cw + i) % T;
            const float tx = plug->telemetry.chaos_trail_x[idx].load(std::memory_order_relaxed);
            const float tz = plug->telemetry.chaos_trail_z[idx].load(std::memory_order_relaxed);
            if (std::abs(tx) < 1e-6f && std::abs(tz) < 1e-6f) continue;
            const float px = mcx + tx * rad_x;
            const float pz = mcy - tz * rad_z;
            const float age_u = static_cast<float>(i + 1) / static_cast<float>(T);
            if (has_prev) {
                const uint8_t a = static_cast<uint8_t>(22.0f + age_u * age_u * 215.0f);
                const Color lc = (age_u > 0.72f) ? p.accent.with_alpha(a) : p.accent2.with_alpha(a);
                c.draw_line_aa(lx0, lz0, px, pz, 0.55f + 0.55f * age_u, lc);
            }
            lx0 = px; lz0 = pz; has_prev = true;
        }
        const float hx = mcx + cx_l * rad_x;
        const float hz = mcy - cz_l * rad_z;
        c.fill_rect(hx - 2.5f, hz - 2.5f, 5.0f, 5.0f, p.accent);
        c.stroke_rect_sharp({hx - 5.5f, hz - 5.5f, 11.0f, 11.0f}, p.text_pri.with_alpha(180));

        char xyz_buf[64]{};
        std::snprintf(xyz_buf, sizeof(xyz_buf), "X:%+.2F Y:%+.2F Z:%+.2F", cx_l, cy_l, cz_l);
        c.draw_text(r_mid.cx(), r_mid.bottom() - 10.0f, xyz_buf, 4.7f, p.text_dim, CadCanvas::Align::Center, 0.9f);

        // ==================================================================
        // PANEL 3 (RIGHT): 24DB/OCT LIQUID-ODE LADDER + 8-MODE BODY STEMS + SPECTRUM
        // ==================================================================
        plug->fft_widget.update_and_draw(c, r_rgt, p, static_cast<float>(plug->sample_rate), true, true, 3.0f, 0.35f);
        c.draw_text(r_rgt.x + 6.0f, r_rgt.y + 4.5f, "ODE + BODY MODES", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        // Draw live 8-Mode Physical KÖRPER Resonator stems right on the log-frequency axis!
        const float cmix = static_cast<float>(plug->get_param_val(pid_CORPUS_MIX));
        const float eff_mat_ui = std::clamp(mat + ch_d * 0.20f * cz_l, 0.0f, 1.0f);
        const float fy_top = r_rgt.y + 18.0f;
        const float fy_bot = r_rgt.bottom() - 12.0f;
        const float fy_mid = fy_top + (fy_bot - fy_top) * 0.42f;
        if (cmix > 0.02f) {
            int ref_key = 50; // D3 default reference for modal visualization
            if (voices > 0) {
                const int mk = plug->telemetry.active_notes[0].load(std::memory_order_relaxed);
                if (mk >= 24 && mk <= 108) ref_key = mk;
            }
            const float f_ref = 440.0f * std::pow(2.0f, (static_cast<float>(ref_key) - 69.0f) / 12.0f);
            for (int m = 0; m < kCorpusModes; ++m) {
                float mf = f_ref, mg = 0.5f, qmul = 1.0f;
                eval_corpus_mode(m, f_ref, eff_mat_ui, cy_l * (0.25f + 0.75f * ch_d), mf, mg, qmul);
                if (mf < 24.0f || mf > 19000.0f) continue;
                const float mu = std::clamp(std::log10(mf / 20.0f) / 3.0f, 0.0f, 1.0f);
                const float mx = r_rgt.x + 4.0f + mu * (r_rgt.w - 8.0f);
                const float mh = std::clamp(mg * (0.35f + 0.65f * cmix) * (fy_bot - fy_top) * 0.58f, 4.0f, (fy_bot - fy_top) * 0.82f);
                const uint8_t ma = static_cast<uint8_t>(std::clamp(70.0f + cmix * 160.0f, 70.0f, 230.0f));
                c.draw_vline(mx, fy_bot - mh, fy_bot, p.accent2.with_alpha(ma));
                c.fill_rect(mx - 1.5f, fy_bot - mh - 1.0f, 3.0f, 2.0f, p.accent2.with_alpha(std::min<uint8_t>(255, ma + 25)));
            }
        }

        // Exact analytical 4-pole transistor ladder transfer magnitude |H(jw)| = |(1 + jw)^4 + k_res|^-1
        const float eff_cut = std::clamp(cut + ch_d * 0.25f * cy_l, 0.0f, 1.0f);
        const float fc = cutoff_param_to_hz(eff_cut);
        const float k_res = drv * drv * 3.55f;
        float fx0 = 0.0f, fyy0 = fy_mid;
        for (int i = 0; i <= 76; ++i) {
            const float u = static_cast<float>(i) / 76.0f;
            const float f = 20.0f * std::pow(1000.0f, u);
            const float w = f / std::max(30.0f, fc);
            // (1 + jw)^4 = (1 - 6w^2 + w^4) + j(4w - 4w^3)
            const float w2 = w * w;
            const float re = (1.0f - 6.0f * w2 + w2 * w2) + k_res;
            const float im = 4.0f * w * (1.0f - w2);
            const float mag = (1.0f + k_res) / std::sqrt(re * re + im * im + 1e-6f);
            const float db = std::clamp(20.0f * std::log10(std::max(mag, 1e-3f)), -34.0f, 18.0f);
            const float px = r_rgt.x + 4.0f + u * (r_rgt.w - 8.0f);
            const float py = std::clamp(fy_mid - (db / 32.0f) * (fy_bot - fy_top) * 0.62f, fy_top + 2.0f, fy_bot - 2.0f);
            if (i > 0) c.draw_line_aa(fx0, fyy0, px, py, 1.05f, p.accent);
            fx0 = px; fyy0 = py;
        }
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

// ============================================================================
// CLAP GUI / Timer / Posix FD Bridge
// ============================================================================

bool kr_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
bool kr_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool kr_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_koerper_ui(plug));
    return plug->gui != nullptr;
}
void kr_gui_destroy(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data)) plug->gui.reset();
}
bool kr_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool kr_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    if (!w || !h) return false;
    if (plug && plug->gui) return plug->gui->get_size(w, h);
    *w = kFlagshipW; *h = kFlagshipH;
    return true;
}
bool kr_gui_can_resize(const clap_plugin_t *) { return true; }
bool kr_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = kFlagshipW;
    hints->aspect_ratio_height = kFlagshipH;
    return true;
}
bool kr_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
    if (!w || !h) return false;
    if (*w == 0 || *h == 0) { *w = kFlagshipW; *h = kFlagshipH; return true; }
    *w = std::clamp<uint32_t>(*w, 640u, 2240u);
    *h = std::clamp<uint32_t>(*h, 420u, 1624u);
    return true;
}
bool kr_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool kr_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_parent(window);
}
bool kr_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void kr_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool kr_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->show();
}
bool kr_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_kr_gui = {
    kr_gui_is_api_supported, kr_gui_get_preferred_api, kr_gui_create, kr_gui_destroy,
    kr_gui_set_scale, kr_gui_get_size, kr_gui_can_resize, kr_gui_get_resize_hints,
    kr_gui_adjust_size, kr_gui_set_size, kr_gui_set_parent, kr_gui_set_transient,
    kr_gui_suggest_title, kr_gui_show, kr_gui_hide
};

void kr_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    if (auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data); plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_kr_timer = {kr_on_timer};

void kr_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    if (auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data); plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_kr_fd = {kr_on_posix_fd};

// ============================================================================
// Lifecycle & Sample-Accurate Audio Processing
// ============================================================================

bool kr_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}
void kr_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}
bool kr_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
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
void kr_deactivate(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data)) plug->active = false;
}
bool kr_start_processing(const clap_plugin_t *) { return true; }
void kr_stop_processing(const clap_plugin_t *) {}
void kr_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->hb_l.reset();
    plug->hb_r.reset();
    plug->fft_widget.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->snap_smoothed();
}

clap_process_status kr_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelKoerperPlug *>(plugin->plugin_data);

    kr_drain_ui_events(plug, process->out_events);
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
        for (uint32_t i = 0; i < nev; ++i) kr_process_event(plug, process->in_events->get(process->in_events, i));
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
            kr_process_event(plug, hdr);
            ++ev_idx;
        }

        for (int k = 0; k < 12; ++k) {
            const float tgt = std::clamp(plug->p[k].load(std::memory_order_relaxed) + plug->mod[k], 0.0f, 1.0f);
            plug->sm[k] += c * (tgt - plug->sm[k]);
        }
        const int32_t topo = plug->p_topology.load(std::memory_order_relaxed);

        float ol = 0.0f, or_ = 0.0f;
        if (plug->active_2x) {
            float l0 = 0.0f, r0 = 0.0f, l1 = 0.0f, r1 = 0.0f;
            plug->dsp.process_sample(plug->sm, topo, alloc, &plug->telemetry, l0, r0);
            plug->dsp.process_sample(plug->sm, topo, alloc, nullptr, l1, r1);
            ol  = plug->hb_l.downsample(l0, l1);
            or_ = plug->hb_r.downsample(r0, r1);
        } else {
            plug->dsp.process_sample(plug->sm, topo, alloc, &plug->telemetry, ol, or_);
        }

        pk_l = std::max(pk_l, std::abs(ol));
        pk_r = std::max(pk_r, std::abs(or_));
        out_l[i] = ol;
        if (out_ch > 1 && out_r != out_l) out_r[i] = or_;
        plug->fft_widget.push_stereo(ol, or_);
    }

    while (ev_idx < nev) kr_process_event(plug, process->in_events->get(process->in_events, ev_idx++));
    plug->dsp.publish_telemetry(plug->telemetry, pk_l, pk_r);
    return CLAP_PROCESS_CONTINUE;
}

const void *kr_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_kr_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))       return &s_kr_note_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_kr_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_kr_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_kr_latency;
    if (!std::strcmp(id, CLAP_EXT_TAIL))             return &s_kr_tail;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_kr_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_kr_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_kr_fd;
    return nullptr;
}
void kr_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_koerper_plugin(const clap_host_t *host) {
    auto *plug = new AethelKoerperPlug();
    plug->host = host;
    plug->plugin.desc = &s_aethel_koerper_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = kr_init;
    plug->plugin.destroy = kr_destroy;
    plug->plugin.activate = kr_activate;
    plug->plugin.deactivate = kr_deactivate;
    plug->plugin.start_processing = kr_start_processing;
    plug->plugin.stop_processing = kr_stop_processing;
    plug->plugin.reset = kr_reset;
    plug->plugin.process = kr_process;
    plug->plugin.get_extension = kr_get_extension;
    plug->plugin.on_main_thread = kr_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_koerper_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_koerper_desc.id) ? create_koerper_plugin(host) : nullptr;
}
static const clap_plugin_factory_t s_kr_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};
#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_kr_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_koerper_init(const char *) { return true; }
void aethel_koerper_deinit(void) {}
const void *aethel_koerper_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_kr_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_kr_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_kr_factory_as_vst3;
#endif
    return nullptr;
}
