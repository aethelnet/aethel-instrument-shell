#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace aethel_meter {

enum ParamIds : uint32_t {
    pid_TILT     = 0, // FFT Slope (0.0 .. +6.0 dB/oct, default +3.0 pink-flat)
    pid_SMOOTH   = 1, // FFT Ballistics / Smoothing (0..1)
    pid_TARGET   = 2, // Reference Target LUFS (-24.0 .. -5.0 LUFS)
    pid_CEILING  = 3, // True Peak Alert Ceiling (-3.0 .. 0.0 dBTP)
    pid_TRIM_DB  = 4, // Audition Monitor Trim (-12.0 .. +12.0 dB, 0 = bit-exact bypass)
    pid_MONO     = 5, // Stereo -> Mono Audition Check (0.0 = Stereo, 1.0 = Mono Sum)
    pid_PROFILE  = 6  // Target Standard Profile (0=CLUB -9, 1=MASTER -11, 2=STREAM -14, 3=BROADCAST -23)
};

constexpr uint32_t kParamCount = 7;

enum TargetProfile : int32_t {
    PROF_CLUB      = 0, // -9.0 LUFS / -0.3 dBTP
    PROF_MASTER    = 1, // -11.0 LUFS / -1.0 dBTP
    PROF_STREAM    = 2, // -14.0 LUFS / -1.0 dBTP
    PROF_BROADCAST = 3  // -23.0 LUFS / -1.0 dBTP
};

struct ParamRange {
    float min_v;
    float max_v;
    float def_v;
};

constexpr ParamRange kParamRanges[kParamCount] = {
    {  0.0f,  6.0f,   3.0f}, // pid_TILT
    {  0.0f,  1.0f,   0.45f},// pid_SMOOTH
    {-24.0f, -5.0f, -14.0f}, // pid_TARGET
    { -3.0f,  0.0f,  -1.0f}, // pid_CEILING
    {-12.0f, 12.0f,   0.0f}, // pid_TRIM_DB
    {  0.0f,  1.0f,   0.0f}, // pid_MONO
    {  0.0f,  3.0f,   2.0f}  // pid_PROFILE (Default: STREAM -14)
};

static constexpr const char *kProfileLabels[4] = {
    "CLUB -9",
    "MASTER -11",
    "STREAM -14",
    "EBU -23"
};

static constexpr float kProfileTargetLufs[4] = {-9.0f, -11.0f, -14.0f, -23.0f};
static constexpr float kProfileCeilingTp[4]  = {-0.3f,  -1.0f,  -1.0f,  -1.0f};

inline float clamp_param(uint32_t id, double val) noexcept {
    if (id >= kParamCount || !std::isfinite(val)) {
        return (id < kParamCount) ? kParamRanges[id].def_v : 0.0f;
    }
    if (id == pid_PROFILE) {
        return static_cast<float>(std::clamp(static_cast<int32_t>(std::round(val)), 0, 3));
    }
    return std::clamp(static_cast<float>(val), kParamRanges[id].min_v, kParamRanges[id].max_v);
}

struct MeterTelemetry {
    std::atomic<float> in_peak{0.0f};
    std::atomic<float> out_peak{0.0f};
    std::atomic<float> momentary_lufs{-70.0f};
    std::atomic<float> short_term_lufs{-70.0f};
    std::atomic<float> integrated_lufs{-70.0f};
    std::atomic<float> true_peak_db{-90.0f};
    std::atomic<float> max_true_peak_db{-90.0f};
    std::atomic<float> plr_db{0.0f};
    std::atomic<bool>  reset_requested{false};
};

// ============================================================================
// AethelMeterDsp — ITU-R BS.1770-4 K-Weighted LUFS & 4x True-Peak Lab Engine
//
// Zero heap allocations, zero latency, bit-exact transparent pass-through when
// trim == 0 dB and mono == 0. Analytical sample-rate-adaptive K-weighting works
// identically at 44.1 / 48 / 88.2 / 96 / 192 kHz.
// ============================================================================
class AethelMeterDsp {
public:
    static constexpr int kShortBlocks = 30;  // 30 x 100 ms = 3.0 s Short-Term
    static constexpr int kMomBlocks   = 4;   //  4 x 100 ms = 400 ms Momentary
    static constexpr int kHistBins    = 760; // -70.0 .. +6.0 dB in 0.1 dB bins
    static constexpr int kTpTapsPerPhase = 12;

    AethelMeterDsp() {
        build_true_peak_kernel();
        set_sample_rate(48000.0);
        reset();
    }

    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 8000.0 && std::isfinite(sr)) ? sr : 48000.0;
        m_block_len = std::max(64, static_cast<int>(std::llround(m_sr * 0.100))); // 100 ms hop
        design_k_weighting(m_sr);
    }

    void reset() noexcept {
        m_s1_l = {}; m_s1_r = {};
        m_s2_l = {}; m_s2_r = {};
        m_tp_hist_l.fill(0.0f);
        m_tp_hist_r.fill(0.0f);
        m_tp_wr = 0;
        m_block_energy.fill(0.0);
        m_block_idx = 0;
        m_block_count = 0;
        m_cur_acc = 0.0;
        m_cur_smp = 0;
        m_hist.fill(0);
        m_mom_lufs = -70.0f;
        m_short_lufs = -70.0f;
        m_int_lufs = -70.0f;
        m_tp_lin = 0.0f;
        m_max_tp_lin = 0.0f;
        m_plr_db = 0.0f;
    }

    void reset_integrated_and_peaks() noexcept {
        m_s1_l = {}; m_s1_r = {};
        m_s2_l = {}; m_s2_r = {};
        m_cur_acc = 0.0;
        m_cur_smp = 0;
        m_hist.fill(0);
        m_int_lufs = -70.0f;
        m_max_tp_lin = 0.0f;
        m_tp_lin = 0.0f;
    }

    inline void process_sample(float in_l, float in_r,
                               float trim_db, float mono_amt,
                               float &out_l, float &out_r) noexcept {
        // 1. Apply monitoring trim / mono check only when non-default (preserves bit-exact pass-through for finite audio!)
        float xl = std::isfinite(in_l) ? in_l : 0.0f;
        float xr = std::isfinite(in_r) ? in_r : 0.0f;
        if (std::abs(trim_db) > 0.01f) {
            const float g = std::pow(10.0f, trim_db * 0.05f);
            xl *= g;
            xr *= g;
        }
        if (mono_amt > 0.001f) {
            const float mid = 0.5f * (xl + xr);
            const float k = std::clamp(mono_amt, 0.0f, 1.0f);
            xl = xl * (1.0f - k) + mid * k;
            xr = xr * (1.0f - k) + mid * k;
        }
        out_l = xl;
        out_r = xr;

        // Clamp analysis feed so upstream +1e9 overload bombs never overflow squared K-weighting accumulator
        const float ml = std::clamp(xl, -16.0f, 16.0f);
        const float mr = std::clamp(xr, -16.0f, 16.0f);

        // 2. 4x Oversampled True-Peak Detector (ITU-R BS.1770-4 polyphase FIR)
        const float tp_l = compute_true_peak_4x(m_tp_hist_l, ml);
        const float tp_r = compute_true_peak_4x(m_tp_hist_r, mr);
        m_tp_wr = (m_tp_wr + 1) % kTpTapsPerPhase;
        const float tp = std::max(tp_l, tp_r);
        m_tp_lin = std::max(tp, m_tp_lin * 0.9997f);
        if (tp > m_max_tp_lin) m_max_tp_lin = tp;

        // 3. ITU-R BS.1770-4 K-Weighting (Stage 1 Pre-Filter + Stage 2 RLB HPF)
        const double kl = m_s2_l.process(m_s1_l.process(static_cast<double>(ml), m_c1), m_c2);
        const double kr = m_s2_r.process(m_s1_r.process(static_cast<double>(mr), m_c1), m_c2);
        m_cur_acc += (kl * kl + kr * kr);
        if (++m_cur_smp >= m_block_len) {
            const double mean_sq = m_cur_acc / static_cast<double>(m_block_len);
            m_cur_acc = 0.0;
            m_cur_smp = 0;
            commit_100ms_block(mean_sq);
        }
    }

    void publish_telemetry(MeterTelemetry &t, float in_pk, float out_pk) noexcept {
        if (t.reset_requested.exchange(false, std::memory_order_acq_rel)) {
            reset_integrated_and_peaks();
        }
        const float tp_db = (m_tp_lin > 1e-5f) ? (20.0f * std::log10(m_tp_lin)) : -90.0f;
        const float max_tp_db = (m_max_tp_lin > 1e-5f) ? (20.0f * std::log10(m_max_tp_lin)) : -90.0f;
        t.in_peak.store(in_pk, std::memory_order_relaxed);
        t.out_peak.store(out_pk, std::memory_order_relaxed);
        t.momentary_lufs.store(m_mom_lufs, std::memory_order_relaxed);
        t.short_term_lufs.store(m_short_lufs, std::memory_order_relaxed);
        t.integrated_lufs.store(m_int_lufs, std::memory_order_relaxed);
        t.true_peak_db.store(tp_db, std::memory_order_relaxed);
        t.max_true_peak_db.store(max_tp_db, std::memory_order_relaxed);
        t.plr_db.store(m_plr_db, std::memory_order_relaxed);
    }

    [[nodiscard]] float momentary_lufs() const noexcept { return m_mom_lufs; }
    [[nodiscard]] float short_term_lufs() const noexcept { return m_short_lufs; }
    [[nodiscard]] float integrated_lufs() const noexcept { return m_int_lufs; }
    [[nodiscard]] float max_true_peak_db() const noexcept {
        return (m_max_tp_lin > 1e-5f) ? (20.0f * std::log10(m_max_tp_lin)) : -90.0f;
    }

private:
    struct BiquadCoeff { double b0{1}, b1{0}, b2{0}, a1{0}, a2{0}; };
    struct BiquadState {
        double z1{0}, z2{0};
        inline double process(double x, const BiquadCoeff &c) noexcept {
            const double y = c.b0 * x + z1;
            z1 = c.b1 * x - c.a1 * y + z2;
            z2 = c.b2 * x - c.a2 * y;
            if (!std::isfinite(z1) || std::abs(z1) < 1e-18) z1 = 0.0;
            if (!std::isfinite(z2) || std::abs(z2) < 1e-18) z2 = 0.0;
            return std::isfinite(y) ? y : 0.0;
        }
    };

    void design_k_weighting(double sr) noexcept {
        // Exact analytical ITU-R BS.1770-4 Stage 1 (Pre-filter High Shelf: +3.99984385 dB @ 1681.97445 Hz, Q=0.707175237)
        constexpr double pi = 3.14159265358979323846;
        {
            const double db = 3.999843853973347;
            const double f0 = 1681.974450955533;
            const double Q  = 0.7071752369554196;
            const double K  = std::tan(pi * f0 / sr);
            const double Vh = std::pow(10.0, db / 20.0);
            const double Vb = std::pow(Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            m_c1.b0 = (Vh + Vb * K / Q + K * K) / a0;
            m_c1.b1 = 2.0 * (K * K - Vh) / a0;
            m_c1.b2 = (Vh - Vb * K / Q + K * K) / a0;
            m_c1.a1 = 2.0 * (K * K - 1.0) / a0;
            m_c1.a2 = (1.0 - K / Q + K * K) / a0;
        }
        // Stage 2 (RLB High-Pass Filter: f0 = 38.135470876 Hz, Q = 0.500327037)
        {
            const double f0 = 38.13547087602444;
            const double Q  = 0.5003270373238773;
            const double K  = std::tan(pi * f0 / sr);
            const double a0 = 1.0 + K / Q + K * K;
            m_c2.b0 =  1.0 / a0;
            m_c2.b1 = -2.0 / a0;
            m_c2.b2 =  1.0 / a0;
            m_c2.a1 =  2.0 * (K * K - 1.0) / a0;
            m_c2.a2 =  (1.0 - K / Q + K * K) / a0;
        }
    }

    void build_true_peak_kernel() noexcept {
        // 48-tap Hann-windowed sinc partitioned into 4 polyphase branches of 12 taps each
        constexpr double pi = 3.14159265358979323846;
        constexpr int total = 4 * kTpTapsPerPhase;
        const double mid = 0.5 * static_cast<double>(total - 1);
        for (int ph = 0; ph < 4; ++ph) {
            double sum = 0.0;
            for (int k = 0; k < kTpTapsPerPhase; ++k) {
                const int n = k * 4 + ph;
                const double x = (static_cast<double>(n) - mid) * 0.25;
                const double sinc = (std::abs(x) < 1e-9) ? 1.0 : (std::sin(pi * x) / (pi * x));
                const double win = 0.5 * (1.0 - std::cos(2.0 * pi * static_cast<double>(n) / static_cast<double>(total - 1)));
                m_tp_coeff[ph][k] = static_cast<float>(sinc * win);
                sum += m_tp_coeff[ph][k];
            }
            const float inv = (sum > 1e-9) ? static_cast<float>(1.0 / sum) : 1.0f;
            for (int k = 0; k < kTpTapsPerPhase; ++k) m_tp_coeff[ph][k] *= inv;
        }
    }

    inline float compute_true_peak_4x(std::array<float, kTpTapsPerPhase> &hist, float x) noexcept {
        hist[m_tp_wr] = x;
        float pk = std::abs(x);
        for (int ph = 0; ph < 4; ++ph) {
            float acc = 0.0f;
            int idx = m_tp_wr;
            for (int k = 0; k < kTpTapsPerPhase; ++k) {
                acc += hist[idx] * m_tp_coeff[ph][k];
                if (--idx < 0) idx = kTpTapsPerPhase - 1;
            }
            pk = std::max(pk, std::abs(acc));
        }
        return pk;
    }

    void commit_100ms_block(double mean_sq) noexcept {
        m_block_energy[m_block_idx] = mean_sq;
        m_block_idx = (m_block_idx + 1) % kShortBlocks;
        if (m_block_count < kShortBlocks) ++m_block_count;

        // Momentary (400 ms = last 4 blocks)
        const int mom_n = std::min(m_block_count, kMomBlocks);
        double mom_sum = 0.0;
        for (int k = 0; k < mom_n; ++k) {
            const int idx = (m_block_idx - 1 - k + kShortBlocks) % kShortBlocks;
            mom_sum += m_block_energy[idx];
        }
        const double mom_ms = mom_sum / static_cast<double>(mom_n);
        m_mom_lufs = (mom_ms > 1e-10) ? static_cast<float>(-0.691 + 10.0 * std::log10(mom_ms)) : -70.0f;

        // Short-Term (3.0 s = last 30 blocks)
        double sh_sum = 0.0;
        for (int k = 0; k < m_block_count; ++k) {
            const int idx = (m_block_idx - 1 - k + kShortBlocks) % kShortBlocks;
            sh_sum += m_block_energy[idx];
        }
        const double sh_ms = sh_sum / static_cast<double>(m_block_count);
        m_short_lufs = (sh_ms > 1e-10) ? static_cast<float>(-0.691 + 10.0 * std::log10(sh_ms)) : -70.0f;

        // Gated Integrated LUFS (BS.1770-4: 400 ms overlapping blocks @ 100 ms hop, -70 abs gate, -10 LU rel gate)
        if (m_block_count >= kMomBlocks && m_mom_lufs > -70.0f) {
            const int bin = std::clamp(static_cast<int>(std::lround((m_mom_lufs + 70.0f) * 10.0f)), 0, kHistBins - 1);
            ++m_hist[bin];

            // Pass 1: Ungated above -70 LUFS -> absolute mean Gamma_a
            double sum_a = 0.0;
            uint64_t cnt_a = 0;
            for (int b = 0; b < kHistBins; ++b) {
                if (m_hist[b] == 0) continue;
                const double lufs = -70.0 + 0.1 * static_cast<double>(b);
                const double z = std::pow(10.0, (lufs + 0.691) * 0.1);
                sum_a += z * static_cast<double>(m_hist[b]);
                cnt_a += m_hist[b];
            }
            if (cnt_a > 0 && sum_a > 1e-12) {
                const double gamma_a = -0.691 + 10.0 * std::log10(sum_a / static_cast<double>(cnt_a));
                const double rel_thresh = gamma_a - 10.0;
                // Pass 2: Relative gate above Gamma_a - 10 LU
                double sum_r = 0.0;
                uint64_t cnt_r = 0;
                for (int b = 0; b < kHistBins; ++b) {
                    if (m_hist[b] == 0) continue;
                    const double lufs = -70.0 + 0.1 * static_cast<double>(b);
                    if (lufs < rel_thresh) continue;
                    const double z = std::pow(10.0, (lufs + 0.691) * 0.1);
                    sum_r += z * static_cast<double>(m_hist[b]);
                    cnt_r += m_hist[b];
                }
                if (cnt_r > 0 && sum_r > 1e-12) {
                    m_int_lufs = static_cast<float>(-0.691 + 10.0 * std::log10(sum_r / static_cast<double>(cnt_r)));
                }
            }
        }

        // Peak-to-Loudness Ratio (PLR / Crest Factor in dB)
        const float max_tp_db = max_true_peak_db();
        if (m_short_lufs > -60.0f && max_tp_db > -60.0f) {
            m_plr_db = std::clamp(max_tp_db - m_short_lufs, 0.0f, 36.0f);
        }
    }

    double m_sr{48000.0};
    int m_block_len{4800};
    BiquadCoeff m_c1{}, m_c2{};
    BiquadState m_s1_l{}, m_s1_r{}, m_s2_l{}, m_s2_r{};

    std::array<std::array<float, kTpTapsPerPhase>, 4> m_tp_coeff{};
    std::array<float, kTpTapsPerPhase> m_tp_hist_l{}, m_tp_hist_r{};
    int m_tp_wr{0};

    std::array<double, kShortBlocks> m_block_energy{};
    int m_block_idx{0};
    int m_block_count{0};
    double m_cur_acc{0.0};
    int m_cur_smp{0};

    std::array<uint64_t, kHistBins> m_hist{};
    float m_mom_lufs{-70.0f};
    float m_short_lufs{-70.0f};
    float m_int_lufs{-70.0f};
    float m_tp_lin{0.0f};
    float m_max_tp_lin{0.0f};
    float m_plr_db{0.0f};
};

} // namespace aethel_meter
