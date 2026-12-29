#include "aethel_meter_entry.h"
#include "aethel_meter_dsp.hpp"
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

using namespace aethel_meter;
using namespace aethel_ui;
using namespace aethel_ui::widgets;

namespace {

static const char *s_mt_features[] = {
    CLAP_PLUGIN_FEATURE_AUDIO_EFFECT,
    CLAP_PLUGIN_FEATURE_ANALYZER,
    CLAP_PLUGIN_FEATURE_UTILITY,
    CLAP_PLUGIN_FEATURE_MASTERING,
    CLAP_PLUGIN_FEATURE_STEREO,
    nullptr
};

static const clap_plugin_descriptor_t s_aethel_meter_desc = {
    CLAP_VERSION_INIT,
    "org.aethel.audio.meter",
    "Aethel METER",
    "Aethel Audio",
    "https://odyssey.aethelburg.network",
    "https://github.com/aethelnet/aethel-instrument-shell",
    "https://aethelnet.gumroad.com/l/aethel-lab-duo",
    "1.1.0",
    "Calibrated ITU-R BS.1770-4 LUFS, 4x True-Peak, Live FFT Spectrum & M/S Stereo Vectorscope Laboratory Meter.",
    s_mt_features
};

struct AethelMeterPlug {
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};
    const clap_host_params_t *host_params{nullptr};

    double sample_rate{48000.0};
    bool active{false};

    std::atomic<float> p_tilt{kParamRanges[pid_TILT].def_v};
    std::atomic<float> p_smooth{kParamRanges[pid_SMOOTH].def_v};
    std::atomic<float> p_target{kParamRanges[pid_TARGET].def_v};
    std::atomic<float> p_ceiling{kParamRanges[pid_CEILING].def_v};
    std::atomic<float> p_trim{kParamRanges[pid_TRIM_DB].def_v};
    std::atomic<float> p_mono{kParamRanges[pid_MONO].def_v};
    std::atomic<int32_t> p_profile{static_cast<int32_t>(kParamRanges[pid_PROFILE].def_v)};
    std::atomic<bool> state_dirty{false};

    float sm_trim{0.0f}, sm_mono{0.0f};
    float sm_coeff{0.0014f};

    AethelMeterDsp dsp;
    MeterTelemetry telemetry;
    FftSpectrumWidget<1024> fft_widget;
    StereoVectorscopeWidget<256> vs_widget;
    aethel_dsp::ShellParams shell_params;
    aethel_dsp::StereoDspShell shell;
    UiEventQueue ui_queue;
    std::unique_ptr<NativeWindowBridge> gui;

    void update_smooth_coeff() noexcept {
        const float sr = static_cast<float>(sample_rate > 1.0 ? sample_rate : 48000.0);
        sm_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.012f * sr));
    }

    void snap_smoothed() noexcept {
        sm_trim = p_trim.load(std::memory_order_relaxed);
        sm_mono = p_mono.load(std::memory_order_relaxed);
    }

    double get_param_val(uint32_t id) const noexcept {
        switch (id) {
            case pid_TILT:    return p_tilt.load(std::memory_order_relaxed);
            case pid_SMOOTH:  return p_smooth.load(std::memory_order_relaxed);
            case pid_TARGET:  return p_target.load(std::memory_order_relaxed);
            case pid_CEILING: return p_ceiling.load(std::memory_order_relaxed);
            case pid_TRIM_DB: return p_trim.load(std::memory_order_relaxed);
            case pid_MONO:    return p_mono.load(std::memory_order_relaxed);
            case pid_PROFILE: return static_cast<double>(p_profile.load(std::memory_order_relaxed));
            default: return 0.0;
        }
    }

    void store_param_val(uint32_t id, double val) noexcept {
        const float v = clamp_param(id, val);
        switch (id) {
            case pid_TILT:    p_tilt.store(v, std::memory_order_relaxed); break;
            case pid_SMOOTH:  p_smooth.store(v, std::memory_order_relaxed); break;
            case pid_TARGET:  p_target.store(v, std::memory_order_relaxed); break;
            case pid_CEILING: p_ceiling.store(v, std::memory_order_relaxed); break;
            case pid_TRIM_DB: p_trim.store(v, std::memory_order_relaxed); break;
            case pid_MONO:    p_mono.store(v, std::memory_order_relaxed); break;
            case pid_PROFILE: {
                const int32_t pr = std::clamp(static_cast<int32_t>(std::round(v)), 0, 3);
                p_profile.store(pr, std::memory_order_relaxed);
                p_target.store(kProfileTargetLufs[pr], std::memory_order_relaxed);
                p_ceiling.store(kProfileCeilingTp[pr], std::memory_order_relaxed);
                break;
            }
            default: break;
        }
    }
};

// ============================================================================
// CLAP Parameters
// ============================================================================

uint32_t mt_param_count(const clap_plugin_t *) { return kParamCount; }

bool mt_param_get_info(const clap_plugin_t *, uint32_t idx, clap_param_info_t *info) {
    if (!info || idx >= kParamCount) return false;
    std::memset(info, 0, sizeof(*info));
    info->id = idx;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE;
    info->min_value = kParamRanges[idx].min_v;
    info->max_value = kParamRanges[idx].max_v;
    info->default_value = kParamRanges[idx].def_v;
    switch (idx) {
        case pid_TILT:
            std::strncpy(info->name, "FFT Tilt", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Analyzer", CLAP_PATH_SIZE - 1);
            break;
        case pid_SMOOTH:
            std::strncpy(info->name, "FFT Smooth", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Analyzer", CLAP_PATH_SIZE - 1);
            break;
        case pid_TARGET:
            std::strncpy(info->name, "Target LUFS", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Loudness", CLAP_PATH_SIZE - 1);
            break;
        case pid_CEILING:
            std::strncpy(info->name, "TP Ceiling", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Loudness", CLAP_PATH_SIZE - 1);
            break;
        case pid_TRIM_DB:
            std::strncpy(info->name, "Monitor Trim", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Monitor", CLAP_PATH_SIZE - 1);
            break;
        case pid_MONO:
            std::strncpy(info->name, "Mono Check", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Monitor", CLAP_PATH_SIZE - 1);
            break;
        case pid_PROFILE:
            std::strncpy(info->name, "Target Standard", CLAP_NAME_SIZE - 1);
            std::strncpy(info->module, "Loudness", CLAP_PATH_SIZE - 1);
            info->flags |= CLAP_PARAM_IS_STEPPED | CLAP_PARAM_IS_ENUM;
            break;
    }
    return true;
}

bool mt_param_get_value(const clap_plugin_t *plugin, clap_id param_id, double *value) {
    if (!plugin || !value || param_id >= kParamCount) return false;
    *value = static_cast<AethelMeterPlug *>(plugin->plugin_data)->get_param_val(param_id);
    return true;
}

bool mt_param_value_to_text(const clap_plugin_t *, clap_id param_id, double value, char *buf, uint32_t sz) {
    if (!buf || sz == 0 || param_id >= kParamCount) return false;
    const float v = clamp_param(param_id, value);
    switch (param_id) {
        case pid_TILT:    std::snprintf(buf, sz, "+%.1f DB/OCT", v); break;
        case pid_SMOOTH:  std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_TARGET:  std::snprintf(buf, sz, "%.1f LUFS", v); break;
        case pid_CEILING: std::snprintf(buf, sz, "%.1f DBTP", v); break;
        case pid_TRIM_DB: std::snprintf(buf, sz, "%+.1f DB", v); break;
        case pid_MONO:    std::snprintf(buf, sz, "%.0f %%", v * 100.0f); break;
        case pid_PROFILE: std::snprintf(buf, sz, "%s", kProfileLabels[std::clamp(static_cast<int>(std::round(v)), 0, 3)]); break;
    }
    return true;
}

bool mt_param_text_to_value(const clap_plugin_t *, clap_id param_id, const char *display, double *value) {
    if (!display || !value || param_id >= kParamCount) return false;
    char *endptr = nullptr;
    const double raw = std::strtod(display, &endptr);
    if (endptr == display || !std::isfinite(raw)) return false;
    if (param_id == pid_SMOOTH || param_id == pid_MONO) {
        *value = clamp_param(param_id, (raw > 1.0) ? (raw * 0.01) : raw);
    } else {
        *value = clamp_param(param_id, raw);
    }
    return true;
}

static void mt_drain_ui_events(AethelMeterPlug *plug, const clap_output_events_t *out) noexcept {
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

static void mt_process_event(AethelMeterPlug *plug, const clap_event_header_t *hdr) noexcept {
    if (!hdr || hdr->space_id != CLAP_CORE_EVENT_SPACE_ID) return;
    if (hdr->type == CLAP_EVENT_PARAM_VALUE) {
        const auto *ev = reinterpret_cast<const clap_event_param_value_t *>(hdr);
        plug->store_param_val(ev->param_id, ev->value);
    }
}

void mt_flush(const clap_plugin_t *plugin, const clap_input_events_t *in, const clap_output_events_t *out) {
    if (!plugin) return;
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    mt_drain_ui_events(plug, out);
    if (in) {
        const uint32_t sz = in->size(in);
        for (uint32_t i = 0; i < sz; ++i) mt_process_event(plug, in->get(in, i));
    }
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel) || !plug->active) {
        plug->snap_smoothed();
    }
}

static const clap_plugin_params_t s_mt_params = {
    mt_param_count, mt_param_get_info, mt_param_get_value,
    mt_param_value_to_text, mt_param_text_to_value, mt_flush
};

// ============================================================================
// Audio Ports, State & Latency
// ============================================================================

uint32_t mt_audio_ports_count(const clap_plugin_t *, bool) { return 1; }
bool mt_audio_ports_get(const clap_plugin_t *, uint32_t index, bool is_input, clap_audio_port_info_t *info) {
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
static const clap_plugin_audio_ports_t s_mt_audio_ports = {mt_audio_ports_count, mt_audio_ports_get};

#pragma pack(push, 1)
struct MeterState {
    uint32_t magic;   // 'AMTR'
    uint32_t version; // 2
    float tilt, smooth, target, ceiling, trim, mono;
    int32_t profile;
    int32_t routing;
    uint8_t hq_2x;
    uint8_t bypass;
    uint8_t reserved[2];
};
#pragma pack(pop)

bool mt_state_save(const clap_plugin_t *plugin, const clap_ostream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    MeterState st{};
    st.magic   = 0x414D5452u; // 'AMTR'
    st.version = 2;
    st.tilt    = plug->p_tilt.load(std::memory_order_acquire);
    st.smooth  = plug->p_smooth.load(std::memory_order_acquire);
    st.target  = plug->p_target.load(std::memory_order_acquire);
    st.ceiling = plug->p_ceiling.load(std::memory_order_acquire);
    st.trim    = plug->p_trim.load(std::memory_order_acquire);
    st.mono    = plug->p_mono.load(std::memory_order_acquire);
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

bool mt_state_load(const clap_plugin_t *plugin, const clap_istream_t *stream) {
    if (!plugin || !stream) return false;
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    MeterState st{};
    char *ptr = reinterpret_cast<char *>(&st);
    int64_t rem = static_cast<int64_t>(sizeof(st));
    while (rem > 0) {
        const int64_t r = stream->read(stream, ptr, rem);
        if (r <= 0) return false;
        ptr += r; rem -= r;
    }
    if (st.magic != 0x414D5452u || st.version != 2) return false;
    plug->p_profile.store(std::clamp(st.profile, 0, 3), std::memory_order_relaxed);
    plug->p_tilt.store(clamp_param(pid_TILT, st.tilt), std::memory_order_relaxed);
    plug->p_smooth.store(clamp_param(pid_SMOOTH, st.smooth), std::memory_order_relaxed);
    plug->p_target.store(clamp_param(pid_TARGET, st.target), std::memory_order_relaxed);
    plug->p_ceiling.store(clamp_param(pid_CEILING, st.ceiling), std::memory_order_relaxed);
    plug->p_trim.store(clamp_param(pid_TRIM_DB, st.trim), std::memory_order_relaxed);
    plug->p_mono.store(clamp_param(pid_MONO, st.mono), std::memory_order_relaxed);
    plug->shell_params.routing.store(std::clamp(st.routing, 0, 2), std::memory_order_relaxed);
    plug->shell_params.hq_2x.store(st.hq_2x != 0u, std::memory_order_relaxed);
    plug->shell_params.bypass.store(st.bypass != 0u, std::memory_order_relaxed);
    plug->state_dirty.store(true, std::memory_order_release);
    return true;
}
static const clap_plugin_state_t s_mt_state = {mt_state_save, mt_state_load};

uint32_t mt_latency_get(const clap_plugin_t *) { return 0; }
static const clap_plugin_latency_t s_mt_latency = {mt_latency_get};

// ============================================================================
// Baukasten v2 Scientific CAD UI — Triple Calibrated Mastering Lab Viewport
// ============================================================================

static std::unique_ptr<AethelCadUi> create_meter_ui(AethelMeterPlug *plug) {
    PluginUiSpec spec{};
    spec.brand = "AETHEL";
    spec.title = "METER";
    spec.catalog_id = "P04";
    spec.subtitle = "BS.1770-4 LUFS  /  4X TRUE PEAK  /  LIVE FFT + M/S VECTORSCOPE";
    spec.param_count = kParamCount;
    spec.accent = Color::hex(0xE04A2E);
    spec.accent2 = Color::hex(0x8FA8B8);
    spec.default_light = false;

    spec.mode_bar.enabled = true;
    spec.mode_bar.param_id = pid_PROFILE;
    spec.mode_bar.count = 4;
    for (int i = 0; i < 4; ++i) spec.mode_bar.labels[i] = kProfileLabels[i];

    // Right-clicking the stage triggers clean Integrated LUFS & Max True Peak reset!
    spec.xy_pad.enabled = false;

    spec.presets = {
        {"STREAMING -14",  {3.0, 0.45, -14.0, -1.0,  0.0, 0.0, 2.0}},
        {"BERLIN CLUB -9", {3.5, 0.35,  -9.0, -0.3,  0.0, 0.0, 0.0}},
        {"MASTERING -11",  {4.5, 0.65, -11.0, -1.0,  0.0, 0.0, 1.0}},
        {"BROADCAST -23",  {3.0, 0.55, -23.0, -1.0,  0.0, 0.0, 3.0}},
        {"MONO PHASE CHK", {3.0, 0.40, -14.0, -1.0,  0.0, 1.0, 2.0}}
    };

    spec.sliders = {
        {pid_TILT,    "FFT SLOPE",     0.0,   6.0,   3.0,  false, "FFT TILT  /  +3.0 DB/OCT FLATTENS PINK NOISE SPECTRUM"},
        {pid_SMOOTH,  "FFT BALLISTIC", 0.0,   1.0,   0.45, false, "FFT SMOOTH  /  FAST TRANSIENT SNAP TO MASTERING AVERAGE"},
        {pid_TARGET,  "TARGET LUFS", -24.0,  -5.0, -14.0,  false, "TARGET LUFS  /  REFERENCE INTEGRATED LOUDNESS MARKER"},
        {pid_CEILING, "TP CEILING",   -3.0,   0.0,  -1.0,  false, "TRUE PEAK CEILING  /  ALERTS WHEN 4X INTER-SAMPLE PEAK EXCEEDS LIMIT"},
        {pid_TRIM_DB, "MONITOR TRIM",-12.0,  12.0,   0.0,  true,  "MONITOR TRIM  /  0.0 DB = BIT-EXACT TRANSPARENT PASS-THROUGH"},
        {pid_MONO,    "MONO CHECK",    0.0,   1.0,   0.0,  false, "MONO CHECK  /  SUM STEREO TO MONO FOR PHASE COMPATIBILITY CHECK"}
    };

    PluginUiCallbacks cb{};
    cb.get_param = [plug](uint32_t id) { return plug->get_param_val(id); };
    cb.send_param = [plug](UiParamEvent::Type t, uint32_t id, double val) {
        if (t == UiParamEvent::Change) {
            plug->store_param_val(id, val);
            if (id == pid_PROFILE) plug->telemetry.reset_requested.store(true, std::memory_order_release);
        }
        plug->ui_queue.push({t, id, val});
        if (plug->host && plug->host_params && plug->host_params->request_flush) {
            plug->host_params->request_flush(plug->host);
        }
    };
    cb.format_param = [](uint32_t id, double val, char *buf, size_t sz) {
        mt_param_value_to_text(nullptr, id, val, buf, static_cast<uint32_t>(sz));
    };
    cb.get_meters = [plug]() -> MeterSnapshot {
        return {plug->telemetry.in_peak.load(std::memory_order_relaxed),
                plug->telemetry.out_peak.load(std::memory_order_relaxed)};
    };
    cb.shell_params = &plug->shell_params;

    cb.draw_stage = [plug](CadCanvas &c, Rect s, const Palette &p, float) {
        const float tilt    = plug->p_tilt.load(std::memory_order_relaxed);
        const float smooth  = plug->p_smooth.load(std::memory_order_relaxed);
        const float target  = plug->p_target.load(std::memory_order_relaxed);
        const float ceiling = plug->p_ceiling.load(std::memory_order_relaxed);
        const int32_t prof  = std::clamp(plug->p_profile.load(std::memory_order_relaxed), 0, 3);

        const float mom   = plug->telemetry.momentary_lufs.load(std::memory_order_relaxed);
        const float shrt  = plug->telemetry.short_term_lufs.load(std::memory_order_relaxed);
        const float integ = plug->telemetry.integrated_lufs.load(std::memory_order_relaxed);
        const float tp    = plug->telemetry.true_peak_db.load(std::memory_order_relaxed);
        const float maxtp = plug->telemetry.max_true_peak_db.load(std::memory_order_relaxed);
        const float plr   = plug->telemetry.plr_db.load(std::memory_order_relaxed);
        const float corr  = plug->vs_widget.correlation();

        char hdr[128]{};
        std::snprintf(hdr, sizeof(hdr), "ITU-R BS.1770-4  //  %s   (TARGET %.1F LUFS / %.1F DBTP)",
                      kProfileLabels[prof], target, ceiling);
        c.draw_text(s.x + 12.0f, s.y + 7.5f, hdr, 6.6f, p.text_sec, CadCanvas::Align::Left, 1.0f);

        char corr_hdr[64]{};
        std::snprintf(corr_hdr, sizeof(corr_hdr), "CORR:%+.2F   PLR:%.1F DB", corr, plr);
        c.draw_text(s.right() - 12.0f, s.y + 7.5f, corr_hdr, 6.6f,
                    (corr < 0.0f) ? p.warn : p.text_sec, CadCanvas::Align::Right, 1.0f);

        // Triple Responsive Scientific Panel Layout:
        //   Left   (~48%): 1024-pt Calibrated Log-Hz Live FFT Spectrum
        //   Center (~26%): Giant DIN-1451 BS.1770 LUFS & 4x True-Peak Telemetry Plate
        //   Right  (~26%): 45-deg M/S Stereo Lissajous Vectorscope + Phase Correlation Bar
        const float vy = s.y + 22.0f;
        const float vh = std::max(80.0f, s.h - 38.0f);
        const float gap = 10.0f;
        const float avail = s.w - 40.0f - gap * 2.0f;
        const float w_fft = std::floor(avail * 0.48f);
        const float w_tel = std::floor(avail * 0.27f);
        const float w_vs  = avail - w_fft - w_tel;

        const Rect r_fft{s.x + 28.0f, vy, w_fft, vh};
        const Rect r_tel{r_fft.right() + gap, vy, w_tel, vh};
        const Rect r_vs {r_tel.right() + gap, vy, w_vs,  vh};

        // 1. Live 1024-pt Tilted FFT Spectrum Analyzer
        plug->fft_widget.update_and_draw(c, r_fft, p, static_cast<float>(plug->sample_rate), true, true, tilt, smooth);
        char fft_tag[40]{};
        std::snprintf(fft_tag, sizeof(fft_tag), "FFT 1024  +%.1F DB/OCT", tilt);
        c.draw_text(r_fft.x + 5.0f, r_fft.y + 5.0f, fft_tag, 5.4f, p.text_dim, CadCanvas::Align::Left, 0.9f);

        // 2. Calibrated BS.1770 Loudness & 4x True-Peak Telemetry Plate
        c.stroke_rect_sharp(r_tel, p.border);
        const float thdr = 15.0f;
        c.draw_hline(r_tel.x + 1.0f, r_tel.right() - 1.0f, r_tel.y + thdr - 1.0f, p.grid);
        c.draw_text(r_tel.x + 6.0f, r_tel.y + 4.5f, "LOUDNESS", 5.2f, p.text_dim, CadCanvas::Align::Left, 0.9f);
        c.draw_text(r_tel.right() - 6.0f, r_tel.y + 4.5f, "4X TP", 5.2f, p.text_dim, CadCanvas::Align::Right, 0.9f);

        auto fmt_lufs = [](float v, char *b, size_t n) {
            if (v <= -69.5f) std::snprintf(b, n, "--.-");
            else std::snprintf(b, n, "%.1f", v);
        };
        auto fmt_tp = [](float v, char *b, size_t n) {
            if (v <= -85.0f) std::snprintf(b, n, "--.-");
            else std::snprintf(b, n, "%+.1f", v);
        };

        const float body_y = r_tel.y + thdr;
        const float body_h = std::max(50.0f, r_tel.h - thdr - 22.0f);
        const float row_h = body_h / 4.0f;

        auto draw_readout_row = [&](int idx, const char *lbl, const char *val, const char *unit, Color vcol) {
            const float ry = body_y + idx * row_h;
            if (idx > 0) c.draw_hline(r_tel.x + 4.0f, r_tel.right() - 4.0f, ry, p.grid_sub);
            const float ty = ry + std::max(3.0f, (row_h - 9.0f) * 0.5f);
            c.draw_text(r_tel.x + 6.0f, ty + 1.0f, lbl, 5.6f, p.text_dim, CadCanvas::Align::Left, 0.95f);
            c.draw_text(r_tel.right() - 28.0f, ty - 0.5f, val, 9.0f, vcol, CadCanvas::Align::Right, 1.3f);
            c.draw_text(r_tel.right() - 6.0f, ty + 1.5f, unit, 5.0f, p.text_dim, CadCanvas::Align::Right, 0.85f);
        };

        char v_int[16]{}, v_sht[16]{}, v_mom[16]{}, v_mtp[16]{};
        fmt_lufs(integ, v_int, sizeof(v_int));
        fmt_lufs(shrt,  v_sht, sizeof(v_sht));
        fmt_lufs(mom,   v_mom, sizeof(v_mom));
        fmt_tp(maxtp,   v_mtp, sizeof(v_mtp));

        const bool over_tp = (maxtp > ceiling + 0.05f);
        const bool over_lufs = (integ > target + 1.5f);
        draw_readout_row(0, "INT",   v_int, "LUFS", over_lufs ? p.warn : p.text_pri);
        draw_readout_row(1, "SHORT", v_sht, "LUFS", p.text_pri);
        draw_readout_row(2, "MOM",   v_mom, "LUFS", p.accent2);
        draw_readout_row(3, "MAXTP", v_mtp, "DBTP", over_tp ? p.warn : (tp > ceiling ? p.warn : p.text_pri));

        // Bottom Target Deviation Bar (-12 LU .. 0 .. +6 LU vs Target)
        const float by = r_tel.bottom() - 20.0f;
        c.draw_hline(r_tel.x, r_tel.right(), by, p.border);
        const float bx0 = r_tel.x + 8.0f, bw = std::max(24.0f, r_tel.w - 16.0f);
        const float zero_x = bx0 + bw * 0.667f; // -12..0..+6 -> 0 at 2/3
        c.fill_rect(bx0, by + 8.5f, bw, 3.0f, p.track_bg);
        c.draw_vline(zero_x, by + 5.0f, by + 14.5f, p.border_hi);
        if (shrt > -65.0f) {
            const float diff = std::clamp(shrt - target, -12.0f, 6.0f);
            const float dx = bx0 + ((diff + 12.0f) / 18.0f) * bw;
            const Color dc = (diff > 1.0f) ? p.warn : ((diff > -2.0f) ? p.accent : p.accent2);
            c.fill_rect(std::min(zero_x, dx), by + 8.5f, std::abs(dx - zero_x), 3.0f, dc);
            c.fill_rect(std::round(dx) - 1.0f, by + 6.0f, 3.0f, 8.0f, dc);
        }

        // 3. 45-deg Stereo Lissajous Vectorscope + Phase Correlation Bar
        plug->vs_widget.draw(c, r_vs, p);
    };

    return std::make_unique<AethelCadUi>(std::move(spec), std::move(cb));
}

bool mt_gui_is_api_supported(const clap_plugin_t *, const char *api, bool is_floating) {
    return NativeWindowBridge::is_api_supported(api, is_floating);
}
bool mt_gui_get_preferred_api(const clap_plugin_t *, const char **api, bool *is_floating) {
    if (api) *api = NativeWindowBridge::preferred_api();
    if (is_floating) *is_floating = false;
    return true;
}
bool mt_gui_create(const clap_plugin_t *plugin, const char *api, bool is_floating) {
    if (!plugin || !NativeWindowBridge::is_api_supported(api, is_floating)) return false;
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    plug->gui = std::make_unique<NativeWindowBridge>(plug->host, create_meter_ui(plug));
    return plug->gui != nullptr;
}
void mt_gui_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    static_cast<AethelMeterPlug *>(plugin->plugin_data)->gui.reset();
}
bool mt_gui_set_scale(const clap_plugin_t *, double) { return false; }
bool mt_gui_get_size(const clap_plugin_t *plugin, uint32_t *w, uint32_t *h) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    if (plug->gui) return plug->gui->get_size(w, h);
    if (w) *w = AethelCadUi::kLogicalWidth;
    if (h) *h = AethelCadUi::kLogicalHeight;
    return true;
}
bool mt_gui_can_resize(const clap_plugin_t *) { return true; }
bool mt_gui_get_resize_hints(const clap_plugin_t *, clap_gui_resize_hints_t *hints) {
    if (!hints) return false;
    hints->can_resize_horizontally = true;
    hints->can_resize_vertically = true;
    hints->preserve_aspect_ratio = false;
    hints->aspect_ratio_width = AethelCadUi::kLogicalWidth;
    hints->aspect_ratio_height = AethelCadUi::kLogicalHeight;
    return true;
}
bool mt_gui_adjust_size(const clap_plugin_t *, uint32_t *w, uint32_t *h) {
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
bool mt_gui_set_size(const clap_plugin_t *plugin, uint32_t w, uint32_t h) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_size(w, h);
}
bool mt_gui_set_parent(const clap_plugin_t *plugin, const clap_window_t *window) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->set_parent(window);
}
bool mt_gui_set_transient(const clap_plugin_t *, const clap_window_t *) { return false; }
void mt_gui_suggest_title(const clap_plugin_t *, const char *) {}
bool mt_gui_show(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->show();
}
bool mt_gui_hide(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    return plug && plug->gui && plug->gui->hide();
}

static const clap_plugin_gui_t s_mt_gui = {
    mt_gui_is_api_supported, mt_gui_get_preferred_api, mt_gui_create, mt_gui_destroy,
    mt_gui_set_scale, mt_gui_get_size, mt_gui_can_resize, mt_gui_get_resize_hints,
    mt_gui_adjust_size, mt_gui_set_size, mt_gui_set_parent, mt_gui_set_transient,
    mt_gui_suggest_title, mt_gui_show, mt_gui_hide
};

void mt_on_timer(const clap_plugin_t *plugin, clap_id timer_id) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_timer(timer_id);
}
static const clap_plugin_timer_support_t s_mt_timer = {mt_on_timer};

void mt_on_posix_fd(const clap_plugin_t *plugin, int fd, clap_posix_fd_flags_t) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    if (plug && plug->gui) plug->gui->on_posix_fd(fd);
}
static const clap_plugin_posix_fd_support_t s_mt_fd = {mt_on_posix_fd};

// ============================================================================
// Lifecycle & Audio Processing
// ============================================================================

bool mt_init(const clap_plugin_t *plugin) {
    if (!plugin) return false;
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    if (!plug || !plug->host) return false;
    plug->host_params = static_cast<const clap_host_params_t *>(plug->host->get_extension(plug->host, CLAP_EXT_PARAMS));
    return true;
}

void mt_destroy(const clap_plugin_t *plugin) {
    if (!plugin) return;
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    plug->gui.reset();
    delete plug;
}

bool mt_activate(const clap_plugin_t *plugin, double sr, uint32_t, uint32_t) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    plug->sample_rate = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
    plug->shell.set_base_sample_rate(plug->sample_rate);
    plug->dsp.set_sample_rate(plug->sample_rate);
    plug->dsp.reset();
    plug->fft_widget.reset();
    plug->vs_widget.reset();
    plug->update_smooth_coeff();
    plug->snap_smoothed();
    plug->state_dirty.store(false, std::memory_order_release);
    plug->active = true;
    return true;
}

void mt_deactivate(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    if (plug) plug->active = false;
}
bool mt_start_processing(const clap_plugin_t *) { return true; }
void mt_stop_processing(const clap_plugin_t *) {}
void mt_reset(const clap_plugin_t *plugin) {
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);
    plug->dsp.reset();
    plug->shell.reset();
    plug->fft_widget.reset();
    plug->vs_widget.reset();
    plug->snap_smoothed();
}

clap_process_status mt_process(const clap_plugin_t *plugin, const clap_process_t *process) {
    audio_core::platform::ScopedNoDenormals no_denormals;
    if (!plugin || !process) return CLAP_PROCESS_ERROR;
    auto *plug = static_cast<AethelMeterPlug *>(plugin->plugin_data);

    mt_drain_ui_events(plug, process->out_events);
    if (plug->state_dirty.exchange(false, std::memory_order_acq_rel)) plug->snap_smoothed();

    const uint32_t nframes = process->frames_count;
    const uint32_t nev = process->in_events ? process->in_events->size(process->in_events) : 0;
    if (nframes == 0) {
        for (uint32_t i = 0; i < nev; ++i) mt_process_event(plug, process->in_events->get(process->in_events, i));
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

    for (uint32_t e = 0; e < nev; ++e) mt_process_event(plug, process->in_events->get(process->in_events, e));

    const float t_trim = plug->p_trim.load(std::memory_order_relaxed);
    const float t_mono = plug->p_mono.load(std::memory_order_relaxed);
    const auto routing = static_cast<aethel_dsp::RoutingMode>(
        std::clamp(plug->shell_params.routing.load(std::memory_order_relaxed), 0, 2));
    const bool is_byp = plug->shell_params.bypass.load(std::memory_order_relaxed);
    const bool is_delta = plug->shell_params.delta.load(std::memory_order_relaxed);
    const float c = plug->sm_coeff;
    float in_pk = 0.0f, out_pk = 0.0f;

    for (uint32_t i = 0; i < nframes; ++i) {
        plug->sm_trim += c * (t_trim - plug->sm_trim);
        plug->sm_mono += c * (t_mono - plug->sm_mono);
        const float il = in_l[i], ir = in_r[i];
        in_pk = std::max(in_pk, std::max(std::abs(il), std::abs(ir)));

        float ol = il, or_ = ir;
        if (!is_byp) {
            // Optional M/S solo audition when routing is Mid or Side
            float al = il, ar = ir;
            if (routing == aethel_dsp::RoutingMode::Mid) {
                const float m = 0.5f * (il + ir);
                al = m; ar = m;
            } else if (routing == aethel_dsp::RoutingMode::Side) {
                const float sd = 0.5f * (il - ir);
                al = sd; ar = -sd;
            }
            plug->dsp.process_sample(al, ar, plug->sm_trim, plug->sm_mono, ol, or_);
            if (is_delta) { ol -= il; or_ -= ir; }
        }
        plug->fft_widget.push_stereo(ol, or_);
        plug->vs_widget.push_stereo(ol, or_);
        out_pk = std::max(out_pk, std::max(std::abs(ol), std::abs(or_)));
        out_l[i] = ol;
        if (out_ch > 1 && out_r != out_l) out_r[i] = or_;
    }

    plug->dsp.publish_telemetry(plug->telemetry, in_pk, out_pk);
    return CLAP_PROCESS_CONTINUE;
}

const void *mt_get_extension(const clap_plugin_t *, const char *id) {
    if (!id) return nullptr;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))      return &s_mt_audio_ports;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))           return &s_mt_params;
    if (!std::strcmp(id, CLAP_EXT_STATE))            return &s_mt_state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))          return &s_mt_latency;
    if (!std::strcmp(id, CLAP_EXT_GUI))              return &s_mt_gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))    return &s_mt_timer;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT)) return &s_mt_fd;
    return nullptr;
}
void mt_on_main_thread(const clap_plugin_t *) {}

const clap_plugin_t *create_meter_plugin(const clap_host_t *host) {
    auto *plug = new AethelMeterPlug();
    plug->host = host;
    plug->plugin.desc = &s_aethel_meter_desc;
    plug->plugin.plugin_data = plug;
    plug->plugin.init = mt_init;
    plug->plugin.destroy = mt_destroy;
    plug->plugin.activate = mt_activate;
    plug->plugin.deactivate = mt_deactivate;
    plug->plugin.start_processing = mt_start_processing;
    plug->plugin.stop_processing = mt_stop_processing;
    plug->plugin.reset = mt_reset;
    plug->plugin.process = mt_process;
    plug->plugin.get_extension = mt_get_extension;
    plug->plugin.on_main_thread = mt_on_main_thread;
    return &plug->plugin;
}

uint32_t factory_get_plugin_count(const clap_plugin_factory_t *) { return 1; }
const clap_plugin_descriptor_t *factory_get_plugin_descriptor(const clap_plugin_factory_t *, uint32_t idx) {
    return (idx == 0) ? &s_aethel_meter_desc : nullptr;
}
const clap_plugin_t *factory_create_plugin(const clap_plugin_factory_t *, const clap_host_t *host, const char *plugin_id) {
    if (!host || !plugin_id || !clap_version_is_compatible(host->clap_version)) return nullptr;
    return !std::strcmp(plugin_id, s_aethel_meter_desc.id) ? create_meter_plugin(host) : nullptr;
}
static const clap_plugin_factory_t s_mt_factory = {
    factory_get_plugin_count, factory_get_plugin_descriptor, factory_create_plugin
};
#ifdef AETHEL_HAS_CLAP_WRAPPER
const char *factory_get_vst3_compatibility(const clap_plugin_factory_as_vst3 *) { return "[]"; }
static const clap_plugin_factory_as_vst3_t s_mt_factory_as_vst3 = {
    nullptr, nullptr, nullptr, nullptr, factory_get_vst3_compatibility
};
#endif

} // anonymous namespace

bool aethel_meter_init(const char *) { return true; }
void aethel_meter_deinit(void) {}
const void *aethel_meter_get_factory(const char *factory_id) {
    if (!factory_id) return nullptr;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_ID)) return &s_mt_factory;
#ifdef AETHEL_HAS_CLAP_WRAPPER
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3)) return &s_mt_factory_as_vst3;
    if (!std::strcmp(factory_id, CLAP_PLUGIN_FACTORY_INFO_VST3_V1)) return &s_mt_factory_as_vst3;
#endif
    return nullptr;
}
