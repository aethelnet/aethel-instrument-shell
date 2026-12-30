#include <clap/clap.h>
#ifdef AETHEL_HAS_CLAP_WRAPPER
#include "clapwrapper/vst3.h"
#endif
#include "aethel_liquid_ode_entry.h"

#include "aethel_liquid_ode_dsp.hpp"
#include "audio_core/platform/platform_detect.hpp"
#include "plugins/aethel_cad_ui/aethel_gui_host.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

static const char *s_plugin_features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_FILTER,
    CLAP_PLUGIN_FEATURE_DISTORTION,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_liquid_ode_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.liquid-ode",
    "Aethel Liquid ODE",
    "Aethel Audio",
    "https://github.com/aethelnet/audio-engine-core",
    "",
    "",
    "1.0.0",
    "Continuous-Time Liquid ODE Nonlinear Filter & Buchla LPG Saturator",
    s_plugin_features
};

using aethel_plugin::ParamIds;
using aethel_plugin::pid_CUTOFF;
using aethel_plugin::pid_DRIVE;
using aethel_plugin::pid_MODE;
using aethel_plugin::pid_VISCOSITY;
using aethel_plugin::pid_MEMORY;
using aethel_plugin::pid_MIX;
using aethel_plugin::pid_OUTPUT_TRIM;
using aethel_plugin::kParamCount;
using aethel_plugin::FilterMode;
using aethel_plugin::MODE_LOWPASS;
using aethel_plugin::MODE_HIGHPASS;
using aethel_plugin::MODE_BANDPASS;
using aethel_plugin::MODE_BUCHLA_LPG;
using aethel_plugin::kParamRanges;
using aethel_plugin::clamp_param;
using aethel_plugin::norm_to_cutoff;
using aethel_plugin::cutoff_to_norm;
using aethel_plugin::norm_to_drive;
using aethel_plugin::drive_to_norm;
using aethel_plugin::norm_to_viscosity;
using aethel_plugin::viscosity_to_norm;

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

struct AethelLiquidOdePlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_log_t *host_log{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    uint32_t channels{2};
    bool active{false};

    // Thread-safe atomic base parameters (Cutoff/Drive/Viscosity stored in normalized 0..1 log space
    // so DAW generic sliders & CLAP modulators sweep logarithmically in octaves/ratios!)
    std::atomic<float> cutoff_norm{static_cast<float>(cutoff_to_norm(1000.0))};
    std::atomic<float> drive_norm{static_cast<float>(drive_to_norm(1.0))};
    std::atomic<int32_t> mode{MODE_LOWPASS};
    std::atomic<float> viscosity_norm{static_cast<float>(viscosity_to_norm(1.0))};
    std::atomic<float> memory_depth{0.5f};
    std::atomic<float> mix{1.0f};
    std::atomic<float> output_trim_db{0.0f};
    std::atomic<bool> state_dirty{false};

    // Audio-thread non-destructive modulation offsets (CLAP_EVENT_PARAM_MOD)
    float mod_cutoff{0.0f};
    float mod_drive{0.0f};
    float mod_viscosity{0.0f};
    float mod_memory{0.0f};
    float mod_mix{0.0f};
    float mod_trim{0.0f};

    // Audio-thread smoothed parameter state (anti-zipper)
    float smooth_cutoff{1000.0f};
    float smooth_drive{1.0f};
    float smooth_viscosity{1.0f};
    float smooth_memory{0.5f};
    float smooth_mix{1.0f};
    float smooth_trim_gain{1.0f};
    float smooth_coeff{0.00416f}; // ~5ms @ 48kHz

    // Shared DSP Engine + Pro Instrument Shell (ST/MID/SIDE, HQ 2X, DELTA, BYPASS)
    aethel_plugin::AethelLiquidOdeDsp dsp;
    aethel_dsp::StereoDspShell shell;
    aethel_dsp::ShellParams shell_params;

    // Lock-free telemetry for Anti-Skeuomorphic CAD UI Physics Stage
    std::atomic<float> tel_cond{0.0f};
    std::atomic<float> tel_trap{0.0f};
    std::atomic<float> tel_in_peak{0.0f};
    std::atomic<float> tel_out_peak{0.0f};

    // UI scrolling history (main thread only)
    std::array<float, 96> hist_cond{};
    std::array<float, 96> hist_trap{};
    size_t hist_pos{0};

    aethel_ui::UiEventQueue ui_queue;
    std::unique_ptr<aethel_ui::NativeWindowBridge> gui;

    void reset_modulation_offsets() noexcept {
        mod_cutoff = 0.0f;
        mod_drive = 0.0f;
        mod_viscosity = 0.0f;
        mod_memory = 0.0f;
        mod_mix = 0.0f;
        mod_trim = 0.0f;
    }

    void update_smoothing_coeff() noexcept {
        const float sr = (sample_rate > 1.0) ? static_cast<float>(sample_rate) : 48000.0f;
        const float tau_samples = 0.005f * sr; // 5 ms exponential smoothing
        smooth_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, tau_samples));
    }

    void snap_smoothed_targets() noexcept {
        smooth_cutoff = norm_to_cutoff(cutoff_norm.load(std::memory_order_acquire) + mod_cutoff);
        smooth_drive = norm_to_drive(drive_norm.load(std::memory_order_acquire) + mod_drive);
        smooth_viscosity = norm_to_viscosity(viscosity_norm.load(std::memory_order_acquire) + mod_viscosity);
        smooth_memory = clamp_param(pid_MEMORY, memory_depth.load(std::memory_order_acquire) + mod_memory);
        smooth_mix = clamp_param(pid_MIX, mix.load(std::memory_order_acquire) + mod_mix);
        const float trim_db = clamp_param(pid_OUTPUT_TRIM, output_trim_db.load(std::memory_order_acquire) + mod_trim);
        smooth_trim_gain = std::pow(10.0f, trim_db / 20.0f);
    }
};

// ============================================================================
// Parameter Management
// ============================================================================

uint32_t plug_param_count(const clap_plugin_t * /*plugin*/) {
    return kParamCount;
}

bool plug_param_get_info(const clap_plugin_t * /*plugin*/, uint32_t param_index, clap_param_info_t *info) {
    if (!info) return false;
    std::memset(info, 0, sizeof(*info));

    switch (param_index) {
        case pid_CUTOFF:
            info->id = pid_CUTOFF;
            std::strncpy(info->name, "Cutoff", sizeof(info->name) - 1);
            std::strncpy(info->module, "Filter", sizeof(info->module) - 1);
            info->min_value = 0.0;
            info->max_value = 1.0;
            info->default_value = cutoff_to_norm(kParamRanges[pid_CUTOFF].def_v);
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
            return true;

        case pid_DRIVE:
            info->id = pid_DRIVE;
            std::strncpy(info->name, "Drive", sizeof(info->name) - 1);
            std::strncpy(info->module, "Nonlinear", sizeof(info->module) - 1);
            info->min_value = 0.0;
            info->max_value = 1.0;
            info->default_value = drive_to_norm(kParamRanges[pid_DRIVE].def_v);
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
            return true;

        case pid_MODE:
            info->id = pid_MODE;
            std::strncpy(info->name, "Mode", sizeof(info->name) - 1);
            std::strncpy(info->module, "Topology", sizeof(info->module) - 1);
            info->min_value = kParamRanges[pid_MODE].min_v;
            info->max_value = kParamRanges[pid_MODE].max_v;
            info->default_value = kParamRanges[pid_MODE].def_v;
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED;
            return true;

        case pid_VISCOSITY:
            info->id = pid_VISCOSITY;
            std::strncpy(info->name, "Viscosity / Tau", sizeof(info->name) - 1);
            std::strncpy(info->module, "Liquid Core", sizeof(info->module) - 1);
            info->min_value = 0.0;
            info->max_value = 1.0;
            info->default_value = viscosity_to_norm(kParamRanges[pid_VISCOSITY].def_v);
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
            return true;

        case pid_MEMORY:
            info->id = pid_MEMORY;
            std::strncpy(info->name, "Vactrol Trap Memory", sizeof(info->name) - 1);
            std::strncpy(info->module, "Liquid Core", sizeof(info->module) - 1);
            info->min_value = kParamRanges[pid_MEMORY].min_v;
            info->max_value = kParamRanges[pid_MEMORY].max_v;
            info->default_value = kParamRanges[pid_MEMORY].def_v;
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
            return true;

        case pid_MIX:
            info->id = pid_MIX;
            std::strncpy(info->name, "Dry/Wet Mix", sizeof(info->name) - 1);
            std::strncpy(info->module, "Master", sizeof(info->module) - 1);
            info->min_value = kParamRanges[pid_MIX].min_v;
            info->max_value = kParamRanges[pid_MIX].max_v;
            info->default_value = kParamRanges[pid_MIX].def_v;
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
            return true;

        case pid_OUTPUT_TRIM:
            info->id = pid_OUTPUT_TRIM;
            std::strncpy(info->name, "Output Trim", sizeof(info->name) - 1);
            std::strncpy(info->module, "Master", sizeof(info->module) - 1);
            info->min_value = kParamRanges[pid_OUTPUT_TRIM].min_v;
            info->max_value = kParamRanges[pid_OUTPUT_TRIM].max_v;
            info->default_value = kParamRanges[pid_OUTPUT_TRIM].def_v;
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
            return true;

        default:
            return false;
    }
}

bool plug_param_get_value(const clap_plugin_t *plugin, clap_id param_id, double *value) {
    if (!plugin || !value) return false;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug) return false;

    switch (param_id) {
        case pid_CUTOFF:
            *value = plug->cutoff_norm.load(std::memory_order_acquire);
            return true;
        case pid_DRIVE:
            *value = plug->drive_norm.load(std::memory_order_acquire);
            return true;
        case pid_MODE:
            *value = static_cast<double>(plug->mode.load(std::memory_order_acquire));
            return true;
        case pid_VISCOSITY:
            *value = plug->viscosity_norm.load(std::memory_order_acquire);
            return true;
        case pid_MEMORY:
            *value = plug->memory_depth.load(std::memory_order_acquire);
            return true;
        case pid_MIX:
            *value = plug->mix.load(std::memory_order_acquire);
            return true;
        case pid_OUTPUT_TRIM:
            *value = plug->output_trim_db.load(std::memory_order_acquire);
            return true;
        default:
            return false;
    }
}

bool plug_param_value_to_text(const clap_plugin_t * /*plugin*/, clap_id param_id, double value,
                              char *display, uint32_t size) {
    if (!display || size == 0 || !std::isfinite(value)) return false;

    switch (param_id) {
        case pid_CUTOFF: {
            const float hz = norm_to_cutoff(value);
            if (hz >= 1000.0f) {
                std::snprintf(display, size, "%.2f kHz", hz * 0.001f);
            } else {
                std::snprintf(display, size, "%.1f Hz", hz);
            }
            return true;
        }
        case pid_DRIVE:
            std::snprintf(display, size, "%.2fx", norm_to_drive(value));
            return true;
        case pid_MODE: {
            const int m = std::clamp(static_cast<int>(std::round(value)), 0, 3);
            switch (m) {
                case MODE_LOWPASS:
                    std::snprintf(display, size, "Lowpass (ODE)");
                    break;
                case MODE_HIGHPASS:
                    std::snprintf(display, size, "Highpass (Complement)");
                    break;
                case MODE_BANDPASS:
                    std::snprintf(display, size, "Bandpass (Subtractive)");
                    break;
                case MODE_BUCHLA_LPG:
                    std::snprintf(display, size, "Buchla LPG (Vactrol)");
                    break;
                default:
                    std::snprintf(display, size, "Mode %d", m);
                    break;
            }
            return true;
        }
        case pid_VISCOSITY:
            std::snprintf(display, size, "%.2fx", norm_to_viscosity(value));
            return true;
        case pid_MEMORY:
            std::snprintf(display, size, "%.1f %%", value * 100.0);
            return true;
        case pid_MIX:
            std::snprintf(display, size, "%.1f %%", value * 100.0);
            return true;
        case pid_OUTPUT_TRIM:
            std::snprintf(display, size, "%+.1f dB", value);
            return true;
        default:
            return false;
    }
}

bool plug_param_text_to_value(const clap_plugin_t * /*plugin*/, clap_id param_id, const char *display, double *value) {
    if (!display || !value || param_id >= kParamCount) return false;

    if (param_id == pid_MODE) {
        if (contains_ci(display, "buchla") || contains_ci(display, "lpg") || contains_ci(display, "vactrol")) {
            *value = static_cast<double>(MODE_BUCHLA_LPG);
            return true;
        }
        if (contains_ci(display, "highpass")) {
            *value = static_cast<double>(MODE_HIGHPASS);
            return true;
        }
        if (contains_ci(display, "bandpass")) {
            *value = static_cast<double>(MODE_BANDPASS);
            return true;
        }
        if (contains_ci(display, "lowpass")) {
            *value = static_cast<double>(MODE_LOWPASS);
            return true;
        }
    }

    char *endptr = nullptr;
    const double raw = std::strtod(display, &endptr);
    if (endptr == display || !std::isfinite(raw)) return false;

    if (param_id == pid_CUTOFF) {
        const double hz = contains_ci(endptr, "k") ? (raw * 1000.0) : raw;
        *value = cutoff_to_norm(hz);
        return true;
    }
    if (param_id == pid_DRIVE) {
        *value = drive_to_norm(raw);
        return true;
    }
    if (param_id == pid_VISCOSITY) {
        *value = viscosity_to_norm(raw);
        return true;
    }

    double scaled = raw;
    if (param_id == pid_MEMORY || param_id == pid_MIX) {
        scaled = raw / 100.0;
    }
    *value = static_cast<double>(clamp_param(param_id, scaled));
    return true;
}

static void plug_process_event(AethelLiquidOdePlug *plug, const clap_event_header_t *hdr) noexcept {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;

    if (hdr->type == CLAP_EVENT_PARAM_VALUE) {
        const auto *ev = reinterpret_cast<const clap_event_param_value_t*>(hdr);
        const double v = std::isfinite(ev->value) ? ev->value : 0.0;
        switch (ev->param_id) {
            case pid_CUTOFF:      plug->cutoff_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
            case pid_DRIVE:       plug->drive_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
            case pid_MODE:        plug->mode.store(static_cast<int32_t>(clamp_param(pid_MODE, v)), std::memory_order_relaxed); break;
            case pid_VISCOSITY:   plug->viscosity_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
            case pid_MEMORY:      plug->memory_depth.store(clamp_param(pid_MEMORY, v), std::memory_order_relaxed); break;
            case pid_MIX:         plug->mix.store(clamp_param(pid_MIX, v), std::memory_order_relaxed); break;
            case pid_OUTPUT_TRIM: plug->output_trim_db.store(clamp_param(pid_OUTPUT_TRIM, v), std::memory_order_relaxed); break;
            default: break;
        }
    } else if (hdr->type == CLAP_EVENT_PARAM_MOD) {
        const auto *ev = reinterpret_cast<const clap_event_param_mod_t*>(hdr);
        const float amt = std::isfinite(ev->amount) ? static_cast<float>(ev->amount) : 0.0f;
        switch (ev->param_id) {
            case pid_CUTOFF:      plug->mod_cutoff = amt; break;
            case pid_DRIVE:       plug->mod_drive = amt; break;
            case pid_VISCOSITY:   plug->mod_viscosity = amt; break;
            case pid_MEMORY:      plug->mod_memory = amt; break;
            case pid_MIX:         plug->mod_mix = amt; break;
            case pid_OUTPUT_TRIM: plug->mod_trim = amt; break;
            default: break;
        }
    }
}

static void plug_drain_ui_events(AethelLiquidOdePlug *plug, const clap_output_events_t *out) noexcept {
    aethel_ui::UiParamEvent uev{};
    while (plug->ui_queue.pop(uev)) {
        if (uev.type == aethel_ui::UiParamEvent::Change) {
            const double v = std::isfinite(uev.value) ? uev.value : 0.0;
            switch (uev.param_id) {
                case pid_CUTOFF:      plug->cutoff_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
                case pid_DRIVE:       plug->drive_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
                case pid_MODE:        plug->mode.store(static_cast<int32_t>(clamp_param(pid_MODE, v)), std::memory_order_relaxed); break;
                case pid_VISCOSITY:   plug->viscosity_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
                case pid_MEMORY:      plug->memory_depth.store(clamp_param(pid_MEMORY, v), std::memory_order_relaxed); break;
                case pid_MIX:         plug->mix.store(clamp_param(pid_MIX, v), std::memory_order_relaxed); break;
                case pid_OUTPUT_TRIM: plug->output_trim_db.store(clamp_param(pid_OUTPUT_TRIM, v), std::memory_order_relaxed); break;
                default: break;
            }
        }
        if (!out || !out->try_push) continue;
        if (uev.type == aethel_ui::UiParamEvent::Begin || uev.type == aethel_ui::UiParamEvent::End) {
            clap_event_param_gesture_t g{};
            g.header.size = sizeof(g);
            g.header.time = 0;
            g.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            g.header.type = (uev.type == aethel_ui::UiParamEvent::Begin)
                                ? CLAP_EVENT_PARAM_GESTURE_BEGIN
                                : CLAP_EVENT_PARAM_GESTURE_END;
            g.header.flags = 0;
            g.param_id = uev.param_id;
            out->try_push(out, &g.header);
        } else {
            clap_event_param_value_t pv{};
            pv.header.size = sizeof(pv);
            pv.header.time = 0;
            pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            pv.header.type = CLAP_EVENT_PARAM_VALUE;
            pv.header.flags = 0;
            pv.param_id = uev.param_id;
            pv.cookie = nullptr;
            pv.note_id = -1;
            pv.port_index = -1;
            pv.channel = -1;
            pv.key = -1;
            pv.value = uev.value;
            out->try_push(out, &pv.header);
        }
    }
}

void plug_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    if (!plugin) return;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug) return;

    plug_drain_ui_events(plug, out);

    if (in) {
        const uint32_t size = in->size(in);
        for (uint32_t i = 0; i < size; ++i) {
            const clap_event_header_t *hdr = in->get(in, i);
            plug_process_event(plug, hdr);
        }
    }

    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel) || !plug->active) {
        plug->snap_smoothed_targets();
    }
}

static const clap_plugin_params_t s_plug_params = {
    plug_param_count,
    plug_param_get_info,
    plug_param_get_value,
    plug_param_value_to_text,
    plug_param_text_to_value,
    plug_flush
};

// ============================================================================
// Audio Ports
// ============================================================================

uint32_t plug_audio_ports_count(const clap_plugin_t * /*plugin*/, bool /*is_input*/) {
    return 1;
}

bool plug_audio_ports_get(const clap_plugin_t *plugin, uint32_t index, bool is_input, clap_audio_port_info_t *info) {
    if (!plugin || index > 0 || !info) return false;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug) return false;

    std::memset(info, 0, sizeof(*info));
    info->id = is_input ? 0 : 1;
    std::strncpy(info->name, is_input ? "Stereo In" : "Stereo Out", sizeof(info->name) - 1);
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = plug->channels;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = is_input ? 1 : 0;
    return true;
}

static const clap_plugin_audio_ports_t s_plug_audio_ports = {
    plug_audio_ports_count,
    plug_audio_ports_get
};

// ============================================================================
// State Save / Load
// ============================================================================

#pragma pack(push, 1)
struct AethelPluginState {
    uint32_t magic;      // 'AODE'
    uint32_t version;    // 1 or 2
    float cutoff_hz;
    float drive;
    int32_t mode;
    float viscosity;
    float memory_depth;
    float mix;
    float output_trim_db;
};
struct AethelShellStateExt {
    int32_t routing;
    uint8_t hq_2x;
    uint8_t bypass;
    uint8_t reserved[2];
};
#pragma pack(pop)

bool plug_state_save(const clap_plugin_t *plugin, const clap_ostream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug) return false;

    AethelPluginState state{};
    state.magic = 0x414F4445; // 'AODE'
    state.version = 2;
    state.cutoff_hz = norm_to_cutoff(plug->cutoff_norm.load(std::memory_order_acquire));
    state.drive = norm_to_drive(plug->drive_norm.load(std::memory_order_acquire));
    state.mode = plug->mode.load(std::memory_order_acquire);
    state.viscosity = norm_to_viscosity(plug->viscosity_norm.load(std::memory_order_acquire));
    state.memory_depth = plug->memory_depth.load(std::memory_order_acquire);
    state.mix = plug->mix.load(std::memory_order_acquire);
    state.output_trim_db = plug->output_trim_db.load(std::memory_order_acquire);

    AethelShellStateExt ext{};
    ext.routing = plug->shell_params.routing.load(std::memory_order_acquire);
    ext.hq_2x   = plug->shell_params.hq_2x.load(std::memory_order_acquire) ? 1u : 0u;
    ext.bypass  = plug->shell_params.bypass.load(std::memory_order_acquire) ? 1u : 0u;

    auto write_all = [&](const void *src, size_t sz) -> bool {
        const char *ptr = static_cast<const char *>(src);
        int64_t rem = static_cast<int64_t>(sz);
        while (rem > 0) {
            int64_t w = stream->write(stream, ptr, rem);
            if (w <= 0) return false;
            ptr += w; rem -= w;
        }
        return true;
    };
    return write_all(&state, sizeof(state)) && write_all(&ext, sizeof(ext));
}

bool plug_state_load(const clap_plugin_t *plugin, const clap_istream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug) return false;

    auto read_all = [&](void *dst, size_t sz) -> bool {
        char *ptr = static_cast<char *>(dst);
        int64_t rem = static_cast<int64_t>(sz);
        while (rem > 0) {
            int64_t r = stream->read(stream, ptr, rem);
            if (r <= 0) return false;
            ptr += r; rem -= r;
        }
        return true;
    };

    AethelPluginState state{};
    if (!read_all(&state, sizeof(state))) return false;
    if (state.magic != 0x414F4445 || (state.version != 1 && state.version != 2)) {
        return false;
    }

    plug->cutoff_norm.store(static_cast<float>(cutoff_to_norm(clamp_param(pid_CUTOFF, state.cutoff_hz))), std::memory_order_relaxed);
    plug->drive_norm.store(static_cast<float>(drive_to_norm(clamp_param(pid_DRIVE, state.drive))), std::memory_order_relaxed);
    plug->mode.store(static_cast<int32_t>(clamp_param(pid_MODE, state.mode)), std::memory_order_relaxed);
    plug->viscosity_norm.store(static_cast<float>(viscosity_to_norm(clamp_param(pid_VISCOSITY, state.viscosity))), std::memory_order_relaxed);
    plug->memory_depth.store(clamp_param(pid_MEMORY, state.memory_depth), std::memory_order_relaxed);
    plug->mix.store(clamp_param(pid_MIX, state.mix), std::memory_order_relaxed);
    plug->output_trim_db.store(clamp_param(pid_OUTPUT_TRIM, state.output_trim_db), std::memory_order_relaxed);

    if (state.version >= 2) {
        AethelShellStateExt ext{};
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

static const clap_plugin_state_t s_plug_state = {
    plug_state_save,
    plug_state_load
};

// ============================================================================
// Latency: Zero Latency Continuous-Time Dynamical System
// ============================================================================

uint32_t plug_latency_get(const clap_plugin_t * /*plugin*/) {
    return 0; // Pure zero-latency continuous ODE
}

static const clap_plugin_latency_t s_plug_latency = {
    plug_latency_get
};

// ============================================================================
// Anti-Skeuomorphic CAD UI — Live ODE Slope + CdS Vactrol Dark-Memory Trace
// ============================================================================

static std::unique_ptr<aethel_ui::AethelCadUi> create_ode_ui(AethelLiquidOdePlug *plug) {
    using namespace aethel_ui;
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "LIQUID ODE";
    spec.catalog_id = "P01";
    spec.subtitle = "CONTINUOUS-TIME TUSTIN ODE  /  BUCHLA 292 CDS VACTROL";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);  // Braun Signal Vermilion
    spec.accent2 = Color::hex(0x8FA8B8); // Oscilloscope Cold Steel

    spec.presets = {
        {"INIT ODE",       {cutoff_to_norm(1000.0), drive_to_norm(1.0), 0.0, viscosity_to_norm(1.0),  0.50, 1.00, 0.0}},
        {"BUCHLA PLUCK",   {cutoff_to_norm(1250.0), drive_to_norm(4.2), 3.0, viscosity_to_norm(0.85), 0.72, 1.00, 0.0}},
        {"STICKY VACTROL", {cutoff_to_norm(780.0),  drive_to_norm(2.6), 3.0, viscosity_to_norm(2.40), 0.92, 1.00, 0.0}},
        {"BERLIN SUB LP",  {cutoff_to_norm(420.0),  drive_to_norm(5.5), 0.0, viscosity_to_norm(1.35), 0.64, 1.00, 0.0}},
        {"COMPLEMENT HP",  {cutoff_to_norm(900.0),  drive_to_norm(3.8), 1.0, viscosity_to_norm(0.90), 0.70, 1.00, 0.0}},
        {"ACID BANDPASS",  {cutoff_to_norm(1400.0), drive_to_norm(6.2), 2.0, viscosity_to_norm(0.75), 0.82, 1.00, 0.0}}
    };

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_MODE;
    spec.mode_bar.count = 4;
    spec.mode_bar.labels[0] = "LOWPASS ODE";
    spec.mode_bar.labels[1] = "HIGHPASS COMP";
    spec.mode_bar.labels[2] = "BANDPASS SUB";
    spec.mode_bar.labels[3] = "BUCHLA LPG";

    spec.xy_pad.enabled = true;
    spec.xy_pad.param_x = pid_CUTOFF;
    spec.xy_pad.param_y = pid_DRIVE;
    spec.xy_pad.x_min = 0.0; spec.xy_pad.x_max = 1.0; spec.xy_pad.x_def = cutoff_to_norm(1000.0);
    spec.xy_pad.y_min = 0.0; spec.xy_pad.y_max = 1.0; spec.xy_pad.y_def = drive_to_norm(1.0);
    spec.xy_pad.x_label = "FC";
    spec.xy_pad.y_label = "DRV";
    spec.xy_pad.plot_bottom_inset = 64.0f;

    spec.sliders = {
        {pid_CUTOFF,      "CUTOFF FREQ",    0.0, 1.0, cutoff_to_norm(1000.0), false},
        {pid_DRIVE,       "NONLINEAR DRIVE",0.0, 1.0, drive_to_norm(1.0),     false},
        {pid_VISCOSITY,   "TIME CONST TAU", 0.0, 1.0, viscosity_to_norm(1.0), false},
        {pid_MEMORY,      "TRAP MEMORY Q",  0.0, 1.0, 0.5,                    false},
        {pid_MIX,         "WET / DRY RATIO",0.0, 1.0, 1.0,                    false},
        {pid_OUTPUT_TRIM, "OUTPUT TRIM",  -24.0, 24.0, 0.0,                   true}
    };

    PluginUiCallbacks cb{};
    cb.get_param = [plug](uint32_t id) -> double {
        switch (id) {
            case pid_CUTOFF:      return plug->cutoff_norm.load(std::memory_order_acquire);
            case pid_DRIVE:       return plug->drive_norm.load(std::memory_order_acquire);
            case pid_MODE:        return static_cast<double>(plug->mode.load(std::memory_order_acquire));
            case pid_VISCOSITY:   return plug->viscosity_norm.load(std::memory_order_acquire);
            case pid_MEMORY:      return plug->memory_depth.load(std::memory_order_acquire);
            case pid_MIX:         return plug->mix.load(std::memory_order_acquire);
            case pid_OUTPUT_TRIM: return plug->output_trim_db.load(std::memory_order_acquire);
            default:              return 0.0;
        }
    };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double val) {
        if (t == UiParamEvent::Change) {
            const double v = std::isfinite(val) ? val : 0.0;
            switch (id) {
                case pid_CUTOFF:      plug->cutoff_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
                case pid_DRIVE:       plug->drive_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
                case pid_MODE:        plug->mode.store(static_cast<int32_t>(clamp_param(pid_MODE, v)), std::memory_order_relaxed); break;
                case pid_VISCOSITY:   plug->viscosity_norm.store(static_cast<float>(std::clamp(v, 0.0, 1.0)), std::memory_order_relaxed); break;
                case pid_MEMORY:      plug->memory_depth.store(clamp_param(pid_MEMORY, v), std::memory_order_relaxed); break;
                case pid_MIX:         plug->mix.store(clamp_param(pid_MIX, v), std::memory_order_relaxed); break;
                case pid_OUTPUT_TRIM: plug->output_trim_db.store(clamp_param(pid_OUTPUT_TRIM, v), std::memory_order_relaxed); break;
                default: break;
            }
        }
        plug->ui_queue.push({t, id, val});
        if (plug->host && plug->host_params && plug->host_params->request_flush) {
            plug->host_params->request_flush(plug->host);
        }
    };
    cb.format_param = [](uint32_t id, double val, char *buf, size_t sz) {
        plug_param_value_to_text(nullptr, id, val, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->tel_in_peak.load(std::memory_order_relaxed),
                plug->tel_out_peak.load(std::memory_order_relaxed)};
    };
    cb.shell_params = &plug->shell_params;
    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float /*time_sec*/) {
        const float cut_hz = norm_to_cutoff(plug->cutoff_norm.load(std::memory_order_relaxed));
        const float drv_n  = plug->drive_norm.load(std::memory_order_relaxed);
        const float visc   = norm_to_viscosity(plug->viscosity_norm.load(std::memory_order_relaxed));
        const float mem    = plug->memory_depth.load(std::memory_order_relaxed);
        const int32_t mode = plug->mode.load(std::memory_order_relaxed);

        const float cond = std::clamp(plug->tel_cond.load(std::memory_order_relaxed), 0.0f, 1.2f);
        const float trap = std::clamp(plug->tel_trap.load(std::memory_order_relaxed), 0.0f, 1.0f);

        plug->hist_cond[plug->hist_pos] = std::clamp(cond, 0.0f, 1.0f);
        plug->hist_trap[plug->hist_pos] = trap;
        plug->hist_pos = (plug->hist_pos + 1u) % plug->hist_cond.size();

        // Top-left differential equation stamp
        static constexpr const char *kEqHud[4] = {
            "DY/DT = -(1/TAU)Y + (1/TAU)TANH(G*X)   //   LP ODE",
            "H(S) = U - LP(U)   //   0.000 DC COMPLEMENT HP",
            "H(S) = LP(2*FC) - LP(0.5*FC)   //   2-OCT BP",
            "BUCHLA 292 LPG   //   DC/DT = (L - C)/TAU(Q)"
        };
        c.draw_text(s.x + 12.0f, s.y + 7.5f, kEqHud[std::clamp(mode, 0, 3)], 6.8f, p.text_sec, CadCanvas::Align::Left, 1.0f);

        // Calibrated Transfer-Function Plot Frame
        const Rect plot{s.x + 36.0f, s.y + 22.0f, s.w - 50.0f, s.h - 86.0f};
        c.stroke_rect_sharp(plot, p.border);

        auto db_to_y = [&](float db) -> float {
            const float n = std::clamp((db + 30.0f) / 46.0f, 0.0f, 1.0f);
            return plot.y + (1.0f - n) * plot.h;
        };
        static constexpr float kDbTicks[4] = {12.0f, 0.0f, -12.0f, -24.0f};
        static constexpr const char *kDbLbl[4] = {"+12", "0", "-12", "-24"};
        for (int i = 0; i < 4; ++i) {
            const float gy = db_to_y(kDbTicks[i]);
            c.draw_hline(plot.x + 1.0f, plot.right() - 1.0f, gy, (i == 1) ? p.border_hi : p.grid);
            c.draw_text(plot.x - 5.0f, gy - 3.0f, kDbLbl[i], 5.8f, p.text_dim, CadCanvas::Align::Right, 0.95f);
        }

        static constexpr float kFreqTicks[8] = {20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 5000.0f, 20000.0f};
        static constexpr const char *kFreqLbl[8] = {"20", "50", "100", "200", "500", "1K", "5K", "20K"};
        for (int i = 0; i < 8; ++i) {
            const float u = std::log10(kFreqTicks[i] / 20.0f) / 3.0f;
            const float gx = plot.x + u * plot.w;
            if (i > 0 && i < 7) c.draw_vline(gx, plot.y + 1.0f, plot.bottom() - 1.0f, p.grid);
            c.draw_text(gx, plot.bottom() + 4.0f, kFreqLbl[i], 5.8f, p.text_dim,
                        (i == 0) ? CadCanvas::Align::Left : (i == 7 ? CadCanvas::Align::Right : CadCanvas::Align::Center), 0.95f);
        }

        // 1. Live ODE Frequency Response Curve (Static reference dotted + Live modulated solid)
        const float base_fc = (mode == MODE_BUCHLA_LPG)
            ? std::clamp(cut_hz * (0.12f + 0.88f * std::clamp(cond + 0.25f * mem * trap, 0.0f, 1.0f)), 25.0f, 18000.0f)
            : std::clamp(cut_hz / visc, 18.0f, 20000.0f);
        const float vact_env = std::clamp(cond + 0.45f * trap, 0.0f, 1.6f);
        const float dyn_fc = (mode == MODE_BUCHLA_LPG)
            ? std::clamp(cut_hz * (0.25f + 1.45f * std::clamp(cond + 0.35f * trap, 0.0f, 1.2f)), 25.0f, 18000.0f)
            : std::clamp(base_fc * std::exp2((mode == MODE_HIGHPASS ? -1.0f : 1.0f) * mem * 2.4f * vact_env), 18.0f, 20000.0f);

        auto eval_mag_db = [mode, drv_n, mem](float f, float fc) -> float {
            const float r = f / std::max(10.0f, fc);
            float mag = 1.0f;
            if (mode == MODE_LOWPASS) {
                mag = 1.0f / std::sqrt(1.0f + r * r);
            } else if (mode == MODE_HIGHPASS) {
                mag = r / std::sqrt(1.0f + r * r);
            } else if (mode == MODE_BANDPASS) {
                const float r_hi = f / std::max(20.0f, fc * 2.0f);
                const float r_lo = f / std::max(10.0f, fc * 0.5f);
                mag = std::abs(1.0f / std::sqrt(1.0f + r_hi * r_hi) - 1.0f / std::sqrt(1.0f + r_lo * r_lo)) * 1.85f;
            } else {
                const float q = 0.72f + drv_n * 3.4f + mem * 0.5f;
                const float r2 = r * r;
                mag = 1.0f / std::max(0.12f, std::sqrt((1.0f - r2) * (1.0f - r2) + (r / q) * (r / q)));
            }
            return std::clamp(20.0f * std::log10(std::max(1e-4f, mag)), -30.0f, 15.0f);
        };

        const int steps = 110;
        float prev_x = 0.0f, prev_ys = 0.0f, prev_yd = 0.0f;
        for (int i = 0; i <= steps; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(steps);
            const float f = 20.0f * std::pow(1000.0f, u);
            const float px = plot.x + u * plot.w;
            const float ys = db_to_y(eval_mag_db(f, base_fc));
            const float yd = db_to_y(eval_mag_db(f, dyn_fc));
            if ((i % 2) == 0 && yd < plot.bottom() - 2.0f) {
                c.draw_vline(px, yd + 1.0f, plot.bottom() - 1.0f, p.text_pri.with_alpha(15));
            }
            if (i > 0) {
                if ((i % 2) == 0) c.draw_line_aa(prev_x, prev_ys, px, ys, 0.55f, p.text_dim);
                c.draw_line_aa(prev_x, prev_yd, px, yd, 0.90f, p.text_pri);
            }
            prev_x = px; prev_ys = ys; prev_yd = yd;
        }

        // 2. Lower Dedicated Dual-Trace Oscilloscope Strip: CH1 C(t) + CH2 Q(t) + Numeric Telemetry
        const float strip_y = s.bottom() - 48.0f;
        c.draw_hline(s.x, s.right(), strip_y, p.border);
        c.draw_text(s.x + 12.0f, strip_y + 6.0f, "CH1:C(T) PHOTOCELL   CH2:Q(T) TRAP CHARGE", 6.2f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        const float tau_ms = 1000.0f / (6.2831853f * std::max(15.0f, base_fc));
        char tel_buf[96]{};
        std::snprintf(tel_buf, sizeof(tel_buf), "C:%.2F   Q:%.2F   TAU:%.2FMS", cond, trap, tau_ms);
        c.draw_text(s.right() - 12.0f, strip_y + 6.0f, tel_buf, 6.4f, p.text_sec, CadCanvas::Align::Right, 0.95f);

        const Rect scope{s.x + 12.0f, strip_y + 16.0f, s.w - 24.0f, 26.0f};
        c.stroke_rect_sharp(scope, p.grid);
        c.draw_hline(scope.x + 1.0f, scope.right() - 1.0f, scope.cy(), p.grid_sub);

        const size_t N = plug->hist_cond.size();
        float lx = 0.0f, lc = 0.0f, lq = 0.0f;
        for (size_t i = 0; i < N; ++i) {
            const size_t idx = (plug->hist_pos + i) % N;
            const float u = static_cast<float>(i) / static_cast<float>(N - 1);
            const float px = scope.x + 2.0f + u * (scope.w - 4.0f);
            const float yc = scope.bottom() - 2.0f - plug->hist_cond[idx] * (scope.h - 4.0f);
            const float yq = scope.bottom() - 2.0f - plug->hist_trap[idx] * (scope.h - 4.0f);
            if (i > 0) {
                c.draw_line_aa(lx, lq, px, yq, 0.70f, p.accent2);
                c.draw_line_aa(lx, lc, px, yc, 0.85f, p.accent);
            }
            lx = px; lc = yc; lq = yq;
        }
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

bool ode_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return aethel_ui::NativeWindowBridge::is_api_supported(api, is_floating);
}
bool ode_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = aethel_ui::NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool ode_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !aethel_ui::NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<aethel_ui::NativeWindowBridge>(plug->host, create_ode_ui(plug));
    return plug->gui != nullptr;
}
void ode_gui_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    plug->gui.reset();
}
bool ode_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool ode_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    if (plug->gui) return plug->gui->get_size(w, h);
    if (w) *w = aethel_ui::AethelCadUi::kLogicalWidth;
    if (h) *h = aethel_ui::AethelCadUi::kLogicalHeight;
    return true;
}
bool ode_gui_can_resize(const clap_plugin_t *) { return true; }
bool ode_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = aethel_ui::AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = aethel_ui::AethelCadUi::kLogicalHeight;
    return true;
}
bool ode_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
    if (!w || !h) return false;
    if (*w == 0 || *h == 0) {
        *w = aethel_ui::AethelCadUi::kLogicalWidth;
        *h = aethel_ui::AethelCadUi::kLogicalHeight;
        return true;
    }
    *w = std::clamp<uint32_t>(*w, 480u, 2240u);
    *h = std::clamp<uint32_t>(*h, 348u, 1624u);
    return true;
}
bool ode_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool ode_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->set_parent(window);
}
bool ode_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void ode_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool ode_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->show();
}
bool ode_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    return plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_plug_gui = {
    ode_gui_is_api_supported, ode_gui_get_preferred_api, ode_gui_create, ode_gui_destroy,
    ode_gui_set_scale, ode_gui_get_size, ode_gui_can_resize, ode_gui_get_resize_hints,
    ode_gui_adjust_size, ode_gui_set_size, ode_gui_set_parent, ode_gui_set_transient,
    ode_gui_suggest_title, ode_gui_show, ode_gui_hide
};

void ode_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_plug_timer = {ode_on_timer};

void ode_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelLiquidOdePlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_plug_fd = {ode_on_posix_fd};

// ============================================================================
// Lifecycle & Audio Processing
// ============================================================================

bool plug_init(const struct clap_plugin *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug || !plug->host) return false;

    plug->host_log = static_cast<const clap_host_log_t*>(plug->host->get_extension(plug->host, CLAP_EXT_LOG));
    plug->host_params = static_cast<const clap_host_params_t*>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    plug->channels = 2;

    if (plug->host_log) {
        plug->host_log->log(plug->host, CLAP_LOG_INFO, "Aethel Liquid ODE plugin initialized successfully.");
    }
    return true;
}

void plug_destroy(const struct clap_plugin *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}

bool plug_activate(const struct clap_plugin *plugin, double sample_rate,
                   uint32_t /*min_frames_count*/, uint32_t /*max_frames_count*/) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug) return false;

    plug->sample_rate = (sample_rate > 0.0 && std::isfinite(sample_rate)) ? sample_rate : 48000.0;
    plug->shell.set_base_sample_rate(plug->sample_rate);
    const bool want_2x = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    plug->shell.sync_oversampling_rate(want_2x, [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    if (!want_2x) plug->dsp.set_sample_rate(plug->sample_rate);
    plug->dsp.reset();
    plug->reset_modulation_offsets();
    plug->update_smoothing_coeff();
    plug->snap_smoothed_targets();
    plug->state_dirty.store(false, std::memory_order_release);
    plug->active = true;
    return true;
}

void plug_deactivate(const struct clap_plugin *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (plug) {
        plug->active = false;
    }
}

bool plug_start_processing(const struct clap_plugin * /*plugin*/) {
    return true;
}

void plug_stop_processing(const struct clap_plugin * /*plugin*/) {
}

void plug_reset(const struct clap_plugin *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug) return;

    plug->dsp.reset();
    plug->shell.reset();
    plug->reset_modulation_offsets();
    plug->snap_smoothed_targets();
    plug->state_dirty.store(false, std::memory_order_release);
}

clap_process_status plug_process(const struct clap_plugin *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;

    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelLiquidOdePlug*>(plugin->plugin_data);
    if (!plug) return CLAP_PROCESS_ERROR;

    plug_drain_ui_events(plug, process->out_events);

    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) {
        plug->snap_smoothed_targets();
    }

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;

    if (nframes == 0) {
        for (uint32_t ev_i = 0; ev_i < nev; ++ev_i) {
            plug_process_event(plug, process->in_events->get(process->in_events, ev_i));
        }
        return CLAP_PROCESS_CONTINUE;
    }

    if (process->audio_inputs_count == 0 || process->audio_outputs_count == 0 ||
        !process->audio_inputs || !process->audio_outputs) {
        return CLAP_PROCESS_CONTINUE;
    }

    const uint32_t in_chans = process->audio_inputs[0].channel_count;
    const uint32_t out_chans = process->audio_outputs[0].channel_count;
    if (in_chans == 0 || out_chans == 0 ||
        !process->audio_inputs[0].data32 || !process->audio_outputs[0].data32) {
        return CLAP_PROCESS_CONTINUE;
    }

    const float *in_l = process->audio_inputs[0].data32[0];
    const float *in_r = (in_chans > 1 && process->audio_inputs[0].data32[1])
                            ? process->audio_inputs[0].data32[1]
                            : in_l;
    float *out_l = process->audio_outputs[0].data32[0];
    float *out_r = (out_chans > 1 && process->audio_outputs[0].data32[1])
                       ? process->audio_outputs[0].data32[1]
                       : out_l;
    if (!in_l || !out_l) return CLAP_PROCESS_CONTINUE;

    uint32_t ev_index = 0;
    uint32_t next_ev_frame = nframes;
    if (nev > 0) {
        const clap_event_header_t *first_hdr = process->in_events->get(process->in_events, 0);
        next_ev_frame = first_hdr ? std::min(first_hdr->time, nframes) : nframes;
    }

    const float c = plug->smooth_coeff;
    float in_pk = 0.0f, out_pk = 0.0f;

    plug->shell.sync_oversampling_rate(
        plug->shell_params.hq_2x.load(std::memory_order_relaxed),
        [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    const auto routing = static_cast<aethel_dsp::RoutingMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const bool is_byp = plug->shell_params.bypass.load(std::memory_order_relaxed);
    const bool is_delta = plug->shell_params.delta.load(std::memory_order_relaxed);

    for (uint32_t i = 0; i < nframes;) {
        // Dispatch all events scheduled at or before frame i
        while (ev_index < nev && next_ev_frame <= i) {
            const clap_event_header_t *hdr = process->in_events->get(process->in_events, ev_index);
            if (hdr && hdr->time > i) {
                next_ev_frame = std::min(hdr->time, nframes);
                break;
            }
            plug_process_event(plug, hdr);
            ++ev_index;
            if (ev_index == nev) {
                next_ev_frame = nframes;
                break;
            }
            const clap_event_header_t *next_hdr = process->in_events->get(process->in_events, ev_index);
            next_ev_frame = next_hdr ? std::min(next_hdr->time, nframes) : nframes;
        }

        const uint32_t end_frame = std::max(i + 1, std::min(next_ev_frame, nframes));
        const float target_cutoff = norm_to_cutoff(plug->cutoff_norm.load(std::memory_order_relaxed) + plug->mod_cutoff);
        const float target_drive = norm_to_drive(plug->drive_norm.load(std::memory_order_relaxed) + plug->mod_drive);
        const int32_t eff_mode = plug->mode.load(std::memory_order_relaxed);
        const float target_viscosity = norm_to_viscosity(plug->viscosity_norm.load(std::memory_order_relaxed) + plug->mod_viscosity);
        const float target_memory = clamp_param(pid_MEMORY, plug->memory_depth.load(std::memory_order_relaxed) + plug->mod_memory);
        const float target_mix = clamp_param(pid_MIX, plug->mix.load(std::memory_order_relaxed) + plug->mod_mix);
        const float target_trim_db = clamp_param(pid_OUTPUT_TRIM, plug->output_trim_db.load(std::memory_order_relaxed) + plug->mod_trim);
        const float target_trim_gain = std::pow(10.0f, target_trim_db / 20.0f);

        for (; i < end_frame; ++i) {
            plug->smooth_cutoff += c * (target_cutoff - plug->smooth_cutoff);
            plug->smooth_drive += c * (target_drive - plug->smooth_drive);
            plug->smooth_viscosity += c * (target_viscosity - plug->smooth_viscosity);
            plug->smooth_memory += c * (target_memory - plug->smooth_memory);
            plug->smooth_mix += c * (target_mix - plug->smooth_mix);
            plug->smooth_trim_gain += c * (target_trim_gain - plug->smooth_trim_gain);

            const float il = in_l[i], ir = in_r[i];
            in_pk = std::max(in_pk, std::max(std::abs(il), std::abs(ir)));

            float s_out_l = 0.0f;
            float s_out_r = 0.0f;
            plug->shell.process_frame(
                il, ir, routing, is_byp, is_delta,
                [&](float xl, float xr, float &yl, float &yr) noexcept {
                    plug->dsp.process_sample(
                        xl, xr,
                        plug->smooth_cutoff,
                        plug->smooth_drive,
                        eff_mode,
                        plug->smooth_viscosity,
                        plug->smooth_memory,
                        plug->smooth_mix,
                        plug->smooth_trim_gain,
                        yl, yr);
                },
                s_out_l, s_out_r
            );

            out_pk = std::max(out_pk, std::max(std::abs(s_out_l), std::abs(s_out_r)));
            out_l[i] = s_out_l;
            if (out_chans > 1 && out_r != out_l) {
                out_r[i] = s_out_r;
            }
        }
    }

    plug->tel_cond.store(plug->dsp.conductance_l(), std::memory_order_relaxed);
    plug->tel_trap.store(plug->dsp.trap_charge_l(), std::memory_order_relaxed);
    plug->tel_in_peak.store(in_pk, std::memory_order_relaxed);
    plug->tel_out_peak.store(out_pk, std::memory_order_relaxed);
    return CLAP_PROCESS_CONTINUE;
}

const void *plug_get_extension(const struct clap_plugin * /*plugin*/, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_plug_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_plug_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_plug_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_plug_latency;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_plug_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_plug_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_plug_fd;
    return nullptr;
}

void plug_on_main_thread(const struct clap_plugin * /*plugin*/) {
}

const clap_plugin_t *aethel_create_plugin(const clap_host_t *host) {
    auto *plug = new AethelLiquidOdePlug();
    plug->shell_params.hq_2x.store(true, std::memory_order_relaxed); // Default 2x Polyphase HQ (0 latency, silky nonlinear ODE saturation)
    plug->host = host;
    plug->plugin.desc = &s_aethel_liquid_ode_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = plug_init;
    plug->plugin.destroy = plug_destroy;
    plug->plugin.activate = plug_activate;
    plug->plugin.deactivate = plug_deactivate;
    plug->plugin.start_processing = plug_start_processing;
    plug->plugin.stop_processing = plug_stop_processing;
    plug->plugin.reset = plug_reset;
    plug->plugin.process = plug_process;
    plug->plugin.get_extension = plug_get_extension;
    plug->plugin.on_main_thread = plug_on_main_thread;
    return &plug->plugin;
}

// ============================================================================
// Factory Implementation
// ============================================================================

uint32_t factory_get_plugin_count(const struct clap_plugin_factory * /*factory*/) {
    return 1;
}

const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const struct clap_plugin_factory * /*factory*/, uint32_t index) {
    return (index == 0) ? &s_aethel_liquid_ode_desc : nullptr;
}

const clap_plugin_t *factory_create_plugin(const struct clap_plugin_factory * /*factory*/,
                                           const clap_host_t *host,
                                           const char *plugin_id) {
    if (!host || !plugin_id) return nullptr;
    if (!clap_version_is_compatible(host->clap_version)) return nullptr;
    if (!std::strcmp(plugin_id, s_aethel_liquid_ode_desc.id)) {
        return aethel_create_plugin(host);
    }
    return nullptr;
}

static const clap_plugin_factory_t s_plugin_factory = {
    factory_get_plugin_count,
    factory_get_plugin_descriptor,
    factory_create_plugin
};

#ifdef AETHEL_HAS_CLAP_WRAPPER
// VST3 Compatibility JSON
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 * /*factory*/) {
    return "[]";
}

static const clap_plugin_factory_as_vst3_t s_plugin_factory_as_vst3 = {
    nullptr, // vendor
    nullptr, // vendor_url
    nullptr, // email_contact
    nullptr, // get_vst3_info
    factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

// ============================================================================
// Exported Entry Functions
// ============================================================================

bool aethel_liquid_ode_init(const char * /*plugin_path*/) {
    return true;
}

void aethel_liquid_ode_deinit(void) {
}

const void *aethel_liquid_ode_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_plugin_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_plugin_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_plugin_factory_as_vst3;
#endif
    return nullptr;
}
