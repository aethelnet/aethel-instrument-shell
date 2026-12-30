#include <clap/clap.h>
#ifdef AETHEL_HAS_CLAP_WRAPPER
#include "clapwrapper/vst3.h"
#endif

#include "aethel_zerfall_entry.h"
#include "aethel_zerfall_dsp.hpp"
#include "audio_core/platform/platform_detect.hpp"
#include "plugins/aethel_cad_ui/aethel_gui_host.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

using namespace aethel_zerfall;
using namespace aethel_ui;

static const char *s_plugin_features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_DISTORTION,
    CLAP_PLUGIN_FEATURE_FILTER,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_zerfall_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.zerfall",
    "Aethel ZERFALL",
    "Aethel Audio",
    "https://aethelburg.network",
    "",
    "",
    "1.0.0",
    "Berlin Degradation Console: Cassette Tape, SP-1200 12-Bit DAC, Buchla Wavefolder & ZDF Output Filter",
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

struct AethelZerfallPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};

    std::atomic<float> p_drive{kParamRanges[pid_DRIVE].def_v};
    std::atomic<float> p_crush{kParamRanges[pid_CRUSH].def_v};
    std::atomic<float> p_wobble{kParamRanges[pid_WOBBLE].def_v};
    std::atomic<float> p_filter{kParamRanges[pid_FILTER].def_v};
    std::atomic<float> p_noise{kParamRanges[pid_NOISE].def_v};
    std::atomic<float> p_mix{kParamRanges[pid_MIX].def_v};
    std::atomic<int32_t> p_topo{static_cast<int32_t>(kParamRanges[pid_TOPOLOGY].def_v)};
    std::atomic<bool> state_dirty{false};

    float mod[6]{0, 0, 0, 0, 0, 0};

    float sm_drive{kParamRanges[pid_DRIVE].def_v};
    float sm_crush{kParamRanges[pid_CRUSH].def_v};
    float sm_wobble{kParamRanges[pid_WOBBLE].def_v};
    float sm_filter{kParamRanges[pid_FILTER].def_v};
    float sm_noise{kParamRanges[pid_NOISE].def_v};
    float sm_mix{kParamRanges[pid_MIX].def_v};
    float sm_coeff{0.00104f};

    AethelZerfallDsp dsp;
    aethel_dsp::StereoDspShell shell;
    aethel_dsp::ShellParams shell_params;
    ZerfallTelemetry telemetry;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    void update_smooth_coeff() noexcept {
        const float sr = (sample_rate > 1.0) ? static_cast<float>(sample_rate) : 48000.0f;
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * sr));
    }

    void snap_smoothed() noexcept {
        sm_drive  = std::clamp(p_drive.load(std::memory_order_acquire)  + mod[0], 0.0f, 1.0f);
        sm_crush  = std::clamp(p_crush.load(std::memory_order_acquire)  + mod[1], 0.0f, 1.0f);
        sm_wobble = std::clamp(p_wobble.load(std::memory_order_acquire) + mod[2], 0.0f, 1.0f);
        sm_filter = std::clamp(p_filter.load(std::memory_order_acquire) + mod[3], 0.0f, 1.0f);
        sm_noise  = std::clamp(p_noise.load(std::memory_order_acquire)  + mod[4], 0.0f, 1.0f);
        sm_mix    = std::clamp(p_mix.load(std::memory_order_acquire)    + mod[5], 0.0f, 1.0f);
    }

    double get_param_val(uint32_t id) const noexcept {
        switch (id) {
            case pid_DRIVE:    return p_drive.load(std::memory_order_acquire);
            case pid_CRUSH:    return p_crush.load(std::memory_order_acquire);
            case pid_WOBBLE:   return p_wobble.load(std::memory_order_acquire);
            case pid_FILTER:   return p_filter.load(std::memory_order_acquire);
            case pid_NOISE:    return p_noise.load(std::memory_order_acquire);
            case pid_MIX:      return p_mix.load(std::memory_order_acquire);
            case pid_TOPOLOGY: return static_cast<double>(p_topo.load(std::memory_order_acquire));
            default:           return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float c = clamp_param(id, val);
        switch (id) {
            case pid_DRIVE:    p_drive.store(c, std::memory_order_relaxed); break;
            case pid_CRUSH:    p_crush.store(c, std::memory_order_relaxed); break;
            case pid_WOBBLE:   p_wobble.store(c, std::memory_order_relaxed); break;
            case pid_FILTER:   p_filter.store(c, std::memory_order_relaxed); break;
            case pid_NOISE:    p_noise.store(c, std::memory_order_relaxed); break;
            case pid_MIX:      p_mix.store(c, std::memory_order_relaxed); break;
            case pid_TOPOLOGY: p_topo.store(static_cast<int32_t>(c), std::memory_order_relaxed); break;
            default: break;
        }
    }
};

// ============================================================================
// Parameters (Cleanly ordered for Ableton / Renoise / Bitwig Inline Racks)
// ============================================================================

uint32_t zf_param_count(const clap_plugin_t *) { return kParamCount; }

bool zf_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    static constexpr const char *kNames[kParamCount] = {
        "Drive / Fold", "DAC Crush", "Wow / Flutter", "Head Filter", "Hiss / Dust", "Dry/Wet Mix", "Topology"
    };
    static constexpr const char *kMods[kParamCount] = {
        "Saturation", "12-Bit DAC", "Transport", "Output Filter", "Oxide", "Master", "Console"
    };
    info->id = idx;
    std::strncpy(info->name, kNames[idx], sizeof(info->name) - 1);
    std::strncpy(info->module, kMods[idx], sizeof(info->module) - 1);
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;
    info->flags = (idx == pid_TOPOLOGY)
        ? (CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED)
        : (CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE);
    return true;
}

bool zf_param_get_value(const clap_plugin_t *plugin, clap_id param_id, double *value) {
    if (!plugin || !value || param_id >= kParamCount) return false;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    *value = plug->get_param_val(param_id);
    return true;
}

bool zf_param_value_to_text(const clap_plugin_t *, clap_id param_id, double value, char *display, uint32_t size) {
    if (!display || size == 0 || !std::isfinite(value)) return false;
    switch (param_id) {
        case pid_CRUSH:
            format_crush(value, display, size);
            return true;
        case pid_FILTER:
            format_filter_hz(value, display, size);
            return true;
        case pid_TOPOLOGY: {
            const int m = std::clamp(static_cast<int>(std::round(value)), 0, 3);
            std::snprintf(display, size, "%s", kTopologyLabels[m]);
            return true;
        }
        default:
            std::snprintf(display, size, "%.0f %%", std::clamp(value, 0.0, 1.0) * 100.0);
            return true;
    }
}

bool zf_param_text_to_value(const clap_plugin_t *, clap_id param_id, const char *display, double *value) {
    if (!display || !value || param_id >= kParamCount) return false;
    if (param_id == pid_TOPOLOGY) {
        if (contains_ci(display, "tape"))   { *value = 0.0; return true; }
        if (contains_ci(display, "1200") || contains_ci(display, "dac")) { *value = 1.0; return true; }
        if (contains_ci(display, "buchla") || contains_ci(display, "fold")) { *value = 2.0; return true; }
        if (contains_ci(display, "full") || contains_ci(display, "zerfall")) { *value = 3.0; return true; }
    }
    char *endptr = nullptr;
    const double raw = std::strtod(display, &endptr);
    if (endptr == display || !std::isfinite(raw)) return false;
    if (param_id == pid_FILTER && raw > 20.0) {
        const double hz = contains_ci(display, "k") ? (raw * 1000.0) : raw;
        *value = std::clamp(std::log2(std::max(180.0, hz) / 180.0) / 6.675, 0.0, 1.0);
        return true;
    }
    if (param_id == pid_TOPOLOGY) {
        *value = clamp_param(pid_TOPOLOGY, raw);
        return true;
    }
    *value = std::clamp((raw > 1.0) ? (raw * 0.01) : raw, 0.0, 1.0);
    return true;
}

static void zf_drain_ui_events(AethelZerfallPlug *plug, const clap_output_events_t *out) noexcept {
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

static void zf_process_event(AethelZerfallPlug *plug, const clap_event_header_t *hdr) noexcept {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
    if (hdr->type == CLAP_EVENT_PARAM_VALUE) {
        const auto *ev = reinterpret_cast<const clap_event_param_value_t *>(hdr);
        plug->store_param_val(ev->param_id, ev->value);
    } else if (hdr->type == CLAP_EVENT_PARAM_MOD) {
        const auto *ev = reinterpret_cast<const clap_event_param_mod_t *>(hdr);
        if (ev->param_id < 6 && std::isfinite(ev->amount)) {
            plug->mod[ev->param_id] = static_cast<float>(ev->amount);
        }
    }
}

void zf_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    if (!plugin) return;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    zf_drain_ui_events(plug, out);
    if (in) {
        const uint32_t sz = in->size(in);
        for (uint32_t i = 0; i < sz; ++i) zf_process_event(plug, in->get(in, i));
    }
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel) || !plug->active) {
        plug->snap_smoothed();
    }
}

static const clap_plugin_params_t s_zf_params = {
    zf_param_count, zf_param_get_info, zf_param_get_value,
    zf_param_value_to_text, zf_param_text_to_value, zf_flush
};

// ============================================================================
// Audio Ports, State, Latency & Tail
// ============================================================================

uint32_t zf_audio_ports_count(const clap_plugin_t *, bool) { return 1; }
bool zf_audio_ports_get(const clap_plugin_t *, uint32_t index, bool is_input, clap_audio_port_info_t *info) {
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
static const clap_plugin_audio_ports_t s_zf_audio_ports = {zf_audio_ports_count, zf_audio_ports_get};

#pragma pack(push, 1)
struct ZerfallState {
    uint32_t magic;   // 'ZRFL'
    uint32_t version; // 1 or 2
    float drive, crush, wobble, filter, noise, mix;
    int32_t topology;
};
struct ZerfallShellExt {
    int32_t routing;
    uint8_t hq_2x;
    uint8_t bypass;
    uint8_t reserved[2];
};
#pragma pack(pop)

bool zf_state_save(const clap_plugin_t *plugin, const clap_ostream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    ZerfallState st{};
    st.magic    = 0x5A52464Cu; // 'ZRFL'
    st.version  = 2;
    st.drive    = plug->p_drive.load(std::memory_order_acquire);
    st.crush    = plug->p_crush.load(std::memory_order_acquire);
    st.wobble   = plug->p_wobble.load(std::memory_order_acquire);
    st.filter   = plug->p_filter.load(std::memory_order_acquire);
    st.noise    = plug->p_noise.load(std::memory_order_acquire);
    st.mix      = plug->p_mix.load(std::memory_order_acquire);
    st.topology = plug->p_topo.load(std::memory_order_acquire);
    ZerfallShellExt ext{};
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

bool zf_state_load(const clap_plugin_t *plugin, const clap_istream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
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
    ZerfallState st{};
    if (!read_all(&st, sizeof(st))) return false;
    if (st.magic != 0x5A52464Cu || (st.version != 1 && st.version != 2)) return false;
    plug->store_param_val(pid_DRIVE,    st.drive);
    plug->store_param_val(pid_CRUSH,    st.crush);
    plug->store_param_val(pid_WOBBLE,   st.wobble);
    plug->store_param_val(pid_FILTER,   st.filter);
    plug->store_param_val(pid_NOISE,    st.noise);
    plug->store_param_val(pid_MIX,      st.mix);
    plug->store_param_val(pid_TOPOLOGY, st.topology);
    if (st.version >= 2) {
        ZerfallShellExt ext{};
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
static const clap_plugin_state_t s_zf_state = {zf_state_save, zf_state_load};

uint32_t zf_latency_get(const clap_plugin_t *) { return 0; }
static const clap_plugin_latency_t s_zf_latency = {zf_latency_get};

uint32_t zf_tail_get(const clap_plugin_t *plugin) {
    if (!plugin) return 48000u;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    const float noise = plug ? plug->p_noise.load(std::memory_order_relaxed) : 0.0f;
    return (noise > 0.002f) ? UINT32_MAX : 24000u;
}
static const clap_plugin_tail_t s_zf_tail = {zf_tail_get};

// ============================================================================
// Anti-Skeuomorphic Laboratory CAD UI — Dual Transfer Curve + Live Scope
// ============================================================================

static std::unique_ptr<AethelCadUi> create_zerfall_ui(AethelZerfallPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "ZERFALL";
    spec.catalog_id = "P03";
    spec.subtitle = "BERLIN DEGRADATION CONSOLE  /  TAPE + 12-BIT DAC + BUCHLA FOLD";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);  // Braun Signal Vermilion
    spec.accent2 = Color::hex(0x8FA8B8); // Oscilloscope Cold Steel
    spec.default_light = true;           // Flagship Console Series: Braun Atelier Light default!

    spec.presets = {
        {"BERLIN CASSETTE",  {0.34, 0.00, 0.32, 0.72, 0.10, 0.85, 0.0}},
        {"SP-1200 DRUMS",    {0.28, 0.30, 0.04, 0.68, 0.04, 0.90, 1.0}},
        {"BUCHLA BASS FOLD", {0.62, 0.08, 0.14, 0.64, 0.03, 0.80, 2.0}},
        {"BANDZERFALL BUS",  {0.44, 0.28, 0.34, 0.66, 0.14, 0.88, 3.0}},
        {"DUB TAPE WARMTH",  {0.52, 0.00, 0.48, 0.42, 0.18, 0.78, 0.0}},
        {"OXIDE DESTROY",    {0.78, 0.66, 0.56, 0.50, 0.45, 0.95, 3.0}}
    };

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_TOPOLOGY;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kTopologyLabels[i];

    spec.xy_pad.enabled = true;
    spec.xy_pad.param_x = pid_DRIVE;
    spec.xy_pad.param_y = pid_CRUSH;
    spec.xy_pad.x_min = 0.0; spec.xy_pad.x_max = 1.0; spec.xy_pad.x_def = kParamRanges[pid_DRIVE].def_v;
    spec.xy_pad.y_min = 0.0; spec.xy_pad.y_max = 1.0; spec.xy_pad.y_def = kParamRanges[pid_CRUSH].def_v;
    spec.xy_pad.x_label = "DRV";
    spec.xy_pad.y_label = "DAC";
    spec.xy_pad.plot_bottom_inset = 36.0f;

    spec.sliders = {
        {pid_DRIVE,  "DRIVE / FOLD",    0.0, 1.0, kParamRanges[pid_DRIVE].def_v,  false},
        {pid_CRUSH,  "DAC CRUSH",       0.0, 1.0, kParamRanges[pid_CRUSH].def_v,  false},
        {pid_WOBBLE, "WOW / FLUTTER",   0.0, 1.0, kParamRanges[pid_WOBBLE].def_v, false},
        {pid_FILTER, "HEAD / FILTER",   0.0, 1.0, kParamRanges[pid_FILTER].def_v, false},
        {pid_NOISE,  "HISS / DUST",     0.0, 1.0, kParamRanges[pid_NOISE].def_v,  false},
        {pid_MIX,    "WET / DRY RATIO", 0.0, 1.0, kParamRanges[pid_MIX].def_v,    false}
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
        zf_param_value_to_text(nullptr, id, val, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.in_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_peak.load(std::memory_order_relaxed)};
    };
    cb.shell_params = &plug->shell_params;
    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float /*time_sec*/) {
        const float drive  = plug->p_drive.load(std::memory_order_relaxed);
        const float crush  = plug->p_crush.load(std::memory_order_relaxed);
        const float wobble = plug->p_wobble.load(std::memory_order_relaxed);
        const float filter = plug->p_filter.load(std::memory_order_relaxed);
        const float noise  = plug->p_noise.load(std::memory_order_relaxed);
        const int32_t topo = std::clamp(plug->p_topo.load(std::memory_order_relaxed), 0, 3);

        // Top-left specification formula
        char spec_lbl[112]{};
        std::snprintf(spec_lbl, sizeof(spec_lbl), "Y = TAPE(QUANT(FOLD(X)))   //   %s", kTopologyLabels[topo]);
        c.draw_text(s.x + 12.0f, s.y + 7.5f, spec_lbl, 6.8f, p.text_sec, CadCanvas::Align::Left, 1.05f);

        // Split analytical viewport: Left = Transfer Curve Y=F(X), Right = Live Output Waveform Scope
        const float vp_y = s.y + 22.0f;
        const float vp_h = s.h - 56.0f;
        const float gap = 10.0f;
        const float left_w = std::floor((s.w - 36.0f - gap) * 0.46f);
        const float right_w = (s.w - 36.0f - gap) - left_w;
        const Rect tf_box{s.x + 24.0f, vp_y, left_w, vp_h};
        const Rect sc_box{tf_box.right() + gap, vp_y, right_w, vp_h};

        // --- LEFT PANEL: Nonlinear Waveshaper + Bit Staircase Transfer Function ---
        c.stroke_rect_sharp(tf_box, p.border);
        const float tf_cx = tf_box.x + tf_box.w * 0.5f;
        const float tf_cy = tf_box.y + tf_box.h * 0.5f;
        c.draw_hline(tf_box.x + 1.0f, tf_box.right() - 1.0f, tf_cy, p.border_hi);
        c.draw_vline(tf_cx, tf_box.y + 1.0f, tf_box.bottom() - 1.0f, p.border_hi);
        for (int g = 1; g < 4; ++g) {
            if (g == 2) continue;
            const float gx = tf_box.x + tf_box.w * (g * 0.25f);
            const float gy = tf_box.y + tf_box.h * (g * 0.25f);
            c.draw_vline(gx, tf_box.y + 1.0f, tf_box.bottom() - 1.0f, p.grid);
            c.draw_hline(tf_box.x + 1.0f, tf_box.right() - 1.0f, gy, p.grid);
        }
        // Dashed unity reference diagonal y = x
        c.draw_line_aa(tf_box.x + 4.0f, tf_box.bottom() - 4.0f,
                       tf_box.right() - 4.0f, tf_box.y + 4.0f, 0.45f, p.text_dim.with_alpha(95));

        const int npts = 160;
        float px0 = 0.0f, py0 = 0.0f;
        for (int i = 0; i <= npts; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(npts);
            const float x_in = -1.0f + 2.0f * u;
            const float y_out = eval_transfer_curve(x_in, drive, crush, topo);
            const float px = tf_box.x + 4.0f + u * (tf_box.w - 8.0f);
            const float py = tf_cy - std::clamp(y_out, -1.05f, 1.05f) * (tf_box.h * 0.44f);
            if (i > 0) {
                c.draw_line_aa(px0, py0, px, py, 0.80f, p.accent);
            }
            px0 = px; py0 = py;
        }
        c.draw_text(tf_box.x + 5.0f, tf_box.y + 5.0f, "TRANSFER Y=F(X)", 5.6f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        // Live operating point marker on transfer curve
        const float in_pk = std::clamp(plug->telemetry.in_peak.load(std::memory_order_relaxed), 0.0f, 1.0f);
        if (in_pk > 0.02f) {
            const float op_y = eval_transfer_curve(in_pk, drive, crush, topo);
            const float mx = tf_box.x + 4.0f + (0.5f + 0.5f * in_pk) * (tf_box.w - 8.0f);
            const float my = tf_cy - std::clamp(op_y, -1.05f, 1.05f) * (tf_box.h * 0.44f);
            c.fill_rect(mx - 2.0f, my - 2.0f, 5.0f, 5.0f, p.text_pri);
        }

        // --- RIGHT PANEL: Calibrated Time-Domain Degraded Output Oscilloscope ---
        c.stroke_rect_sharp(sc_box, p.border);
        const float sc_cy = sc_box.y + sc_box.h * 0.5f;
        c.draw_hline(sc_box.x + 1.0f, sc_box.right() - 1.0f, sc_cy, p.border_hi);
        for (int g = 1; g < 4; ++g) {
            if (g != 2) c.draw_hline(sc_box.x + 1.0f, sc_box.right() - 1.0f, sc_box.y + sc_box.h * (g * 0.25f), p.grid);
            c.draw_vline(sc_box.x + sc_box.w * (g * 0.25f), sc_box.y + 1.0f, sc_box.bottom() - 1.0f, p.grid);
        }
        c.draw_text(sc_box.x + 5.0f, sc_box.y + 5.0f, "OUTPUT SCOPE", 5.6f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        // Draw live captured scope buffer (or preview sine through transfer curve when idle!)
        float scope_energy = 0.0f;
        float pts[ZerfallTelemetry::kScopePts]{};
        for (int i = 0; i < ZerfallTelemetry::kScopePts; ++i) {
            pts[i] = plug->telemetry.scope[i].load(std::memory_order_relaxed);
            scope_energy = std::max(scope_energy, std::abs(pts[i]));
        }
        float sx0 = 0.0f, sy0 = 0.0f;
        for (int i = 0; i < ZerfallTelemetry::kScopePts; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(ZerfallTelemetry::kScopePts - 1);
            const float v = (scope_energy > 0.015f)
                ? pts[i]
                : eval_transfer_curve(std::sin(u * 12.56637f) * 0.78f, drive, crush, topo);
            const float sx = sc_box.x + 4.0f + u * (sc_box.w - 8.0f);
            const float sy = sc_cy - std::clamp(v, -1.05f, 1.05f) * (sc_box.h * 0.42f);
            if (i > 0) {
                c.draw_line_aa(sx0, sy0, sx, sy, 0.75f,
                               (scope_energy > 0.015f) ? p.text_pri.with_alpha(230) : p.accent2.with_alpha(180));
            }
            sx0 = sx; sy0 = sy;
        }

        // --- BOTTOM TELEMETRY STRIP ---
        const float strip_y = s.bottom() - 22.0f;
        c.draw_hline(s.x, s.right(), strip_y, p.border);
        const float sr_hz = crush_to_sample_rate_hz(crush, 48000.0);
        const float bits = crush_to_bits(crush);
        const float fc_hz = filter_norm_to_hz(filter);
        const float az_ms = plug->telemetry.azimuth_ms.load(std::memory_order_relaxed);
        const float crk = plug->telemetry.crackle_peak.load(std::memory_order_relaxed);

        char left_info[96]{};
        std::snprintf(left_info, sizeof(left_info), "DAC:%.1FKHZ / %.1FB   FC:%.1FKHZ",
                      sr_hz * 0.001f, bits, fc_hz * 0.001f);
        c.draw_text(s.x + 12.0f, strip_y + 7.0f, left_info, 6.3f, p.text_sec, CadCanvas::Align::Left, 0.95f);

        char right_info[80]{};
        std::snprintf(right_info, sizeof(right_info), "WOB:%.0F%%  AZ:%+.2FMS  OXIDE:%.0F%%",
                      wobble * 100.0f, az_ms, noise * 100.0f);
        c.draw_text(s.right() - 12.0f, strip_y + 7.0f, right_info, 6.3f,
                    (crk > 0.25f) ? p.accent : p.text_dim, CadCanvas::Align::Right, 0.95f);
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

bool zf_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
bool zf_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool zf_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_zerfall_ui(plug));
    return plug->gui != nullptr;
}
void zf_gui_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    plug->gui.reset();
}
bool zf_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool zf_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    if (plug->gui) return plug->gui->get_size(w, h);
    if (w) *w = AethelCadUi::kLogicalWidth;
    if (h) *h = AethelCadUi::kLogicalHeight;
    return true;
}
bool zf_gui_can_resize(const clap_plugin_t *) { return true; }
bool zf_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = AethelCadUi::kLogicalHeight;
    return true;
}
bool zf_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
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
bool zf_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool zf_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->set_parent(window);
}
bool zf_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void zf_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool zf_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->show();
}
bool zf_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_zf_gui = {
    zf_gui_is_api_supported, zf_gui_get_preferred_api, zf_gui_create, zf_gui_destroy,
    zf_gui_set_scale, zf_gui_get_size, zf_gui_can_resize, zf_gui_get_resize_hints,
    zf_gui_adjust_size, zf_gui_set_size, zf_gui_set_parent, zf_gui_set_transient,
    zf_gui_suggest_title, zf_gui_show, zf_gui_hide
};

void zf_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_zf_timer = {zf_on_timer};

void zf_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_zf_fd = {zf_on_posix_fd};

// ============================================================================
// Lifecycle & Audio Processing
// ============================================================================

bool zf_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}

void zf_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}

bool zf_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    plug->sample_rate = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    plug->shell.set_base_sample_rate(plug->sample_rate);
    const bool want_2x = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    plug->shell.sync_oversampling_rate(want_2x, [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    if (!want_2x) plug->dsp.set_sample_rate(plug->sample_rate);
    plug->dsp.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->update_smooth_coeff();
    plug->snap_smoothed();
    plug->state_dirty.store(false, std::memory_order_release);
    plug->active = true;
    return true;
}

void zf_deactivate(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    if (plug) plug->active = false;
}

bool zf_start_processing(const clap_plugin_t *) { return true; }
void zf_stop_processing(const clap_plugin_t *) {}

void zf_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->shell.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->snap_smoothed();
}

clap_process_status zf_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelZerfallPlug *>(plugin->plugin_data);

    zf_drain_ui_events(plug, process->out_events);
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) {
        plug->snap_smoothed();
    }

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;
    if (nframes == 0) {
        for (uint32_t i = 0; i < nev; ++i) zf_process_event(plug, process->in_events->get(process->in_events, i));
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

    for (uint32_t i = 0; i < nframes;) {
        while (ev_idx < nev && next_ev <= i) {
            const clap_event_header_t *hdr = process->in_events->get(process->in_events, ev_idx);
            if (hdr && hdr->time > i) { next_ev = std::min(hdr->time, nframes); break; }
            zf_process_event(plug, hdr);
            ++ev_idx;
            next_ev = (ev_idx < nev && process->in_events->get(process->in_events, ev_idx))
                          ? std::min(process->in_events->get(process->in_events, ev_idx)->time, nframes)
                          : nframes;
        }

        const uint32_t end_f = std::max(i + 1u, std::min(next_ev, nframes));
        const float t_drive  = std::clamp(plug->p_drive.load(std::memory_order_relaxed)  + plug->mod[0], 0.0f, 1.0f);
        const float t_crush  = std::clamp(plug->p_crush.load(std::memory_order_relaxed)  + plug->mod[1], 0.0f, 1.0f);
        const float t_wobble = std::clamp(plug->p_wobble.load(std::memory_order_relaxed) + plug->mod[2], 0.0f, 1.0f);
        const float t_filter = std::clamp(plug->p_filter.load(std::memory_order_relaxed) + plug->mod[3], 0.0f, 1.0f);
        const float t_noise  = std::clamp(plug->p_noise.load(std::memory_order_relaxed)  + plug->mod[4], 0.0f, 1.0f);
        const float t_mix    = std::clamp(plug->p_mix.load(std::memory_order_relaxed)    + plug->mod[5], 0.0f, 1.0f);
        const int32_t topo   = plug->p_topo.load(std::memory_order_relaxed);

        for (; i < end_f; ++i) {
            plug->sm_drive  += c * (t_drive  - plug->sm_drive);
            plug->sm_crush  += c * (t_crush  - plug->sm_crush);
            plug->sm_wobble += c * (t_wobble - plug->sm_wobble);
            plug->sm_filter += c * (t_filter - plug->sm_filter);
            plug->sm_noise  += c * (t_noise  - plug->sm_noise);
            plug->sm_mix    += c * (t_mix    - plug->sm_mix);

            const float il = in_l[i], ir = in_r[i];
            in_pk = std::max(in_pk, std::max(std::abs(il), std::abs(ir)));

            float ol = 0.0f, or_ = 0.0f;
            plug->shell.process_frame(
                il, ir, routing, is_byp, is_delta,
                [&](float xl, float xr, float &yl, float &yr) noexcept {
                    plug->dsp.process_sample(xl, xr,
                                             plug->sm_drive, plug->sm_crush, plug->sm_wobble,
                                             plug->sm_filter, plug->sm_noise, plug->sm_mix,
                                             topo, yl, yr);
                },
                ol, or_);
            out_pk = std::max(out_pk, std::max(std::abs(ol), std::abs(or_)));
            out_l[i] = ol;
            if (out_ch > 1 && out_r != out_l) out_r[i] = or_;
        }
    }

    plug->dsp.publish_telemetry(plug->telemetry, in_pk, out_pk);
    return CLAP_PROCESS_CONTINUE;
}

const void *zf_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_zf_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_zf_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_zf_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_zf_latency;
    if (!std::strcmp(id, CLAP_EXT_TAIL))             return &s_zf_tail;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_zf_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_zf_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_zf_fd;
    return nullptr;
}

void zf_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_zerfall_plugin(const clap_host_t *host) {
    auto *plug = new AethelZerfallPlug();
    plug->shell_params.hq_2x.store(true, std::memory_order_relaxed); // Default 2x Polyphase HQ (0 latency, anti-aliased wavefold & tape)
    plug->host = host;
    plug->plugin.desc = &s_aethel_zerfall_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = zf_init;
    plug->plugin.destroy = zf_destroy;
    plug->plugin.activate = zf_activate;
    plug->plugin.deactivate = zf_deactivate;
    plug->plugin.start_processing = zf_start_processing;
    plug->plugin.stop_processing = zf_stop_processing;
    plug->plugin.reset = zf_reset;
    plug->plugin.process = zf_process;
    plug->plugin.get_extension = zf_get_extension;
    plug->plugin.on_main_thread = zf_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_zerfall_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_zerfall_desc.id) ? create_zerfall_plugin(host) : nullptr;
}

static const clap_plugin_factory_t s_zf_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};

#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_zf_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_zerfall_init(const char *) { return true; }
void aethel_zerfall_deinit(void) {}
const void *aethel_zerfall_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_zf_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_zf_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_zf_factory_as_vst3;
#endif
    return nullptr;
}
