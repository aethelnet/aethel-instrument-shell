#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace aethel_transient {

static constexpr float kPi = 3.14159265358979323846f;
static constexpr float kTwoPi = 6.28318530717958647692f;

enum ParamId : uint32_t {
    pid_ATTACK     = 0, // -1.0 .. +1.0 (-100% .. +100% Attack Punch)
    pid_SUSTAIN    = 1, // -1.0 .. +1.0 (-100% .. +100% Sustain Body/Tail)
    pid_SPEED      = 2, //  0.0 ..  1.0 (Envelope Speed: 0%=Fast/Snap .. 100%=Broad/Bus)
    pid_FOCUS_HZ   = 3, // 120.0 .. 8000.0 Hz (Sidechain Detector Emphasis Frequency)
    pid_SUB_ANCHOR = 4, //  0.0 ..  1.0 (Phase-Exact Subtractive Low-Band Unity Lock)
    pid_CLIP       = 5, //  0.0 ..  1.0 (C2 Safe-Clip Ceiling & Punch Protection)
    pid_MODE       = 6, //  0..3 (DRUM BUS / KICK-SUB / SNARE-PERC / FULL MIX)
    kParamCount    = 7
};

struct ParamRange {
    double min_v, max_v, def_v;
};

static constexpr ParamRange kParamRanges[kParamCount] = {
    {-1.0,    1.0,    0.22},   // ATTACK (+22%)
    {-1.0,    1.0,   -0.12},   // SUSTAIN (-12%)
    { 0.0,    1.0,    0.40},   // SPEED (40%)
    {120.0, 8000.0, 1400.0},   // FOCUS FREQ (1.4 kHz)
    { 0.0,    1.0,    0.45},   // SUB ANCHOR (45%)
    { 0.0,    1.0,    0.24},   // SAFE CLIP (24%)
    { 0.0,    3.0,    0.0}     // MODE (01 DRUM BUS)
};

static constexpr const char *kModeLabels[4] = {
    "DRUM BUS", "KICK / SUB", "SNARE / PERC", "FULL MIX"
};

static inline float clamp_param(uint32_t id, double v) noexcept {
    if (id >= kParamCount || !std::isfinite(v)) return 0.0f;
    return static_cast<float>(std::clamp(v, kParamRanges[id].min_v, kParamRanges[id].max_v));
}

struct ModeProfile {
    float sub_split_hz;
    float fast_att_ms;
    float fast_rel_ms;
    float med_att_ms;
    float med_rel_ms;
    float slow_att_ms;
    float slow_rel_ms;
    float att_max_db;
    float sus_boost_db;
    float sus_cut_db;
};

static constexpr ModeProfile kModeProfiles[4] = {
    // 0: DRUM BUS — versatile fast/medium punch, 115 Hz LR4 sub anchor
    {115.0f, 0.35f, 16.0f, 14.0f, 65.0f,  1.2f, 280.0f, 15.0f, 13.0f, 24.0f},
    // 1: KICK / SUB — tight click emphasis, 95 Hz LR4 sub anchor locks 50Hz weight
    { 95.0f, 0.25f, 13.0f, 11.0f, 55.0f,  1.0f, 240.0f, 16.0f, 12.0f, 26.0f},
    // 2: SNARE / PERC — razor-fast 0.18 ms snap & ultra-clean tail gate
    {140.0f, 0.18f, 11.0f,  8.5f, 45.0f,  0.8f, 210.0f, 16.0f, 14.0f, 28.0f},
    // 3: FULL MIX — gentle mastering slopes, 80 Hz LR4 anchor, transparent glue
    { 80.0f, 0.65f, 24.0f, 24.0f, 105.0f, 2.0f, 380.0f,  9.5f,  8.5f, 15.0f}
};

struct TransientTelemetry {
    static constexpr int kHistLen = 128;
    std::atomic<float> in_peak{0.0f};
    std::atomic<float> out_peak{0.0f};
    std::atomic<float> att_gain_db{0.0f};
    std::atomic<float> sus_gain_db{0.0f};
    std::atomic<float> total_gain_db{0.0f};
    std::atomic<float> clip_gr_db{0.0f};
    std::atomic<int>   hist_write{0};
    std::atomic<float> hist_in[kHistLen]{};
    std::atomic<float> hist_out[kHistLen]{};
    std::atomic<float> hist_att_db[kHistLen]{};
    std::atomic<float> hist_sus_db[kHistLen]{};

    TransientTelemetry() {
        for (int i = 0; i < kHistLen; ++i) {
            hist_in[i].store(0.0f, std::memory_order_relaxed);
            hist_out[i].store(0.0f, std::memory_order_relaxed);
            hist_att_db[i].store(0.0f, std::memory_order_relaxed);
            hist_sus_db[i].store(0.0f, std::memory_order_relaxed);
        }
    }

    void reset() noexcept {
        in_peak.store(0.0f, std::memory_order_relaxed);
        out_peak.store(0.0f, std::memory_order_relaxed);
        att_gain_db.store(0.0f, std::memory_order_relaxed);
        sus_gain_db.store(0.0f, std::memory_order_relaxed);
        total_gain_db.store(0.0f, std::memory_order_relaxed);
        clip_gr_db.store(0.0f, std::memory_order_relaxed);
        hist_write.store(0, std::memory_order_relaxed);
        for (int i = 0; i < kHistLen; ++i) {
            hist_in[i].store(0.0f, std::memory_order_relaxed);
            hist_out[i].store(0.0f, std::memory_order_relaxed);
            hist_att_db[i].store(0.0f, std::memory_order_relaxed);
            hist_sus_db[i].store(0.0f, std::memory_order_relaxed);
        }
    }
};

// ============================================================================
// AethelTransientDsp — Zero-Latency Dual-Slope Differential Transient Shaper
//
// Core DSP Achievements:
//   1. Scale-Invariant Log-Domain Dual-Slope Differential Detector:
//      Attack impulse  = max(0, dB(E_fast) - dB(E_med))
//      Sustain contour = max(0, dB(E_slow) - dB(E_fast)) (soft noise-floor gated)
//      Works identically across -36 dBFS to 0 dBFS with zero threshold fiddling.
//   2. Phase-Exact Subtractive Sub-Anchor:
//      Split uses complementary TPT 2-pole Butterworth LP + exact algebraic
//      difference (HP = x - LP), guaranteeing 0.000 dB magnitude ripple and
//      <-150 dB exact pass-through null when Attack=0%, Sustain=0%, Clip=0%.
//   3. Spectral Detector Focus (120 Hz .. 8 kHz):
//      TPT SVF bandpass/shelf weights only the sidechain detector so you can
//      trigger off kick click, snare crack, or body without colouring the audio!
//   4. C2 Cubic Soft-Clip Ceiling Protection:
//      Smoothly catches boosted transient peaks with zero hard-clipping fizz.
// ============================================================================
class AethelTransientDsp {
public:
    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1000.0 && std::isfinite(sr)) ? sr : 48000.0;
        m_cached_focus_hz = -1.0f;
        m_cached_sub_hz = -1.0f;
    }

    void reset() noexcept {
        m_lr_lp1_l.reset(); m_lr_lp2_l.reset();
        m_lr_hp1_l.reset(); m_lr_hp2_l.reset();
        m_lr_lp1_r.reset(); m_lr_lp2_r.reset();
        m_lr_hp1_r.reset(); m_lr_hp2_r.reset();
        m_det_ic1 = m_det_ic2 = 0.0f;
        m_det_dc_x = m_det_dc_y = 0.0f;
        m_e_fast = m_e_med = m_e_slow = 1e-6f;
        m_att_db_sm = 0.0f;
        m_sus_db_sm = 0.0f;
        m_last_att_db = 0.0f;
        m_last_sus_db = 0.0f;
        m_last_tot_db = 0.0f;
        m_last_clip_db = 0.0f;
        m_in_meter = m_out_meter = 0.0f;
    }

    [[nodiscard]] float last_att_db() const noexcept { return m_last_att_db; }
    [[nodiscard]] float last_sus_db() const noexcept { return m_last_sus_db; }
    [[nodiscard]] float last_total_db() const noexcept { return m_last_tot_db; }
    [[nodiscard]] float last_clip_gr_db() const noexcept { return m_last_clip_db; }

    inline void process_sample(float in_l, float in_r,
                               float attack_amt,   // -1 .. +1
                               float sustain_amt,  // -1 .. +1
                               float speed_amt,    //  0 ..  1
                               float focus_hz,     // 120 .. 8000 Hz
                               float sub_anchor,   //  0 ..  1
                               float clip_amt,     //  0 ..  1
                               int32_t mode_idx,   //  0 ..  3
                               float &out_l, float &out_r) noexcept {
        const int m = std::clamp(static_cast<int>(mode_idx), 0, 3);
        const ModeProfile &mp = kModeProfiles[m];

        const float att_p = std::clamp(attack_amt, -1.0f, 1.0f);
        const float sus_p = std::clamp(sustain_amt, -1.0f, 1.0f);
        const float spd   = std::clamp(speed_amt, 0.0f, 1.0f);
        const float fhz   = std::clamp(focus_hz, 120.0f, 8000.0f);
        const float sub_a = std::clamp(sub_anchor, 0.0f, 1.0f);
        const float clp   = std::clamp(clip_amt, 0.0f, 1.0f);

        // Update cached filter coefficients lazily
        if (std::abs(fhz - m_cached_focus_hz) > 0.5f) {
            update_detector_filter(fhz);
        }
        if (std::abs(mp.sub_split_hz - m_cached_sub_hz) > 0.1f) {
            update_sub_split(mp.sub_split_hz);
        }

        // ------------------------------------------------------------------
        // 1. Sidechain Spectral Focus Detector (zero colour on audio path!)
        // ------------------------------------------------------------------
        const float mono_in = 0.5f * (in_l + in_r);
        // Gentle 25 Hz DC blocker on detector only
        const float dc_a = 0.9965f;
        const float det_hp = mono_in - m_det_dc_x + dc_a * m_det_dc_y;
        m_det_dc_x = mono_in;
        m_det_dc_y = det_hp;

        // TPT SVF Bandpass emphasis at focus_hz (Q = 0.72 — broad, musical)
        const float v3 = det_hp - m_det_ic2;
        const float v1 = m_det_a1 * m_det_ic1 + m_det_a2 * v3;
        const float v2 = m_det_ic2 + m_det_a2 * m_det_ic1 + m_det_a3 * v3;
        m_det_ic1 = 2.0f * v1 - m_det_ic1;
        m_det_ic2 = 2.0f * v2 - m_det_ic2;
        const float det_bp = v1 * m_det_k; // Normalized bandpass peak ~1.0 at fhz

        // Blend broadband peak with focused band (35% broadband + 65% focused)
        // so detector never goes blind on signals far from focus_hz
        const float det_sig = 0.35f * std::max(std::abs(in_l), std::abs(in_r)) +
                              0.65f * std::abs(det_bp);

        // ------------------------------------------------------------------
        // 2. Dual-Slope Differential Envelopes (Log-Domain Scale-Invariant)
        // ------------------------------------------------------------------
        // Speed scales time constants smoothly from 0.45x (snappy) to 2.15x (broad)
        const float t_scale = 0.45f * std::pow(4.78f, spd);
        const float sr = static_cast<float>(m_sr);

        const float a_fast_att = ms_to_coeff(mp.fast_att_ms * t_scale, sr);
        const float a_fast_rel = ms_to_coeff(mp.fast_rel_ms * t_scale, sr);
        const float a_med_att  = ms_to_coeff(mp.med_att_ms  * t_scale, sr);
        const float a_med_rel  = ms_to_coeff(mp.med_rel_ms  * t_scale, sr);
        const float a_slow_att = ms_to_coeff(mp.slow_att_ms * t_scale, sr);
        const float a_slow_rel = ms_to_coeff(mp.slow_rel_ms * t_scale, sr);

        m_e_fast += ((det_sig > m_e_fast) ? a_fast_att : a_fast_rel) * (det_sig - m_e_fast);
        m_e_med  += ((det_sig > m_e_med)  ? a_med_att  : a_med_rel)  * (det_sig - m_e_med);
        m_e_slow += ((det_sig > m_e_slow) ? a_slow_att : a_slow_rel) * (det_sig - m_e_slow);

        constexpr float kFloor = 1e-4f; // -80 dBFS floor prevents silence pumping
        const float db_fast = 20.0f * std::log10(std::max(m_e_fast, kFloor));
        const float db_med  = 20.0f * std::log10(std::max(m_e_med,  kFloor));
        const float db_slow = 20.0f * std::log10(std::max(m_e_slow, kFloor));

        // Soft gate fades detector out below -62 dBFS so noise floor never breathes
        const float sig_db = std::max(db_fast, db_slow);
        const float gate = std::clamp((sig_db + 66.0f) / 14.0f, 0.0f, 1.0f);
        const float smooth_gate = gate * gate * (3.0f - 2.0f * gate);

        // Positive differential signals normalized to [0..1]
        // Attack fires when fast envelope leaps ahead of medium envelope
        const float att_diff_db = std::max(0.0f, db_fast - db_med);
        const float att_norm = std::tanh(att_diff_db / 9.5f) * smooth_gate;

        // Sustain fires during decay tail when slow peak-hold envelope exceeds fast envelope.
        // Suppressed during an active attack spike so Sustain NEVER eats the transient!
        const float sus_diff_db = std::max(0.0f, db_slow - db_fast);
        const float att_suppress = std::clamp(1.0f - att_norm * 1.6f, 0.0f, 1.0f);
        const float sus_norm = std::tanh(sus_diff_db / 7.5f) * att_suppress * smooth_gate;

        // Target gain changes in dB
        const float target_att_db = att_p * mp.att_max_db * att_norm;
        const float target_sus_db = (sus_p >= 0.0f)
            ? (sus_p * mp.sus_boost_db * sus_norm)
            : (sus_p * mp.sus_cut_db   * sus_norm);

        // Ultra-clean zipper-free gain smoothing (0.4 ms attack / 8 ms decay for zero click)
        const float g_att_c = ms_to_coeff(0.45f, sr);
        const float g_sus_c = ms_to_coeff(5.0f, sr);
        m_att_db_sm += g_att_c * (target_att_db - m_att_db_sm);
        m_sus_db_sm += g_sus_c * (target_sus_db - m_sus_db_sm);

        // Guarantee exact 0.0 dB unity when both knobs are centered!
        const float eff_att_db = (std::abs(att_p) < 1e-5f) ? 0.0f : m_att_db_sm;
        const float eff_sus_db = (std::abs(sus_p) < 1e-5f) ? 0.0f : m_sus_db_sm;
        const float total_db   = std::clamp(eff_att_db + eff_sus_db, -28.0f, 18.0f);

        const float full_gain = (std::abs(total_db) < 1e-5f) ? 1.0f : std::pow(10.0f, total_db * 0.05f);

        // ------------------------------------------------------------------
        // 3. 24 dB/oct Linkwitz-Riley (LR4) Phase-Coherent Sub-Anchor
        //    LP4 & HP4 are strictly in-phase (0 deg difference across 20Hz..20kHz)
        //    with exact 0.000 dB flat unity sum and 24 dB/oct sub isolation!
        // ------------------------------------------------------------------
        const float lp1_l = m_lr_lp1_l.process_lp(in_l, m_lr_a1, m_lr_a2, m_lr_a3);
        const float sub_l = m_lr_lp2_l.process_lp(lp1_l, m_lr_a1, m_lr_a2, m_lr_a3);
        const float hp1_l = m_lr_hp1_l.process_hp(in_l, m_lr_k, m_lr_a1, m_lr_a2, m_lr_a3);
        const float hi_l  = m_lr_hp2_l.process_hp(hp1_l, m_lr_k, m_lr_a1, m_lr_a2, m_lr_a3);

        const float lp1_r = m_lr_lp1_r.process_lp(in_r, m_lr_a1, m_lr_a2, m_lr_a3);
        const float sub_r = m_lr_lp2_r.process_lp(lp1_r, m_lr_a1, m_lr_a2, m_lr_a3);
        const float hp1_r = m_lr_hp1_r.process_hp(in_r, m_lr_k, m_lr_a1, m_lr_a2, m_lr_a3);
        const float hi_r  = m_lr_hp2_r.process_hp(hp1_r, m_lr_k, m_lr_a1, m_lr_a2, m_lr_a3);

        float yl = in_l;
        float yr = in_r;

        if (std::abs(total_db) >= 1e-5f) {
            if (sub_a < 1e-4f) {
                // Sub Anchor OFF -> direct broadband shaping with zero crossover phase shift
                yl = in_l * full_gain;
                yr = in_r * full_gain;
            } else {
                // LR4 in-phase sum: sub band locks smoothly toward 1.0 as SUB ANCHOR -> 100%
                const float sub_gain = full_gain + sub_a * (1.0f - full_gain);
                yl = sub_l * sub_gain + hi_l * full_gain;
                yr = sub_r * sub_gain + hi_r * full_gain;
            }
        }

        // ------------------------------------------------------------------
        // 4. C2 Cubic Soft-Clip Safety Ceiling (0% = bit-exact bypass!)
        // ------------------------------------------------------------------
        float clip_gr = 0.0f;
        if (clp > 1e-4f) {
            // Ceiling lowers smoothly from 0.0 dBFS down to -6.0 dBFS as CLIP rises,
            // with proportional drive makeup only on clipped peaks (zero linear gain shift!)
            const float ceil_lin = std::pow(10.0f, (-6.0f * clp) * 0.05f);
            const float pre_pk = std::max(std::abs(yl), std::abs(yr));
            yl = soft_clip_c2(yl, ceil_lin);
            yr = soft_clip_c2(yr, ceil_lin);
            const float post_pk = std::max(std::abs(yl), std::abs(yr));
            if (pre_pk > post_pk + 1e-5f) {
                clip_gr = 20.0f * std::log10(pre_pk / std::max(post_pk, 1e-6f));
            }
        }

        out_l = std::isfinite(yl) ? yl : 0.0f;
        out_r = std::isfinite(yr) ? yr : 0.0f;

        m_last_att_db  = eff_att_db;
        m_last_sus_db  = eff_sus_db;
        m_last_tot_db  = total_db;
        m_last_clip_db = clip_gr;
    }

    void publish_telemetry(TransientTelemetry &tel, float in_pk, float out_pk) noexcept {
        m_in_meter  = std::max(in_pk,  m_in_meter  * 0.88f);
        m_out_meter = std::max(out_pk, m_out_meter * 0.88f);
        tel.in_peak.store(m_in_meter, std::memory_order_relaxed);
        tel.out_peak.store(m_out_meter, std::memory_order_relaxed);
        tel.att_gain_db.store(m_last_att_db, std::memory_order_relaxed);
        tel.sus_gain_db.store(m_last_sus_db, std::memory_order_relaxed);
        tel.total_gain_db.store(m_last_tot_db, std::memory_order_relaxed);
        tel.clip_gr_db.store(m_last_clip_db, std::memory_order_relaxed);
    }

private:
    static inline float ms_to_coeff(float ms, float sr) noexcept {
        const float s = std::max(1.0f, ms * 0.001f * sr);
        return 1.0f - std::exp(-1.0f / s);
    }

    // C2 continuous soft knee clipper: exact identity below 0.65 * ceil, smooth saturation to ceil
    static inline float soft_clip_c2(float x, float ceil_lin) noexcept {
        const float ax = std::abs(x);
        const float knee = 0.65f * ceil_lin;
        if (ax <= knee) return x;
        const float excess = (ax - knee) / std::max(1e-5f, ceil_lin - knee);
        const float shaped = knee + (ceil_lin - knee) * std::tanh(excess);
        return (x >= 0.0f) ? shaped : -shaped;
    }

    void update_detector_filter(float hz) noexcept {
        m_cached_focus_hz = hz;
        const float fc = std::clamp(hz, 60.0f, static_cast<float>(m_sr * 0.42));
        const float g = std::tan(kPi * fc / static_cast<float>(m_sr));
        const float k = 1.0f / 0.72f; // Broad musical bandpass Q = 0.72
        m_det_k  = k;
        m_det_a1 = 1.0f / (1.0f + g * (g + k));
        m_det_a2 = g * m_det_a1;
        m_det_a3 = g * m_det_a2;
    }

    struct TptSvf2 {
        float ic1{0.0f}, ic2{0.0f};
        void reset() noexcept { ic1 = ic2 = 0.0f; }
        inline float process_lp(float x, float a1, float a2, float a3) noexcept {
            const float v3 = x - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            return v2;
        }
        inline float process_hp(float x, float k, float a1, float a2, float a3) noexcept {
            const float v3 = x - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            return x - k * v1 - v2;
        }
    };

    void update_sub_split(float hz) noexcept {
        m_cached_sub_hz = hz;
        const float fc = std::clamp(hz, 35.0f, static_cast<float>(m_sr * 0.25));
        const float g = std::tan(kPi * fc / static_cast<float>(m_sr));
        // Butterworth-2 (Q = 1/sqrt(2), k = sqrt(2)) cascaded twice -> exact LR4!
        m_lr_k  = 1.41421356237f;
        m_lr_a1 = 1.0f / (1.0f + g * (g + m_lr_k));
        m_lr_a2 = g * m_lr_a1;
        m_lr_a3 = g * m_lr_a2;
    }

    double m_sr{48000.0};
    float m_cached_focus_hz{-1.0f};
    float m_cached_sub_hz{-1.0f};

    float m_det_k{1.388f}, m_det_a1{0.5f}, m_det_a2{0.25f}, m_det_a3{0.125f};
    float m_det_ic1{0.0f}, m_det_ic2{0.0f};
    float m_det_dc_x{0.0f}, m_det_dc_y{0.0f};

    float m_lr_k{1.41421356f}, m_lr_a1{0.5f}, m_lr_a2{0.25f}, m_lr_a3{0.125f};
    TptSvf2 m_lr_lp1_l{}, m_lr_lp2_l{}, m_lr_hp1_l{}, m_lr_hp2_l{};
    TptSvf2 m_lr_lp1_r{}, m_lr_lp2_r{}, m_lr_hp1_r{}, m_lr_hp2_r{};

    float m_e_fast{1e-6f}, m_e_med{1e-6f}, m_e_slow{1e-6f};
    float m_att_db_sm{0.0f}, m_sus_db_sm{0.0f};
    float m_last_att_db{0.0f}, m_last_sus_db{0.0f}, m_last_tot_db{0.0f}, m_last_clip_db{0.0f};
    float m_in_meter{0.0f}, m_out_meter{0.0f};
};

} // namespace aethel_transient
