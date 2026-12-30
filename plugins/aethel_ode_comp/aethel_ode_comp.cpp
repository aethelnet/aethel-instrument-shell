#include "aethel_ode_comp_entry.h"
#include "aethel_ode_comp_dsp.hpp"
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

using namespace aethel_ode_comp;
using namespace aethel_ui;
using namespace aethel_ui::widgets;

namespace {

static const char *s_oc_features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_COMPRESSOR,
    CLAP_PLUGIN_FEATURE_MASTERING,
    CLAP_PLUGIN_FEATURE_MIXING,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_ode_comp_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.odecomp",
    "Aethel ODE COMP",
    "Aethel Audio",
    "https://odyssey.aethelburg.network",
    "https://github.com/aethelnet/aethel-instrument-shell",
    "https://aethelnet.gumroad.com/",
    "1.0.0",
    "4-Band Multihead-ODE Mastering Compressor — LR4 / Subtractive Zero-Smear Crossovers, Inter-Head Flux Coupling & 0.67 ms Lookahead.",
    s_oc_features
};

struct AethelOdeCompPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    uint32_t base_lookahead{32};
    bool active{false};

    std::atomic<float> p_thresh{kParamRanges[pid_THRESHOLD].def_v};
    std::atomic<float> p_ratio{kParamRanges[pid_RATIO].def_v};
    std::atomic<float> p_ballistic{kParamRanges[pid_BALLISTIC].def_v};
    std::atomic<float> p_coupling{kParamRanges[pid_COUPLING].def_v};
    std::atomic<float> p_tilt{kParamRanges[pid_TILT].def_v};
    std::atomic<float> p_mix{kParamRanges[pid_MIX].def_v};
    std::atomic<int32_t> p_profile{static_cast<int32_t>(kParamRanges[pid_PROFILE].def_v)};
    std::atomic<bool> state_dirty{false};

    float mod[6]{};
    float sm_thresh{-18.0f}, sm_ratio{3.2f}, sm_ballistic{0.42f};
    float sm_coupling{0.32f}, sm_tilt{0.0f}, sm_mix{1.0f};
    float sm_coeff{0.0014f};

    AethelOdeCompDsp dsp;
    OdeCompTelemetry telemetry;
    FftSpectrumWidget<1024> fft_widget;
    GainReductionWidget<128> gr_widget;
    int gr_accum_smp{0};
    float gr_blk_in{0.0f}, gr_blk_out{0.0f}, gr_blk_max{0.0f};

    aethel_dsp::ShellParams shell_params;
    aethel_dsp::StereoDspShell shell;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    void update_smooth_coeff() noexcept {
        const float sr = static_cast<float>(sample_rate > 1.0 ? sample_rate : 48000.0);
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * sr));
    }

    void snap_smoothed() noexcept {
        sm_thresh    = p_thresh.load(std::memory_order_relaxed);
        sm_ratio     = p_ratio.load(std::memory_order_relaxed);
        sm_ballistic = p_ballistic.load(std::memory_order_relaxed);
        sm_coupling  = p_coupling.load(std::memory_order_relaxed);
        sm_tilt      = p_tilt.load(std::memory_order_relaxed);
        sm_mix       = p_mix.load(std::memory_order_relaxed);
    }

    double get_param_val(uint32_t id) const noexcept {
        switch (id) {
            case pid_THRESHOLD: return p_thresh.load(std::memory_order_relaxed);
            case pid_RATIO:     return p_ratio.load(std::memory_order_relaxed);
            case pid_BALLISTIC: return p_ballistic.load(std::memory_order_relaxed);
            case pid_COUPLING:  return p_coupling.load(std::memory_order_relaxed);
            case pid_TILT:      return p_tilt.load(std::memory_order_relaxed);
            case pid_MIX:       return p_mix.load(std::memory_order_relaxed);
            case pid_PROFILE:   return static_cast<double>(p_profile.load(std::memory_order_relaxed));
            default: return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float v = clamp_param(id, val);
        switch (id) {
            case pid_THRESHOLD: p_thresh.store(v, std::memory_order_relaxed); break;
            case pid_RATIO:     p_ratio.store(v, std::memory_order_relaxed); break;
            case pid_BALLISTIC: p_ballistic.store(v, std::memory_order_relaxed); break;
            case pid_COUPLING:  p_coupling.store(v, std::memory_order_relaxed); break;
            case pid_TILT:      p_tilt.store(v, std::memory_order_relaxed); break;
            case pid_MIX:       p_mix.store(v, std::memory_order_relaxed); break;
            case pid_PROFILE:   p_profile.store(static_cast<int32_t>(std::round(v)), std::memory_order_relaxed); break;
            default: break;
        }
    }
};

// ============================================================================
// CLAP Parameters
// ============================================================================

uint32_t oc_param_count(const clap_plugin_t *) { return kParamCount; }

bool oc_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = idx;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;
    switch (idx) {
        case pid_THRESHOLD:
            std::strncpy(info->name, "Threshold", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Dynamics", CLAP_PATH_SIZE - 1);
            break;
        case pid_RATIO:
            std::strncpy(info->name, "ODE Ratio", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Dynamics", CLAP_PATH_SIZE - 1);
            break;
        case pid_BALLISTIC:
            std::strncpy(info->name, "ODE Ballistics", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Dynamics", CLAP_PATH_SIZE - 1);
            break;
        case pid_COUPLING:
            std::strncpy(info->name, "Cross-Head Flux", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Coupling", CLAP_PATH_SIZE - 1);
            break;
        case pid_TILT:
            std::strncpy(info->name, "Spectral Tilt", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Tone", CLAP_PATH_SIZE - 1);
            break;
        case pid_MIX:
            std::strncpy(info->name, "Parallel Mix", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Master", CLAP_PATH_SIZE - 1);
            break;
        case pid_PROFILE:
            std::strncpy(info->name, "Operating Profile", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Topology", CLAP_PATH_SIZE - 1);
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM;
            break;
    }
    return true;
}

bool oc_param_get_value(const clap_plugin_t *plugin, clap_id param_id, double *value) {
    if (!plugin || !value || param_id >= kParamCount) return false;
    *value = static_cast<AethelOdeCompPlug *>(plugin->plugin_data)->get_param_val(param_id);
    return true;
}

bool oc_param_value_to_text(const clap_plugin_t *, clap_id param_id, double value, char *buf, uint32_t sz) {
    if (!buf || sz == 0 || param_id >= kParamCount) return false;
    const float v = clamp_param(param_id, value);
    switch (param_id) {
        case pid_THRESHOLD: std::snprintf(buf, sz, "%.1f DB", v); break;
        case pid_RATIO:     std::snprintf(buf, sz, "%.1f:1", v); break;
        case pid_BALLISTIC: std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_COUPLING:  std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_TILT:      std::snprintf(buf, sz, "%+.0f %%", v * 100.0f); break;
        case pid_MIX:       std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_PROFILE:   std::snprintf(buf, sz, "%s", kProfileLabels[std::clamp(static_cast<int>(std::round(v)), 0, 3)]); break;
    }
    return true;
}

bool oc_param_text_to_value(const clap_plugin_t *, clap_id param_id, const char *display, double *value) {
    if (!display || !value || param_id >= kParamCount) return false;
    char *endptr = nullptr;
    const double raw = std::strtod(display, &endptr);
    if (endptr == display || !std::isfinite(raw)) return false;
    if (param_id == pid_THRESHOLD || param_id == pid_RATIO || param_id == pid_PROFILE) {
        *value = clamp_param(param_id, raw);
    } else if (param_id == pid_TILT) {
        *value = clamp_param(param_id, (std::abs(raw) > 1.0) ? (raw * 0.01) : raw);
    } else {
        *value = clamp_param(param_id, (raw > 1.0) ? (raw * 0.01) : raw);
    }
    return true;
}

static void oc_drain_ui_events(AethelOdeCompPlug *plug, const clap_output_events_t *out) noexcept {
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

static void oc_process_event(AethelOdeCompPlug *plug, const clap_event_header_t *hdr) noexcept {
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

void oc_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    if (!plugin) return;
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    oc_drain_ui_events(plug, out);
    if (in) {
        const uint32_t sz = in->size(in);
        for (uint32_t i = 0; i < sz; ++i) oc_process_event(plug, in->get(in, i));
    }
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel) || !plug->active) {
        plug->snap_smoothed();
    }
}

static const clap_plugin_params_t s_oc_params = {
    oc_param_count, oc_param_get_info, oc_param_get_value,
    oc_param_value_to_text, oc_param_text_to_value, oc_flush
};

// ============================================================================
// Audio Ports, State-v2 & Accurate Lookahead Latency
// ============================================================================

uint32_t oc_audio_ports_count(const clap_plugin_t *, bool) { return 1; }
bool oc_audio_ports_get(const clap_plugin_t *, uint32_t index, bool is_input, clap_audio_port_info_t *info) {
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
static const clap_plugin_audio_ports_t s_oc_audio_ports = {oc_audio_ports_count, oc_audio_ports_get};

#pragma pack(push, 1)
struct OdeCompState {
    uint32_t magic;   // 'AOCM'
    uint32_t version; // 2
    float thresh, ratio, ballistic, coupling, tilt, mix;
    int32_t profile;
    int32_t routing;
    uint8_t hq_2x;
    uint8_t bypass;
    uint8_t reserved[2];
};
#pragma pack(pop)

bool oc_state_save(const clap_plugin_t *plugin, const clap_ostream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    OdeCompState st{};
    st.magic     = 0x414F434Du; // 'AOCM'
    st.version   = 2;
    st.thresh    = plug->p_thresh.load(std::memory_order_acquire);
    st.ratio     = plug->p_ratio.load(std::memory_order_acquire);
    st.ballistic = plug->p_ballistic.load(std::memory_order_acquire);
    st.coupling  = plug->p_coupling.load(std::memory_order_acquire);
    st.tilt      = plug->p_tilt.load(std::memory_order_acquire);
    st.mix       = plug->p_mix.load(std::memory_order_acquire);
    st.profile   = plug->p_profile.load(std::memory_order_acquire);
    st.routing   = plug->shell_params.routing.load(std::memory_order_acquire);
    st.hq_2x     = plug->shell_params.hq_2x.load(std::memory_order_acquire) ? 1u : 0u;
    st.bypass    = plug->shell_params.bypass.load(std::memory_order_acquire) ? 1u : 0u;
    const char *ptr = reinterpret_cast<const char *>(&st);
    int64_t rem = static_cast<int64_t>(sizeof(st));
    while (rem > 0) {
        const int64_t w = stream->write(stream, ptr, rem);
        if (w <= 0) return false;
        ptr += w; rem -= w;
    }
    return true;
}

bool oc_state_load(const clap_plugin_t *plugin, const clap_istream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    OdeCompState st{};
    char *ptr = reinterpret_cast<char *>(&st);
    int64_t rem = static_cast<int64_t>(sizeof(st));
    while (rem > 0) {
        const int64_t r = stream->read(stream, ptr, rem);
        if (r <= 0) return false;
        ptr += r; rem -= r;
    }
    if (st.magic != 0x414F434Du || st.version != 2) return false;
    plug->store_param_val(pid_THRESHOLD, st.thresh);
    plug->store_param_val(pid_RATIO,     st.ratio);
    plug->store_param_val(pid_BALLISTIC, st.ballistic);
    plug->store_param_val(pid_COUPLING,  st.coupling);
    plug->store_param_val(pid_TILT,      st.tilt);
    plug->store_param_val(pid_MIX,       st.mix);
    plug->store_param_val(pid_PROFILE,   st.profile);
    plug->shell_params.routing.store(std::clamp(st.routing, 0, 2), std::memory_order_relaxed);
    plug->shell_params.hq_2x.store(st.hq_2x != 0u, std::memory_order_relaxed);
    plug->shell_params.bypass.store(st.bypass != 0u, std::memory_order_relaxed);
    plug->state_dirty.store(true, std::memory_order_release);
    if (plug->host && plug->host_params) {
        plug->host_params->rescan(plug->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT);
        plug->host_params->request_flush(plug->host);
    }
    return true;
}

static const clap_plugin_state_t s_oc_state = {oc_state_save, oc_state_load};

uint32_t oc_latency_get(const clap_plugin_t *plugin) {
    if (!plugin) return 32;
    return static_cast<AethelOdeCompPlug *>(plugin->plugin_data)->base_lookahead;
}
static const clap_plugin_latency_t s_oc_latency = {oc_latency_get};

// ============================================================================
// Anti-Skeuomorphic Laboratory CAD UI — 4-Band Multihead Dynamics + GR Trace
// ============================================================================

static std::unique_ptr<AethelCadUi> create_ode_comp_ui(AethelOdeCompPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "ODE COMP";
    spec.catalog_id = "P06";
    spec.subtitle = "4-BAND MULTIHEAD ODE MASTERING COMPRESSOR  /  CROSS-HEAD FLUX";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);   // Braun Signal Vermilion
    spec.accent2 = Color::hex(0x7FA8C0);  // Mastering Oscilloscope Cyan-Steel
    spec.default_light = false;           // High-Contrast Dark Lab default
    spec.latency_samples = plug->base_lookahead;

    spec.presets = {
        {"MASTER GLUE",      {-18.0, 2.8, 0.48, 0.35,  0.00, 1.00, 0.0}},
        {"BERLIN BUS PUNCH", {-16.0, 4.2, 0.56, 0.45, -0.15, 0.90, 1.0}},
        {"NY PARALLEL SMASH",{-26.0, 7.5, 0.28, 0.62,  0.10, 0.42, 2.0}},
        {"DE-HARSH AIR",     {-20.0, 3.8, 0.22, 0.20, -0.25, 1.00, 3.0}},
        {"SUB WEIGHT LOCK",  {-21.0, 5.0, 0.65, 0.55, -0.35, 0.95, 1.0}},
        {"TRANSPARENT LEVEL",{-14.0, 2.0, 0.52, 0.18,  0.08, 1.00, 0.0}}
    };

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_PROFILE;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kProfileLabels[i];

    spec.xy_pad.enabled = true;
    spec.xy_pad.param_x = pid_THRESHOLD;
    spec.xy_pad.param_y = pid_RATIO;
    spec.xy_pad.x_min = -36.0; spec.xy_pad.x_max = 0.0;  spec.xy_pad.x_def = kParamRanges[pid_THRESHOLD].def_v;
    spec.xy_pad.y_min = 1.0;   spec.xy_pad.y_max = 12.0; spec.xy_pad.y_def = kParamRanges[pid_RATIO].def_v;
    spec.xy_pad.x_label = "THR";
    spec.xy_pad.y_label = "RAT";
    spec.xy_pad.plot_bottom_inset = 36.0f;
    spec.xy_pad.plot_width_ratio = 0.60f;

    spec.sliders = {
        {pid_THRESHOLD, "THRESHOLD",       -36.0,  0.0, kParamRanges[pid_THRESHOLD].def_v, false,
         "P1 THRESHOLD  /  GLOBAL 4-BAND ODE ENGAGEMENT LEVEL (-36..0 DBFS)"},
        {pid_RATIO,     "ODE RATIO",         1.0, 12.0, kParamRanges[pid_RATIO].def_v,     false,
         "P2 ODE RATIO  /  CONTINUOUS-TIME COMPRESSION SLOPE (1:1..12:1)"},
        {pid_BALLISTIC, "ODE BALLISTICS",    0.0,  1.0, kParamRanges[pid_BALLISTIC].def_v, false,
         "P3 BALLISTICS  /  FAST TRANSIENT CLAMP (0%) TO SLOW MASTERING GLUE (100%)"},
        {pid_COUPLING,  "CROSS-HEAD FLUX",   0.0,  1.0, kParamRanges[pid_COUPLING].def_v,  false,
         "P4 CROSS-FLUX  /  INTER-BAND ODE COUPLING (SUB GROUNDS MIDS)"},
        {pid_TILT,      "SPECTRAL TILT",    -1.0,  1.0, kParamRanges[pid_TILT].def_v,      true,
         "P5 SPECTRAL TILT  /  WARM WEIGHT (-100%) TO OPEN AIR LIFT (+100%)"},
        {pid_MIX,       "PARALLEL MIX",      0.0,  1.0, kParamRanges[pid_MIX].def_v,       false,
         "P6 PARALLEL MIX  /  PHASE-EXACT LOOKAHEAD-ALIGNED DRY/WET BLEND"}
    };

    PluginUiCallbacks cb{};
    cb.shell_params = &plug->shell_params;
    cb.get_param = [plug](uint32_t id) { return plug->get_param_val(id); };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double v) {
        plug->ui_queue.push({t, id, v});
        if (t == UiParamEvent::Change) plug->store_param_val(id, v);
    };
    cb.format_param = [](uint32_t id, double v, char *buf, size_t sz) {
        oc_param_value_to_text(nullptr, id, v, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.in_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_peak.load(std::memory_order_relaxed)};
    };

    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float) {
        const int prof_idx = std::clamp(static_cast<int>(std::round(plug->get_param_val(pid_PROFILE))), 0, 3);
        const auto &prof = kProfiles[prof_idx];
        const float thresh = static_cast<float>(plug->get_param_val(pid_THRESHOLD));
        const float coup = static_cast<float>(plug->get_param_val(pid_COUPLING));

        // Header line inside viewport
        char eq_hdr[96]{};
        std::snprintf(eq_hdr, sizeof(eq_hdr), "4-HEAD ODE // %s // %s // LA:%u SMP",
                      prof.subtractive_xover ? "SUBTR ZERO-SMEAR" : "LR4 PHASE-COMP",
                      prof.label, plug->base_lookahead);
        c.draw_text(s.x + 12.0f, s.y + 7.5f, eq_hdr, 6.2f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        // Split viewport: Left 60% = 4-Band Spectral GR Curtains + Flux Bridges, Right 34% = Scrolling GR Trace
        const float pad_l = 32.0f;
        const float pad_r = 12.0f;
        const float top_y = s.y + 22.0f;
        const float bot_h = std::max(72.0f, s.h - 46.0f);
        const float avail_w = std::max(260.0f, s.w - pad_l - pad_r);
        const float gap = 26.0f;
        const float mb_w = std::floor((avail_w - gap) * 0.64f);
        const float gr_w = std::max(116.0f, avail_w - gap - mb_w);

        const Rect mb_r{s.x + pad_l, top_y, mb_w, bot_h};
        const Rect gr_r{mb_r.right() + gap, top_y, gr_w, bot_h};

        // 1. Live Tilted FFT Spectrum underneath the 4-band GR curtains
        plug->fft_widget.update_and_draw(c, mb_r, p, static_cast<float>(plug->sample_rate), true, true, 3.0f, 0.45f);

        const float hdr_h = 15.0f;
        const float y_top = mb_r.y + hdr_h;
        const float plot_h = std::max(24.0f, mb_r.bottom() - y_top - 1.0f);
        // Clean dedicated top telemetry bar so red GR curtains never cross band labels
        c.fill_rect(mb_r.x + 1.0f, mb_r.y + 1.0f, mb_r.w - 2.0f, hdr_h - 1.0f, p.bg.with_alpha(220));
        c.draw_hline(mb_r.x + 1.0f, mb_r.right() - 1.0f, y_top - 1.0f, p.border);

        auto hz_to_x = [&](float hz) -> float {
            const float u = std::clamp(std::log10(std::max(20.0f, hz) / 20.0f) / 3.0f, 0.0f, 1.0f);
            return mb_r.x + 1.0f + u * (mb_r.w - 2.0f);
        };
        auto gr_to_y = [&](float gr_db) -> float {
            // Map 0..18 dB GR from below header bar downwards
            const float n = std::clamp(gr_db / 18.0f, 0.0f, 1.0f);
            return y_top + n * plot_h;
        };

        const float sx1 = hz_to_x(prof.f1_hz);
        const float sx2 = hz_to_x(prof.f2_hz);
        const float sx3 = hz_to_x(prof.f3_hz);
        const float bx[5] = {mb_r.x + 1.0f, sx1, sx2, sx3, mb_r.right() - 1.0f};
        static constexpr const char *kBandLbl[4] = {"SUB", "LO-M", "HI-M", "AIR"};

        // 2. Per-Band Real-Time Gain-Reduction Curtains + Digital GR Readouts
        float gr_vals[4]{};
        float flux_vals[4]{};
        for (int b = 0; b < 4; ++b) {
            gr_vals[b] = plug->telemetry.band_gr_db[b].load(std::memory_order_relaxed);
            flux_vals[b] = plug->telemetry.band_flux[b].load(std::memory_order_relaxed);

            const float x0 = bx[b];
            const float bw = std::max(4.0f, bx[b + 1] - x0);
            const float gy = gr_to_y(gr_vals[b]);

            if (gr_vals[b] > 0.06f) {
                // Translucent vermilion curtain dropping cleanly from below header strip
                c.fill_rect(x0 + 1.0f, y_top, bw - 2.0f, std::max(1.0f, gy - y_top),
                            p.accent.with_alpha(44));
                c.draw_hline(x0 + 1.0f, bx[b + 1] - 1.0f, gy, p.accent);
                c.draw_hline(x0 + 1.0f, bx[b + 1] - 1.0f, gy + 1.0f, p.accent.with_alpha(150));
            }

            // Clean single-line Band + -X.X dB readout inside dedicated top header strip
            const float cx = 0.5f * (x0 + bx[b + 1]);
            char band_hud[24]{};
            std::snprintf(band_hud, sizeof(band_hud), "%s -%.1F", kBandLbl[b], gr_vals[b]);
            c.draw_text(cx, mb_r.y + 4.5f, band_hud, 5.1f,
                        (gr_vals[b] > 0.25f) ? p.accent : p.text_sec,
                        CadCanvas::Align::Center, 1.0f);
        }

        // 3. Calibrated Crossover Split Lines & Inter-Head Flux Bridges
        const float splits[3] = {sx1, sx2, sx3};
        const float sf[3] = {prof.f1_hz, prof.f2_hz, prof.f3_hz};
        for (int k = 0; k < 3; ++k) {
            c.draw_vline(splits[k], mb_r.y + 1.0f, y_top - 1.0f, p.border);
            c.draw_dashed_vline(splits[k], y_top, mb_r.bottom() - 1.0f, 3.0f, 3.0f, p.border_hi);
            // Draw Inter-Head Coupling Flux indicator bar straddling the crossover split
            const float fl = std::clamp(0.5f * (flux_vals[k] + flux_vals[k + 1]) + coup * 0.12f, 0.0f, 1.0f);
            if (coup > 0.02f) {
                const float fy = y_top + 10.0f;
                const float span = 5.0f + fl * 14.0f;
                const Color fc = (fl > 0.25f) ? p.accent : p.accent2.with_alpha(180);
                c.draw_line_aa(splits[k] - span, fy, splits[k] + span, fy, 0.72f, fc);
                c.fill_rect(std::round(splits[k] - 1.5f), fy - 1.5f, 3.0f, 3.0f, fc);
            }
            char flbl[16]{};
            if (sf[k] >= 1000.0f) std::snprintf(flbl, sizeof(flbl), "%.1FK", sf[k] * 0.001f);
            else std::snprintf(flbl, sizeof(flbl), "%.0F", sf[k]);
            c.draw_text(splits[k] + 3.0f, mb_r.bottom() - 10.0f, flbl, 5.0f, p.text_dim, CadCanvas::Align::Left, 0.85f);
        }

        // Global Threshold reference line across the spectrum
        const float ty = mb_r.y + (1.0f - std::clamp((thresh + 72.0f) / 72.0f, 0.0f, 1.0f)) * mb_r.h;
        c.draw_dashed_hline(mb_r.x + 1.0f, mb_r.right() - 1.0f, ty, 4.0f, 4.0f, p.text_pri.with_alpha(130));

        // 4. Right Side: Live Scrolling Pro-C / Kotelnikov Gain-Reduction Trace
        plug->gr_widget.draw(c, gr_r, p, 18.0f);
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

// ============================================================================
// CLAP GUI / Timer / Posix FD Bridge
// ============================================================================

bool oc_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}

bool oc_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}

bool oc_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_ode_comp_ui(plug));
    return plug->gui != nullptr;
}
void oc_gui_destroy(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data)) plug->gui.reset();
}
bool oc_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool oc_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    if (!w || !h) return false;
    if (plug && plug->gui) return plug->gui->get_size(w, h);
    *w = AethelCadUi::kLogicalWidth;
    *h = AethelCadUi::kLogicalHeight;
    return true;
}
bool oc_gui_can_resize(const clap_plugin_t *) { return true; }
bool oc_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = AethelCadUi::kLogicalHeight;
    return true;
}
bool oc_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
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
bool oc_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool oc_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_parent(window);
}
bool oc_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void oc_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool oc_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->show();
}
bool oc_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_oc_gui = {
    oc_gui_is_api_supported, oc_gui_get_preferred_api, oc_gui_create, oc_gui_destroy,
    oc_gui_set_scale, oc_gui_get_size, oc_gui_can_resize, oc_gui_get_resize_hints,
    oc_gui_adjust_size, oc_gui_set_size, oc_gui_set_parent, oc_gui_set_transient,
    oc_gui_suggest_title, oc_gui_show, oc_gui_hide
};

void oc_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_oc_timer = {oc_on_timer};

void oc_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_oc_fd = {oc_on_posix_fd};

// ============================================================================
// Lifecycle & Audio Processing
// ============================================================================

bool oc_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}
void oc_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}
bool oc_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    plug->sample_rate = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    plug->dsp.set_sample_rate(plug->sample_rate);
    plug->base_lookahead = plug->dsp.lookahead_samples();
    plug->shell.set_base_sample_rate(plug->sample_rate);
    plug->shell.set_dry_delay(plug->base_lookahead);
    const bool want_2x = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    plug->shell.sync_oversampling_rate(want_2x, [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    plug->dsp.reset();
    plug->fft_widget.reset();
    plug->gr_widget.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->update_smooth_coeff();
    plug->snap_smoothed();
    plug->state_dirty.store(false, std::memory_order_release);
    plug->active = true;
    return true;
}
void oc_deactivate(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data)) plug->active = false;
}
bool oc_start_processing(const clap_plugin_t *) { return true; }
void oc_stop_processing(const clap_plugin_t *) {}
void oc_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->shell.reset();
    plug->shell.set_dry_delay(plug->base_lookahead);
    plug->fft_widget.reset();
    plug->gr_widget.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->snap_smoothed();
}

clap_process_status oc_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelOdeCompPlug *>(plugin->plugin_data);

    oc_drain_ui_events(plug, process->out_events);
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) plug->snap_smoothed();

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;
    if (nframes == 0) {
        for (uint32_t i = 0; i < nev; ++i) oc_process_event(plug, process->in_events->get(process->in_events, i));
        return CLAP_PROCESS_CONTINUE;
    }
    if (process->audio_inputs_count == 0 || process->audio_outputs_count == 0 ||
        !process->audio_inputs || !process->audio_outputs) return CLAP_PROCESS_CONTINUE;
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

    for (uint32_t e = 0; e < nev; ++e) oc_process_event(plug, process->in_events->get(process->in_events, e));

    plug->shell.sync_oversampling_rate(
        plug->shell_params.hq_2x.load(std::memory_order_relaxed),
        [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    const auto routing = static_cast<aethel_dsp::RoutingMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const bool is_byp   = plug->shell_params.bypass.load(std::memory_order_relaxed);
    const bool is_delta = plug->shell_params.delta.load(std::memory_order_relaxed);

    const float t_thresh    = std::clamp(plug->p_thresh.load(std::memory_order_relaxed) + plug->mod[0] * 36.0f, -36.0f, 0.0f);
    const float t_ratio     = std::clamp(plug->p_ratio.load(std::memory_order_relaxed) + plug->mod[1] * 11.0f, 1.0f, 12.0f);
    const float t_ballistic = std::clamp(plug->p_ballistic.load(std::memory_order_relaxed) + plug->mod[2], 0.0f, 1.0f);
    const float t_coupling  = std::clamp(plug->p_coupling.load(std::memory_order_relaxed) + plug->mod[3], 0.0f, 1.0f);
    const float t_tilt      = std::clamp(plug->p_tilt.load(std::memory_order_relaxed) + plug->mod[4], -1.0f, 1.0f);
    const float t_mix       = std::clamp(plug->p_mix.load(std::memory_order_relaxed) + plug->mod[5], 0.0f, 1.0f);
    const int32_t prof      = plug->p_profile.load(std::memory_order_relaxed);

    const float c = plug->sm_coeff;
    const int gr_hop = std::max(256, static_cast<int>(plug->sample_rate * 0.025));
    float in_pk = 0.0f, out_pk = 0.0f;

    for (uint32_t i = 0; i < nframes; ++i) {
        plug->sm_thresh    += c * (t_thresh    - plug->sm_thresh);
        plug->sm_ratio     += c * (t_ratio     - plug->sm_ratio);
        plug->sm_ballistic += c * (t_ballistic - plug->sm_ballistic);
        plug->sm_coupling  += c * (t_coupling  - plug->sm_coupling);
        plug->sm_tilt      += c * (t_tilt      - plug->sm_tilt);
        plug->sm_mix       += c * (t_mix       - plug->sm_mix);

        const float il = in_l[i], ir = in_r[i];
        const float ip = std::max(std::abs(il), std::abs(ir));
        in_pk = std::max(in_pk, ip);

        float ol = 0.0f, or_ = 0.0f;
        plug->shell.process_frame(
            il, ir, routing, is_byp, is_delta,
            [&](float xl, float xr, float &yl, float &yr) noexcept {
                plug->dsp.process_sample(xl, xr,
                                         plug->sm_thresh, plug->sm_ratio, plug->sm_ballistic,
                                         plug->sm_coupling, plug->sm_tilt, plug->sm_mix,
                                         prof, yl, yr);
            }, ol, or_);

        const float op = std::max(std::abs(ol), std::abs(or_));
        out_pk = std::max(out_pk, op);
        out_l[i] = ol;
        if (out_ch > 1 && out_r != out_l) out_r[i] = or_;

        plug->fft_widget.push_stereo(ol, or_);
        plug->gr_blk_in  = std::max(plug->gr_blk_in, ip);
        plug->gr_blk_out = std::max(plug->gr_blk_out, op);
        plug->gr_blk_max = std::max(plug->gr_blk_max, plug->dsp.total_gr_db());
        if (++plug->gr_accum_smp >= gr_hop) {
            const float idb = (plug->gr_blk_in > 1e-5f) ? (20.0f * std::log10(plug->gr_blk_in)) : -60.0f;
            const float odb = (plug->gr_blk_out > 1e-5f) ? (20.0f * std::log10(plug->gr_blk_out)) : -60.0f;
            plug->gr_widget.push_point(idb, odb, is_byp ? 0.0f : plug->gr_blk_max);
            plug->gr_accum_smp = 0;
            plug->gr_blk_in = plug->gr_blk_out = plug->gr_blk_max = 0.0f;
        }
    }

    plug->dsp.publish_telemetry(plug->telemetry, in_pk, out_pk);
    return CLAP_PROCESS_CONTINUE;
}

const void *oc_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_oc_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_oc_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_oc_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_oc_latency;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_oc_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_oc_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_oc_fd;
    return nullptr;
}
void oc_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_ode_comp_plugin(const clap_host_t *host) {
    auto *plug = new AethelOdeCompPlug();
    plug->shell_params.hq_2x.store(true, std::memory_order_relaxed); // Default 2x Polyphase HQ (0 latency, crisp air band & soft ceiling)
    plug->host = host;
    plug->plugin.desc = &s_aethel_ode_comp_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = oc_init;
    plug->plugin.destroy = oc_destroy;
    plug->plugin.activate = oc_activate;
    plug->plugin.deactivate = oc_deactivate;
    plug->plugin.start_processing = oc_start_processing;
    plug->plugin.stop_processing = oc_stop_processing;
    plug->plugin.reset = oc_reset;
    plug->plugin.process = oc_process;
    plug->plugin.get_extension = oc_get_extension;
    plug->plugin.on_main_thread = oc_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_ode_comp_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_ode_comp_desc.id) ? create_ode_comp_plugin(host) : nullptr;
}
static const clap_plugin_factory_t s_oc_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};
#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_oc_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_ode_comp_init(const char *) { return true; }
void aethel_ode_comp_deinit(void) {}
const void *aethel_ode_comp_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_oc_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_oc_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_oc_factory_as_vst3;
#endif
    return nullptr;
}
