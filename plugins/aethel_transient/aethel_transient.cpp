#include "aethel_transient_entry.h"
#include "aethel_transient_dsp.hpp"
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

using namespace aethel_transient;
using namespace aethel_ui;
using namespace aethel_ui::widgets;

namespace {

static const char *s_tr_features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_TRANSIENT_SHAPER,
    CLAP_PLUGIN_FEATURE_MIXING,
    CLAP_PLUGIN_FEATURE_MASTERING,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_transient_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.transient",
    "Aethel TRANSIENT",
    "Aethel Audio",
    "https://odyssey.aethelburg.network",
    "https://github.com/aethelnet/aethel-instrument-shell",
    "https://aethelnet.gumroad.com/",
    "1.0.0",
    "Zero-Latency Dual-Slope Differential Transient Shaper — Phase-Exact Sub-Anchor, Spectral Focus Detector & C2 Safe Clipper.",
    s_tr_features
};

struct AethelTransientPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};

    std::atomic<float> p_attack{static_cast<float>(kParamRanges[pid_ATTACK].def_v)};
    std::atomic<float> p_sustain{static_cast<float>(kParamRanges[pid_SUSTAIN].def_v)};
    std::atomic<float> p_speed{static_cast<float>(kParamRanges[pid_SPEED].def_v)};
    std::atomic<float> p_focus{static_cast<float>(kParamRanges[pid_FOCUS_HZ].def_v)};
    std::atomic<float> p_sub_anchor{static_cast<float>(kParamRanges[pid_SUB_ANCHOR].def_v)};
    std::atomic<float> p_clip{static_cast<float>(kParamRanges[pid_CLIP].def_v)};
    std::atomic<int32_t> p_mode{static_cast<int32_t>(kParamRanges[pid_MODE].def_v)};
    std::atomic<bool> state_dirty{false};

    float mod[6]{};
    float sm_attack{0.22f}, sm_sustain{-0.12f}, sm_speed{0.40f};
    float sm_focus{1400.0f}, sm_sub_anchor{0.45f}, sm_clip{0.24f};
    float sm_coeff{0.0014f};

    AethelTransientDsp dsp;
    TransientTelemetry telemetry;

    // Scrolling oscilloscope history accumulator (~50 Hz)
    int hist_accum{0};
    float blk_in{0.0f}, blk_out{0.0f};
    float blk_att_max{0.0f}, blk_sus_ext{0.0f};

    aethel_dsp::ShellParams shell_params;
    aethel_dsp::StereoDspShell shell;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    void update_smooth_coeff() noexcept {
        const float sr = static_cast<float>(sample_rate > 1.0 ? sample_rate : 48000.0);
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * sr));
    }

    void snap_smoothed() noexcept {
        sm_attack     = p_attack.load(std::memory_order_relaxed);
        sm_sustain    = p_sustain.load(std::memory_order_relaxed);
        sm_speed      = p_speed.load(std::memory_order_relaxed);
        sm_focus      = p_focus.load(std::memory_order_relaxed);
        sm_sub_anchor = p_sub_anchor.load(std::memory_order_relaxed);
        sm_clip       = p_clip.load(std::memory_order_relaxed);
    }

    double get_param_val(uint32_t id) const noexcept {
        switch (id) {
            case pid_ATTACK:     return p_attack.load(std::memory_order_relaxed);
            case pid_SUSTAIN:    return p_sustain.load(std::memory_order_relaxed);
            case pid_SPEED:      return p_speed.load(std::memory_order_relaxed);
            case pid_FOCUS_HZ:   return p_focus.load(std::memory_order_relaxed);
            case pid_SUB_ANCHOR: return p_sub_anchor.load(std::memory_order_relaxed);
            case pid_CLIP:       return p_clip.load(std::memory_order_relaxed);
            case pid_MODE:       return static_cast<double>(p_mode.load(std::memory_order_relaxed));
            default: return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float v = clamp_param(id, val);
        switch (id) {
            case pid_ATTACK:     p_attack.store(v, std::memory_order_relaxed); break;
            case pid_SUSTAIN:    p_sustain.store(v, std::memory_order_relaxed); break;
            case pid_SPEED:      p_speed.store(v, std::memory_order_relaxed); break;
            case pid_FOCUS_HZ:   p_focus.store(v, std::memory_order_relaxed); break;
            case pid_SUB_ANCHOR: p_sub_anchor.store(v, std::memory_order_relaxed); break;
            case pid_CLIP:       p_clip.store(v, std::memory_order_relaxed); break;
            case pid_MODE:       p_mode.store(static_cast<int32_t>(std::round(v)), std::memory_order_relaxed); break;
            default: break;
        }
    }
};

// ============================================================================
// CLAP Parameters
// ============================================================================

uint32_t tr_param_count(const clap_plugin_t *) { return kParamCount; }

bool tr_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = idx;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE | CLAP_PARAM_IS_MODULATABLE;
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;
    switch (idx) {
        case pid_ATTACK:
            std::strncpy(info->name, "Attack Punch", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Shaper", CLAP_PATH_SIZE - 1);
            break;
        case pid_SUSTAIN:
            std::strncpy(info->name, "Sustain Tail", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Shaper", CLAP_PATH_SIZE - 1);
            break;
        case pid_SPEED:
            std::strncpy(info->name, "Envelope Speed", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Detector", CLAP_PATH_SIZE - 1);
            break;
        case pid_FOCUS_HZ:
            std::strncpy(info->name, "Detector Focus", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Detector", CLAP_PATH_SIZE - 1);
            break;
        case pid_SUB_ANCHOR:
            std::strncpy(info->name, "Sub Anchor", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Crossover", CLAP_PATH_SIZE - 1);
            break;
        case pid_CLIP:
            std::strncpy(info->name, "Safe Clip", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Output", CLAP_PATH_SIZE - 1);
            break;
        case pid_MODE:
            info->flags |= CLAP_PARAM_IS_STEPPED;
            std::strncpy(info->name, "Envelope Mode", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Shaper", CLAP_PATH_SIZE - 1);
            break;
        default: return false;
    }
    return true;
}

bool tr_param_get_value(const clap_plugin_t *plugin, clap_id id, double *out_val) {
    if (!plugin || !out_val || id >= kParamCount) return false;
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    *out_val = plug->get_param_val(id);
    return true;
}

bool tr_param_value_to_text(const clap_plugin_t *, clap_id id, double v, char *buf, uint32_t sz) {
    if (!buf || sz == 0) return false;
    switch (id) {
        case pid_ATTACK: {
            const int pct = static_cast<int>(std::lround(v * 100.0));
            std::snprintf(buf, sz, "%+d %%", pct);
            return true;
        }
        case pid_SUSTAIN: {
            const int pct = static_cast<int>(std::lround(v * 100.0));
            std::snprintf(buf, sz, "%+d %%", pct);
            return true;
        }
        case pid_SPEED:
            std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            return true;
        case pid_FOCUS_HZ:
            if (v >= 1000.0) std::snprintf(buf, sz, "%.2f KHZ", v * 0.001);
            else std::snprintf(buf, sz, "%d HZ", static_cast<int>(std::lround(v)));
            return true;
        case pid_SUB_ANCHOR:
            std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            return true;
        case pid_CLIP:
            if (v < 0.005) std::snprintf(buf, sz, "OFF");
            else std::snprintf(buf, sz, "%d %%", static_cast<int>(std::lround(v * 100.0)));
            return true;
        case pid_MODE: {
            const int idx = std::clamp(static_cast<int>(std::lround(v)), 0, 3);
            std::snprintf(buf, sz, "%s", kModeLabels[idx]);
            return true;
        }
        default: return false;
    }
}

bool tr_param_text_to_value(const clap_plugin_t *, clap_id id, const char *txt, double *out_val) {
    if (!txt || !out_val || id >= kParamCount) return false;
    char *end = nullptr;
    double v = std::strtod(txt, &end);
    if (end == txt) return false;
    if (id == pid_FOCUS_HZ) {
        if (std::strstr(txt, "k") || std::strstr(txt, "K")) v *= 1000.0;
    } else if (id != pid_MODE && std::abs(v) > 1.01) {
        v *= 0.01;
    }
    *out_val = clamp_param(id, v);
    return true;
}

void tr_process_event(AethelTransientPlug *plug, const clap_event_header_t *hdr) {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
    if (hdr->type == CLAP_EVENT_PARAM_VALUE) {
        const auto *ev = reinterpret_cast<const clap_event_param_value_t *>(hdr);
        plug->store_param_val(ev->param_id, ev->value);
    } else if (hdr->type == CLAP_EVENT_PARAM_MOD) {
        const auto *ev = reinterpret_cast<const clap_event_param_mod_t *>(hdr);
        if (ev->param_id < 6) plug->mod[ev->param_id] = static_cast<float>(ev->amount);
    }
}

void tr_drain_ui_events(AethelTransientPlug *plug, const clap_output_events_t *out) {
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

void tr_param_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    if (!plug) return;
    tr_drain_ui_events(plug, out);
    if (in) {
        const uint32_t n = in->size(in);
        for (uint32_t i = 0; i < n; ++i) tr_process_event(plug, in->get(in, i));
    }
}

static const clap_plugin_params_t s_tr_params = {
    tr_param_count, tr_param_get_info, tr_param_get_value,
    tr_param_value_to_text, tr_param_text_to_value, tr_param_flush
};

// ============================================================================
// CLAP Audio Ports & Binary State
// ============================================================================

uint32_t tr_audio_ports_count(const clap_plugin_t *, bool) { return 1; }
bool tr_audio_ports_get(const clap_plugin_t *, uint32_t idx, bool is_in, clap_audio_port_info_t *info) {
    if (!info || idx > 0) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = 0;
    std::strncpy(info->name, is_in ? "Stereo In" : "Stereo Out", CLAP_NAME_SIZE - 1);
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = 0;
    return true;
}
static const clap_plugin_audio_ports_t s_tr_audio_ports = {tr_audio_ports_count, tr_audio_ports_get};

struct TransientStateV1 {
    uint32_t magic{0x4154524Eu}; // 'ATRN'
    uint32_t version{1};
    float attack, sustain, speed, focus, sub_anchor, clip;
    int32_t mode;
    int32_t routing;
    uint8_t hq_2x, delta, bypass, pad{0};
};

bool tr_state_save(const clap_plugin_t *plugin, const clap_ostream_t *s) {
    if (!plugin || !s) return false;
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    TransientStateV1 st{};
    st.attack     = plug->p_attack.load(std::memory_order_relaxed);
    st.sustain    = plug->p_sustain.load(std::memory_order_relaxed);
    st.speed      = plug->p_speed.load(std::memory_order_relaxed);
    st.focus      = plug->p_focus.load(std::memory_order_relaxed);
    st.sub_anchor = plug->p_sub_anchor.load(std::memory_order_relaxed);
    st.clip       = plug->p_clip.load(std::memory_order_relaxed);
    st.mode       = plug->p_mode.load(std::memory_order_relaxed);
    st.routing    = plug->shell_params.routing.load(std::memory_order_relaxed);
    st.hq_2x      = plug->shell_params.hq_2x.load(std::memory_order_relaxed) ? 1u : 0u;
    st.delta      = plug->shell_params.delta.load(std::memory_order_relaxed) ? 1u : 0u;
    st.bypass     = plug->shell_params.bypass.load(std::memory_order_relaxed) ? 1u : 0u;
    return s->write(s, &st, sizeof(st)) == static_cast<int64_t>(sizeof(st));
}

bool tr_state_load(const clap_plugin_t *plugin, const clap_istream_t *s) {
    if (!plugin || !s) return false;
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    TransientStateV1 st{};
    uint8_t *dst = reinterpret_cast<uint8_t *>(&st);
    size_t got = 0;
    while (got < sizeof(st)) {
        const int64_t r = s->read(s, dst + got, sizeof(st) - got);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    if (st.magic != 0x4154524Eu || st.version != 1) return false;
    plug->store_param_val(pid_ATTACK,     st.attack);
    plug->store_param_val(pid_SUSTAIN,    st.sustain);
    plug->store_param_val(pid_SPEED,      st.speed);
    plug->store_param_val(pid_FOCUS_HZ,   st.focus);
    plug->store_param_val(pid_SUB_ANCHOR, st.sub_anchor);
    plug->store_param_val(pid_CLIP,       st.clip);
    plug->store_param_val(pid_MODE,       st.mode);
    plug->shell_params.routing.store(std::clamp(st.routing, 0, 2), std::memory_order_relaxed);
    plug->shell_params.hq_2x.store(st.hq_2x != 0u, std::memory_order_relaxed);
    plug->shell_params.delta.store(st.delta != 0u, std::memory_order_relaxed);
    plug->shell_params.bypass.store(st.bypass != 0u, std::memory_order_relaxed);
    plug->state_dirty.store(true, std::memory_order_release);
    if (plug->host && plug->host_params) {
        plug->host_params->rescan(plug->host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT);
        plug->host_params->request_flush(plug->host);
    }
    return true;
}

static const clap_plugin_state_t s_tr_state = {tr_state_save, tr_state_load};
uint32_t tr_latency_get(const clap_plugin_t *) { return 0; }
static const clap_plugin_latency_t s_tr_latency = {tr_latency_get};

// ============================================================================
// Anti-Skeuomorphic Laboratory CAD UI — Live Envelope Scope + Transient Contour
// ============================================================================

static std::unique_ptr<AethelCadUi> create_transient_ui(AethelTransientPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "TRANSIENT";
    spec.catalog_id = "P07";
    spec.subtitle = "DUAL-SLOPE TRANSIENT SHAPER  /  SUB-ANCHOR + LIVE ENVELOPE";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);   // Braun Signal Vermilion (Attack)
    spec.accent2 = Color::hex(0x6FA0B8);  // Oscilloscope Steel Blue (Sustain)
    spec.default_light = false;           // Dark Lab default

    spec.presets = {
        {"BERLIN DRUM PUNCH", { 0.34, -0.18, 0.35, 1600.0, 0.65, 0.28, 0.0}},
        {"KICK CLICK + SUB",  { 0.52, -0.35, 0.28, 2800.0, 0.90, 0.32, 1.0}},
        {"SNARE RAZOR SNAP",  { 0.48, -0.52, 0.20, 3200.0, 0.40, 0.35, 2.0}},
        {"ROOM TAIL BLOOM",   {-0.18,  0.56, 0.62,  900.0, 0.55, 0.20, 0.0}},
        {"RUMBLE TIGHTENER",  { 0.14, -0.68, 0.44,  420.0, 0.80, 0.18, 1.0}},
        {"MASTER GLUE POLISH",{ 0.16,  0.10, 0.70, 1800.0, 0.75, 0.14, 3.0}}
    };

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_MODE;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kModeLabels[i];

    // Opinionated Rohde & Schwarz CAD analyzer viewport (non-draggable — sliders govern!)
    spec.xy_pad.enabled = false;

    spec.sliders = {
        {pid_ATTACK,     "ATTACK PUNCH",   -1.0,    1.0, kParamRanges[pid_ATTACK].def_v,     true,
         "P1 ATTACK  /  DUAL-SLOPE TRANSIENT ONSET SHAPING (-100% SOFT TO +100% SNAP)"},
        {pid_SUSTAIN,    "SUSTAIN TAIL",   -1.0,    1.0, kParamRanges[pid_SUSTAIN].def_v,    true,
         "P2 SUSTAIN  /  DECAY BODY & ROOM TAIL SCULPTING (-100% TIGHT TO +100% BLOOM)"},
        {pid_SPEED,      "ENVELOPE SPEED",  0.0,    1.0, kParamRanges[pid_SPEED].def_v,      false,
         "P3 SPEED  /  DETECTOR WINDOW WIDTH (0% RAZOR PERC TO 100% BROAD BUS)"},
        {pid_FOCUS_HZ,   "DETECTOR FOCUS", 120.0, 8000.0, kParamRanges[pid_FOCUS_HZ].def_v,  false,
         "P4 FOCUS  /  SIDECHAIN BANDPASS EMPHASIS (ZERO COLOUR ON DRY AUDIO)"},
        {pid_SUB_ANCHOR, "SUB ANCHOR",      0.0,    1.0, kParamRanges[pid_SUB_ANCHOR].def_v, false,
         "P5 SUB ANCHOR  /  PHASE-EXACT SUBTRACTIVE LOW-BAND UNITY LOCK"},
        {pid_CLIP,       "SAFE CLIP",       0.0,    1.0, kParamRanges[pid_CLIP].def_v,       false,
         "P6 SAFE CLIP  /  C2 SOFT-KNEE CEILING PROTECTION FOR EXTREME PUNCH"}
    };

    PluginUiCallbacks cb{};
    cb.shell_params = &plug->shell_params;
    cb.get_param = [plug](uint32_t id) { return plug->get_param_val(id); };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double v) {
        plug->ui_queue.push({t, id, v});
        if (t == UiParamEvent::Change) plug->store_param_val(id, v);
    };
    cb.format_param = [](uint32_t id, double v, char *buf, size_t sz) {
        tr_param_value_to_text(nullptr, id, v, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.in_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_peak.load(std::memory_order_relaxed)};
    };

    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float) {
        const float att_p = static_cast<float>(plug->get_param_val(pid_ATTACK));
        const float sus_p = static_cast<float>(plug->get_param_val(pid_SUSTAIN));
        const float spd   = static_cast<float>(plug->get_param_val(pid_SPEED));
        const float foc   = static_cast<float>(plug->get_param_val(pid_FOCUS_HZ));
        const float sub_a = static_cast<float>(plug->get_param_val(pid_SUB_ANCHOR));
        const int mode    = std::clamp(static_cast<int>(std::round(plug->get_param_val(pid_MODE))), 0, 3);
        const auto &mp    = kModeProfiles[mode];

        const float live_att = plug->telemetry.att_gain_db.load(std::memory_order_relaxed);
        const float live_sus = plug->telemetry.sus_gain_db.load(std::memory_order_relaxed);
        const float live_clp = plug->telemetry.clip_gr_db.load(std::memory_order_relaxed);

        char hdr[112]{};
        std::snprintf(hdr, sizeof(hdr), "DUAL-SLOPE // %s // SUB LOCK:%dHZ (%d%%) // FOCUS:%dHZ",
                      kModeLabels[mode], static_cast<int>(mp.sub_split_hz),
                      static_cast<int>(std::lround(sub_a * 100.0f)), static_cast<int>(std::lround(foc)));
        c.draw_text(s.x + 12.0f, s.y + 7.5f, hdr, 6.0f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        const float pad_l = 14.0f, pad_r = 12.0f;
        const float top_y = s.y + 22.0f;
        const float bot_h = std::max(74.0f, s.h - 32.0f);
        const float avail_w = std::max(260.0f, s.w - pad_l - pad_r);
        const float gap = 14.0f;
        const float scope_w = std::floor((avail_w - gap) * 0.67f);
        const float shape_w = std::max(120.0f, avail_w - gap - scope_w);

        const Rect sc_r{s.x + pad_l, top_y, scope_w, bot_h};
        const Rect sh_r{sc_r.right() + gap, top_y, shape_w, bot_h};

        // ------------------------------------------------------------------
        // 1. Left Frame: Scrolling Waveform + Live Attack/Sustain Gain Overlay
        // ------------------------------------------------------------------
        c.stroke_rect_sharp(sc_r, p.border);
        const float hdr_h = 16.0f;
        const float y0 = sc_r.y + hdr_h;
        const float bh = std::max(24.0f, sc_r.bottom() - y0 - 1.0f);
        const float mid_y = y0 + bh * 0.50f;

        c.fill_rect(sc_r.x + 1.0f, sc_r.y + 1.0f, sc_r.w - 2.0f, hdr_h - 1.0f, p.bg.with_alpha(225));
        c.draw_hline(sc_r.x + 1.0f, sc_r.right() - 1.0f, y0 - 1.0f, p.border);
        c.draw_text(sc_r.x + 6.0f, sc_r.y + 5.0f, "LIVE ENVELOPE SCOPE", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        char mtxt[64]{};
        std::snprintf(mtxt, sizeof(mtxt), "ATT:%+.1F DB  SUS:%+.1F DB", live_att, live_sus);
        c.draw_text(sc_r.right() - 6.0f, sc_r.y + 5.0f, mtxt, 5.2f,
                    (std::abs(live_att) > 0.4f) ? p.accent : p.text_dim, CadCanvas::Align::Right, 0.95f);

        // Calibrated grid
        for (int g = 1; g < 4; ++g) {
            c.draw_vline(sc_r.x + sc_r.w * (g * 0.25f), y0, sc_r.bottom() - 1.0f, p.grid_sub);
        }
        c.draw_hline(sc_r.x + 1.0f, sc_r.right() - 1.0f, y0 + bh * 0.25f, p.grid_sub);
        c.draw_hline(sc_r.x + 1.0f, sc_r.right() - 1.0f, y0 + bh * 0.75f, p.grid_sub);
        c.draw_hline(sc_r.x + 1.0f, sc_r.right() - 1.0f, mid_y, p.grid);

        constexpr int N = TransientTelemetry::kHistLen;
        const int widx = plug->telemetry.hist_write.load(std::memory_order_relaxed);
        const float dx = (sc_r.w - 4.0f) / static_cast<float>(N - 1);

        float prev_x = 0.0f, prev_in_y = mid_y, prev_out_y = mid_y, prev_gain_y = mid_y;
        for (int i = 0; i < N; ++i) {
            const int idx = (widx + i) & (N - 1);
            const float in_v  = std::clamp(plug->telemetry.hist_in[idx].load(std::memory_order_relaxed), 0.0f, 1.0f);
            const float out_v = std::clamp(plug->telemetry.hist_out[idx].load(std::memory_order_relaxed), 0.0f, 1.0f);
            const float a_db  = plug->telemetry.hist_att_db[idx].load(std::memory_order_relaxed);
            const float s_db  = plug->telemetry.hist_sus_db[idx].load(std::memory_order_relaxed);

            const float px = sc_r.x + 2.0f + static_cast<float>(i) * dx;
            const float in_h  = std::pow(in_v, 0.72f)  * (bh * 0.44f);
            const float out_h = std::pow(out_v, 0.72f) * (bh * 0.44f);

            // Input envelope ghost fill
            if (in_h > 0.8f) {
                c.draw_vline(px, mid_y - in_h, mid_y + in_h, p.text_dim.with_alpha(42));
            }
            // Output envelope crisp fill
            if (out_h > 0.8f) {
                c.draw_vline(px, mid_y - out_h, mid_y + out_h, p.text_pri.with_alpha(52));
            }

            // Combined gain modulation trace overlaid around centerline (+15..-18 dB)
            const float tot_db = std::clamp(a_db + s_db, -18.0f, 15.0f);
            const float gain_y = mid_y - (tot_db / 18.0f) * (bh * 0.43f);

            // Highlight Attack gain spikes in Vermilion, Sustain sculpting in Steel Blue
            if (std::abs(a_db) > 0.35f) {
                const float ay = mid_y - (std::clamp(a_db, -18.0f, 15.0f) / 18.0f) * (bh * 0.43f);
                c.draw_vline(px, std::min(mid_y, ay), std::max(mid_y, ay), p.accent.with_alpha(85));
            } else if (std::abs(s_db) > 0.35f) {
                const float sy = mid_y - (std::clamp(s_db, -18.0f, 15.0f) / 18.0f) * (bh * 0.43f);
                c.draw_vline(px, std::min(mid_y, sy), std::max(mid_y, sy), p.accent2.with_alpha(70));
            }

            const float out_top_y = mid_y - out_h;
            const float in_top_y  = mid_y - in_h;
            if (i > 0) {
                c.draw_line_aa(prev_x, prev_in_y,  px, in_top_y,  0.55f, p.text_dim.with_alpha(120));
                c.draw_line_aa(prev_x, prev_out_y, px, out_top_y, 0.80f, p.text_pri.with_alpha(210));
                const Color gc = (std::abs(a_db) >= std::abs(s_db)) ? p.accent : p.accent2;
                c.draw_line_aa(prev_x, prev_gain_y, px, gain_y, 1.05f, gc);
            }
            prev_x = px; prev_in_y = in_top_y; prev_out_y = out_top_y; prev_gain_y = gain_y;
        }
        c.draw_text(sc_r.x + 5.0f, y0 + 4.0f, "+15 DB", 4.8f, p.text_dim, CadCanvas::Align::Left, 0.75f);
        c.draw_text(sc_r.x + 5.0f, mid_y - 7.0f, "0 DB", 4.8f, p.text_dim, CadCanvas::Align::Left, 0.75f);
        c.draw_text(sc_r.x + 5.0f, sc_r.bottom() - 10.0f, "-18 DB", 4.8f, p.text_dim, CadCanvas::Align::Left, 0.75f);

        // ------------------------------------------------------------------
        // 2. Right Frame: Instantaneous Parametric Transient Contour Diagram
        // ------------------------------------------------------------------
        c.stroke_rect_sharp(sh_r, p.border);
        c.fill_rect(sh_r.x + 1.0f, sh_r.y + 1.0f, sh_r.w - 2.0f, hdr_h - 1.0f, p.bg.with_alpha(225));
        c.draw_hline(sh_r.x + 1.0f, sh_r.right() - 1.0f, y0 - 1.0f, p.border);
        c.draw_text(sh_r.x + 6.0f, sh_r.y + 5.0f, "SHAPE CONTOUR", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.95f);

        const float base_y = sh_r.bottom() - 18.0f;
        const float plot_h = std::max(28.0f, base_y - (y0 + 8.0f));
        c.draw_hline(sh_r.x + 4.0f, sh_r.right() - 4.0f, base_y, p.grid);

        // Draw idealized Reference Impulse (dashed/dim) vs Shaped Impulse (bold)
        const int steps = 56;
        const float att_width = 0.08f + spd * 0.14f;
        float rx0 = 0.0f, ry0 = base_y, sx0 = 0.0f, sy0 = base_y, subx0 = 0.0f, suby0 = base_y;
        for (int k = 0; k <= steps; ++k) {
            const float u = static_cast<float>(k) / static_cast<float>(steps); // 0..1 normalized drum hit
            // Dry reference envelope: quick attack peak at u=0.09, exponential tail decay
            const float env_dry = (u < 0.09f)
                ? (u / 0.09f)
                : std::exp(-(u - 0.09f) * 3.4f);
            // Attack window kernel concentrated at onset
            const float w_att = std::exp(-std::pow((u - 0.09f) / att_width, 2.0f));
            // Sustain window kernel concentrated in body/tail
            const float w_sus = (u > 0.11f) ? (1.0f - std::exp(-(u - 0.11f) * 5.0f)) : 0.0f;

            const float att_mul = std::pow(2.0f, att_p * 0.85f * w_att);
            const float sus_mul = (sus_p >= 0.0f)
                ? std::pow(2.0f, sus_p * 0.72f * w_sus)
                : std::pow(2.0f, sus_p * 1.45f * w_sus);
            const float env_shaped = std::clamp(env_dry * att_mul * sus_mul, 0.0f, 1.38f);
            const float env_sub    = env_dry * (1.0f + (1.0f - sub_a) * (att_mul * sus_mul - 1.0f));

            const float px = sh_r.x + 6.0f + u * (sh_r.w - 12.0f);
            const float ry = base_y - (env_dry    / 1.40f) * plot_h;
            const float sy = base_y - (env_shaped / 1.40f) * plot_h;
            const float by = base_y - (std::clamp(env_sub, 0.0f, 1.38f) / 1.40f) * plot_h;

            if (k > 0) {
                // Shaded difference fill between dry and shaped
                if (sy < ry - 0.8f) {
                    const Color fc = (w_att > 0.35f) ? p.accent.with_alpha(52) : p.accent2.with_alpha(48);
                    c.draw_vline(px, sy, ry, fc);
                } else if (sy > ry + 0.8f) {
                    const Color fc = (w_att > 0.35f) ? p.accent.with_alpha(36) : p.accent2.with_alpha(36);
                    c.draw_vline(px, ry, sy, fc);
                }
                c.draw_line_aa(rx0, ry0, px, ry, 0.65f, p.text_dim.with_alpha(150));
                if (sub_a > 0.05f) {
                    c.draw_line_aa(subx0, suby0, px, by, 0.55f, p.accent2.with_alpha(135));
                }
                const Color lc = (w_att > 0.35f && std::abs(att_p) > 0.02f) ? p.accent : p.text_pri;
                c.draw_line_aa(sx0, sy0, px, sy, 1.05f, lc);
            }
            rx0 = px; ry0 = ry; sx0 = px; sy0 = sy; subx0 = px; suby0 = by;
        }

        // Bottom status strip inside Shape Contour
        char clp_txt[48]{};
        if (live_clp > 0.1f) std::snprintf(clp_txt, sizeof(clp_txt), "CLIP -%.1F DB", live_clp);
        else std::snprintf(clp_txt, sizeof(clp_txt), "SUB:%d%%  0 SMP", static_cast<int>(std::lround(sub_a * 100.0f)));
        c.draw_text(sh_r.x + 6.0f, sh_r.bottom() - 12.0f, "ATT", 4.9f, p.accent, CadCanvas::Align::Left, 0.9f);
        c.draw_text(sh_r.x + 26.0f, sh_r.bottom() - 12.0f, "SUS", 4.9f, p.accent2, CadCanvas::Align::Left, 0.9f);
        c.draw_text(sh_r.right() - 6.0f, sh_r.bottom() - 12.0f, clp_txt, 4.9f,
                    (live_clp > 0.1f) ? p.accent : p.text_dim, CadCanvas::Align::Right, 0.9f);
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

// ============================================================================
// CLAP GUI / Timer / Posix FD Bridge
// ============================================================================

bool tr_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
bool tr_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool tr_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_transient_ui(plug));
    return plug->gui != nullptr;
}
void tr_gui_destroy(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data)) plug->gui.reset();
}
bool tr_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool tr_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    if (!w || !h) return false;
    if (plug && plug->gui) return plug->gui->get_size(w, h);
    *w = AethelCadUi::kLogicalWidth;
    *h = AethelCadUi::kLogicalHeight;
    return true;
}
bool tr_gui_can_resize(const clap_plugin_t *) { return true; }
bool tr_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = AethelCadUi::kLogicalHeight;
    return true;
}
bool tr_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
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
bool tr_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool tr_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_parent(window);
}
bool tr_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void tr_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool tr_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->show();
}
bool tr_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_tr_gui = {
    tr_gui_is_api_supported, tr_gui_get_preferred_api, tr_gui_create, tr_gui_destroy,
    tr_gui_set_scale, tr_gui_get_size, tr_gui_can_resize, tr_gui_get_resize_hints,
    tr_gui_adjust_size, tr_gui_set_size, tr_gui_set_parent, tr_gui_set_transient,
    tr_gui_suggest_title, tr_gui_show, tr_gui_hide
};

void tr_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_tr_timer = {tr_on_timer};

void tr_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_tr_fd = {tr_on_posix_fd};

// ============================================================================
// Lifecycle & Audio Processing
// ============================================================================

bool tr_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}
void tr_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}
bool tr_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    plug->sample_rate = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    plug->shell.set_base_sample_rate(plug->sample_rate);
    const bool want_2x = plug->shell_params.hq_2x.load(std::memory_order_relaxed);
    plug->shell.sync_oversampling_rate(want_2x, [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    if (!want_2x) plug->dsp.set_sample_rate(plug->sample_rate);
    plug->dsp.reset();
    plug->telemetry.reset();
    plug->hist_accum = 0;
    plug->blk_in = plug->blk_out = plug->blk_att_max = plug->blk_sus_ext = 0.0f;
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->update_smooth_coeff();
    plug->snap_smoothed();
    plug->state_dirty.store(false, std::memory_order_release);
    plug->active = true;
    return true;
}
void tr_deactivate(const clap_plugin_t *plugin) {
    if (auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data)) plug->active = false;
}
bool tr_start_processing(const clap_plugin_t *) { return true; }
void tr_stop_processing(const clap_plugin_t *) {}
void tr_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->shell.reset();
    plug->telemetry.reset();
    plug->hist_accum = 0;
    plug->blk_in = plug->blk_out = plug->blk_att_max = plug->blk_sus_ext = 0.0f;
    std::memset(plug->mod, 0, sizeof(plug->mod));
    plug->snap_smoothed();
}

clap_process_status tr_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelTransientPlug *>(plugin->plugin_data);

    tr_drain_ui_events(plug, process->out_events);
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) plug->snap_smoothed();

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;
    if (nframes == 0) {
        for (uint32_t i = 0; i < nev; ++i) tr_process_event(plug, process->in_events->get(process->in_events, i));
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

    for (uint32_t e = 0; e < nev; ++e) tr_process_event(plug, process->in_events->get(process->in_events, e));

    plug->shell.sync_oversampling_rate(
        plug->shell_params.hq_2x.load(std::memory_order_relaxed),
        [&](double eff_sr) { plug->dsp.set_sample_rate(eff_sr); });
    const auto routing = static_cast<aethel_dsp::RoutingMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const bool is_byp   = plug->shell_params.bypass.load(std::memory_order_relaxed);
    const bool is_delta = plug->shell_params.delta.load(std::memory_order_relaxed);

    const float t_att = std::clamp(plug->p_attack.load(std::memory_order_relaxed) + plug->mod[0], -1.0f, 1.0f);
    const float t_sus = std::clamp(plug->p_sustain.load(std::memory_order_relaxed) + plug->mod[1], -1.0f, 1.0f);
    const float t_spd = std::clamp(plug->p_speed.load(std::memory_order_relaxed) + plug->mod[2], 0.0f, 1.0f);
    const float t_foc = std::clamp(plug->p_focus.load(std::memory_order_relaxed) + plug->mod[3] * 7880.0f, 120.0f, 8000.0f);
    const float t_sub = std::clamp(plug->p_sub_anchor.load(std::memory_order_relaxed) + plug->mod[4], 0.0f, 1.0f);
    const float t_clp = std::clamp(plug->p_clip.load(std::memory_order_relaxed) + plug->mod[5], 0.0f, 1.0f);
    const int32_t mode = plug->p_mode.load(std::memory_order_relaxed);

    const float c = plug->sm_coeff;
    const int hist_hop = std::max(128, static_cast<int>(plug->sample_rate * 0.018)); // ~55 Hz scope scroll
    float in_pk = 0.0f, out_pk = 0.0f;

    for (uint32_t i = 0; i < nframes; ++i) {
        plug->sm_attack     += c * (t_att - plug->sm_attack);
        plug->sm_sustain    += c * (t_sus - plug->sm_sustain);
        plug->sm_speed      += c * (t_spd - plug->sm_speed);
        plug->sm_focus      += c * (t_foc - plug->sm_focus);
        plug->sm_sub_anchor += c * (t_sub - plug->sm_sub_anchor);
        plug->sm_clip       += c * (t_clp - plug->sm_clip);

        const float il = in_l[i], ir = in_r[i];
        const float ip = std::max(std::abs(il), std::abs(ir));
        in_pk = std::max(in_pk, ip);

        float ol = 0.0f, or_ = 0.0f;
        plug->shell.process_frame(
            il, ir, routing, is_byp, is_delta,
            [&](float xl, float xr, float &yl, float &yr) noexcept {
                plug->dsp.process_sample(xl, xr,
                                         plug->sm_attack, plug->sm_sustain, plug->sm_speed,
                                         plug->sm_focus, plug->sm_sub_anchor, plug->sm_clip,
                                         mode, yl, yr);
            }, ol, or_);

        const float op = std::max(std::abs(ol), std::abs(or_));
        out_pk = std::max(out_pk, op);
        out_l[i] = ol;
        if (out_ch > 1 && out_r != out_l) out_r[i] = or_;

        plug->blk_in  = std::max(plug->blk_in, ip);
        plug->blk_out = std::max(plug->blk_out, op);
        const float ad = is_byp ? 0.0f : plug->dsp.last_att_db();
        const float sd = is_byp ? 0.0f : plug->dsp.last_sus_db();
        if (std::abs(ad) > std::abs(plug->blk_att_max)) plug->blk_att_max = ad;
        if (std::abs(sd) > std::abs(plug->blk_sus_ext)) plug->blk_sus_ext = sd;

        if (++plug->hist_accum >= hist_hop) {
            const int wi = plug->telemetry.hist_write.load(std::memory_order_relaxed);
            plug->telemetry.hist_in[wi].store(plug->blk_in, std::memory_order_relaxed);
            plug->telemetry.hist_out[wi].store(plug->blk_out, std::memory_order_relaxed);
            plug->telemetry.hist_att_db[wi].store(plug->blk_att_max, std::memory_order_relaxed);
            plug->telemetry.hist_sus_db[wi].store(plug->blk_sus_ext, std::memory_order_relaxed);
            plug->telemetry.hist_write.store((wi + 1) & (TransientTelemetry::kHistLen - 1), std::memory_order_relaxed);
            plug->hist_accum = 0;
            plug->blk_in = plug->blk_out = plug->blk_att_max = plug->blk_sus_ext = 0.0f;
        }
    }

    plug->dsp.publish_telemetry(plug->telemetry, in_pk, out_pk);
    return CLAP_PROCESS_CONTINUE;
}

const void *tr_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_tr_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_tr_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_tr_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_tr_latency;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_tr_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_tr_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_tr_fd;
    return nullptr;
}
void tr_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_transient_plugin(const clap_host_t *host) {
    auto *plug = new AethelTransientPlug();
    plug->shell_params.hq_2x.store(true, std::memory_order_relaxed); // Default 2x Polyphase HQ (0 latency, clean C2 safe-clip ceiling)
    plug->host = host;
    plug->plugin.desc = &s_aethel_transient_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = tr_init;
    plug->plugin.destroy = tr_destroy;
    plug->plugin.activate = tr_activate;
    plug->plugin.deactivate = tr_deactivate;
    plug->plugin.start_processing = tr_start_processing;
    plug->plugin.stop_processing = tr_stop_processing;
    plug->plugin.reset = tr_reset;
    plug->plugin.process = tr_process;
    plug->plugin.get_extension = tr_get_extension;
    plug->plugin.on_main_thread = tr_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_transient_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_transient_desc.id) ? create_transient_plugin(host) : nullptr;
}
static const clap_plugin_factory_t s_tr_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};
#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_tr_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_transient_init(const char *) { return true; }
void aethel_transient_deinit(void) {}
const void *aethel_transient_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_tr_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_tr_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_tr_factory_as_vst3;
#endif
    return nullptr;
}
