#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace aethel_zerfall {

enum ParamIds : uint32_t {
    pid_DRIVE    = 0,
    pid_CRUSH    = 1,
    pid_WOBBLE   = 2,
    pid_FILTER   = 3,
    pid_NOISE    = 4,
    pid_MIX      = 5,
    pid_TOPOLOGY = 6
};

constexpr uint32_t kParamCount = 7;

enum TopologyMode : int32_t {
    TOPO_BERLIN_TAPE  = 0, // Asymmetric magnetic tape + wow/flutter + hiss + head roll-off
    TOPO_SP1200_DAC   = 1, // Fractional SR decimation + TPDF 12-bit quantizer + ZDF SSM2044 LP
    TOPO_BUCHLA_FOLD  = 2, // West-Coast trigonometric wavefolder -> tape saturation + ZDF LP
    TOPO_FULL_ZERFALL = 3  // Complete 3-stage Berlin degradation chain (Fold -> DAC -> Tape -> ZDF)
};

struct ParamRange {
    float min_v;
    float max_v;
    float def_v;
};

constexpr ParamRange kParamRanges[kParamCount] = {
    {0.0f, 1.0f, 0.38f}, // pid_DRIVE    (Drive / Wavefold)
    {0.0f, 1.0f, 0.28f}, // pid_CRUSH    (DAC Sample Rate & Bit Depth)
    {0.0f, 1.0f, 0.30f}, // pid_WOBBLE   (Wow & Flutter + Azimuth Drift)
    {0.0f, 1.0f, 0.72f}, // pid_FILTER   (ZDF Analog Output LP / Tape Head)
    {0.0f, 1.0f, 0.06f}, // pid_NOISE    (Signal-Gated Tape Hiss + Dust Crackle)
    {0.0f, 1.0f, 0.85f}, // pid_MIX      (Wet / Dry Ratio)
    {0.0f, 3.0f, 3.0f}   // pid_TOPOLOGY (Default: FULL ZERFALL)
};

static constexpr const char *kTopologyLabels[4] = {
    "BERLIN TAPE",
    "SP-1200 DAC",
    "BUCHLA FOLD",
    "FULL ZERFALL"
};

inline float clamp_param(uint32_t id, double val) noexcept {
    if (id >= kParamCount || !std::isfinite(val)) {
        return (id < kParamCount) ? kParamRanges[id].def_v : 0.0f;
    }
    if (id == pid_TOPOLOGY) {
        return static_cast<float>(std::clamp(static_cast<int32_t>(std::round(val)), 0, 3));
    }
    return std::clamp(static_cast<float>(val), kParamRanges[id].min_v, kParamRanges[id].max_v);
}

// Musical SP-1200 / Decimort decimation curve:
//   0.00 -> 48.0 kHz / 16.0 bit (transparent)
//   0.25 -> 24.0 kHz / 12.8 bit (classic SP-1200 sweet spot)
//   0.50 -> 10.5 kHz /  9.6 bit (gritty MPC/Akai crunch)
//   1.00 ->  1.2 kHz /  3.2 bit (extreme alias crush)
inline float crush_to_sample_rate_hz(double crush, double base_sr = 48000.0) noexcept {
    const float c = std::clamp(static_cast<float>(crush), 0.0f, 1.0f);
    if (c < 0.004f) return static_cast<float>(base_sr);
    return static_cast<float>(base_sr) / std::exp2(c * 5.321928f); // /1 .. /40 (48k -> 1.2k)
}

inline float crush_to_bits(double crush) noexcept {
    const float c = std::clamp(static_cast<float>(crush), 0.0f, 1.0f);
    return 16.0f - c * 12.8f; // 16.0 .. 3.2 bits
}

inline float filter_norm_to_hz(double norm) noexcept {
    const float n = std::clamp(static_cast<float>(norm), 0.0f, 1.0f);
    return 180.0f * std::exp2(n * 6.675f); // 180 Hz .. 18.4 kHz
}

inline void format_crush(double crush, char *buf, size_t sz) noexcept {
    const float c = std::clamp(static_cast<float>(crush), 0.0f, 1.0f);
    if (c < 0.004f) {
        std::snprintf(buf, sz, "BYP / 16B");
        return;
    }
    const float hz = crush_to_sample_rate_hz(c, 48000.0);
    const float bits = crush_to_bits(c);
    if (hz >= 1000.0f) {
        std::snprintf(buf, sz, "%.1fKHZ/%.0fB", hz * 0.001f, bits);
    } else {
        std::snprintf(buf, sz, "%.0fHZ/%.0fB", hz, bits);
    }
}

inline void format_filter_hz(double norm, char *buf, size_t sz) noexcept {
    const float hz = filter_norm_to_hz(norm);
    if (hz >= 1000.0f) {
        std::snprintf(buf, sz, "%.2f KHZ", hz * 0.001f);
    } else {
        std::snprintf(buf, sz, "%.0f HZ", hz);
    }
}

// Analytical static transfer function for real-time CAD oscilloscope / waveshaper plot
inline float eval_transfer_curve(float x, float drive, float crush, int32_t topo) noexcept {
    float y = x;
    const int32_t mode = std::clamp(topo, 0, 3);

    // 1. Wavefolder stage (active in BUCHLA FOLD and FULL ZERFALL, RMS-compensated)
    if (mode == TOPO_BUCHLA_FOLD || mode == TOPO_FULL_ZERFALL) {
        const float fold_amt = (mode == TOPO_BUCHLA_FOLD) ? drive : (drive * 0.65f);
        if (fold_amt > 0.005f) {
            const float gain = 1.0f + fold_amt * 4.8f;
            const float sym = fold_amt * 0.22f;
            const float fold_comp = 1.0f / (1.0f + fold_amt * 1.45f);
            const float folded = (std::tanh(std::sin((y * gain + sym) * 1.5707963f) * 1.20f)
                                - std::tanh(std::sin(sym * 1.5707963f) * 1.20f)) * fold_comp;
            const float blend = std::min(1.0f, fold_amt * 1.35f);
            y = y * (1.0f - blend) + folded * blend;
        }
    }

    // 2. Bit quantizer staircase (active in SP-1200 DAC and FULL ZERFALL, subtle in Tape/Fold if > 0)
    const float bit_scale = (mode == TOPO_SP1200_DAC || mode == TOPO_FULL_ZERFALL) ? 1.0f : 0.45f;
    const float eff_crush = crush * bit_scale;
    if (eff_crush > 0.004f) {
        const float eff_bits = std::clamp(crush_to_bits(eff_crush), 2.5f, 16.0f);
        const float levels = std::exp2(eff_bits - 1.0f);
        const float q = std::clamp(y, -1.5f, 1.5f) * levels;
        y = std::round(q) / levels;
    }

    // 3. Asymmetric magnetic tape saturation (true loudness-neutral RMS compensation)
    const float tape_drv = (mode == TOPO_SP1200_DAC) ? (drive * 0.55f) : drive;
    if (tape_drv > 0.003f) {
        const float pre = 1.0f + tape_drv * tape_drv * 4.5f;
        const float bias = tape_drv * 0.12f;
        const float dc = std::tanh(bias);
        const float comp = 1.0f / std::pow(pre, 0.78f);
        y = (std::tanh(y * pre + bias) - dc) * comp;
    }
    return std::clamp(y, -1.0f, 1.0f);
}

// Lock-free telemetry snapshot for CAD UI (Transfer cursor + 64-pt live output scope)
struct ZerfallTelemetry {
    static constexpr int kScopePts = 64;
    std::atomic<float> in_peak{0.0f};
    std::atomic<float> out_peak{0.0f};
    std::atomic<float> crackle_peak{0.0f};
    std::atomic<float> azimuth_ms{0.0f};
    std::atomic<float> scope[kScopePts]{};
};

// ============================================================================
// AethelZerfallDsp — Complete Berlin Degradation Console DSP Core
//
// Fuses three signature Aethel engines into one phase-clean, zero-alloc engine:
//   1. West-Coast Buchla Trigonometric Wavefolder (even/odd harmonic symmetry)
//   2. SP-1200 / Decimort Fractional SR Decimator + TPDF-Dithered Quantizer
//   3. Berlin Cassette Transport (Dual-LFO Catmull-Rom Wow/Flutter, Stereo
//      Azimuth Drift, Asymmetric Magnetic Tape Saturation, Oxide Hiss & Dust)
//   4. Cytomic ZDF SSM2044-Inspired Resonant Analog Output Filter + DC Blocker
// ============================================================================
class AethelZerfallDsp {
public:
    static constexpr uint32_t kDelaySize = 8192;
    static constexpr uint32_t kDelayMask = kDelaySize - 1;

    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 8000.0 && std::isfinite(sr)) ? static_cast<float>(sr) : 48000.0f;
        m_inv_sr = 1.0f / m_sr;
    }

    void reset() noexcept {
        m_buf_l.fill(0.0f);
        m_buf_r.fill(0.0f);
        m_wr = 0;
        m_wow_phase = 0.0f;
        m_flt_phase = 0.17f;
        m_hold_l = m_hold_r = 0.0f;
        m_phase_acc = 0.0f;
        m_ic1_l = m_ic2_l = 0.0f;
        m_ic1_r = m_ic2_r = 0.0f;
        m_dc_x_l = m_dc_y_l = 0.0f;
        m_dc_x_r = m_dc_y_r = 0.0f;
        m_fold_dc_l = m_fold_dc_r = 0.0f;
        m_az_side_lp1 = m_az_side_lp2 = 0.0f;
        m_hiss_lp_l = m_hiss_lp_r = 0.0f;
        m_hiss_hp_l = m_hiss_hp_r = 0.0f;
        m_crackle_env = 0.0f;
        m_dropout_env = 1.0f;
        m_noise_gate_env = 0.0f;
        m_rng = 0xA37E1C45u;
        m_scope_decim = 0;
        m_scope_idx = 0;
        m_scope_buf.fill(0.0f);
        m_last_crackle = 0.0f;
        m_last_azimuth_ms = 0.0f;
    }

    inline void process_sample(float in_l, float in_r,
                               float drive, float crush, float wobble,
                               float filter, float noise, float mix,
                               int32_t topology,
                               float &out_l, float &out_r) noexcept {
        const int32_t mode = std::clamp(topology, 0, 3);
        float yl = in_l;
        float yr = in_r;

        // --------------------------------------------------------------------
        // Signal-Gated Noise/Dither Envelope:
        //   Opens smoothly (~25 ms) above -66 dBFS and auto-mutes to exact
        //   0.0000 digital silence (~155 ms tau, squared curve -> dead silent <1s)!
        // --------------------------------------------------------------------
        const float sig_abs = std::max(std::abs(in_l), std::abs(in_r));
        const float gate_target = (sig_abs > 0.0005f) ? 1.0f : 0.0f; // -66 dBFS threshold
        const float gate_coeff = (gate_target > m_noise_gate_env)
            ? std::min(1.0f, 200.0f * m_inv_sr) // ~5 ms snappy click-free open
            : std::min(1.0f, 6.5f * m_inv_sr);  // ~155 ms natural fade to exact silence
        m_noise_gate_env = flush_denorm(m_noise_gate_env + gate_coeff * (gate_target - m_noise_gate_env));
        if (m_noise_gate_env < 1e-3f) m_noise_gate_env = 0.0f;
        const float gate_gain = m_noise_gate_env * m_noise_gate_env;

        // --------------------------------------------------------------------
        // Stage 1: West-Coast Buchla Wavefolder (RMS-compensated, zero jump!)
        // --------------------------------------------------------------------
        if (mode == TOPO_BUCHLA_FOLD || mode == TOPO_FULL_ZERFALL) {
            const float fold_amt = (mode == TOPO_BUCHLA_FOLD) ? drive : (drive * 0.65f);
            if (fold_amt > 0.005f) {
                const float gain = 1.0f + fold_amt * 4.8f;
                const float sym = fold_amt * 0.22f;
                const float fold_comp = 1.0f / (1.0f + fold_amt * 1.45f);
                const float fold_zero = std::tanh(std::sin(sym * 1.5707963f) * 1.20f) * fold_comp;
                float fl = std::tanh(std::sin((yl * gain + sym) * 1.5707963f) * 1.20f) * fold_comp - fold_zero;
                float fr = std::tanh(std::sin((yr * gain + sym) * 1.5707963f) * 1.20f) * fold_comp - fold_zero;
                // Smooth 1-pole DC blocker for asymmetric signal-dependent DC offset
                const float dc_a = std::clamp(120.0f * m_inv_sr, 0.0005f, 0.02f);
                m_fold_dc_l = flush_denorm(m_fold_dc_l + dc_a * (fl - m_fold_dc_l));
                m_fold_dc_r = flush_denorm(m_fold_dc_r + dc_a * (fr - m_fold_dc_r));
                fl -= m_fold_dc_l;
                fr -= m_fold_dc_r;
                const float blend = std::min(1.0f, fold_amt * 1.35f);
                yl = yl * (1.0f - blend) + fl * blend;
                yr = yr * (1.0f - blend) + fr * blend;
            }
        }

        // --------------------------------------------------------------------
        // Stage 2: SP-1200 Fractional Sample-Rate Decimation + TPDF Quantizer
        //   Sample-rate invariant: hits exact target Hz at 44.1k, 48k, AND HQ 2X (96k)!
        // --------------------------------------------------------------------
        const float dac_scale = (mode == TOPO_SP1200_DAC || mode == TOPO_FULL_ZERFALL) ? 1.0f : 0.45f;
        const float eff_crush = crush * dac_scale;
        if (eff_crush > 0.004f) {
            const float target_sr = crush_to_sample_rate_hz(eff_crush, 48000.0);
            const float sr_ratio = std::clamp(target_sr * m_inv_sr, 0.005f, 1.0f);
            m_phase_acc += sr_ratio;
            if (m_phase_acc >= 1.0f) {
                m_phase_acc -= 1.0f;
                if (m_phase_acc >= 1.0f) m_phase_acc = 0.0f;
                m_hold_l = yl;
                m_hold_r = yr;
            }
            yl = m_hold_l;
            yr = m_hold_r;

            const float eff_bits = std::clamp(crush_to_bits(eff_crush), 2.5f, 16.0f);
            const float levels = std::exp2(eff_bits - 1.0f);
            const float inv_levels = 1.0f / levels;
            // Signal-gated TPDF dither keeps tails musical while remaining 0.0000 silent when idle!
            const float dith_scale = 0.28f * inv_levels * gate_gain;
            const float dith_l = (dith_scale > 0.0f) ? ((rand_bipolar() + rand_bipolar()) * dith_scale) : 0.0f;
            const float dith_r = (dith_scale > 0.0f) ? ((rand_bipolar() + rand_bipolar()) * dith_scale) : 0.0f;
            yl = std::round(std::clamp(yl + dith_l, -1.5f, 1.5f) * levels) * inv_levels;
            yr = std::round(std::clamp(yr + dith_r, -1.5f, 1.5f) * levels) * inv_levels;
        } else {
            m_hold_l = yl;
            m_hold_r = yr;
        }

        // --------------------------------------------------------------------
        // Stage 3: Asymmetric Magnetic Tape Saturation (Loudness-Neutral RMS)
        //   (Tape Transport Wow/Flutter runs AFTER the Wet/Dry blend below
        //    so parallel saturation/crush NEVER comb-phases against dry!)
        // --------------------------------------------------------------------
        const float tape_drv = (mode == TOPO_SP1200_DAC) ? (drive * 0.55f) : drive;
        if (tape_drv > 0.003f) {
            const float pre = 1.0f + tape_drv * tape_drv * 4.5f;
            const float bias = tape_drv * 0.12f;
            const float dc = std::tanh(bias);
            const float comp = 1.0f / std::pow(pre, 0.78f);
            yl = (std::tanh(yl * pre + bias) - dc) * comp;
            yr = (std::tanh(yr * pre + bias) - dc) * comp;
        }

        // --------------------------------------------------------------------
        // Stage 5: Cytomic ZDF Analog Output Filter (SSM2044 / Tape Head)
        // --------------------------------------------------------------------
        const float fc = std::clamp(filter_norm_to_hz(filter), 60.0f, m_sr * 0.43f);
        const float g = std::tan(3.14159265359f * fc * m_inv_sr);
        // Subtle hardware head-bump / SSM2044 resonance scaled by topology & drive
        const float reso = (mode == TOPO_SP1200_DAC)
            ? (0.28f + drive * 0.30f)
            : ((mode == TOPO_BUCHLA_FOLD) ? (0.20f + drive * 0.25f) : (0.12f + drive * 0.18f));
        const float k = 2.0f - std::clamp(reso, 0.0f, 0.78f) * 1.75f;
        const float a1 = 1.0f / (1.0f + g * (g + k));
        const float a2 = g * a1;
        const float a3 = g * a2;

        const float v3_l = yl - m_ic2_l;
        const float v1_l = a1 * m_ic1_l + a2 * v3_l;
        const float v2_l = m_ic2_l + a2 * m_ic1_l + a3 * v3_l;
        m_ic1_l = flush_denorm(2.0f * v1_l - m_ic1_l);
        m_ic2_l = flush_denorm(2.0f * v2_l - m_ic2_l);

        const float v3_r = yr - m_ic2_r;
        const float v1_r = a1 * m_ic1_r + a2 * v3_r;
        const float v2_r = m_ic2_r + a2 * m_ic1_r + a3 * v3_r;
        m_ic1_r = flush_denorm(2.0f * v1_r - m_ic1_r);
        m_ic2_r = flush_denorm(2.0f * v2_r - m_ic2_r);

        yl = std::tanh(v2_l * 1.04f);
        yr = std::tanh(v2_r * 1.04f);

        // DC Blocker (~28 Hz gentle cassette sub cleanup)
        const float hp_r = 1.0f - std::clamp(175.0f * m_inv_sr, 0.0005f, 0.04f);
        const float hyl = yl - m_dc_x_l + hp_r * m_dc_y_l;
        m_dc_x_l = yl;
        m_dc_y_l = flush_denorm(hyl);
        const float hyr = yr - m_dc_x_r + hp_r * m_dc_y_r;
        m_dc_x_r = yr;
        m_dc_y_r = flush_denorm(hyr);
        yl = hyl;
        yr = hyr;

        // --------------------------------------------------------------------
        // Stage 6: Signal-Gated Stereo Oxide Hiss, Dust Crackle & Dropouts
        //   Uses m_noise_gate_env computed above -> exact 0.0000 on silence!
        // --------------------------------------------------------------------
        if (noise > 0.002f && gate_gain > 0.0f) {
            const float nl = rand_bipolar();
            const float nr = rand_bipolar();
            // Band-shaped tape air hiss (~2..9 kHz)
            m_hiss_lp_l = flush_denorm(m_hiss_lp_l + 0.42f * (nl - m_hiss_lp_l));
            m_hiss_lp_r = flush_denorm(m_hiss_lp_r + 0.42f * (nr - m_hiss_lp_r));
            m_hiss_hp_l = flush_denorm(m_hiss_hp_l + 0.14f * (m_hiss_lp_l - m_hiss_hp_l));
            m_hiss_hp_r = flush_denorm(m_hiss_hp_r + 0.14f * (m_hiss_lp_r - m_hiss_hp_r));
            const float hiss_gain = noise * noise * 0.036f * gate_gain;
            const float hiss_l = (m_hiss_lp_l - m_hiss_hp_l) * hiss_gain;
            const float hiss_r = (m_hiss_lp_r - m_hiss_hp_r) * hiss_gain;

            // Sparse vinyl / oxide dust pops
            const float trig = rand_bipolar();
            if (trig > (0.99945f - noise * 0.00050f)) {
                m_crackle_env = (0.3f + 0.7f * std::abs(nl)) * noise * 0.11f;
            }
            const float crack = m_crackle_env * (nl - nr) * 0.5f * gate_gain;
            m_crackle_env = flush_denorm(m_crackle_env * 0.78f);
            m_last_crackle = std::max(m_last_crackle * 0.999f, std::abs(crack) * 14.0f);

            // Subtle occasional magnetic tape oxide dropout dip at higher noise
            if (noise > 0.35f && trig < (-0.99965f + (noise - 0.35f) * 0.0004f)) {
                m_dropout_env = 1.0f - (noise - 0.35f) * 0.65f;
            }
            m_dropout_env += (1.0f - m_dropout_env) * (35.0f * m_inv_sr);

            yl = yl * m_dropout_env + hiss_l + crack;
            yr = yr * m_dropout_env + hiss_r - crack * 0.6f;
        } else {
            m_last_crackle *= 0.998f;
            m_dropout_env = 1.0f;
        }

        // Parallel Wet/Dry Mix BEFORE Tape Transport Delay -> ZERO comb-phasing at any Mix %!
        const float dry = 1.0f - mix;
        float mix_l = in_l * dry + yl * mix;
        float mix_r = in_r * dry + yr * mix;

        // Stage 7: Berlin Cassette Transport (Dual-LFO Wow/Flutter + Azimuth, scaled by Mix)
        m_buf_l[m_wr] = mix_l;
        m_buf_r[m_wr] = mix_r;

        const float wow_inc = 0.52f * m_inv_sr; // 0.52 Hz reel eccentricity
        const float flt_inc = 5.73f * m_inv_sr; // 5.73 Hz capstan flutter
        const float wow_l = std::sin(m_wow_phase * 6.2831853f);
        const float wow_r = std::sin((m_wow_phase + 0.045f) * 6.2831853f);
        const float flt_l = std::sin(m_flt_phase * 6.2831853f);
        const float flt_r = std::sin((m_flt_phase + 0.135f) * 6.2831853f);
        m_wow_phase += wow_inc;
        if (m_wow_phase >= 1.0f) m_wow_phase -= 1.0f;
        m_flt_phase += flt_inc;
        if (m_flt_phase >= 1.0f) m_flt_phase -= 1.0f;

        const float eff_wob = wobble * mix;
        if (eff_wob > 0.001f) {
            const float ms_to_smp = m_sr * 0.001f;
            const float wob_sq = eff_wob * eff_wob;
            const float base_ms = 1.6f + eff_wob * 7.5f;
            const float mod_l_ms = wow_l * (0.20f + wob_sq * 4.2f) + flt_l * (eff_wob * 0.72f);
            const float mod_r_ms = wow_r * (0.20f + wob_sq * 4.2f) + flt_r * (eff_wob * 0.72f);
            m_last_azimuth_ms = mod_r_ms - mod_l_ms;
            const float dl = std::max(2.0f, (base_ms + mod_l_ms) * ms_to_smp);
            const float dr = std::max(2.0f, (base_ms + mod_r_ms) * ms_to_smp);
            float wl = read_cubic(m_buf_l.data(), m_wr, dl);
            float wr_ = read_cubic(m_buf_r.data(), m_wr, dr);
            // Bass-Safe Azimuth Mono-Maker (2-pole 12 dB/oct Side HPF @ 145 Hz):
            // Keeps sub-bass phase dead-locked while upper tape azimuth drifts organically!
            const float w_mid  = 0.5f * (wl + wr_);
            const float w_side = 0.5f * (wl - wr_);
            const float c_az = 1.0f - std::exp(-6.2831853f * 145.0f * m_inv_sr);
            m_az_side_lp1 = flush_denorm(m_az_side_lp1 + c_az * (w_side - m_az_side_lp1));
            const float hp1 = w_side - m_az_side_lp1;
            m_az_side_lp2 = flush_denorm(m_az_side_lp2 + c_az * (hp1 - m_az_side_lp2));
            const float clean_side = hp1 - m_az_side_lp2;
            wl  = w_mid + clean_side;
            wr_ = w_mid - clean_side;
            const float fade = std::min(1.0f, eff_wob * 25.0f);
            out_l = mix_l * (1.0f - fade) + wl * fade;
            out_r = mix_r * (1.0f - fade) + wr_ * fade;
        } else {
            m_last_azimuth_ms = 0.0f;
            out_l = mix_l;
            out_r = mix_r;
        }
        m_wr = (m_wr + 1u) & kDelayMask;

        // Hot-input safe C1 console headroom ceiling (-0.3 dBFS = 0.966f) when wet is engaged;
        // bit-exact bypass at Mix=0 and bit-exact identity below 0.86!
        if (mix > 0.001f) {
            auto soft_ceil = [](float x) noexcept -> float {
                const float a = std::abs(x);
                if (a <= 0.86f) return x;
                return std::copysign(0.86f + 0.106f * std::tanh((a - 0.86f) / 0.106f), x);
            };
            out_l = soft_ceil(out_l);
            out_r = soft_ceil(out_r);
        }

        // Capture decimated oscilloscope waveform for CAD display
        if (++m_scope_decim >= 6) {
            m_scope_decim = 0;
            m_scope_buf[m_scope_idx] = 0.5f * (out_l + out_r);
            m_scope_idx = (m_scope_idx + 1) % ZerfallTelemetry::kScopePts;
        }
    }

    void publish_telemetry(ZerfallTelemetry &t, float in_pk, float out_pk) const noexcept {
        t.in_peak.store(in_pk, std::memory_order_relaxed);
        t.out_peak.store(out_pk, std::memory_order_relaxed);
        t.crackle_peak.store(std::clamp(m_last_crackle, 0.0f, 1.0f), std::memory_order_relaxed);
        t.azimuth_ms.store(m_last_azimuth_ms, std::memory_order_relaxed);
        for (int i = 0; i < ZerfallTelemetry::kScopePts; ++i) {
            const int idx = (m_scope_idx + i) % ZerfallTelemetry::kScopePts;
            t.scope[i].store(m_scope_buf[idx], std::memory_order_relaxed);
        }
    }

private:
    static inline float flush_denorm(float x) noexcept {
        return (std::abs(x) < 1e-12f) ? 0.0f : x;
    }

    inline float rand_bipolar() noexcept {
        m_rng ^= m_rng << 13;
        m_rng ^= m_rng >> 17;
        m_rng ^= m_rng << 5;
        return static_cast<float>(static_cast<int32_t>(m_rng)) * 4.65661287e-10f;
    }

    static inline float read_cubic(const float *buf, uint32_t wr, float d) noexcept {
        const float dc = std::clamp(d, 2.0f, static_cast<float>(kDelaySize - 4));
        const uint32_t di = static_cast<uint32_t>(dc);
        const float f = dc - static_cast<float>(di);
        const float y0 = buf[(wr - di + 1u) & kDelayMask];
        const float y1 = buf[(wr - di)      & kDelayMask];
        const float y2 = buf[(wr - di - 1u) & kDelayMask];
        const float y3 = buf[(wr - di - 2u) & kDelayMask];
        const float c0 = y1;
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * f + c2) * f + c1) * f + c0;
    }

    float m_sr{48000.0f};
    float m_inv_sr{1.0f / 48000.0f};

    std::array<float, kDelaySize> m_buf_l{};
    std::array<float, kDelaySize> m_buf_r{};
    uint32_t m_wr{0};

    float m_wow_phase{0.0f}, m_flt_phase{0.17f};
    float m_hold_l{0.0f}, m_hold_r{0.0f}, m_phase_acc{0.0f};
    float m_ic1_l{0.0f}, m_ic2_l{0.0f}, m_ic1_r{0.0f}, m_ic2_r{0.0f};
    float m_dc_x_l{0.0f}, m_dc_y_l{0.0f}, m_dc_x_r{0.0f}, m_dc_y_r{0.0f};
    float m_fold_dc_l{0.0f}, m_fold_dc_r{0.0f};
    float m_az_side_lp1{0.0f}, m_az_side_lp2{0.0f};
    float m_hiss_lp_l{0.0f}, m_hiss_lp_r{0.0f}, m_hiss_hp_l{0.0f}, m_hiss_hp_r{0.0f};
    float m_crackle_env{0.0f}, m_dropout_env{1.0f}, m_noise_gate_env{0.0f};
    uint32_t m_rng{0xA37E1C45u};

    int m_scope_decim{0};
    int m_scope_idx{0};
    std::array<float, ZerfallTelemetry::kScopePts> m_scope_buf{};
    float m_last_crackle{0.0f};
    float m_last_azimuth_ms{0.0f};
};

} // namespace aethel_zerfall
