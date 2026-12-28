#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace aethel_beton {

enum ParamIds : uint32_t {
    pid_ROOT_PITCH = 0,
    pid_RESONANCE  = 1,
    pid_DAMPING    = 2,
    pid_SMEAR      = 3,
    pid_DRIVE      = 4,
    pid_MIX        = 5,
    pid_VOICING    = 6
};

constexpr uint32_t kParamCount = 7;

enum VoicingMode : int32_t {
    VOICING_CONCRETE_9TH  = 0,
    VOICING_BERLIN_MINOR  = 1,
    VOICING_BRUTALIST_5TH = 2,
    VOICING_METAL_SLAB    = 3
};

struct ParamRange {
    float min_v;
    float max_v;
    float def_v;
};

constexpr ParamRange kParamRanges[kParamCount] = {
    {0.0f, 1.0f, 0.38f}, // pid_ROOT_PITCH (MIDI 36 C2 .. MIDI 72 C5)
    {0.0f, 1.0f, 0.68f}, // pid_RESONANCE
    {0.0f, 1.0f, 0.42f}, // pid_DAMPING
    {0.0f, 1.0f, 0.45f}, // pid_SMEAR
    {0.0f, 1.0f, 0.28f}, // pid_DRIVE
    {0.0f, 1.0f, 0.78f}, // pid_MIX
    {0.0f, 3.0f, 0.0f}   // pid_VOICING
};

inline float clamp_param(uint32_t id, double val) noexcept {
    if (id >= kParamCount || !std::isfinite(val)) {
        return (id < kParamCount) ? kParamRanges[id].def_v : 0.0f;
    }
    if (id == pid_VOICING) {
        return static_cast<float>(std::clamp(static_cast<int32_t>(std::round(val)), 0, 3));
    }
    return std::clamp(static_cast<float>(val), kParamRanges[id].min_v, kParamRanges[id].max_v);
}

inline float pitch_norm_to_midi(double norm) noexcept {
    return 36.0f + std::clamp(static_cast<float>(norm), 0.0f, 1.0f) * 36.0f;
}

inline float pitch_norm_to_hz(double norm) noexcept {
    const float midi = pitch_norm_to_midi(norm);
    return 440.0f * std::exp2((midi - 69.0f) / 12.0f);
}

inline double midi_to_pitch_norm(int midi_note) noexcept {
    return std::clamp((static_cast<double>(midi_note) - 36.0) / 36.0, 0.0, 1.0);
}

inline void format_pitch_note(double norm, char *buf, size_t sz) noexcept {
    static constexpr const char *kNotes[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const float midi = pitch_norm_to_midi(norm);
    const int m_int = static_cast<int>(std::round(midi));
    const int oct = (m_int / 12) - 1;
    const int pc = ((m_int % 12) + 12) % 12;
    const float hz = pitch_norm_to_hz(norm);
    std::snprintf(buf, sz, "%s%d (%.0f HZ)", kNotes[pc], oct, hz);
}

// 4 Architectural Modal Voicings (L/R micro-detuned for wide stereo chamber shimmer)
struct VoicingTable {
    float ratio_l[4];
    float ratio_r[4];
    float gain[4];
    const char *label;
};

constexpr VoicingTable kVoicings[4] = {
    // 0: Concrete 9th — Root, Just 5th, Octave, Major 9th (signature Musique Concrete halo)
    {{1.0000f, 1.4983f, 2.0020f, 2.2465f}, {1.0028f, 1.5022f, 1.9975f, 2.2535f}, {0.34f, 0.29f, 0.22f, 0.17f}, "CONCRETE 9TH"},
    // 1: Berlin Minor — Root, Minor 3rd, 5th, Minor 7th (dark Dub-Techno chord)
    {{1.0000f, 1.1892f, 1.4983f, 1.7818f}, {1.0025f, 1.1924f, 1.5020f, 1.7780f}, {0.33f, 0.28f, 0.24f, 0.18f}, "BERLIN MINOR"},
    // 2: Brutalist 5th — Root, 5th, Octave, 12th (cavernous power-fifth monolith)
    {{1.0000f, 1.4983f, 2.0000f, 2.9966f}, {1.0030f, 1.5018f, 1.9965f, 3.0040f}, {0.35f, 0.29f, 0.22f, 0.16f}, "BRUTALIST 5TH"},
    // 3: Metal Slab — Inharmonic architectural steel/concrete resonant modes
    {{1.0000f, 1.4142f, 2.1310f, 2.8930f}, {1.0040f, 1.4190f, 2.1240f, 2.9020f}, {0.34f, 0.28f, 0.23f, 0.18f}, "METAL SLAB"}
};

// Lock-free telemetry shared from audio thread -> CAD UI Physics Stage
struct BetonTelemetry {
    std::atomic<float> pillar_env[4]{0.0f, 0.0f, 0.0f, 0.0f};
    std::atomic<float> grain_env{0.0f};
    std::atomic<float> grain_phase0{0.0f};
    std::atomic<float> grain_phase1{0.5f};
    std::atomic<float> in_peak{0.0f};
    std::atomic<float> out_peak{0.0f};
};

// ============================================================================
// AethelBetonDsp — 4-Tap Modal Concrete Resonator + Reverse -1 Oct Grain Smear
// Zero allocations, RT-safe, denormal-safe, deterministic PRNG.
// ============================================================================
class AethelBetonDsp {
public:
    static constexpr uint32_t kCombSize  = 8192;  // Up to ~170 ms @ 48 kHz (safe up to 192 kHz!)
    static constexpr uint32_t kCombMask  = kCombSize - 1u;
    static constexpr uint32_t kGrainSize = 131072; // ~2.73 s @ 48 kHz (safe up to 96 kHz!)
    static constexpr uint32_t kGrainMask = kGrainSize - 1u;

    AethelBetonDsp() {
        m_comb_l.fill({});
        m_comb_r.fill({});
        m_gbuf_l.fill(0.0f);
        m_gbuf_r.fill(0.0f);
        reset();
    }

    void set_sample_rate(double sr) noexcept {
        m_sr = (sr >= 8000.0 && sr <= 192000.0 && std::isfinite(sr)) ? static_cast<float>(sr) : 48000.0f;
        m_env_decay = std::exp(-1.0f / std::max(1.0f, 0.045f * m_sr));
    }

    void reset() noexcept {
        for (int t = 0; t < 4; ++t) {
            m_comb_l[t].fill(0.0f);
            m_comb_r[t].fill(0.0f);
            m_lp_l[t] = 0.0f;
            m_lp_r[t] = 0.0f;
            m_pillar_peak[t] = 0.0f;
        }
        m_gbuf_l.fill(0.0f);
        m_gbuf_r.fill(0.0f);
        m_cwr = 0;
        m_gwr = 0;
        m_gfb_l = m_gfb_r = 0.0f;
        m_dc_xl = m_dc_yl = m_dc_xr = m_dc_yr = 0.0f;
        m_rng = 0x51A7E93Du;
        m_grains[0] = {0.0f, 0.0f, 0.0f, 1.0f};
        m_grains[1] = {0.0f, 0.0f, 0.5f, -0.5f};
        m_grain_peak = 0.0f;
    }

    inline void process_sample(float in_l, float in_r,
                               float pitch_norm, float res_norm, float damp_norm,
                               float smear_norm, float drive_norm, float mix_norm,
                               int32_t voicing_idx,
                               float &out_l, float &out_r) noexcept {
        if (!std::isfinite(in_l)) in_l = 0.0f;
        if (!std::isfinite(in_r)) in_r = 0.0f;

        const int v_idx = std::clamp(voicing_idx, 0, 3);
        const auto &vt = kVoicings[v_idx];

        const float root_hz = pitch_norm_to_hz(pitch_norm);
        // Wide musical comb feedback range: 0.22 (tight room) -> 0.965 (singing monolith, strictly < 1.0)
        const float rn = std::clamp(res_norm, 0.0f, 1.0f);
        const float fb = 0.22f + std::pow(rn, 0.78f) * 0.745f;
        const float dn = std::clamp(damp_norm, 0.0f, 1.0f);
        const float damp = 0.055f + dn * dn * 0.55f;
        const float smear = std::clamp(smear_norm, 0.0f, 1.0f);
        const float drv_n = std::clamp(drive_norm, 0.0f, 1.0f);
        const float drive = 1.0f + drv_n * 3.0f;
        const float wet = std::clamp(mix_norm, 0.0f, 1.0f);
        const float dry = 1.0f - wet * 0.72f;

        // Stage 1: 4-Tap Tuned Modal Concrete Comb-Resonator Bank
        float comb_sum_l = 0.0f;
        float comb_sum_r = 0.0f;
        for (int t = 0; t < 4; ++t) {
            const float dl = m_sr / (root_hz * vt.ratio_l[t]);
            const float dr = m_sr / (root_hz * vt.ratio_r[t]);
            const float rl = read_comb_lin(m_comb_l[t].data(), m_cwr, dl);
            const float rr = read_comb_lin(m_comb_r[t].data(), m_cwr, dr);

            m_lp_l[t] = flush_denorm(m_lp_l[t] + damp * (rl - m_lp_l[t]));
            m_lp_r[t] = flush_denorm(m_lp_r[t] + damp * (rr - m_lp_r[t]));

            const float wr_l = std::tanh((in_l * 0.55f + m_lp_l[t] * fb) * 1.04f);
            const float wr_r = std::tanh((in_r * 0.55f + m_lp_r[t] * fb) * 1.04f);
            m_comb_l[t][m_cwr] = flush_denorm(wr_l);
            m_comb_r[t][m_cwr] = flush_denorm(wr_r);

            const float tap_mag = 0.5f * (std::abs(rl) + std::abs(rr));
            m_pillar_peak[t] = std::max(tap_mag, m_pillar_peak[t] * m_env_decay);

            const float gt = vt.gain[t];
            comb_sum_l += ((t & 1) ? (rl * 0.72f + rr * 0.28f) : (rl * 0.90f + rr * 0.10f)) * gt;
            comb_sum_r += ((t & 1) ? (rr * 0.72f + rl * 0.28f) : (rr * 0.90f + rl * 0.10f)) * gt;
        }
        m_cwr = (m_cwr + 1u) & kCombMask;

        // Stage 2: Asynchronous Dual-Grain Cloud Smear (Forward + Reverse -1 Oct)
        const float g_in_l = std::tanh(comb_sum_l + in_l * 0.30f + m_gfb_l * smear * 0.30f);
        const float g_in_r = std::tanh(comb_sum_r + in_r * 0.30f + m_gfb_r * smear * 0.30f);
        m_gbuf_l[m_gwr] = flush_denorm(g_in_l);
        m_gbuf_r[m_gwr] = flush_denorm(g_in_r);
        m_gwr = (m_gwr + 1u) & kGrainMask;

        const float ms_to_smp = m_sr * 0.001f;
        const float grain_len = (95.0f + smear * 210.0f) * ms_to_smp;
        const float phase_inc = 1.0f / std::max(64.0f, grain_len);
        float gl = 0.0f, gr = 0.0f;

        for (int k = 0; k < 2; ++k) {
            auto &g = m_grains[k];
            const float w = 0.5f * (1.0f - std::cos(6.28318530718f * g.phase));
            const float kw = (k == 0) ? w : (w * (0.45f + 0.55f * smear));
            gl += read_grain_lin(m_gbuf_l.data(), g.pos_l) * kw;
            gr += read_grain_lin(m_gbuf_r.data(), g.pos_r) * kw;

            g.pos_l += g.speed;
            g.pos_r += g.speed;
            if (g.pos_l >= static_cast<float>(kGrainSize)) g.pos_l -= static_cast<float>(kGrainSize);
            else if (g.pos_l < 0.0f) g.pos_l += static_cast<float>(kGrainSize);
            if (g.pos_r >= static_cast<float>(kGrainSize)) g.pos_r -= static_cast<float>(kGrainSize);
            else if (g.pos_r < 0.0f) g.pos_r += static_cast<float>(kGrainSize);

            g.phase += phase_inc;
            if (g.phase >= 1.0f) {
                g.phase -= 1.0f;
                retrigger_grain(k, grain_len, smear);
            }
        }
        m_gfb_l = flush_denorm(gl * 0.72f);
        m_gfb_r = flush_denorm(gr * 0.72f);
        m_grain_peak = std::max(0.5f * (std::abs(gl) + std::abs(gr)), m_grain_peak * m_env_decay);

        // Stage 3: Pre-Diffuse Asymmetric Console Warmth + DC Block
        float sculpt_l = comb_sum_l * (1.0f - smear * 0.42f) + gl * (smear * 0.78f);
        float sculpt_r = comb_sum_r * (1.0f - smear * 0.42f) + gr * (smear * 0.78f);

        const float norm_d = 1.0f / (0.62f + 0.38f * drive);
        sculpt_l = (std::tanh((sculpt_l + 0.035f * drv_n) * drive) - std::tanh(0.035f * drv_n * drive)) * norm_d;
        sculpt_r = (std::tanh((sculpt_r - 0.035f * drv_n) * drive) + std::tanh(0.035f * drv_n * drive)) * norm_d;

        // 1-pole DC blocker (~16 Hz @ 48 kHz)
        const float dcl = sculpt_l - m_dc_xl + 0.9975f * m_dc_yl;
        m_dc_xl = sculpt_l;
        m_dc_yl = flush_denorm(dcl);
        const float dcr = sculpt_r - m_dc_xr + 0.9975f * m_dc_yr;
        m_dc_xr = sculpt_r;
        m_dc_yr = flush_denorm(dcr);

        float s_l = in_l * dry + dcl * wet;
        float s_r = in_r * dry + dcr * wet;
        if (!std::isfinite(s_l) || !std::isfinite(s_r)) {
            reset();
            s_l = s_r = 0.0f;
        }
        out_l = s_l;
        out_r = s_r;
    }

    void publish_telemetry(BetonTelemetry &tel, float blk_in_pk, float blk_out_pk) const noexcept {
        for (int t = 0; t < 4; ++t) {
            tel.pillar_env[t].store(m_pillar_peak[t], std::memory_order_relaxed);
        }
        tel.grain_env.store(m_grain_peak, std::memory_order_relaxed);
        tel.grain_phase0.store(m_grains[0].phase, std::memory_order_relaxed);
        tel.grain_phase1.store(m_grains[1].phase, std::memory_order_relaxed);
        tel.in_peak.store(blk_in_pk, std::memory_order_relaxed);
        tel.out_peak.store(blk_out_pk, std::memory_order_relaxed);
    }

private:
    struct Grain {
        float pos_l{0.0f};
        float pos_r{0.0f};
        float phase{0.0f};
        float speed{1.0f};
    };

    static inline float flush_denorm(float x) noexcept {
        return (std::abs(x) < 1e-15f) ? 0.0f : x;
    }

    inline float rand_bipolar() noexcept {
        m_rng ^= m_rng << 13;
        m_rng ^= m_rng >> 17;
        m_rng ^= m_rng << 5;
        return (static_cast<float>(m_rng & 0x00FFFFFFu) / 8388608.0f) - 1.0f;
    }

    static inline float read_comb_lin(const float *buf, uint32_t wr, float delay_smp) noexcept {
        const float d = std::clamp(delay_smp, 4.0f, static_cast<float>(kCombSize - 4u));
        float rpos = static_cast<float>(wr) - d;
        while (rpos < 0.0f) rpos += static_cast<float>(kCombSize);
        const uint32_t i0 = static_cast<uint32_t>(rpos) & kCombMask;
        const uint32_t i1 = (i0 + 1u) & kCombMask;
        const float frac = rpos - std::floor(rpos);
        return buf[i0] + frac * (buf[i1] - buf[i0]);
    }

    static inline float read_grain_lin(const float *buf, float pos) noexcept {
        const float fl = std::floor(pos);
        const int32_t i0 = static_cast<int32_t>(fl);
        const float frac = pos - fl;
        const uint32_t idx0 = static_cast<uint32_t>(i0) & kGrainMask;
        const uint32_t idx1 = (idx0 + 1u) & kGrainMask;
        return buf[idx0] + frac * (buf[idx1] - buf[idx0]);
    }

    inline void retrigger_grain(int idx, float grain_len, float smear) noexcept {
        const float r0 = 0.5f * (rand_bipolar() + 1.0f);
        const float r_st = rand_bipolar();
        const float spd = (idx == 0) ? (0.996f + r0 * 0.008f) : -0.50f;
        const float safe_back = grain_len * 1.15f + 128.0f;
        const float jitter = r0 * smear * (m_sr * 0.48f);
        const float st_off = r_st * smear * (m_sr * 0.032f);

        float pl = static_cast<float>(m_gwr) - safe_back - jitter;
        float pr = pl - st_off;
        while (pl < 0.0f) pl += static_cast<float>(kGrainSize);
        while (pr < 0.0f) pr += static_cast<float>(kGrainSize);

        m_grains[idx].pos_l = pl;
        m_grains[idx].pos_r = pr;
        m_grains[idx].speed = spd;
    }

    float m_sr{48000.0f};
    float m_env_decay{0.9995f};

    std::array<std::array<float, kCombSize>, 4> m_comb_l;
    std::array<std::array<float, kCombSize>, 4> m_comb_r;
    float m_lp_l[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float m_lp_r[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float m_pillar_peak[4]{0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t m_cwr{0};

    std::array<float, kGrainSize> m_gbuf_l;
    std::array<float, kGrainSize> m_gbuf_r;
    uint32_t m_gwr{0};
    float m_gfb_l{0.0f}, m_gfb_r{0.0f};
    float m_grain_peak{0.0f};
    Grain m_grains[2]{};
    uint32_t m_rng{0x51A7E93Du};

    float m_dc_xl{0.0f}, m_dc_yl{0.0f};
    float m_dc_xr{0.0f}, m_dc_yr{0.0f};
};

} // namespace aethel_beton
