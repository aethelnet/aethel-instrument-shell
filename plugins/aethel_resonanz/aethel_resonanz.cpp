#include <clap/clap.h>
#ifdef AETHEL_HAS_CLAP_WRAPPER
#include "clapwrapper/vst3.h"
#endif

#include "aethel_resonanz_entry.h"
#include "aethel_resonanz_dsp.hpp"
#include "audio_core/platform/platform_detect.hpp"
#include "plugins/aethel_cad_ui/aethel_gui_host.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

using namespace aethel_resonanz;
using namespace aethel_ui;

static const char *s_plugin_features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_REVERB,
    CLAP_PLUGIN_FEATURE_FILTER,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_resonanz_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.resonanz",
    "Aethel RESONANZ",
    "Aethel Audio",
    "https://aethelburg.network",
    "",
    "",
    "1.0.0",
    "4-Tap Modal Comb Resonator, Polyphonic MIDI Chords & Reverse Sub-Octave Grain Cloud",
    s_plugin_features
};

inline bool contains_ci(const char *haystack, const char *needle) noexcept {
    if (!haystack || !needle || !*needle) return false;
    const size_t nlen = std::strlen(needle);
    for (const char *p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               std::tolower(static_cast<unsigned char>(p[i])) ==
                   std::tolower(static_cast<unsigned char>(needle[i]))) {
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

struct AethelResonanzPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};

    std::atomic<float> p_pitch{kParamRanges[pid_ROOT_PITCH].def_v};
    std::atomic<float> p_res{kParamRanges[pid_RESONANCE].def_v};
    std::atomic<float> p_damp{kParamRanges[pid_DAMPING].def_v};
    std::atomic<float> p_smear{kParamRanges[pid_SMEAR].def_v};
    std::atomic<float> p_drive{kParamRanges[pid_DRIVE].def_v};
    std::atomic<float> p_mix{kParamRanges[pid_MIX].def_v};
    std::atomic<int32_t> p_voicing{0};
    std::atomic<bool> state_dirty{false};
    std::atomic<bool> clear_poly_req{false};

    float mod[6]{0, 0, 0, 0, 0, 0};

    float sm_pitch{kParamRanges[pid_ROOT_PITCH].def_v};
    float sm_res{kParamRanges[pid_RESONANCE].def_v};
    float sm_damp{kParamRanges[pid_DAMPING].def_v};
    float sm_smear{kParamRanges[pid_SMEAR].def_v};
    float sm_drive{kParamRanges[pid_DRIVE].def_v};
    float sm_mix{kParamRanges[pid_MIX].def_v};
    float sm_coeff{0.00104f};

    AethelResonanzDsp dsp;
    MidiChordTracker midi_chord;
    aethel_dsp::StereoDspShell shell;
    aethel_dsp::ShellParams shell_params;
    ResonanzTelemetry telemetry;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    void update_smooth_coeff() noexcept {
        const float sr = (sample_rate > 1.0) ? static_cast<float>(sample_rate) : 48000.0f;
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.020f * sr));
    }

    void snap_smoothed() noexcept {
        sm_pitch = std::clamp(p_pitch.load(std::memory_order_acquire) + mod[0], 0.0f, 1.0f);
        sm_res   = std::clamp(p_res.load(std::memory_order_acquire) + mod[1], 0.0f, 1.0f);
        sm_damp  = std::clamp(p_damp.load(std::memory_order_acquire) + mod[2], 0.0f, 1.0f);
        sm_smear = std::clamp(p_smear.load(std::memory_order_acquire) + mod[3], 0.0f, 1.0f);
        sm_drive = std::clamp(p_drive.load(std::memory_order_acquire) + mod[4], 0.0f, 1.0f);
        sm_mix   = std::clamp(p_mix.load(std::memory_order_acquire) + mod[5], 0.0f, 1.0f);
    }

    double get_param_val(uint32_t id) const noexcept {
        switch (id) {
            case pid_ROOT_PITCH: return p_pitch.load(std::memory_order_acquire);
            case pid_RESONANCE:  return p_res.load(std::memory_order_acquire);
            case pid_DAMPING:    return p_damp.load(std::memory_order_acquire);
            case pid_SMEAR:      return p_smear.load(std::memory_order_acquire);
            case pid_DRIVE:      return p_drive.load(std::memory_order_acquire);
            case pid_MIX:        return p_mix.load(std::memory_order_acquire);
            case pid_VOICING:    return static_cast<double>(p_voicing.load(std::memory_order_acquire));
            default:             return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float c = clamp_param(id, val);
        switch (id) {
            case pid_ROOT_PITCH:
                p_pitch.store(c, std::memory_order_relaxed);
                clear_poly_req.store(true, std::memory_order_release);
                break;
            case pid_RESONANCE:  p_res.store(c, std::memory_order_relaxed); break;
            case pid_DAMPING:    p_damp.store(c, std::memory_order_relaxed); break;
            case pid_SMEAR:      p_smear.store(c, std::memory_order_relaxed); break;
            case pid_DRIVE:      p_drive.store(c, std::memory_order_relaxed); break;
            case pid_MIX:        p_mix.store(c, std::memory_order_relaxed); break;
            case pid_VOICING:
                p_voicing.store(static_cast<int32_t>(c), std::memory_order_relaxed);
                clear_poly_req.store(true, std::memory_order_release);
                break;
            default: break;
        }
    }
};

// ============================================================================
// Parameters (Cleanly ordered for Ableton / Renoise / Bitwig Inline Sliders!)
// ============================================================================

uint32_t res_param_count(const clap_plugin_t *) { return kParamCount; }

bool res_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    static constexpr const char *kNames[kParamCount] = {
        "Fundamental F0", "Modal Feedback", "HF Loop Damping", "Grain Smear", "Console Sat", "Dry/Wet Mix", "Voicing"
    };
    static constexpr const char *kMods[kParamCount] = {
        "Resonator", "Resonator", "Resonator", "Grain Cloud", "Console", "Master", "Resonator"
    };
    info->id = idx;
    std::strncpy(info->name, kNames[idx], sizeof(info->name) - 1);
    std::strncpy(info->module, kMods[idx], sizeof(info->module) - 1);
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;
    info->flags = (idx == pid_VOICING)
        ? (CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED)
        : (CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE);
    return true;
}

bool res_param_get_value(const clap_plugin_t *plugin, clap_id param_id, double *value) {
    if (!plugin || !value || param_id >= kParamCount) return false;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    *value = plug->get_param_val(param_id);
    return true;
}

bool res_param_value_to_text(const clap_plugin_t *, clap_id param_id, double value, char *display, uint32_t size) {
    if (!display || size == 0 || !std::isfinite(value)) return false;
    switch (param_id) {
        case pid_ROOT_PITCH:
            format_pitch_note(value, display, size);
            return true;
        case pid_VOICING: {
            const int v = std::clamp(static_cast<int>(std::round(value)), 0, 3);
            std::snprintf(display, size, "%s", kVoicings[v].label);
            return true;
        }
        default:
            std::snprintf(display, size, "%.0f %%", std::clamp(value, 0.0, 1.0) * 100.0);
            return true;
    }
}

bool res_param_text_to_value(const clap_plugin_t *, clap_id param_id, const char *display, double *value) {
    if (!display || !value || param_id >= kParamCount) return false;
    if (param_id == pid_VOICING) {
        if (contains_ci(display, "minor") || contains_ci(display, "berlin"))   { *value = 1.0; return true; }
        if (contains_ci(display, "stack") || contains_ci(display, "5th"))      { *value = 2.0; return true; }
        if (contains_ci(display, "inharm") || contains_ci(display, "metal"))   { *value = 3.0; return true; }
        if (contains_ci(display, "harm") || contains_ci(display, "9th"))       { *value = 0.0; return true; }
    }
    char *endptr = nullptr;
    const double raw = std::strtod(display, &endptr);
    if (endptr == display || !std::isfinite(raw)) return false;
    if (param_id == pid_ROOT_PITCH) {
        if (raw > 20.0) {
            const double midi = 69.0 + 12.0 * std::log2(raw / 440.0);
            *value = std::clamp((midi - 36.0) / 36.0, 0.0, 1.0);
        } else {
            *value = std::clamp(raw, 0.0, 1.0);
        }
        return true;
    }
    if (param_id == pid_VOICING) {
        *value = clamp_param(pid_VOICING, raw);
        return true;
    }
    *value = std::clamp((raw > 1.0) ? (raw * 0.01) : raw, 0.0, 1.0);
    return true;
}

static void res_drain_ui_events(AethelResonanzPlug *plug, const clap_output_events_t *out) noexcept {
    UiParamEvent uev{};
    while (plug->ui_queue.pop(uev)) {
        if (uev.type == UiParamEvent::Change) {
            plug->store_param_val(uev.param_id, uev.value);
        }
        if (!out || !out->try_push) continue;
        if (uev.type == UiParamEvent::Begin || uev.type == UiParamEvent::End) {
            clap_event_param_gesture_t g{};
            g.header.size = sizeof(g);
            g.header.time = 0;
            g.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            g.header.type = (uev.type == UiParamEvent::Begin) ? CLAP_EVENT_PARAM_GESTURE_BEGIN : CLAP_EVENT_PARAM_GESTURE_END;
            g.param_id = uev.param_id;
            out->try_push(out, &g.header);
        } else {
            clap_event_param_value_t pv{};
            pv.header.size = sizeof(pv);
            pv.header.time = 0;
            pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            pv.header.type = CLAP_EVENT_PARAM_VALUE;
            pv.param_id = uev.param_id;
            pv.note_id = -1; pv.port_index = -1; pv.channel = -1; pv.key = -1;
            pv.value = uev.value;
            out->try_push(out, &pv.header);
        }
    }
}

static void res_handle_note_on(AethelResonanzPlug *plug, int key) noexcept {
    if (plug->midi_chord.note_on(key)) {
        const float norm = static_cast<float>(midi_to_pitch_norm(key));
        plug->p_pitch.store(norm, std::memory_order_relaxed);
    }
}

static void res_process_event(AethelResonanzPlug *plug, const clap_event_header_t *hdr) noexcept {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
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
        res_handle_note_on(plug, nev->key);
    } else if (hdr->type == CLAP_EVENT_NOTE_OFF || hdr->type == CLAP_EVENT_NOTE_CHOKE) {
        const auto *nev = reinterpret_cast<const clap_event_note_t *>(hdr);
        plug->midi_chord.note_off(nev->key);
    } else if (hdr->type == CLAP_EVENT_MIDI) {
        // Raw 3-byte MIDI support (ensures Piano Roll / Tracker routing works in EVERY DAW!)
        const auto *mev = reinterpret_cast<const clap_event_midi_t *>(hdr);
        const uint8_t st = mev->data[0] & 0xF0u;
        if (st == 0x90u && mev->data[2] > 0u) {
            res_handle_note_on(plug, static_cast<int>(mev->data[1]));
        } else if (st == 0x80u || (st == 0x90u && mev->data[2] == 0u)) {
            plug->midi_chord.note_off(static_cast<int>(mev->data[1]));
        } else if (st == 0xE0u) {
            const int bend14 = (static_cast<int>(mev->data[2]) << 7) | static_cast<int>(mev->data[1]);
            plug->midi_chord.pitch_bend_semi = (static_cast<float>(bend14 - 8192) / 8192.0f) * 2.0f;
        }
    }
}

void res_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    if (!plugin) return;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    res_drain_ui_events(plug, out);
    if (in) {
        const uint32_t sz = in->size(in);
        for (uint32_t i = 0; i < sz; ++i) res_process_event(plug, in->get(in, i));
    }
    if (plug->clear_poly_req.exchange(false, std::memory_order_acq_rel)) {
        plug->midi_chord.clear_poly_chord();
    }
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel) || !plug->active) {
        plug->snap_smoothed();
    }
    plug->dsp.publish_telemetry(plug->telemetry, plug->midi_chord, 0.0f, 0.0f);
}

static const clap_plugin_params_t s_res_params = {
    res_param_count, res_param_get_info, res_param_get_value,
    res_param_value_to_text, res_param_text_to_value, res_flush
};

// ============================================================================
// Audio & Note Ports (1-Note & 4-Voice Polyphonic MIDI Chords!)
// ============================================================================

uint32_t res_audio_ports_count(const clap_plugin_t *, bool) { return 1; }
bool res_audio_ports_get(const clap_plugin_t *, uint32_t index, bool is_input, clap_audio_port_info_t *info) {
    if (index > 0 || !info) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = is_input ? 0 : 1;
    std::strncpy(info->name, is_input ? "Stereo In" : "Stereo Out", sizeof(info->name) - 1);
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = is_input ? 1 : 0;
    return true;
}
static const clap_plugin_audio_ports_t s_res_audio_ports = {res_audio_ports_count, res_audio_ports_get};

uint32_t res_note_ports_count(const clap_plugin_t *, bool is_input) { return is_input ? 1u : 0u; }
bool res_note_ports_get(const clap_plugin_t *, uint32_t index, bool is_input, clap_note_port_info_t *info) {
    if (!is_input || index > 0 || !info) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::strncpy(info->name, "MIDI Chord / Pitch", sizeof(info->name) - 1);
    return true;
}
static const clap_plugin_note_ports_t s_res_note_ports = {res_note_ports_count, res_note_ports_get};

// ============================================================================
// State Save / Load
// ============================================================================

#pragma pack(push, 1)
struct ResonanzState {
    uint32_t magic;   // 'RESZ'
    uint32_t version; // 1 or 2
    float pitch, res, damp, smear, drive, mix;
    int32_t voicing;
};
struct ResonanzShellExt {
    int32_t routing;
    uint8_t hq_2x;
    uint8_t bypass;
    uint8_t reserved[2];
};
#pragma pack(pop)

bool res_state_save(const clap_plugin_t *plugin, const clap_ostream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    ResonanzState st{};
    st.magic = 0x5245535Au; // 'RESZ'
    st.version = 2;
    st.pitch   = plug->p_pitch.load(std::memory_order_acquire);
    st.res     = plug->p_res.load(std::memory_order_acquire);
    st.damp    = plug->p_damp.load(std::memory_order_acquire);
    st.smear   = plug->p_smear.load(std::memory_order_acquire);
    st.drive   = plug->p_drive.load(std::memory_order_acquire);
    st.mix     = plug->p_mix.load(std::memory_order_acquire);
    st.voicing = plug->p_voicing.load(std::memory_order_acquire);
    ResonanzShellExt ext{};
    ext.routing = plug->shell_params.routing.load(std::memory_order_acquire);
    ext.hq_2x   = plug->shell_params.hq_2x.load(std::memory_order_acquire) ? 1u : 0u;
    ext.bypass  = plug->shell_params.bypass.load(std::memory_order_acquire) ? 1u : 0u;
    auto write_all = [&](const void *src, size_t sz) -> bool {
        const char *ptr = static_cast<const char *>(src);
        int64_t rem = static_cast<int64_t>(sz);
        while (rem > 0) {
            const int64_t w = stream->write(stream, ptr, rem);
            if (w <= 0) return false;
            ptr += w; rem -= w;
        }
        return true;
    };
    return write_all(&st, sizeof(st)) && write_all(&ext, sizeof(ext));
}

bool res_state_load(const clap_plugin_t *plugin, const clap_istream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    auto read_all = [&](void *dst, size_t sz) -> bool {
        char *ptr = static_cast<char *>(dst);
        int64_t rem = static_cast<int64_t>(sz);
        while (rem > 0) {
            const int64_t r = stream->read(stream, ptr, rem);
            if (r <= 0) return false;
            ptr += r; rem -= r;
        }
        return true;
    };
    ResonanzState st{};
    if (!read_all(&st, sizeof(st))) return false;
    if ((st.magic != 0x5245535Au && st.magic != 0x4245544Eu) || (st.version != 1 && st.version != 2)) return false;
    plug->store_param_val(pid_ROOT_PITCH, st.pitch);
    plug->store_param_val(pid_RESONANCE,  st.res);
    plug->store_param_val(pid_DAMPING,    st.damp);
    plug->store_param_val(pid_SMEAR,      st.smear);
    plug->store_param_val(pid_DRIVE,      st.drive);
    plug->store_param_val(pid_MIX,        st.mix);
    plug->store_param_val(pid_VOICING,    st.voicing);
    if (st.version >= 2) {
        ResonanzShellExt ext{};
        if (read_all(&ext, sizeof(ext))) {
            plug->shell_params.routing.store(std::clamp(ext.routing, 0, 2), std::memory_order_relaxed);
            plug->shell_params.hq_2x.store(ext.hq_2x != 0u, std::memory_order_relaxed);
            plug->shell_params.bypass.store(ext.bypass != 0u, std::memory_order_relaxed);
        }
    }
    plug->state_dirty.store(true, std::memory_order_release);
    if (plug->host && plug->host_params) {
        plug->host_params->rescan(plug->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT);
        plug->host_params->request_flush(plug->host);
    }
    return true;
}

static const clap_plugin_state_t s_res_state = {res_state_save, res_state_load};

uint32_t res_latency_get(const clap_plugin_t *) { return 0; }
static const clap_plugin_latency_t s_res_latency = {res_latency_get};

uint32_t res_tail_get(const clap_plugin_t *) { return UINT32_MAX; }
static const clap_plugin_tail_t s_res_tail = {res_tail_get};

// ============================================================================
// Anti-Skeuomorphic Laboratory CAD UI — Analytical Modal Comb + MIDI Chord HUD
// ============================================================================

static std::unique_ptr<AethelCadUi> create_resonanz_ui(AethelResonanzPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "RESONANZ";
    spec.catalog_id = "P02";
    spec.subtitle = "4-TAP MODAL COMB RESONATOR  /  POLY MIDI CHORD + REVERSE GRAIN";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);  // Braun Signal Vermilion
    spec.accent2 = Color::hex(0x8FA8B8); // Oscilloscope Cold Steel

    spec.presets = {
        {"CATHEDRAL HALO",  {0.36, 0.78, 0.42, 0.58, 0.35, 0.85, 0.0}},
        {"BERLIN DUB CHORD",{0.11, 0.84, 0.28, 0.44, 0.48, 0.76, 1.0}},
        {"FIFTH MONOLITH",  {0.06, 0.90, 0.36, 0.68, 0.52, 0.88, 2.0}},
        {"METAL PLATE WASH",{0.58, 0.76, 0.72, 0.82, 0.40, 0.84, 3.0}},
        {"TIGHT CHAMBER",   {0.53, 0.32, 0.60, 0.14, 0.22, 0.45, 0.0}},
        {"SUB OCTAVE CLOUD",{0.00, 0.68, 0.22, 0.94, 0.62, 0.92, 1.0}}
    };

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_VOICING;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kVoicings[i].label;

    spec.xy_pad.enabled = true;
    spec.xy_pad.param_x = pid_ROOT_PITCH;
    spec.xy_pad.param_y = pid_RESONANCE;
    spec.xy_pad.x_min = 0.0; spec.xy_pad.x_max = 1.0; spec.xy_pad.x_def = kParamRanges[pid_ROOT_PITCH].def_v;
    spec.xy_pad.y_min = 0.0; spec.xy_pad.y_max = 1.0; spec.xy_pad.y_def = kParamRanges[pid_RESONANCE].def_v;
    spec.xy_pad.x_label = "F0";
    spec.xy_pad.y_label = "FB";
    spec.xy_pad.plot_bottom_inset = 52.0f;

    spec.sliders = {
        {pid_ROOT_PITCH, "FUNDAMENTAL F0",  0.0, 1.0, kParamRanges[pid_ROOT_PITCH].def_v, false},
        {pid_RESONANCE,  "MODAL FEEDBACK",  0.0, 1.0, kParamRanges[pid_RESONANCE].def_v,  false},
        {pid_DAMPING,    "HF LOOP DAMPING", 0.0, 1.0, kParamRanges[pid_DAMPING].def_v,    false},
        {pid_SMEAR,      "GRAIN SMEAR",     0.0, 1.0, kParamRanges[pid_SMEAR].def_v,      false},
        {pid_DRIVE,      "CONSOLE SAT",     0.0, 1.0, kParamRanges[pid_DRIVE].def_v,      false},
        {pid_MIX,        "WET / DRY RATIO", 0.0, 1.0, kParamRanges[pid_MIX].def_v,        false}
    };

    PluginUiCallbacks cb{};
    cb.get_param = [plug](uint32_t id) { return plug->get_param_val(id); };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double val) {
        if (t == UiParamEvent::Change) plug->store_param_val(id, val);
        plug->ui_queue.push({t, id, val});
        if (plug->host && plug->host_params && plug->host_params->request_flush) {
            plug->host_params->request_flush(plug->host);
        }
    };
    cb.format_param = [](uint32_t id, double val, char *buf, size_t sz) {
        res_param_value_to_text(nullptr, id, val, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.in_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_peak.load(std::memory_order_relaxed)};
    };
    cb.shell_params = &plug->shell_params;
    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float /*time_sec*/) {
        const float pitch = plug->p_pitch.load(std::memory_order_relaxed);
        const float res   = plug->p_res.load(std::memory_order_relaxed);
        const float damp  = plug->p_damp.load(std::memory_order_relaxed);
        const float smear = plug->p_smear.load(std::memory_order_relaxed);
        const int voicing = std::clamp(plug->p_voicing.load(std::memory_order_relaxed), 0, 3);
        const auto &vt = kVoicings[voicing];
        const float fb = 0.22f + std::pow(res, 0.78f) * 0.745f;
        const float lp_a = 0.055f + damp * damp * 0.55f;

        const bool poly_midi = plug->telemetry.poly_midi_active.load(std::memory_order_relaxed);
        float tap_freqs[4]{};
        if (poly_midi) {
            for (int t = 0; t < 4; ++t) {
                tap_freqs[t] = std::max(24.0f, plug->telemetry.active_freq[t].load(std::memory_order_relaxed));
            }
        } else {
            const float root_hz = pitch_norm_to_hz(pitch);
            for (int t = 0; t < 4; ++t) tap_freqs[t] = root_hz * vt.ratio_l[t];
        }

        const Rect plot{s.x + 36.0f, s.y + 22.0f, s.w - 50.0f, s.h - 74.0f};
        c.stroke_rect_sharp(plot, p.border);

        // Top-left mathematical specification / Live MIDI Chord stamp
        char spec_lbl[112]{};
        if (poly_midi) {
            const int clen = std::clamp(plug->telemetry.chord_len.load(std::memory_order_relaxed), 2, 4);
            char nstr[48]{};
            size_t pos = 0;
            for (int k = 0; k < clen; ++k) {
                char nb[12]{};
                format_midi_note_short(plug->telemetry.chord_notes[k].load(std::memory_order_relaxed), nb, sizeof(nb));
                pos += static_cast<size_t>(std::snprintf(nstr + pos, sizeof(nstr) - pos, "%s%s", (k > 0 ? " " : ""), nb));
            }
            std::snprintf(spec_lbl, sizeof(spec_lbl), "MIDI CHORD LOCK: [%s]   //   FB=%.2F", nstr, fb);
        } else {
            std::snprintf(spec_lbl, sizeof(spec_lbl), "H(Z) = SUM G_K / (1 - %.2F*Z^-D_K)   //   %s", fb, vt.label);
        }
        c.draw_text(s.x + 12.0f, s.y + 7.5f, spec_lbl, 6.8f, poly_midi ? p.accent : p.text_sec, CadCanvas::Align::Left, 1.05f);

        static constexpr float kDbTicks[4] = {12.0f, 0.0f, -12.0f, -24.0f};
        static constexpr const char *kDbNames[4] = {"+12", "0", "-12", "-24"};
        auto db_to_y = [&](float db) -> float {
            const float n = std::clamp((db + 28.0f) / 42.0f, 0.0f, 1.0f);
            return plot.y + (1.0f - n) * plot.h;
        };
        for (int i = 0; i < 4; ++i) {
            const float gy = db_to_y(kDbTicks[i]);
            c.draw_hline(plot.x + 1.0f, plot.right() - 1.0f, gy, (i == 1) ? p.border_hi : p.grid);
            c.draw_text(plot.x - 5.0f, gy - 3.0f, kDbNames[i], 5.8f, p.text_dim, CadCanvas::Align::Right, 0.95f);
        }

        const float f_min = 45.0f, f_max = 4000.0f;
        const float log_span = std::log2(f_max / f_min);
        auto hz_to_x = [&](float hz) -> float {
            const float u = std::clamp(std::log2(std::max(f_min, hz) / f_min) / log_span, 0.0f, 1.0f);
            return plot.x + u * plot.w;
        };
        static constexpr float kFreqTicks[7] = {50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f};
        static constexpr const char *kFreqLbl[7] = {"50", "100", "200", "500", "1K", "2K", "4K"};
        for (int i = 0; i < 7; ++i) {
            const float gx = hz_to_x(kFreqTicks[i]);
            c.draw_vline(gx, plot.y + 1.0f, plot.bottom() - 1.0f, p.grid);
            c.draw_text(gx, plot.bottom() + 4.5f, kFreqLbl[i], 5.8f, p.text_dim,
                        (i == 6) ? CadCanvas::Align::Right : CadCanvas::Align::Center, 0.95f);
        }

        // Analytical 4-Tap Damped Comb Magnitude Spectrum |H(e^jw)|
        const int npts = 220;
        float prev_x = 0.0f, prev_y = 0.0f;
        for (int i = 0; i <= npts; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(npts);
            const float f = f_min * std::exp2(u * log_span);
            const float w = 6.28318530718f * f / 48000.0f;
            const float oma = 1.0f - lp_a;
            const float lr = 1.0f - oma * std::cos(w);
            const float li = oma * std::sin(w);
            const float lp_mag = lp_a / std::max(1e-4f, std::sqrt(lr * lr + li * li));
            const float lp_ph  = -std::atan2(li, lr);

            float sum_re = 0.0f, sum_im = 0.0f;
            for (int t = 0; t < 4; ++t) {
                const float delay_rad = 6.28318530718f * (f / tap_freqs[t]);
                const float r_eff = std::min(0.955f, fb * lp_mag);
                const float ph = delay_rad - lp_ph;
                const float dr = 1.0f - r_eff * std::cos(ph);
                const float di = r_eff * std::sin(ph);
                const float d2 = std::max(1e-4f, dr * dr + di * di);
                const float g_t = poly_midi ? 0.27f : vt.gain[t];
                sum_re += g_t * (dr / d2);
                sum_im += g_t * (-di / d2);
            }
            const float mag = std::sqrt(sum_re * sum_re + sum_im * sum_im) * 0.55f;
            const float db = 20.0f * std::log10(std::max(1e-4f, mag));
            const float px = plot.x + u * plot.w;
            const float py = db_to_y(db);

            if ((i % 2) == 0 && py < plot.bottom() - 2.0f) {
                c.draw_vline(px, py + 1.0f, plot.bottom() - 1.0f, p.accent2.with_alpha(24));
            }
            if (i > 0) {
                c.draw_line_aa(prev_x, prev_y, px, py, 0.72f, p.text_pri.with_alpha(220));
            }
            prev_x = px; prev_y = py;
        }

        // 4 Primary Modal Pole Stems + Live Excitation Telemetry Markers
        for (int t = 0; t < 4; ++t) {
            const float px = hz_to_x(tap_freqs[t]);
            const float env = std::clamp(plug->telemetry.pillar_env[t].load(std::memory_order_relaxed) * 1.3f, 0.0f, 1.0f);
            const float stem_top = plot.bottom() - std::max(8.0f, (plot.h - 14.0f) * (0.20f + 0.78f * env));
            c.draw_vline(px, stem_top, plot.bottom() - 1.0f, p.accent.with_alpha(200));
            c.fill_rect(std::round(px) - 2.0f, std::round(stem_top) - 1.0f, 5.0f, 3.0f, p.accent);
        }

        // Bottom Strip: Exact Modal Delay Table (M1..M4 ms) + Dual-Grain Timeline
        const float strip_y = s.bottom() - 34.0f;
        c.draw_hline(s.x, s.right(), strip_y, p.border);

        char delay_tbl[128]{};
        std::snprintf(delay_tbl, sizeof(delay_tbl),
                      "M1:%.1FMS  M2:%.1FMS  M3:%.1FMS  M4:%.1FMS",
                      1000.0f / tap_freqs[0], 1000.0f / tap_freqs[1],
                      1000.0f / tap_freqs[2], 1000.0f / tap_freqs[3]);
        c.draw_text(s.x + 12.0f, strip_y + 7.0f, delay_tbl, 6.4f, p.text_sec, CadCanvas::Align::Left, 0.95f);

        const float grain_ms = 95.0f + smear * 210.0f;
        char grain_lbl[64]{};
        std::snprintf(grain_lbl, sizeof(grain_lbl), "GRAIN WIN:%.0FMS  FWD:+1.0X  REV:-0.5X", grain_ms);
        c.draw_text(s.right() - 12.0f, strip_y + 7.0f, grain_lbl, 6.4f, p.text_dim, CadCanvas::Align::Right, 0.95f);

        const float g_x0 = s.x + 12.0f, g_w = s.w - 24.0f, g_bot = s.bottom() - 5.0f;
        const float ph0 = plug->telemetry.grain_phase0.load(std::memory_order_relaxed);
        const float ph1 = plug->telemetry.grain_phase1.load(std::memory_order_relaxed);
        const float g_env = std::clamp(plug->telemetry.grain_env.load(std::memory_order_relaxed) * 1.4f, 0.15f, 1.0f);
        c.draw_hline(g_x0, g_x0 + g_w, g_bot, p.border);

        auto draw_hann_win = [&](float center_u, float width_u, float amp, Color col) {
            const int segs = 24;
            float lx = 0.0f, ly = 0.0f;
            for (int k = 0; k <= segs; ++k) {
                const float t = static_cast<float>(k) / static_cast<float>(segs);
                const float x = g_x0 + std::clamp(center_u + (t - 0.5f) * width_u, 0.0f, 1.0f) * g_w;
                const float y = g_bot - 0.5f * (1.0f - std::cos(6.2831853f * t)) * 10.0f * amp;
                if (k > 0) c.draw_line_aa(lx, ly, x, y, 0.65f, col);
                lx = x; ly = y;
            }
        };
        if (smear > 0.01f) {
            draw_hann_win(0.15f + ph0 * 0.70f, 0.16f + smear * 0.14f, g_env * (0.4f + 0.6f * smear), p.accent2);
            draw_hann_win(0.85f - ph1 * 0.70f, 0.16f + smear * 0.14f, g_env * (0.4f + 0.6f * smear), p.accent);
        }
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

bool res_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
bool res_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool res_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_resonanz_ui(plug));
    return plug->gui != nullptr;
}
void res_gui_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    plug->gui.reset();
}
bool res_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool res_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    if (plug->gui) return plug->gui->get_size(w, h);
    if (w) *w = AethelCadUi::kLogicalWidth;
    if (h) *h = AethelCadUi::kLogicalHeight;
    return true;
}
bool res_gui_can_resize(const clap_plugin_t *) { return true; }
bool res_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = true;
    hints->aspect_ratio_width = AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = AethelCadUi::kLogicalHeight;
    return true;
}
bool res_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
    if (!w || !h) return false;
    const float sc = std::clamp(static_cast<float>(*w) / static_cast<float>(AethelCadUi::kLogicalWidth), 1.0f, 2.0f);
    *w = static_cast<uint32_t>(std::lround(AethelCadUi::kLogicalWidth * sc));
    *h = static_cast<uint32_t>(std::lround(AethelCadUi::kLogicalHeight * sc));
    return true;
}
bool res_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool res_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->set_parent(window);
}
bool res_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void res_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool res_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->show();
}
bool res_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_res_gui = {
    res_gui_is_api_supported, res_gui_get_preferred_api, res_gui_create, res_gui_destroy,
    res_gui_set_scale, res_gui_get_size, res_gui_can_resize, res_gui_get_resize_hints,
    res_gui_adjust_size, res_gui_set_size, res_gui_set_parent, res_gui_set_transient,
    res_gui_suggest_title, res_gui_show, res_gui_hide
};

void res_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_res_timer = {res_on_timer};

void res_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_res_fd = {res_on_posix_fd};

// ============================================================================
// Lifecycle & Audio Processing
// ============================================================================

bool res_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}

void res_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}

bool res_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    plug->sample_rate = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    plug->shell.set_base_sample_rate(plug->sample_rate);
    const bool want_2x = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    plug->shell.sync_oversampling_rate(want_2x, [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    if (!want_2x) plug->dsp.set_sample_rate(plug->sample_rate);
    plug->dsp.reset();
    plug->midi_chord.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->update_smooth_coeff();
    plug->snap_smoothed();
    plug->state_dirty.store(false, std::memory_order_release);
    plug->active = true;
    return true;
}

void res_deactivate(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    if (plug) plug->active = false;
}

bool res_start_processing(const clap_plugin_t *) { return true; }
void res_stop_processing(const clap_plugin_t *) {}

void res_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->shell.reset();
    plug->midi_chord.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->snap_smoothed();
}

clap_process_status res_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelResonanzPlug *>(plugin->plugin_data);

    res_drain_ui_events(plug, process->out_events);
    if (plug->clear_poly_req.exchange(false, std::memory_order_acq_rel)) {
        plug->midi_chord.clear_poly_chord();
    }
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) {
        plug->snap_smoothed();
    }

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;
    if (nframes == 0) {
        for (uint32_t i = 0; i < nev; ++i) res_process_event(plug, process->in_events->get(process->in_events, i));
        return CLAP_PROCESS_CONTINUE;
    }

    if (process->audio_inputs_count == 0 || process->audio_outputs_count == 0 ||
        !process->audio_inputs || !process->audio_outputs) {
        return CLAP_PROCESS_CONTINUE;
    }
    const uint32_t in_ch = process->audio_inputs[0].channel_count;
    const uint32_t out_ch = process->audio_outputs[0].channel_count;
    if (in_ch == 0 || out_ch == 0 || !process->audio_inputs[0].data32 || !process->audio_outputs[0].data32) {
        return CLAP_PROCESS_CONTINUE;
    }

    const float *in_l = process->audio_inputs[0].data32[0];
    const float *in_r = (in_ch > 1 && process->audio_inputs[0].data32[1]) ? process->audio_inputs[0].data32[1] : in_l;
    float *out_l = process->audio_outputs[0].data32[0];
    float *out_r = (out_ch > 1 && process->audio_outputs[0].data32[1]) ? process->audio_outputs[0].data32[1] : out_l;
    if (!in_l || !out_l) return CLAP_PROCESS_CONTINUE;

    uint32_t ev_idx = 0;
    uint32_t next_ev = (nev > 0 && process->in_events->get(process->in_events, 0))
                           ? std::min(process->in_events->get(process->in_events, 0)->time, nframes)
                           : nframes;

    const float c = plug->sm_coeff;
    float in_pk = 0.0f, out_pk = 0.0f;

    plug->shell.sync_oversampling_rate(
        plug->shell_params.hq_2x.load(std::memory_order_relaxed),
        [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    const auto routing = static_cast<aethel_dsp::RoutingMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const bool is_byp = plug->shell_params.bypass.load(std::memory_order_relaxed);
    const bool is_delta = plug->shell_params.delta.load(std::memory_order_relaxed);

    static constexpr float kPolyGains[4] = {0.28f, 0.27f, 0.25f, 0.23f};

    for (uint32_t i = 0; i < nframes;) {
        while (ev_idx < nev && next_ev <= i) {
            const clap_event_header_t *hdr = process->in_events->get(process->in_events, ev_idx);
            if (hdr && hdr->time > i) { next_ev = std::min(hdr->time, nframes); break; }
            res_process_event(plug, hdr);
            ++ev_idx;
            next_ev = (ev_idx < nev && process->in_events->get(process->in_events, ev_idx))
                          ? std::min(process->in_events->get(process->in_events, ev_idx)->time, nframes)
                          : nframes;
        }

        const uint32_t end_f = std::max(i + 1u, std::min(next_ev, nframes));
        const float t_pitch = std::clamp(plug->p_pitch.load(std::memory_order_relaxed) + plug->mod[0], 0.0f, 1.0f);
        const float t_res   = std::clamp(plug->p_res.load(std::memory_order_relaxed) + plug->mod[1], 0.0f, 1.0f);
        const float t_damp  = std::clamp(plug->p_damp.load(std::memory_order_relaxed) + plug->mod[2], 0.0f, 1.0f);
        const float t_smear = std::clamp(plug->p_smear.load(std::memory_order_relaxed) + plug->mod[3], 0.0f, 1.0f);
        const float t_drive = std::clamp(plug->p_drive.load(std::memory_order_relaxed) + plug->mod[4], 0.0f, 1.0f);
        const float t_mix   = std::clamp(plug->p_mix.load(std::memory_order_relaxed) + plug->mod[5], 0.0f, 1.0f);
        const int32_t voicing = plug->p_voicing.load(std::memory_order_relaxed);
        const float *gains = plug->midi_chord.poly_chord_active ? kPolyGains : kVoicings[std::clamp(voicing, 0, 3)].gain;

        for (; i < end_f; ++i) {
            plug->sm_pitch += c * (t_pitch - plug->sm_pitch);
            plug->sm_res   += c * (t_res   - plug->sm_res);
            plug->sm_damp  += c * (t_damp  - plug->sm_damp);
            plug->sm_smear += c * (t_smear - plug->sm_smear);
            plug->sm_drive += c * (t_drive - plug->sm_drive);
            plug->sm_mix   += c * (t_mix   - plug->sm_mix);

            float fl[4], fr[4];
            plug->midi_chord.compute_modal_freqs(plug->sm_pitch, voicing, fl, fr);

            const float il = in_l[i], ir = in_r[i];
            in_pk = std::max(in_pk, std::max(std::abs(il), std::abs(ir)));

            float ol = 0.0f, or_ = 0.0f;
            plug->shell.process_frame(
                il, ir, routing, is_byp, is_delta,
                [&](float xl, float xr, float &yl, float &yr) noexcept {
                    plug->dsp.process_sample_freqs(xl, xr, fl, fr, gains,
                                                   plug->sm_res, plug->sm_damp,
                                                   plug->sm_smear, plug->sm_drive, plug->sm_mix,
                                                   yl, yr);
                },
                ol, or_);
            out_pk = std::max(out_pk, std::max(std::abs(ol), std::abs(or_)));
            out_l[i] = ol;
            if (out_ch > 1 && out_r != out_l) out_r[i] = or_;
        }
    }

    plug->dsp.publish_telemetry(plug->telemetry, plug->midi_chord, in_pk, out_pk);
    return CLAP_PROCESS_CONTINUE;
}

const void *res_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_res_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))       return &s_res_note_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_res_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_res_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_res_latency;
    if (!std::strcmp(id, CLAP_EXT_TAIL))             return &s_res_tail;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_res_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_res_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_res_fd;
    return nullptr;
}

void res_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_resonanz_plugin(const clap_host_t *host) {
    auto *plug = new AethelResonanzPlug();
    plug->host = host;
    plug->plugin.desc = &s_aethel_resonanz_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = res_init;
    plug->plugin.destroy = res_destroy;
    plug->plugin.activate = res_activate;
    plug->plugin.deactivate = res_deactivate;
    plug->plugin.start_processing = res_start_processing;
    plug->plugin.stop_processing = res_stop_processing;
    plug->plugin.reset = res_reset;
    plug->plugin.process = res_process;
    plug->plugin.get_extension = res_get_extension;
    plug->plugin.on_main_thread = res_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_resonanz_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_resonanz_desc.id) ? create_resonanz_plugin(host) : nullptr;
}

static const clap_plugin_factory_t s_res_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};

#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_res_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_resonanz_init(const char *) { return true; }
void aethel_resonanz_deinit(void) {}
const void *aethel_resonanz_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_res_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_res_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_res_factory_as_vst3;
#endif
    return nullptr;
}
