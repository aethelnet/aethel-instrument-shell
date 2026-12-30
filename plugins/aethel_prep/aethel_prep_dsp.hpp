#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace aethel_prep {

enum ParamIds : uint32_t {
    pid_SUB_HZ   = 0, // Sub Cleanup HPF + Bass Mono-Maker (20..200 Hz, <22Hz = bypassed)
    pid_MUD      = 1, // Dynamic + Static Boxiness/Mud Repair (0..1)
    pid_HARSH    = 2, // Dynamic Harshness / Ear-Fatigue Tamer (0..1)
    pid_TILT     = 3, // Spectral Tilt + Silky Air Shelf (-1..+1)
    pid_CONTROL  = 4, // 1-Knob Continuous-Time ODE Leveler (0..1, auto-gain matched)
    pid_CLIP     = 5, // Loudness-Matched Density & Safety Soft-Clipper (0..1)
    pid_PROFILE  = 6  // Track Role Profile (0=DRUM, 1=BASS, 2=SYNTH, 3=MASTER)
};

constexpr uint32_t kParamCount = 7;

enum PrepProfile : int32_t {
    PROF_DRUM   = 0,
    PROF_BASS   = 1,
    PROF_SYNTH  = 2,
    PROF_MASTER = 3
};

struct ParamRange {
    float min_v;
    float max_v;
    float def_v;
};

constexpr ParamRange kParamRanges[kParamCount] = {
    { 20.0f, 200.0f, 32.0f}, // pid_SUB_HZ
    {  0.0f,   1.0f,  0.22f},// pid_MUD
    {  0.0f,   1.0f,  0.20f},// pid_HARSH
    { -1.0f,   1.0f,  0.10f},// pid_TILT
    {  0.0f,   1.0f,  0.28f},// pid_CONTROL
    {  0.0f,   1.0f,  0.18f},// pid_CLIP
    {  0.0f,   3.0f,  0.0f}  // pid_PROFILE (Default: DRUM / PERC)
};

static constexpr const char *kProfileLabels[4] = {
    "DRUM / PERC",
    "BASS / SUB",
    "SYNTH / PAD",
    "MASTER / BUS"
};

struct ProfileTuning {
    float mud_hz;
    float mud_q;
    float harsh_hz;
    float harsh_q;
    float ode_atk_ms;
    float ode_rel_ms;
    float ode_ratio;
};

static constexpr ProfileTuning kProfileTunings[4] = {
    {320.0f, 1.35f, 4600.0f, 1.45f, 14.0f,  85.0f, 3.6f}, // DRUM / PERC
    {220.0f, 1.40f, 2800.0f, 1.30f, 18.0f, 120.0f, 4.0f}, // BASS / SUB
    {280.0f, 1.10f, 3600.0f, 1.35f, 22.0f, 160.0f, 3.0f}, // SYNTH / PAD
    {250.0f, 1.00f, 4200.0f, 1.20f, 28.0f, 210.0f, 2.2f}  // MASTER / BUS
};

inline float clamp_param(uint32_t id, double val) noexcept {
    if (id >= kParamCount || !std::isfinite(val)) {
        return (id < kParamCount) ? kParamRanges[id].def_v : 0.0f;
    }
    if (id == pid_PROFILE) {
        return static_cast<float>(std::clamp(static_cast<int32_t>(std::round(val)), 0, 3));
    }
    return std::clamp(static_cast<float>(val), kParamRanges[id].min_v, kParamRanges[id].max_v);
}

// Analytical magnitude response (in dB) of the Prep EQ stages for real-time CAD plot overlay
inline float eval_prep_eq_db(float f_hz, float sub_hz, float mud_db, float harsh_db,
                             float tilt_norm, int32_t profile) noexcept {
    const auto &pt = kProfileTunings[std::clamp(profile, 0, 3)];
    float db = 0.0f;

    // 1. 2nd-order Butterworth HPF
    if (sub_hz > 22.0f) {
        const float r = sub_hz / std::max(10.0f, f_hz);
        const float r4 = r * r * r * r;
        db += -10.0f * std::log10(1.0f + r4);
    }

    // Helper: analytical bell magnitude in dB
    auto bell_db = [](float f, float fc, float q, float gain_db) -> float {
        if (std::abs(gain_db) < 0.02f) return 0.0f;
        const float u = std::log2(std::max(10.0f, f) / std::max(10.0f, fc));
        const float bw = 1.0f / std::max(0.25f, q);
        const float w = std::exp(-2.7725887f * (u * u) / (bw * bw));
        return gain_db * w;
    };

    // 2. Dynamic + Static Mud Bell
    db += bell_db(f_hz, pt.mud_hz, pt.mud_q, mud_db);
    // 3. Dynamic Harshness Bell
    db += bell_db(f_hz, pt.harsh_hz, pt.harsh_q, harsh_db);

    // 4. Spectral Tilt (850 Hz seesaw) + Air Shelf (10.5 kHz)
    if (std::abs(tilt_norm) > 0.005f) {
        const float oct = std::log2(std::max(20.0f, f_hz) / 850.0f);
        const float shelf = std::tanh(oct * 0.65f);
        db += shelf * (tilt_norm * 4.2f);
        if (tilt_norm > 0.0f) {
            const float air_u = std::clamp((std::log2(std::max(20.0f, f_hz) / 5500.0f)) * 0.6f, 0.0f, 1.0f);
            db += air_u * air_u * (tilt_norm * 2.2f);
        }
    }
    return std::clamp(db, -24.0f, 18.0f);
}

struct PrepTelemetry {
    std::atomic<float> in_peak{0.0f};
    std::atomic<float> out_peak{0.0f};
    std::atomic<float> mud_cut_db{0.0f};
    std::atomic<float> harsh_cut_db{0.0f};
    std::atomic<float> ode_gr_db{0.0f};
    std::atomic<float> clip_gr_db{0.0f};
};

// ============================================================================
// AethelPrepDsp — Surgical Track-Prep & Repair Console Core
//
// Zero-latency, zero-alloc C++20 engine combining 5 calibrated repair stages:
//   1. Sub Cleanup (2nd-order ZDF Butterworth HPF + Side-Only Bass Mono-Maker)
//   2. Dynamic + Static Mud/Boxiness Repair (Cytomic SVF Bell)
//   3. Dynamic Harshness / Ear-Fatigue Tamer (Bandpass-Detected Cytomic Bell)
//   4. Analog Spectral Tilt + Silky Air Shelf (Cytomic Low/High Shelf Pair)
//   5. Continuous-Time ODE Leveler (auto-gain) + C2-Smooth Safety Soft-Clipper
// ============================================================================
class AethelPrepDsp {
public:
    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 8000.0 && std::isfinite(sr)) ? static_cast<float>(sr) : 48000.0f;
        m_inv_sr = 1.0f / m_sr;
        m_ctrl_div = 0; // force immediate coeff update
    }

    void reset() noexcept {
        m_hpf_l = {}; m_hpf_r = {}; m_side_hpf = {};
        m_mud_det = {}; m_mud_l = {}; m_mud_r = {};
        m_hrs_det = {}; m_hrs_l = {}; m_hrs_r = {};
        m_tilt_lo_l = {}; m_tilt_lo_r = {};
        m_tilt_hi_l = {}; m_tilt_hi_r = {};
        m_mud_env = 0.0f; m_hrs_env = 0.0f; m_bb_env = 0.0f;
        m_ode_env = 0.0f; m_ode_gr_lin = 1.0f;
        m_last_mud_db = 0.0f; m_last_hrs_db = 0.0f;
        m_last_ode_gr_db = 0.0f; m_last_clip_gr_db = 0.0f;
        m_ctrl_div = 0;
    }

    inline void process_sample(float in_l, float in_r,
                               float sub_hz, float mud_amt, float harsh_amt,
                               float tilt_norm, float control_amt, float clip_amt,
                               int32_t profile,
                               float &out_l, float &out_r) noexcept {
        const int32_t prof = std::clamp(profile, 0, 3);
        const auto &pt = kProfileTunings[prof];
        float yl = in_l;
        float yr = in_r;

        // Recompute static/dynamic filter coefficients every 16 samples (~0.33 ms @ 48 kHz -> ultra-low CPU!)
        if (--m_ctrl_div <= 0) {
            m_ctrl_div = 16;
            update_filter_coeffs(sub_hz, mud_amt, harsh_amt, tilt_norm, pt);
        }

        // --------------------------------------------------------------------
        // Stage 1: Sub Cleanup (2nd-Order Butterworth HPF + Side Bass Mono-Maker)
        // --------------------------------------------------------------------
        if (sub_hz > 22.0f) {
            yl = m_hpf_l.process_hp(yl, m_c_hpf);
            yr = m_hpf_r.process_hp(yr, m_c_hpf);
            // Mono-maker: high-pass the Side channel at 2.2x sub_hz (tightens sub stereo focus!)
            const float mid  = 0.5f * (yl + yr);
            const float side = m_side_hpf.process_hp(0.5f * (yl - yr), m_c_side_hpf);
            yl = mid + side;
            yr = mid - side;
        }

        // --------------------------------------------------------------------
        // Stage 2: Scale-Invariant Dynamic + Static Mud / Boxiness Repair
        //   Tracks broadband reference (m_bb_env) so driving hot input gain into
        //   PREP NEVER over-scoops mids — only true spectral buildup gets tamed!
        // --------------------------------------------------------------------
        const float mono = 0.5f * (yl + yr);
        const float bb_abs = std::abs(mono);
        const float bb_c = (bb_abs > m_bb_env)
            ? std::min(1.0f, 55.0f * m_inv_sr)  // ~18 ms broadband attack
            : std::min(1.0f, 7.0f * m_inv_sr);  // ~140 ms broadband release
        m_bb_env = flush_denorm(m_bb_env + bb_c * (bb_abs - m_bb_env));

        const float mud_bp = m_mud_det.process_bp(mono, m_c_mud_det);
        const float mud_abs = std::abs(mud_bp);
        const float mud_c = (mud_abs > m_mud_env)
            ? std::min(1.0f, 90.0f * m_inv_sr)  // ~11 ms attack
            : std::min(1.0f, 8.0f * m_inv_sr);  // ~125 ms release
        m_mud_env = flush_denorm(m_mud_env + mud_c * (mud_abs - m_mud_env));

        if (mud_amt > 0.005f) {
            yl = m_mud_l.process_bell(yl, m_c_mud_eq);
            yr = m_mud_r.process_bell(yr, m_c_mud_eq);
        }

        // --------------------------------------------------------------------
        // Stage 3: Dynamic Harshness / Digital-Glare Tamer
        // --------------------------------------------------------------------
        const float hrs_bp = m_hrs_det.process_bp(mono, m_c_hrs_det);
        const float hrs_abs = std::abs(hrs_bp);
        const float hrs_c = (hrs_abs > m_hrs_env)
            ? std::min(1.0f, 220.0f * m_inv_sr) // ~4.5 ms snappy harshness catch
            : std::min(1.0f, 14.0f * m_inv_sr); // ~70 ms natural release
        m_hrs_env = flush_denorm(m_hrs_env + hrs_c * (hrs_abs - m_hrs_env));

        if (harsh_amt > 0.005f) {
            yl = m_hrs_l.process_bell(yl, m_c_hrs_eq);
            yr = m_hrs_r.process_bell(yr, m_c_hrs_eq);
        }

        // --------------------------------------------------------------------
        // Stage 4: Analog Spectral Tilt + Silky Air Shelf
        // --------------------------------------------------------------------
        if (std::abs(tilt_norm) > 0.005f) {
            yl = m_tilt_lo_l.process_lowshelf(yl, m_c_tilt_lo);
            yr = m_tilt_lo_r.process_lowshelf(yr, m_c_tilt_lo);
            yl = m_tilt_hi_l.process_highshelf(yl, m_c_tilt_hi);
            yr = m_tilt_hi_r.process_highshelf(yr, m_c_tilt_hi);
        }

        // --------------------------------------------------------------------
        // Stage 5: 1-Knob Continuous-Time ODE Leveler (Auto-Gain Matched!)
        // --------------------------------------------------------------------
        const float det = std::max(std::abs(yl), std::abs(yr));
        const float atk_c = std::min(1.0f, (1000.0f / std::max(2.0f, pt.ode_atk_ms)) * m_inv_sr);
        const float rel_c = std::min(1.0f, (1000.0f / std::max(20.0f, pt.ode_rel_ms)) * m_inv_sr);
        // Program-dependent ODE relaxation: heavier transients recover smoothly
        const float dyn_rel = rel_c / (1.0f + 2.2f * m_ode_env);
        const float env_c = (det > m_ode_env) ? atk_c : dyn_rel;
        m_ode_env = flush_denorm(m_ode_env + env_c * (det - m_ode_env));

        if (control_amt > 0.005f) {
            const float env_db = (m_ode_env > 1e-5f) ? (20.0f * std::log10(m_ode_env)) : -100.0f;
            // Threshold sweeps smoothly from -6 dBFS down to -30 dBFS as CONTROL goes 0..1
            const float thresh_db = -6.0f - control_amt * 24.0f;
            const float knee = 8.0f;
            const float over = env_db - thresh_db;
            float gr_db = 0.0f;
            if (over > 0.5f * knee) {
                gr_db = over * (1.0f - 1.0f / pt.ode_ratio);
            } else if (over > -0.5f * knee) {
                const float x = over + 0.5f * knee;
                gr_db = (x * x) / (2.0f * knee) * (1.0f - 1.0f / pt.ode_ratio);
            }
            gr_db = std::clamp(gr_db, 0.0f, 24.0f);
            m_last_ode_gr_db = gr_db;

            // Loudness-matched auto-makeup (compensates ~62% of average operating reduction so perceived loudness holds!)
            const float makeup_db = control_amt * (1.0f - 1.0f / pt.ode_ratio) * 5.8f;
            const float gain_lin = std::pow(10.0f, (makeup_db - gr_db) * 0.05f);
            m_ode_gr_lin += 0.02f * (gain_lin - m_ode_gr_lin);
            yl *= m_ode_gr_lin;
            yr *= m_ode_gr_lin;
        } else {
            m_last_ode_gr_db = 0.0f;
            m_ode_gr_lin = 1.0f;
        }

        // --------------------------------------------------------------------
        // Stage 6: Loudness-Matched C2-Smooth Analog Soft-Clipper + Safety Ceiling
        //   Hot-input proof: driving +6..+12 dB hotter saturates smoothly into
        //   -0.3 dBFS (0.966) without digital clipping or level collapse!
        // --------------------------------------------------------------------
        if (clip_amt > 0.005f) {
            const float pre_pk = std::max(std::abs(yl), std::abs(yr));
            const float drv = 1.0f + clip_amt * 1.90f;
            const float ceil_lin = 0.966f; // -0.3 dBFS safety ceiling
            const float comp = 1.0f / std::pow(drv, 0.56f); // loudness-matched analog density
            auto soft_clip = [&](float x) noexcept -> float {
                const float d = x * drv;
                // Transparent linear core up to 0.58, C2 smooth saturation approaching ceiling
                const float a = std::abs(d);
                float y = d;
                if (a > 0.58f) {
                    const float ex = a - 0.58f;
                    y = std::copysign(0.58f + 0.52f * std::tanh(ex / 0.52f), d);
                }
                y *= comp;
                // Final transparent -0.3 dBFS ISP-safe headroom guard
                const float ay = std::abs(y);
                if (ay > 0.86f) {
                    const float over = ay - 0.86f;
                    y = std::copysign(0.86f + 0.106f * std::tanh(over / 0.106f), y);
                }
                return std::clamp(y, -ceil_lin, ceil_lin);
            };
            yl = soft_clip(yl);
            yr = soft_clip(yr);
            const float post_pk = std::max(std::abs(yl), std::abs(yr));
            const float c_gr = (pre_pk > post_pk + 1e-4f && pre_pk > 1e-4f)
                ? std::clamp(20.0f * std::log10(pre_pk / std::max(1e-5f, post_pk)), 0.0f, 18.0f)
                : 0.0f;
            m_last_clip_gr_db = std::max(c_gr, m_last_clip_gr_db * 0.996f);
        } else {
            // Even with CLIP at 0%, gently guard extreme hot-input spikes above -0.3 dBFS
            auto guard = [](float x) noexcept -> float {
                const float a = std::abs(x);
                if (a <= 0.90f) return x;
                return std::copysign(0.90f + 0.066f * std::tanh((a - 0.90f) / 0.066f), x);
            };
            yl = guard(yl);
            yr = guard(yr);
            m_last_clip_gr_db *= 0.99f;
        }

        out_l = yl;
        out_r = yr;
    }

    void publish_telemetry(PrepTelemetry &t, float in_pk, float out_pk) const noexcept {
        t.in_peak.store(in_pk, std::memory_order_relaxed);
        t.out_peak.store(out_pk, std::memory_order_relaxed);
        t.mud_cut_db.store(m_last_mud_db, std::memory_order_relaxed);
        t.harsh_cut_db.store(m_last_hrs_db, std::memory_order_relaxed);
        t.ode_gr_db.store(m_last_ode_gr_db, std::memory_order_relaxed);
        t.clip_gr_db.store(m_last_clip_gr_db, std::memory_order_relaxed);
    }

    [[nodiscard]] float last_ode_gr_db() const noexcept { return m_last_ode_gr_db; }
    [[nodiscard]] float last_clip_gr_db() const noexcept { return m_last_clip_gr_db; }
    [[nodiscard]] float last_mud_db() const noexcept { return m_last_mud_db; }
    [[nodiscard]] float last_harsh_db() const noexcept { return m_last_hrs_db; }

private:
    static inline float flush_denorm(float x) noexcept {
        return (std::abs(x) < 1e-12f) ? 0.0f : x;
    }

    // Cytomic Linear Trapezoidal SVF (zero-delay feedback, artifact-free rapid dynamic modulation!)
    struct SvfCoeffs { float a1{0}, a2{0}, a3{0}, k{1}, m0{1}, m1{0}, m2{0}; };
    struct SvfState {
        float ic1{0}, ic2{0};

        inline float process_hp(float v0, const SvfCoeffs &c) noexcept {
            const float v3 = v0 - ic2;
            const float v1 = c.a1 * ic1 + c.a2 * v3;
            const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
            ic1 = flush_denorm(2.0f * v1 - ic1);
            ic2 = flush_denorm(2.0f * v2 - ic2);
            return v0 - c.k * v1 - v2;
        }
        inline float process_bp(float v0, const SvfCoeffs &c) noexcept {
            const float v3 = v0 - ic2;
            const float v1 = c.a1 * ic1 + c.a2 * v3;
            const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
            ic1 = flush_denorm(2.0f * v1 - ic1);
            ic2 = flush_denorm(2.0f * v2 - ic2);
            return v1;
        }
        inline float process_bell(float v0, const SvfCoeffs &c) noexcept {
            const float v3 = v0 - ic2;
            const float v1 = c.a1 * ic1 + c.a2 * v3;
            const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
            ic1 = flush_denorm(2.0f * v1 - ic1);
            ic2 = flush_denorm(2.0f * v2 - ic2);
            return c.m0 * v0 + c.m1 * v1 + c.m2 * v2;
        }
        inline float process_lowshelf(float v0, const SvfCoeffs &c) noexcept { return process_bell(v0, c); }
        inline float process_highshelf(float v0, const SvfCoeffs &c) noexcept { return process_bell(v0, c); }
    };

    SvfCoeffs make_svf_basic(float fc, float q) const noexcept {
        SvfCoeffs c{};
        const float f = std::clamp(fc, 15.0f, m_sr * 0.44f);
        const float g = std::tan(3.14159265359f * f * m_inv_sr);
        c.k = 1.0f / std::max(0.25f, q);
        c.a1 = 1.0f / (1.0f + g * (g + c.k));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        return c;
    }

    SvfCoeffs make_svf_bell(float fc, float q, float gain_db) const noexcept {
        SvfCoeffs c{};
        const float f = std::clamp(fc, 20.0f, m_sr * 0.44f);
        const float A = std::pow(10.0f, gain_db * 0.025f); // 10^(dB/40)
        const float g = std::tan(3.14159265359f * f * m_inv_sr);
        c.k = 1.0f / (std::max(0.25f, q) * A);
        c.a1 = 1.0f / (1.0f + g * (g + c.k));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        c.m0 = 1.0f;
        c.m1 = c.k * (A * A - 1.0f);
        c.m2 = 0.0f;
        return c;
    }

    SvfCoeffs make_svf_lowshelf(float fc, float q, float gain_db) const noexcept {
        SvfCoeffs c{};
        const float f = std::clamp(fc, 20.0f, m_sr * 0.44f);
        const float A = std::pow(10.0f, gain_db * 0.025f);
        const float g = std::tan(3.14159265359f * f * m_inv_sr) / std::sqrt(A);
        c.k = 1.0f / std::max(0.35f, q);
        c.a1 = 1.0f / (1.0f + g * (g + c.k));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        c.m0 = 1.0f;
        c.m1 = c.k * (A - 1.0f);
        c.m2 = (A * A - 1.0f);
        return c;
    }

    SvfCoeffs make_svf_highshelf(float fc, float q, float gain_db) const noexcept {
        SvfCoeffs c{};
        const float f = std::clamp(fc, 20.0f, m_sr * 0.44f);
        const float A = std::pow(10.0f, gain_db * 0.025f);
        const float g = std::tan(3.14159265359f * f * m_inv_sr) * std::sqrt(A);
        c.k = 1.0f / std::max(0.35f, q);
        c.a1 = 1.0f / (1.0f + g * (g + c.k));
        c.a2 = g * c.a1;
        c.a3 = g * c.a2;
        c.m0 = A * A;
        c.m1 = c.k * (1.0f - A) * A;
        c.m2 = (1.0f - A * A);
        return c;
    }

    void update_filter_coeffs(float sub_hz, float mud_amt, float harsh_amt,
                              float tilt_norm, const ProfileTuning &pt) noexcept {
        m_c_hpf      = make_svf_basic(std::max(20.0f, sub_hz), 0.70710678f);
        m_c_side_hpf = make_svf_basic(std::min(220.0f, std::max(55.0f, sub_hz * 2.2f)), 0.70710678f);
        m_c_mud_det  = make_svf_basic(pt.mud_hz, pt.mud_q);
        m_c_hrs_det  = make_svf_basic(pt.harsh_hz, pt.harsh_q);

        // Scale-invariant spectral-balance detectors: ratio of target band to broadband RMS!
        // Driving +6..+12 dB hotter input gain yields IDENTICAL dynamic EQ carve!
        const float bb_ref   = std::max(0.015f, m_bb_env);
        const float sig_gate = std::clamp((m_bb_env - 0.002f) / 0.012f, 0.0f, 1.0f);
        const float mud_rat  = m_mud_env / bb_ref;
        const float hrs_rat  = m_hrs_env / bb_ref;

        // Mud Repair: smooth static cut + scale-invariant dynamic dip when 220-320 Hz dominates
        const float mud_dyn = std::clamp((mud_rat - 0.24f) * 2.4f, 0.0f, 1.0f) * sig_gate * mud_amt * 4.2f;
        const float mud_db  = -(mud_amt * 5.2f + mud_dyn);
        m_last_mud_db = (mud_amt > 0.005f) ? mud_db : 0.0f;
        m_c_mud_eq = make_svf_bell(pt.mud_hz, pt.mud_q, m_last_mud_db);

        // Harshness Tamer: gentle static polish + scale-invariant snappy cut when 2.8-4.6 kHz spikes
        const float hrs_dyn = std::clamp((hrs_rat - 0.16f) * 2.8f, 0.0f, 1.0f) * sig_gate * harsh_amt * 6.8f;
        const float hrs_db  = -(harsh_amt * 2.2f + hrs_dyn);
        m_last_hrs_db = (harsh_amt > 0.005f) ? hrs_db : 0.0f;
        m_c_hrs_eq = make_svf_bell(pt.harsh_hz, pt.harsh_q, m_last_hrs_db);

        // Spectral Tilt (low shelf @ 650 Hz inverted vs high shelf @ 1100 Hz + air lift)
        const float lo_db = -tilt_norm * 3.8f;
        const float hi_db =  tilt_norm * 4.4f + std::max(0.0f, tilt_norm) * 1.4f;
        m_c_tilt_lo = make_svf_lowshelf(650.0f,  0.65f, lo_db);
        m_c_tilt_hi = make_svf_highshelf(1150.0f, 0.65f, hi_db);
    }

    float m_sr{48000.0f};
    float m_inv_sr{1.0f / 48000.0f};
    int m_ctrl_div{0};

    SvfCoeffs m_c_hpf{}, m_c_side_hpf{}, m_c_mud_det{}, m_c_hrs_det{};
    SvfCoeffs m_c_mud_eq{}, m_c_hrs_eq{}, m_c_tilt_lo{}, m_c_tilt_hi{};

    SvfState m_hpf_l{}, m_hpf_r{}, m_side_hpf{};
    SvfState m_mud_det{}, m_mud_l{}, m_mud_r{};
    SvfState m_hrs_det{}, m_hrs_l{}, m_hrs_r{};
    SvfState m_tilt_lo_l{}, m_tilt_lo_r{}, m_tilt_hi_l{}, m_tilt_hi_r{};

    float m_mud_env{0.0f}, m_hrs_env{0.0f}, m_bb_env{0.0f};
    float m_ode_env{0.0f}, m_ode_gr_lin{1.0f};
    float m_last_mud_db{0.0f}, m_last_hrs_db{0.0f};
    float m_last_ode_gr_db{0.0f}, m_last_clip_gr_db{0.0f};
};

} // namespace aethel_prep
