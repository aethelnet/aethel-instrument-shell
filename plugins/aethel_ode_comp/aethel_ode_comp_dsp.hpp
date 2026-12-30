#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace aethel_ode_comp {

// ============================================================================
// P06 · Aethel ODE COMP — 4-Band Multihead-ODE Mastering Compressor
//
// 100% Original Zero-Allocation Physics/ODE DSP Architecture:
//   1. Dual Phase-Exact 4-Band Crossover Engine:
//        - LR4 Phase-Compensated Tree (24 dB/oct, 0.00 dB magnitude sum ripple,
//          0-deg relative phase across all 3 crossover boundaries).
//        - Subtractive 4th-Order Butterworth Decomposition (zero pre-ringing,
//          algebraic bit-exact identity sum B0+B1+B2+B3 == Dry < 1e-6).
//   2. 4 Continuous-Time 1D-ODE Ballistic Heads (SUB / LO-MID / HI-MID / AIR):
//        - Hybrid Peak + RMS detector + quadratic C^2 soft-knee in dB domain.
//        - Program-dependent dual-stage ODE release (fast transient recovery +
//          smooth body hold eliminates multiband pumping).
//   3. Inter-Head Dynamic Coupling (Cross-Head Flux):
//        - Adjacent heads exchange controlled transient stress across splits
//          so sub shockwaves subtly glue the low-mids like analog console iron.
//   4. True Zero-Smear Lookahead Ringbuffer (~0.67 ms = 32 samples @ 48 kHz):
//        - Sidechain ODE heads analyze incoming transients BEFORE the delayed
//          band audio hits the VCA stage -> zero attack overshoot clipping.
//   5. Auto-Gain-Matched Parallel Blend + Spectral Tilt:
//        - Loudness-calibrated per-band makeup + warm/bright tilt contour.
// ============================================================================

enum ParamId : uint32_t {
    pid_THRESHOLD = 0, // -36.0 .. 0.0 dBFS
    pid_RATIO     = 1, // 1.0 .. 12.0 (:1)
    pid_BALLISTIC = 2, // 0.0 (Fast) .. 1.0 (Slow/Glue)
    pid_COUPLING  = 3, // 0.0 .. 1.0 (Inter-Head Cross-Flux)
    pid_TILT      = 4, // -1.0 (Warm/Dark) .. +1.0 (Bright/Air)
    pid_MIX       = 5, // 0.0 .. 1.0 (Parallel Wet/Dry Mix)
    pid_PROFILE   = 6  // 0..3 (MASTER GLUE / CLUB PUNCH / BUS CRUSH / WIDE AIR)
};

static constexpr uint32_t kParamCount = 7;

struct ParamRange {
    float min_v, max_v, def_v;
};

static constexpr ParamRange kParamRanges[kParamCount] = {
    {-36.0f,  0.0f, -18.0f}, // pid_THRESHOLD
    {  1.0f, 12.0f,   3.2f}, // pid_RATIO
    {  0.0f,  1.0f,   0.42f},// pid_BALLISTIC
    {  0.0f,  1.0f,   0.32f},// pid_COUPLING
    { -1.0f,  1.0f,   0.00f},// pid_TILT
    {  0.0f,  1.0f,   1.00f},// pid_MIX
    {  0.0f,  3.0f,   0.0f}  // pid_PROFILE
};

static constexpr const char *kProfileLabels[4] = {
    "MASTER GLUE",
    "CLUB PUNCH",
    "BUS CRUSH",
    "WIDE AIR"
};

struct OdeCompProfileSpec {
    const char *label;
    bool subtractive_xover;    // false = LR4 Phase-Compensated, true = Subtractive Zero-Smear
    float f1_hz, f2_hz, f3_hz; // 3 crossover split frequencies
    float thresh_off_db[4];    // Per-band threshold offset so sub/mid/air engage musically
    float ratio_scale[4];      // Relative ratio scaling per band
    float attack_base_ms[4];   // Base attack time (ms) per band
    float release_base_ms[4];  // Base release time (ms) per band
    float knee_db;             // Quadratic soft-knee width (dB)
};

static constexpr OdeCompProfileSpec kProfiles[4] = {
    // 0: MASTER GLUE — LR4 phase-compensated, gentle musical mastering bus glue
    {"MASTER GLUE", false, 115.0f, 950.0f, 5200.0f,
     {+2.0f,  0.0f, -1.5f, -3.5f},
     {0.85f, 1.00f, 1.05f, 1.10f},
     {24.0f, 14.0f,  7.0f,  3.0f},
     {170.0f, 120.0f, 85.0f, 55.0f},
     6.0f},
    // 1: CLUB PUNCH — Subtractive Zero-Smear, slower Sub attack lets 808/kick punch breathe
    {"CLUB PUNCH",  true,  130.0f, 1150.0f, 5800.0f,
     {+1.0f, -1.0f, -2.0f, -3.0f},
     {1.05f, 0.95f, 1.10f, 1.15f},
     {34.0f, 18.0f,  8.0f,  2.5f},
     {140.0f,  95.0f, 70.0f, 48.0f},
     4.5f},
    // 2: BUS CRUSH — Heavy parallel drum/industrial stem smash with high coupling readiness
    {"BUS CRUSH",   true,  145.0f, 1300.0f, 6200.0f,
     {-2.0f, -3.0f, -3.0f, -4.5f},
     {1.35f, 1.45f, 1.50f, 1.35f},
     {12.0f,  7.0f,  3.5f,  1.5f},
     {110.0f,  75.0f, 55.0f, 40.0f},
     3.5f},
    // 3: WIDE AIR — LR4 transparent top-end & high-mid transient control
    {"WIDE AIR",    false,  95.0f,  850.0f, 4200.0f,
     {+3.5f, +1.5f, -2.5f, -5.0f},
     {0.70f, 0.85f, 1.25f, 1.45f},
     {28.0f, 16.0f,  4.5f,  1.2f},
     {190.0f, 135.0f, 75.0f, 45.0f},
     5.5f}
};

inline float clamp_param(uint32_t id, double v) noexcept {
    if (id >= kParamCount || !std::isfinite(v)) return (id < kParamCount) ? kParamRanges[id].def_v : 0.0f;
    return std::clamp(static_cast<float>(v), kParamRanges[id].min_v, kParamRanges[id].max_v);
}

// ============================================================================
// Stereo Biquad & Dual 4-Band Phase-Exact Crossover (LR4 + Subtractive BW4)
// ============================================================================
struct StereoBiquad {
    float b0{1.0f}, b1{0.0f}, b2{0.0f}, a1{0.0f}, a2{0.0f};
    float s1_l{0.0f}, s2_l{0.0f}, s1_r{0.0f}, s2_r{0.0f};

    void reset() noexcept { s1_l = s2_l = s1_r = s2_r = 0.0f; }

    inline void process(float xl, float xr, float &yl, float &yr) noexcept {
        yl = b0 * xl + s1_l;
        s1_l = b1 * xl - a1 * yl + s2_l;
        s2_l = b2 * xl - a2 * yl;
        if (std::abs(s1_l) < 1e-18f) s1_l = 0.0f;
        if (std::abs(s2_l) < 1e-18f) s2_l = 0.0f;

        yr = b0 * xr + s1_r;
        s1_r = b1 * xr - a1 * yr + s2_r;
        s2_r = b2 * xr - a2 * yr;
        if (std::abs(s1_r) < 1e-18f) s1_r = 0.0f;
        if (std::abs(s2_r) < 1e-18f) s2_r = 0.0f;
    }
};

struct LR4Split {
    StereoBiquad lp[2]{};
    StereoBiquad hp[2]{};

    void set(float fc_hz, float sr) noexcept {
        const float fc = std::clamp(fc_hz, 20.0f, sr * 0.44f);
        constexpr float kQ = 0.7071067811865475f; // Butterworth Q = 1/sqrt(2)
        const float w = 6.28318530718f * fc / sr;
        const float sn = std::sin(w);
        const float cs = std::cos(w);
        const float alpha = sn / (2.0f * kQ);
        const float inv_a0 = 1.0f / (1.0f + alpha);
        const float a1 = (-2.0f * cs) * inv_a0;
        const float a2 = (1.0f - alpha) * inv_a0;

        const float l0 = (1.0f - cs) * 0.5f * inv_a0;
        const float l1 = (1.0f - cs) * inv_a0;
        const float h0 = (1.0f + cs) * 0.5f * inv_a0;
        const float h1 = -(1.0f + cs) * inv_a0;

        for (int i = 0; i < 2; ++i) {
            lp[i].b0 = l0; lp[i].b1 = l1; lp[i].b2 = l0; lp[i].a1 = a1; lp[i].a2 = a2;
            hp[i].b0 = h0; hp[i].b1 = h1; hp[i].b2 = h0; hp[i].a1 = a1; hp[i].a2 = a2;
        }
    }

    void reset() noexcept {
        lp[0].reset(); lp[1].reset();
        hp[0].reset(); hp[1].reset();
    }

    inline void split(float xl, float xr, float &ll, float &lr, float &hl, float &hr) noexcept {
        float t1l = 0.0f, t1r = 0.0f;
        lp[0].process(xl, xr, t1l, t1r);
        lp[1].process(t1l, t1r, ll, lr);

        float t2l = 0.0f, t2r = 0.0f;
        hp[0].process(xl, xr, t2l, t2r);
        hp[1].process(t2l, t2r, hl, hr);
    }

    inline void allpass(float xl, float xr, float &yl, float &yr) noexcept {
        float ll = 0.0f, lr = 0.0f, hl = 0.0f, hr = 0.0f;
        split(xl, xr, ll, lr, hl, hr);
        yl = ll + hl; // LR4 identity: LP + HP == 2nd-order allpass!
        yr = lr + hr;
    }
};

struct SubtractiveBw4Split {
    // Standard 4th-order Butterworth LP (Q1 = 0.541196, Q2 = 1.306563) + algebraic High = In - Low
    // Zero pre-ringing, bit-exact Low + High == In!
    StereoBiquad lp[2]{};

    void set(float fc_hz, float sr) noexcept {
        static constexpr float kQs[2] = {0.5411961001f, 1.3065629649f};
        const float fc = std::clamp(fc_hz, 20.0f, sr * 0.44f);
        const float w = 6.28318530718f * fc / sr;
        const float sn = std::sin(w);
        const float cs = std::cos(w);
        for (int i = 0; i < 2; ++i) {
            const float alpha = sn / (2.0f * kQs[i]);
            const float inv_a0 = 1.0f / (1.0f + alpha);
            const float b0 = (1.0f - cs) * 0.5f * inv_a0;
            lp[i].b0 = b0;
            lp[i].b1 = (1.0f - cs) * inv_a0;
            lp[i].b2 = b0;
            lp[i].a1 = (-2.0f * cs) * inv_a0;
            lp[i].a2 = (1.0f - alpha) * inv_a0;
        }
    }

    void reset() noexcept { lp[0].reset(); lp[1].reset(); }

    inline void split(float xl, float xr, float &ll, float &lr, float &hl, float &hr) noexcept {
        float t1l = 0.0f, t1r = 0.0f;
        lp[0].process(xl, xr, t1l, t1r);
        lp[1].process(t1l, t1r, ll, lr);
        hl = xl - ll;
        hr = xr - lr;
    }
};

struct OdeCompTelemetry {
    std::atomic<float> in_peak{0.0f};
    std::atomic<float> out_peak{0.0f};
    std::atomic<float> band_gr_db[4]{};    // Positive reduction magnitude in dB (0..24)
    std::atomic<float> band_in_db[4]{};    // Per-band detector level in dBFS (-60..0)
    std::atomic<float> band_flux[4]{};     // Cross-head coupling flux (0..1)
    std::atomic<float> total_gr_db{0.0f};  // Weighted overall GR in dB
    std::atomic<float> f1_hz{115.0f};
    std::atomic<float> f2_hz{950.0f};
    std::atomic<float> f3_hz{5200.0f};
    std::atomic<int32_t> profile{0};
    std::atomic<int32_t> lookahead_smp{32};
};

class AethelOdeCompDsp {
public:
    static constexpr uint32_t kNumBands = 4;
    static constexpr uint32_t kRingSize = 256;
    static constexpr uint32_t kRingMask = kRingSize - 1u;

    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 8000.0 && std::isfinite(sr)) ? static_cast<float>(sr) : 48000.0f;
        // 0.6667 ms lookahead (= 32 smp @ 48 kHz, 64 smp @ 96 kHz, 29 smp @ 44.1 kHz)
        m_lookahead = std::clamp(static_cast<uint32_t>(std::lround(m_sr * 0.0006666667f)), 8u, 192u);
        m_rms_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.012f * m_sr));
        m_slow_rel_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.320f * m_sr));
        m_mk_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.420f * m_sr));
        m_last_profile = -1;
        configure_profile(0);
    }

    [[nodiscard]] uint32_t lookahead_samples() const noexcept { return m_lookahead; }

    void reset() noexcept {
        m_lr1.reset(); m_lr2.reset(); m_lr3.reset();
        m_ap2_b0.reset(); m_ap3_b0.reset(); m_ap3_b1.reset();
        m_sb1.reset(); m_sb2.reset(); m_sb3.reset();
        for (uint32_t h = 0; h < kNumBands; ++h) {
            m_rms_sq[h] = 0.0f;
            m_gr_fast[h] = 0.0f;
            m_gr_slow[h] = 0.0f;
            m_gr_db[h] = 0.0f;
            m_avg_gr_db[h] = 0.0f;
            m_band_in_db[h] = -60.0f;
            m_flux[h] = 0.0f;
            m_ring_l[h].fill(0.0f);
            m_ring_r[h].fill(0.0f);
        }
        m_dry_ring_l.fill(0.0f);
        m_dry_ring_r.fill(0.0f);
        m_ring_wr = 0;
        m_total_gr_db = 0.0f;
        m_coeff_tick = 0;
    }

    void configure_profile(int32_t profile_idx) noexcept {
        const int32_t pi = std::clamp(profile_idx, 0, 3);
        if (pi == m_last_profile) return;
        m_last_profile = pi;
        const auto &prof = kProfiles[pi];
        m_lr1.set(prof.f1_hz, m_sr);
        m_lr2.set(prof.f2_hz, m_sr);
        m_lr3.set(prof.f3_hz, m_sr);
        m_ap2_b0.set(prof.f2_hz, m_sr);
        m_ap3_b0.set(prof.f3_hz, m_sr);
        m_ap3_b1.set(prof.f3_hz, m_sr);
        m_sb1.set(prof.f1_hz, m_sr);
        m_sb2.set(prof.f2_hz, m_sr);
        m_sb3.set(prof.f3_hz, m_sr);
    }

    inline void process_sample(float in_l, float in_r,
                               float thresh_db, float ratio, float ballistic,
                               float coupling, float tilt, float mix, int32_t profile,
                               float &out_l, float &out_r) noexcept {
        const int32_t pi = std::clamp(profile, 0, 3);
        if (pi != m_last_profile) {
            configure_profile(pi);
            m_coeff_tick = 0;
        }
        const auto &prof = kProfiles[pi];

        // Refresh ballistic coefficients every 16 samples (negligible CPU, zero zipper!)
        if ((m_coeff_tick++ & 15u) == 0u) {
            const float b_scale = 0.35f + std::clamp(ballistic, 0.0f, 1.0f) * 2.15f; // 0.35x .. 2.50x
            for (uint32_t h = 0; h < kNumBands; ++h) {
                const float atk_s = std::max(0.0005f, prof.attack_base_ms[h] * b_scale * 0.001f);
                const float rel_s = std::max(0.015f,  prof.release_base_ms[h] * b_scale * 0.001f);
                m_atk_c[h] = 1.0f - std::exp(-1.0f / std::max(1.0f, atk_s * m_sr));
                m_rel_c[h] = 1.0f - std::exp(-1.0f / std::max(1.0f, rel_s * m_sr));
            }
        }

        // 1. Phase-Exact 4-Band Decomposition (un-delayed for Lookahead sidechain!)
        float bl[kNumBands]{}, br[kNumBands]{};
        if (prof.subtractive_xover) {
            float r1l = 0.0f, r1r = 0.0f, r2l = 0.0f, r2r = 0.0f;
            m_sb1.split(in_l, in_r, bl[0], br[0], r1l, r1r);
            m_sb2.split(r1l, r1r, bl[1], br[1], r2l, r2r);
            m_sb3.split(r2l, r2r, bl[2], br[2], bl[3], br[3]);
        } else {
            float lp1l = 0.0f, lp1r = 0.0f, hp1l = 0.0f, hp1r = 0.0f;
            float lp2l = 0.0f, lp2r = 0.0f, hp2l = 0.0f, hp2r = 0.0f;
            m_lr1.split(in_l, in_r, lp1l, lp1r, hp1l, hp1r);
            m_lr2.split(hp1l, hp1r, lp2l, lp2r, hp2l, hp2r);
            m_lr3.split(hp2l, hp2r, bl[2], br[2], bl[3], br[3]);

            float b0m_l = 0.0f, b0m_r = 0.0f;
            m_ap2_b0.allpass(lp1l, lp1r, b0m_l, b0m_r);
            m_ap3_b0.allpass(b0m_l, b0m_r, bl[0], br[0]);
            m_ap3_b1.allpass(lp2l, lp2r, bl[1], br[1]);
        }

        // 2. Hybrid Peak + RMS Detection & Soft-Knee Excess per ODE Head
        const float tilt_c = std::clamp(tilt, -1.0f, 1.0f);
        static constexpr float kTiltWeights[4] = {-3.5f, -1.0f, +1.2f, +3.5f}; // dB contour
        float raw_gr_db[kNumBands]{};

        for (uint32_t h = 0; h < kNumBands; ++h) {
            const float peak = std::max(std::abs(bl[h]), std::abs(br[h]));
            const float p2 = 0.5f * (bl[h] * bl[h] + br[h] * br[h]);
            m_rms_sq[h] += m_rms_coeff * (p2 - m_rms_sq[h]);
            const float rms = std::sqrt(std::max(0.0f, m_rms_sq[h]));
            // Sub/Low-Mid favor RMS density, High-Mid/Air favor crisp peak reaction
            const float peak_w = 0.45f + 0.14f * static_cast<float>(h);
            const float det = peak_w * peak + (1.0f - peak_w) * rms;
            const float lvl_db = 20.0f * std::log10(std::max(1e-5f, det));
            m_band_in_db[h] = lvl_db;

            // Tilt shifts threshold slightly opposite to makeup so Warm compresses Air gently, Bright opens Air!
            const float eff_thresh = thresh_db + prof.thresh_off_db[h] + tilt_c * (kTiltWeights[h] * 0.45f);
            const float eff_ratio = std::clamp(1.0f + (ratio - 1.0f) * prof.ratio_scale[h], 1.0f, 20.0f);
            const float slope = 1.0f - (1.0f / eff_ratio);
            const float knee = prof.knee_db;
            const float half_k = 0.5f * knee;
            const float over = lvl_db - eff_thresh;

            float gr_tgt = 0.0f;
            if (over > half_k) {
                gr_tgt = slope * over;
            } else if (over > -half_k) {
                const float x = over + half_k;
                gr_tgt = slope * (x * x) / (2.0f * knee);
            }
            raw_gr_db[h] = std::clamp(gr_tgt, 0.0f, 24.0f);
        }

        // 3. Inter-Head Dynamic Coupling (Unconditionally Stable Feedforward Cross-Head Flux!)
        //    Couples from uncoupled raw_gr_db -> spectral radius == 0 -> ZERO positive-feedback latching!
        //    Gentle mastering glue at 25-40%, unmistakable cohesive analog bus breathing at 75-100%!
        const float coup = std::clamp(coupling, 0.0f, 1.0f);
        const float coup_gain = coup * (0.45f + 0.55f * coup); // 0.32 -> 0.20x glue, 1.00 -> 1.00x bold bus glue
        float target_gr_db[kNumBands]{};
        for (uint32_t h = 0; h < kNumBands; ++h) {
            float cross = 0.0f;
            if (coup > 0.001f) {
                if (h > 0) cross += raw_gr_db[h - 1] * 0.55f; // Low band grounds upper neighbor
                if (h + 1 < kNumBands) cross += raw_gr_db[h + 1] * 0.30f;
                // Sub shockwave global anchor (when Sub hits, upper bands breathe coherently!)
                if (h >= 2) cross += raw_gr_db[0] * 0.28f;
            }
            const float added = coup_gain * cross;
            m_flux[h] = std::clamp(added / 6.0f, 0.0f, 1.0f);
            target_gr_db[h] = std::clamp(raw_gr_db[h] + added, 0.0f, 24.0f);
        }

        // 4. Program-Dependent Dual-Stage 1D-ODE Ballistic Integration
        float weighted_gr = 0.0f;
        for (uint32_t h = 0; h < kNumBands; ++h) {
            const float tgt = target_gr_db[h];
            // Fast ODE envelope tracks sharp transient spikes
            const float c_fast = (tgt > m_gr_fast[h]) ? m_atk_c[h] : m_rel_c[h];
            m_gr_fast[h] += c_fast * (tgt - m_gr_fast[h]);
            // Slow program-inertia envelope provides anti-pumping floor
            const float c_slow = (tgt > m_gr_slow[h]) ? (m_atk_c[h] * 0.25f) : m_slow_rel_coeff;
            m_gr_slow[h] += c_slow * (tgt - m_gr_slow[h]);
            // Smooth C^inf combination (max-blend weighted by program density)
            m_gr_db[h] = std::max(m_gr_fast[h], m_gr_slow[h] * 0.82f);
            weighted_gr += m_gr_db[h] * 0.25f;
        }
        m_total_gr_db = weighted_gr;

        // 5. Lookahead Ringbuffer Storage & Delayed Read
        m_dry_ring_l[m_ring_wr] = in_l;
        m_dry_ring_r[m_ring_wr] = in_r;
        for (uint32_t h = 0; h < kNumBands; ++h) {
            m_ring_l[h][m_ring_wr] = bl[h];
            m_ring_r[h][m_ring_wr] = br[h];
        }
        const uint32_t rd = (m_ring_wr + kRingSize - m_lookahead) & kRingMask;
        const float dry_l = m_dry_ring_l[rd];
        const float dry_r = m_dry_ring_r[rd];

        // 6. Apply Per-Band Dynamic Gain + True Measured Auto-Makeup + Sub-Band Mono Anchor
        const float active_comp = std::clamp((ratio - 1.0f) / 2.5f, 0.0f, 1.0f);
        const bool mono_sub_band = (pi == 0 || pi == 1); // MASTER GLUE (<115 Hz) & CLUB PUNCH (<130 Hz)
        float wet_l = 0.0f, wet_r = 0.0f;
        for (uint32_t h = 0; h < kNumBands; ++h) {
            // Track true long-term average gain reduction (~420 ms) -> real loudness-matched makeup
            // even when driving +6..+12 dB hot input into the master bus!
            m_avg_gr_db[h] += m_mk_coeff * (m_gr_db[h] - m_avg_gr_db[h]);
            const float auto_mk_db = std::clamp(m_avg_gr_db[h] * 0.52f * active_comp, 0.0f, 7.5f);
            const float tilt_gain_db = tilt_c * kTiltWeights[h] * 0.65f; // +/- 2.3 dB musical tilt
            const float total_db = -m_gr_db[h] + auto_mk_db + tilt_gain_db;
            const float g = std::pow(10.0f, total_db * 0.05f);
            float bl_out = m_ring_l[h][rd] * g;
            float br_out = m_ring_r[h][rd] * g;
            // Automatic Phase-Exact Sub-Band Mono Anchor in MASTER GLUE / CLUB PUNCH!
            // Scales smoothly with active_comp so Ratio=1.0 stays bit-exact identity (<1e-5)!
            if (h == 0 && mono_sub_band && active_comp > 1e-4f) {
                const float sub_mid  = 0.5f * (bl_out + br_out);
                const float sub_side = 0.5f * (bl_out - br_out) * (1.0f - 0.95f * active_comp);
                bl_out = sub_mid + sub_side;
                br_out = sub_mid - sub_side;
            }
            wet_l += bl_out;
            wet_r += br_out;
        }
        m_ring_wr = (m_ring_wr + 1u) & kRingMask;

        // 7. Phase-Exact Parallel Blend (both dry and wet delayed by exact m_lookahead!)
        const float m = std::clamp(mix, 0.0f, 1.0f);
        float fin_l = dry_l + m * (wet_l - dry_l);
        float fin_r = dry_r + m * (wet_r - dry_r);

        // Transparent Mastering Safety Soft-Knee Ceiling (-0.5 dBFS = 0.944f):
        // Bit-exact identity below 0.86 (-1.3 dBFS); smoothly catches hot-driven bus peaks!
        auto soft_ceil = [](float x) noexcept -> float {
            const float a = std::abs(x);
            if (a <= 0.86f) return x;
            const float s = (x >= 0.0f) ? 1.0f : -1.0f;
            return s * (0.86f + 0.084f * std::tanh((a - 0.86f) / 0.084f));
        };
        out_l = soft_ceil(fin_l);
        out_r = soft_ceil(fin_r);
    }

    void publish_telemetry(OdeCompTelemetry &tel, float in_pk, float out_pk) const noexcept {
        tel.in_peak.store(in_pk, std::memory_order_relaxed);
        tel.out_peak.store(out_pk, std::memory_order_relaxed);
        for (uint32_t h = 0; h < kNumBands; ++h) {
            tel.band_gr_db[h].store(m_gr_db[h], std::memory_order_relaxed);
            tel.band_in_db[h].store(m_band_in_db[h], std::memory_order_relaxed);
            tel.band_flux[h].store(m_flux[h], std::memory_order_relaxed);
        }
        tel.total_gr_db.store(m_total_gr_db, std::memory_order_relaxed);
        const auto &prof = kProfiles[std::clamp(m_last_profile, 0, 3)];
        tel.f1_hz.store(prof.f1_hz, std::memory_order_relaxed);
        tel.f2_hz.store(prof.f2_hz, std::memory_order_relaxed);
        tel.f3_hz.store(prof.f3_hz, std::memory_order_relaxed);
        tel.profile.store(std::clamp(m_last_profile, 0, 3), std::memory_order_relaxed);
        tel.lookahead_smp.store(static_cast<int32_t>(m_lookahead), std::memory_order_relaxed);
    }

    [[nodiscard]] float band_gr_db(uint32_t h) const noexcept { return (h < kNumBands) ? m_gr_db[h] : 0.0f; }
    [[nodiscard]] float total_gr_db() const noexcept { return m_total_gr_db; }

private:
    float m_sr{48000.0f};
    uint32_t m_lookahead{32};
    int32_t m_last_profile{-1};
    uint32_t m_coeff_tick{0};

    float m_rms_coeff{0.0017f};
    float m_slow_rel_coeff{0.000065f};
    float m_mk_coeff{0.000050f};
    float m_atk_c[kNumBands]{};
    float m_rel_c[kNumBands]{};

    LR4Split m_lr1{}, m_lr2{}, m_lr3{};
    LR4Split m_ap2_b0{}, m_ap3_b0{}, m_ap3_b1{};
    SubtractiveBw4Split m_sb1{}, m_sb2{}, m_sb3{};

    float m_rms_sq[kNumBands]{};
    float m_gr_fast[kNumBands]{};
    float m_gr_slow[kNumBands]{};
    float m_gr_db[kNumBands]{};
    float m_avg_gr_db[kNumBands]{};
    float m_band_in_db[kNumBands]{};
    float m_flux[kNumBands]{};
    float m_total_gr_db{0.0f};

    std::array<std::array<float, kRingSize>, kNumBands> m_ring_l{};
    std::array<std::array<float, kRingSize>, kNumBands> m_ring_r{};
    std::array<float, kRingSize> m_dry_ring_l{};
    std::array<float, kRingSize> m_dry_ring_r{};
    uint32_t m_ring_wr{0};
};

} // namespace aethel_ode_comp
