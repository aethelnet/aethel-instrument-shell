#include "aethel_prep_entry.h"
#include "aethel_prep_dsp.hpp"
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
#include <vector>

using namespace aethel_prep;
using namespace aethel_ui;
using namespace aethel_ui::widgets;

namespace {

static const char *s_pr_features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_MIXING,
    CLAP_PLUGIN_FEATURE_MASTERING,
    CLAP_PLUGIN_FEATURE_EQUALIZER,
    CLAP_PLUGIN_FEATURE_COMPRESSOR,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_prep_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.prep",
    "Aethel PREP",
    "Aethel Audio",
    "https://odyssey.aethelburg.network",
    "https://github.com/aethelnet/aethel-instrument-shell",
    "https://aethelnet.gumroad.com/",
    "1.0.0",
    "Surgical Track-Prep & Repair Console — Sub Mono-Maker, Dynamic Mud & Harshness Repair, Analog Tilt, ODE Leveler & Safety Clipper.",
    s_pr_features
};

struct AethelPrepPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};

    std::atomic<float> p_sub{kParamRanges[pid_SUB_HZ].def_v};
    std::atomic<float> p_mud{kParamRanges[pid_MUD].def_v};
    std::atomic<float> p_harsh{kParamRanges[pid_HARSH].def_v};
    std::atomic<float> p_tilt{kParamRanges[pid_TILT].def_v};
    std::atomic<float> p_control{kParamRanges[pid_CONTROL].def_v};
    std::atomic<float> p_clip{kParamRanges[pid_CLIP].def_v};
    std::atomic<int32_t> p_profile{static_cast<int32_t>(kParamRanges[pid_PROFILE].def_v)};
    std::atomic<bool> state_dirty{false};

    float mod[6]{};
    float sm_sub{32.0f}, sm_mud{0.22f}, sm_harsh{0.20f};
    float sm_tilt{0.10f}, sm_control{0.28f}, sm_clip{0.18f};
    float sm_coeff{0.0014f};

    AethelPrepDsp dsp;
    PrepTelemetry telemetry;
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
        sm_sub     = p_sub.load(std::memory_order_relaxed);
        sm_mud     = p_mud.load(std::memory_order_relaxed);
        sm_harsh   = p_harsh.load(std::memory_order_relaxed);
        sm_tilt    = p_tilt.load(std::memory_order_relaxed);
        sm_control = p_control.load(std::memory_order_relaxed);
        sm_clip    = p_clip.load(std::memory_order_relaxed);
    }

    double get_param_val(uint32_t id) const noexcept {
        switch (id) {
            case pid_SUB_HZ:  return p_sub.load(std::memory_order_relaxed);
            case pid_MUD:     return p_mud.load(std::memory_order_relaxed);
            case pid_HARSH:   return p_harsh.load(std::memory_order_relaxed);
            case pid_TILT:    return p_tilt.load(std::memory_order_relaxed);
            case pid_CONTROL: return p_control.load(std::memory_order_relaxed);
            case pid_CLIP:    return p_clip.load(std::memory_order_relaxed);
            case pid_PROFILE: return static_cast<double>(p_profile.load(std::memory_order_relaxed));
            default: return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float v = clamp_param(id, val);
        switch (id) {
            case pid_SUB_HZ:  p_sub.store(v, std::memory_order_relaxed); break;
            case pid_MUD:     p_mud.store(v, std::memory_order_relaxed); break;
            case pid_HARSH:   p_harsh.store(v, std::memory_order_relaxed); break;
            case pid_TILT:    p_tilt.store(v, std::memory_order_relaxed); break;
            case pid_CONTROL: p_control.store(v, std::memory_order_relaxed); break;
            case pid_CLIP:    p_clip.store(v, std::memory_order_relaxed); break;
            case pid_PROFILE: p_profile.store(static_cast<int32_t>(std::round(v)), std::memory_order_relaxed); break;
            default: break;
        }
    }
};

// ============================================================================
// CLAP Parameters
// ============================================================================

uint32_t pr_param_count(const clap_plugin_t *) { return kParamCount; }

bool pr_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = idx;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;
    switch (idx) {
        case pid_SUB_HZ:
            std::strncpy(info->name, "Sub Clean & Mono", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Repair", CLAP_PATH_SIZE - 1);
            break;
        case pid_MUD:
            std::strncpy(info->name, "Mud Repair", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Repair", CLAP_PATH_SIZE - 1);
            break;
        case pid_HARSH:
            std::strncpy(info->name, "Harshness Tame", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Repair", CLAP_PATH_SIZE - 1);
            break;
        case pid_TILT:
            std::strncpy(info->name, "Tilt / Air", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Tone", CLAP_PATH_SIZE - 1);
            break;
        case pid_CONTROL:
            std::strncpy(info->name, "ODE Leveler", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Dynamics", CLAP_PATH_SIZE - 1);
            break;
        case pid_CLIP:
            std::strncpy(info->name, "Safety Clip", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Dynamics", CLAP_PATH_SIZE - 1);
            break;
        case pid_PROFILE:
            std::strncpy(info->name, "Track Profile", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Prep", CLAP_PATH_SIZE - 1);
            info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM;
            break;
    }
    return true;
}

bool pr_param_get_value(const clap_plugin_t *plugin, clap_id param_id, double *value) {
    if (!plugin || !value || param_id >= kParamCount) return false;
    *value = static_cast<AethelPrepPlug *>(plugin->plugin_data)->get_param_val(param_id);
    return true;
}

bool pr_param_value_to_text(const clap_plugin_t *, clap_id param_id, double value, char *buf, uint32_t sz) {
    if (!buf || sz == 0 || param_id >= kParamCount) return false;
    const float v = clamp_param(param_id, value);
    switch (param_id) {
        case pid_SUB_HZ:
            if (v <= 22.0f) std::snprintf(buf, sz, "OFF");
            else std::snprintf(buf, sz, "%.0f HZ", v);
            break;
        case pid_MUD:     std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_HARSH:   std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_TILT:    std::snprintf(buf, sz, "%+.0f %%", v * 100.0f); break;
        case pid_CONTROL: std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_CLIP:    std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_PROFILE: std::snprintf(buf, sz, "%s", kProfileLabels[std::clamp(static_cast<int>(std::round(v)), 0, 3)]); break;
    }
    return true;
}

bool pr_param_text_to_value(const clap_plugin_t *, clap_id param_id, const char *display, double *value) {
    if (!display || !value || param_id >= kParamCount) return false;
    char *endptr = nullptr;
    const double raw = std::strtod(display, &endptr);
    if (endptr == display || !std::isfinite(raw)) return false;
    if (param_id == pid_SUB_HZ || param_id == pid_PROFILE) {
        *value = clamp_param(param_id, raw);
    } else if (param_id == pid_TILT) {
        *value = clamp_param(param_id, (std::abs(raw) > 1.0) ? (raw * 0.01) : raw);
    } else {
        *value = clamp_param(param_id, (raw > 1.0) ? (raw * 0.01) : raw);
    }
    return true;
}

static void pr_drain_ui_events(AethelPrepPlug *plug, const clap_output_events_t *out) noexcept {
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

static void pr_process_event(AethelPrepPlug *plug, const clap_event_header_t *hdr) noexcept {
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

void pr_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    if (!plugin) return;
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    pr_drain_ui_events(plug, out);
    if (in) {
        const uint32_t sz = in->size(in);
        for (uint32_t i = 0; i < sz; ++i) pr_process_event(plug, in->get(in, i));
    }
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel) || !plug->active) {
        plug->snap_smoothed();
    }
}

static const clap_plugin_params_t s_pr_params = {
    pr_param_count, pr_param_get_info, pr_param_get_value,
    pr_param_value_to_text, pr_param_text_to_value, pr_flush
};

// ============================================================================
// Audio Ports, State-v2 & Latency
// ============================================================================

uint32_t pr_audio_ports_count(const clap_plugin_t *, bool) { return 1; }
bool pr_audio_ports_get(const clap_plugin_t *, uint32_t index, bool is_input, clap_audio_port_info_t *info) {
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
static const clap_plugin_audio_ports_t s_pr_audio_ports = {pr_audio_ports_count, pr_audio_ports_get};

#pragma pack(push, 1)
struct PrepState {
    uint32_t magic;   // 'APRP'
    uint32_t version; // 2
    float sub_hz, mud, harsh, tilt, control, clip;
    int32_t profile;
    int32_t routing;
    uint8_t hq_2x;
    uint8_t bypass;
    uint8_t reserved[2];
};
#pragma pack(pop)

bool pr_state_save(const clap_plugin_t *plugin, const clap_ostream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    PrepState st{};
    st.magic   = 0x41505250u; // 'APRP'
    st.version = 2;
    st.sub_hz  = plug->p_sub.load(std::memory_order_acquire);
    st.mud     = plug->p_mud.load(std::memory_order_acquire);
    st.harsh   = plug->p_harsh.load(std::memory_order_acquire);
    st.tilt    = plug->p_tilt.load(std::memory_order_acquire);
    st.control = plug->p_control.load(std::memory_order_acquire);
    st.clip    = plug->p_clip.load(std::memory_order_acquire);
    st.profile = plug->p_profile.load(std::memory_order_acquire);
    st.routing = plug->shell_params.routing.load(std::memory_order_acquire);
    st.hq_2x   = plug->shell_params.hq_2x.load(std::memory_order_acquire) ? 1u : 0u;
    st.bypass  = plug->shell_params.bypass.load(std::memory_order_acquire) ? 1u : 0u;
    const char *ptr = reinterpret_cast<const char *>(&st);
    int64_t rem = static_cast<int64_t>(sizeof(st));
    while (rem > 0) {
        const int64_t w = stream->write(stream, ptr, rem);
        if (w <= 0) return false;
        ptr += w; rem -= w;
    }
    return true;
}

bool pr_state_load(const clap_plugin_t *plugin, const clap_istream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    PrepState st{};
    char *ptr = reinterpret_cast<char *>(&st);
    int64_t rem = static_cast<int64_t>(sizeof(st));
    while (rem > 0) {
        const int64_t r = stream->read(stream, ptr, rem);
        if (r <= 0) return false;
        ptr += r; rem -= r;
    }
    if (st.magic != 0x41505250u || st.version != 2) return false;
    plug->store_param_val(pid_SUB_HZ,  st.sub_hz);
    plug->store_param_val(pid_MUD,     st.mud);
    plug->store_param_val(pid_HARSH,   st.harsh);
    plug->store_param_val(pid_TILT,    st.tilt);
    plug->store_param_val(pid_CONTROL, st.control);
    plug->store_param_val(pid_CLIP,    st.clip);
    plug->store_param_val(pid_PROFILE, st.profile);
    plug->shell_params.routing.store(std::clamp(st.routing, 0, 2), std::memory_order_relaxed);
    plug->shell_params.hq_2x.store(st.hq_2x != 0u, std::memory_order_relaxed);
    plug->shell_params.bypass.store(st.bypass != 0u, std::memory_order_relaxed);
    plug->state_dirty.store(true, std::memory_order_release);
    return true;
}
static const clap_plugin_state_t s_pr_state = {pr_state_save, pr_state_load};

uint32_t pr_latency_get(const clap_plugin_t *) { return 0; }
static const clap_plugin_latency_t s_pr_latency = {pr_latency_get};

// ============================================================================
// Baukasten v2 Scientific CAD UI — Live FFT + Dynamic Repair Curve + GR Trace
// ============================================================================

static std::unique_ptr<AethelCadUi> create_prep_ui(AethelPrepPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "PREP";
    spec.catalog_id = "P05";
    spec.subtitle = "SURGICAL TRACK REPAIR CONSOLE  /  SUB MONO + DYNAMIC EQ + ODE + CLIP";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);
    spec.accent2 = Color::hex(0x8FA8B8);
    spec.default_light = true; // Clinical Swiss Braun Laboratory faceplate (1-click DK switch!)

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_PROFILE;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kProfileLabels[i];

    // Opinionated console: strictly driven by the 4 Track Profiles + 6 calibrated sliders (no fiddly XY/node dragging!)
    spec.xy_pad.enabled = false;

    spec.presets = {
        {"DRUM BUS PUNCH", { 34.0, 0.28, 0.22,  0.15, 0.34, 0.32, 0.0}},
        {"BASS MONO LOCK", { 30.0, 0.35, 0.15, -0.10, 0.42, 0.24, 1.0}},
        {"SYNTH DE-HARSH", { 85.0, 0.32, 0.52,  0.08, 0.22, 0.14, 2.0}},
        {"VOCAL CLARITY",  { 95.0, 0.40, 0.46,  0.28, 0.38, 0.18, 2.0}},
        {"MASTER POLISH",  { 26.0, 0.18, 0.20,  0.12, 0.24, 0.22, 3.0}},
        {"INIT CLEAN",     { 20.0, 0.00, 0.00,  0.00, 0.00, 0.00, 3.0}}
    };

    spec.sliders = {
        {pid_SUB_HZ,  "SUB CLEAN",    20.0, 200.0, 32.0, false, "SUB CLEAN  /  2ND-ORDER HPF + SIDE BASS MONO-MAKER BELOW 2.2X FC"},
        {pid_MUD,     "MUD REPAIR",    0.0,   1.0, 0.22, false, "MUD REPAIR  /  DYNAMIC + STATIC BOXINESS SCOOP (220-320 HZ)"},
        {pid_HARSH,   "HARSH TAME",    0.0,   1.0, 0.20, false, "HARSH TAME  /  DYNAMIC EAR-FATIGUE & SIBILANCE TAMER (2.8-4.6 KHZ)"},
        {pid_TILT,    "TILT / AIR",   -1.0,   1.0, 0.10, true,  "TILT / AIR  /  ANALOG SEESAW TONE BALANCE + SILKY 11KHZ AIR LIFT"},
        {pid_CONTROL, "ODE CONTROL",   0.0,   1.0, 0.28, false, "ODE LEVELER  /  1-KNOB AUTO-GAIN CONTINUOUS-TIME DYNAMICS GLUE"},
        {pid_CLIP,    "SAFE CLIP",     0.0,   1.0, 0.18, false, "SAFE CLIP  /  LOUDNESS-MATCHED C2 SOFT-CLIPPER SHAVES ROGUE PEAKS"}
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
        pr_param_value_to_text(nullptr, id, val, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.in_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_peak.load(std::memory_order_relaxed)};
    };
    cb.shell_params = &plug->shell_params;

    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float) {
        const float sub_hz  = plug->p_sub.load(std::memory_order_relaxed);
        const float mud_amt = plug->p_mud.load(std::memory_order_relaxed);
        const float hrs_amt = plug->p_harsh.load(std::memory_order_relaxed);
        const float tilt    = plug->p_tilt.load(std::memory_order_relaxed);
        const int32_t prof  = std::clamp(plug->p_profile.load(std::memory_order_relaxed), 0, 3);
        const auto &pt      = kProfileTunings[prof];

        const float live_mud_db = plug->telemetry.mud_cut_db.load(std::memory_order_relaxed);
        const float live_hrs_db = plug->telemetry.harsh_cut_db.load(std::memory_order_relaxed);
        const float ode_gr      = plug->telemetry.ode_gr_db.load(std::memory_order_relaxed);
        const float clip_gr     = plug->telemetry.clip_gr_db.load(std::memory_order_relaxed);

        // When audio is idle, preview the static baseline curve cleanly
        const float disp_mud_db = (std::abs(live_mud_db) > 0.05f) ? live_mud_db : -(mud_amt * 5.2f);
        const float disp_hrs_db = (std::abs(live_hrs_db) > 0.05f) ? live_hrs_db : -(hrs_amt * 2.4f);

        char hdr[112]{};
        std::snprintf(hdr, sizeof(hdr), "REPAIR CHAIN  //  %s   (MUD %.0FHZ  ·  HRS %.1FKHZ)",
                      kProfileLabels[prof], pt.mud_hz, pt.harsh_hz * 0.001f);
        c.draw_text(s.x + 12.0f, s.y + 7.5f, hdr, 6.6f, p.text_sec, CadCanvas::Align::Left, 1.0f);

        // Dual Fluid Scientific Viewport:
        //   Left  (~62%): Live Tilted FFT Spectrum + Real-Time Dynamic Repair EQ Curve + 4 Calibration Nodes
        //   Right (~38%): Pro-C / Kotelnikov Scrolling Gain Reduction & Dynamics Trace
        const float vy = s.y + 22.0f;
        const float vh = std::max(76.0f, s.h - 56.0f);
        const float gap = 26.0f;
        const float avail = s.w - 40.0f - gap;
        const float w_fft = std::floor(avail * 0.62f);
        const float w_gr  = avail - w_fft;

        const Rect r_fft{s.x + 28.0f, vy, w_fft, vh};
        const Rect r_gr {r_fft.right() + gap, vy, w_gr, vh};

        // 1. Live 1024-pt Tilted FFT Spectrum Background (pure analytical readout — non-interactive)
        plug->fft_widget.update_and_draw(c, r_fft, p, static_cast<float>(plug->sample_rate), true, true, 3.0f, 0.45f);

        // Clean top telemetry header strip inside FFT frame (matches GR Trace header bar)
        const float fh_h = 15.0f;
        const float f_top = r_fft.y + fh_h;
        c.fill_rect(r_fft.x + 1.0f, r_fft.y + 1.0f, r_fft.w - 2.0f, fh_h - 1.0f, p.bg.with_alpha(225));
        c.draw_hline(r_fft.x + 1.0f, r_fft.right() - 1.0f, f_top - 1.0f, p.border);
        c.draw_text(r_fft.x + 6.0f, r_fft.y + 4.5f, "TRANSFER RESPONSE", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);
        char eq_summary[72]{};
        std::snprintf(eq_summary, sizeof(eq_summary), "HPF:%.0F  MUD:%.1F  HRS:%.1F  TILT:%+.0F%%",
                      sub_hz, disp_mud_db, disp_hrs_db, tilt * 100.0f);
        c.draw_text(r_fft.right() - 6.0f, r_fft.y + 4.5f, eq_summary, 5.1f, p.text_sec, CadCanvas::Align::Right, 0.95f);

        // 0 dB EQ reference line inside plot body
        const Rect eq_body{r_fft.x, f_top, r_fft.w, std::max(24.0f, r_fft.bottom() - f_top)};
        const float eq_y0 = InteractiveNodePlot::db_to_y(eq_body, 0.0f, 15.0f);
        c.draw_hline(r_fft.x + 1.0f, r_fft.right() - 1.0f, eq_y0, p.border_hi.with_alpha(150));

        // Subtle calibrated reference hairlines (pure measurement guides — zero draggable handle squares!)
        auto draw_ref_marker = [&](float hz, const char *tag, bool active, bool accent_col) {
            if (!active) return;
            const float mx = InteractiveNodePlot::hz_to_x(eq_body, hz);
            const Color mc = accent_col ? p.accent.with_alpha(120) : p.border_hi.with_alpha(130);
            c.draw_dashed_vline(mx, f_top + 1.0f, r_fft.bottom() - 1.0f, 2.0f, 3.0f, mc);
            c.draw_text(mx + 3.0f, r_fft.bottom() - 10.0f, tag, 4.9f, accent_col ? p.accent : p.text_dim, CadCanvas::Align::Left, 0.9f);
        };
        draw_ref_marker(std::max(24.0f, sub_hz), "SUB", sub_hz > 22.0f, false);
        draw_ref_marker(pt.mud_hz,               "MUD", mud_amt > 0.01f, true);
        draw_ref_marker(pt.harsh_hz,             "HRS", hrs_amt > 0.01f, true);

        // Real-Time Analytical Dynamic Repair EQ Transfer Curve + Shaded Cut/Boost Area
        constexpr int kEqPts = 140;
        float px0 = 0.0f, py0 = 0.0f;
        for (int i = 0; i <= kEqPts; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(kEqPts);
            const float hz = 20.0f * std::pow(1000.0f, u);
            const float db = eval_prep_eq_db(hz, sub_hz, disp_mud_db, disp_hrs_db, tilt, prof);
            const float px = eq_body.x + 1.0f + u * (eq_body.w - 2.0f);
            const float py = InteractiveNodePlot::db_to_y(eq_body, db, 15.0f);
            if ((i % 2) == 0 && std::abs(py - eq_y0) > 1.0f) {
                c.draw_vline(px, std::min(eq_y0, py), std::max(eq_y0, py),
                             (db < 0.0f) ? p.accent.with_alpha(38) : p.accent2.with_alpha(38));
            }
            if (i > 0) {
                c.draw_line_aa(px0, py0, px, py, 0.95f, p.accent);
            }
            px0 = px; py0 = py;
        }

        // 2. Pro-C / Kotelnikov Scrolling Gain Reduction & Level Trace
        plug->gr_widget.draw(c, r_gr, p, 18.0f);

        // 3. Bottom Surgical Telemetry Strip
        const float strip_y = s.bottom() - 22.0f;
        c.draw_hline(s.x, s.right(), strip_y, p.border);
        char left_tel[96]{}, right_tel[96]{};
        std::snprintf(left_tel, sizeof(left_tel), "MONO<%.0FHZ   MUD:%+.1FDB   HARSH:%+.1FDB",
                      (sub_hz > 22.0f) ? std::min(220.0f, sub_hz * 2.2f) : 0.0f, disp_mud_db, disp_hrs_db);
        c.draw_text(s.x + 12.0f, strip_y + 7.0f, left_tel, 6.2f, p.text_sec, CadCanvas::Align::Left, 0.95f);

        std::snprintf(right_tel, sizeof(right_tel), "ODE GR:-%.1FDB   CLIP:-%.1FDB   CEIL:-0.3DBFS", ode_gr, clip_gr);
        c.draw_text(s.right() - 12.0f, strip_y + 7.0f, right_tel, 6.2f,
                    (ode_gr + clip_gr > 4.0f) ? p.accent : p.text_dim, CadCanvas::Align::Right, 0.95f);
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

bool pr_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
bool pr_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool pr_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_prep_ui(plug));
    return plug->gui != nullptr;
}
void pr_gui_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    static_cast<AethelPrepPlug *>(plugin->plugin_data)->gui.reset();
}
bool pr_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool pr_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    if (plug->gui) return plug->gui->get_size(w, h);
    if (w) *w = AethelCadUi::kLogicalWidth;
    if (h) *h = AethelCadUi::kLogicalHeight;
    return true;
}
bool pr_gui_can_resize(const clap_plugin_t *) { return true; }
bool pr_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = AethelCadUi::kLogicalHeight;
    return true;
}
bool pr_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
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
bool pr_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool pr_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_parent(window);
}
bool pr_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void pr_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool pr_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->show();
}
bool pr_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_pr_gui = {
    pr_gui_is_api_supported, pr_gui_get_preferred_api, pr_gui_create, pr_gui_destroy,
    pr_gui_set_scale, pr_gui_get_size, pr_gui_can_resize, pr_gui_get_resize_hints,
    pr_gui_adjust_size, pr_gui_set_size, pr_gui_set_parent, pr_gui_set_transient,
    pr_gui_suggest_title, pr_gui_show, pr_gui_hide
};

void pr_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_pr_timer = {pr_on_timer};

void pr_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_pr_fd = {pr_on_posix_fd};

// ============================================================================
// Lifecycle & Audio Processing
// ============================================================================

bool pr_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}
void pr_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}
bool pr_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    plug->sample_rate = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    plug->shell.set_base_sample_rate(plug->sample_rate);
    const bool want_2x = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    plug->shell.sync_oversampling_rate(want_2x, [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    if (!want_2x) plug->dsp.set_sample_rate(plug->sample_rate);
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
void pr_deactivate(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data)) plug->active = false;
}
bool pr_start_processing(const clap_plugin_t *) { return true; }
void pr_stop_processing(const clap_plugin_t *) {}
void pr_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->shell.reset();
    plug->fft_widget.reset();
    plug->gr_widget.reset();
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->snap_smoothed();
}

clap_process_status pr_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelPrepPlug *>(plugin->plugin_data);

    pr_drain_ui_events(plug, process->out_events);
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) plug->snap_smoothed();

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;
    if (nframes == 0) {
        for (uint32_t i = 0; i < nev; ++i) pr_process_event(plug, process->in_events->get(process->in_events, i));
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

    for (uint32_t e = 0; e < nev; ++e) pr_process_event(plug, process->in_events->get(process->in_events, e));

    plug->shell.sync_oversampling_rate(
        plug->shell_params.hq_2x.load(std::memory_order_relaxed),
        [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    const auto routing = static_cast<aethel_dsp::RoutingMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const bool is_byp   = plug->shell_params.bypass.load(std::memory_order_relaxed);
    const bool is_delta = plug->shell_params.delta.load(std::memory_order_relaxed);

    const float t_sub     = std::clamp(plug->p_sub.load(std::memory_order_relaxed) + plug->mod[0] * 180.0f, 20.0f, 200.0f);
    const float t_mud     = std::clamp(plug->p_mud.load(std::memory_order_relaxed) + plug->mod[1], 0.0f, 1.0f);
    const float t_harsh   = std::clamp(plug->p_harsh.load(std::memory_order_relaxed) + plug->mod[2], 0.0f, 1.0f);
    const float t_tilt    = std::clamp(plug->p_tilt.load(std::memory_order_relaxed) + plug->mod[3], -1.0f, 1.0f);
    const float t_control = std::clamp(plug->p_control.load(std::memory_order_relaxed) + plug->mod[4], 0.0f, 1.0f);
    const float t_clip    = std::clamp(plug->p_clip.load(std::memory_order_relaxed) + plug->mod[5], 0.0f, 1.0f);
    const int32_t prof    = plug->p_profile.load(std::memory_order_relaxed);

    const float c = plug->sm_coeff;
    const int gr_hop = std::max(256, static_cast<int>(plug->sample_rate * 0.025)); // 40 Hz scrolling GR points
    float in_pk = 0.0f, out_pk = 0.0f;

    for (uint32_t i = 0; i < nframes; ++i) {
        plug->sm_sub     += c * (t_sub     - plug->sm_sub);
        plug->sm_mud     += c * (t_mud     - plug->sm_mud);
        plug->sm_harsh   += c * (t_harsh   - plug->sm_harsh);
        plug->sm_tilt    += c * (t_tilt    - plug->sm_tilt);
        plug->sm_control += c * (t_control - plug->sm_control);
        plug->sm_clip    += c * (t_clip    - plug->sm_clip);

        const float il = in_l[i], ir = in_r[i];
        const float ip = std::max(std::abs(il), std::abs(ir));
        in_pk = std::max(in_pk, ip);

        float ol = 0.0f, or_ = 0.0f;
        plug->shell.process_frame(
            il, ir, routing, is_byp, is_delta,
            [&](float xl, float xr, float &yl, float &yr) noexcept {
                plug->dsp.process_sample(xl, xr,
                                         plug->sm_sub, plug->sm_mud, plug->sm_harsh,
                                         plug->sm_tilt, plug->sm_control, plug->sm_clip,
                                         prof, yl, yr);
            }, ol, or_);

        const float op = std::max(std::abs(ol), std::abs(or_));
        out_pk = std::max(out_pk, op);
        out_l[i] = ol;
        if (out_ch > 1 && out_r != out_l) out_r[i] = or_;

        plug->fft_widget.push_stereo(ol, or_);
        plug->gr_blk_in  = std::max(plug->gr_blk_in, ip);
        plug->gr_blk_out = std::max(plug->gr_blk_out, op);
        plug->gr_blk_max = std::max(plug->gr_blk_max, plug->dsp.last_ode_gr_db() + plug->dsp.last_clip_gr_db());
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

const void *pr_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_pr_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_pr_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_pr_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_pr_latency;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_pr_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_pr_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_pr_fd;
    return nullptr;
}
void pr_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_prep_plugin(const clap_host_t *host) {
    auto *plug = new AethelPrepPlug();
    plug->shell_params.hq_2x.store(true, std::memory_order_relaxed); // Default 2x Polyphase HQ (0 latency, anti-aliased clip & SVF)
    plug->host = host;
    plug->plugin.desc = &s_aethel_prep_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = pr_init;
    plug->plugin.destroy = pr_destroy;
    plug->plugin.activate = pr_activate;
    plug->plugin.deactivate = pr_deactivate;
    plug->plugin.start_processing = pr_start_processing;
    plug->plugin.stop_processing = pr_stop_processing;
    plug->plugin.reset = pr_reset;
    plug->plugin.process = pr_process;
    plug->plugin.get_extension = pr_get_extension;
    plug->plugin.on_main_thread = pr_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_prep_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_prep_desc.id) ? create_prep_plugin(host) : nullptr;
}
static const clap_plugin_factory_t s_pr_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};
#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_pr_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_prep_init(const char *) { return true; }
void aethel_prep_deinit(void) {}
const void *aethel_prep_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_pr_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_pr_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_pr_factory_as_vst3;
#endif
    return nullptr;
}
