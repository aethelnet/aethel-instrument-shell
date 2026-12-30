#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace aethel_resonanz {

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
    VOICING_HARMONIC_9TH = 0,
    VOICING_BERLIN_MINOR = 1,
    VOICING_STACKED_5TH  = 2,
    VOICING_INHARMONIC   = 3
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

inline float midi_to_hz(float midi) noexcept {
    return 440.0f * std::exp2((std::clamp(midi, 12.0f, 108.0f) - 69.0f) / 12.0f);
}

inline float pitch_norm_to_midi(double norm) noexcept {
    return 36.0f + std::clamp(static_cast<float>(norm), 0.0f, 1.0f) * 36.0f;
}

inline float pitch_norm_to_hz(double norm) noexcept {
    return midi_to_hz(pitch_norm_to_midi(norm));
}

inline double midi_to_pitch_norm(int midi_note) noexcept {
    return std::clamp((static_cast<double>(midi_note) - 36.0) / 36.0, 0.0, 1.0);
}

inline void format_midi_note_short(int midi_note, char *buf, size_t sz) noexcept {
    static constexpr const char *kNotes[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int oct = (midi_note / 12) - 1;
    const int pc = ((midi_note % 12) + 12) % 12;
    std::snprintf(buf, sz, "%s%d", kNotes[pc], oct);
}

inline void format_pitch_note(double norm, char *buf, size_t sz) noexcept {
    const int m_int = static_cast<int>(std::round(pitch_norm_to_midi(norm)));
    char nbuf[12]{};
    format_midi_note_short(m_int, nbuf, sizeof(nbuf));
    std::snprintf(buf, sz, "%s (%.0f HZ)", nbuf, pitch_norm_to_hz(norm));
}

// 4 Modal Voicing Tables (micro-detuned L/R for natural wide stereo shimmer)
struct VoicingTable {
    float ratio_l[4];
    float ratio_r[4];
    float gain[4];
    const char *label;
};

constexpr VoicingTable kVoicings[4] = {
    {{1.0000f, 1.4983f, 2.0020f, 2.2465f}, {1.0028f, 1.5022f, 1.9975f, 2.2535f}, {0.34f, 0.29f, 0.22f, 0.17f}, "HARMONIC 9TH"},
    {{1.0000f, 1.1892f, 1.4983f, 1.7818f}, {1.0025f, 1.1924f, 1.5020f, 1.7780f}, {0.33f, 0.28f, 0.24f, 0.18f}, "BERLIN MINOR"},
    {{1.0000f, 1.4983f, 2.0000f, 2.9966f}, {1.0030f, 1.5018f, 1.9965f, 3.0040f}, {0.35f, 0.29f, 0.22f, 0.16f}, "STACKED 5TH"},
    {{1.0000f, 1.4142f, 2.1310f, 2.8930f}, {1.0040f, 1.4190f, 2.1240f, 2.9020f}, {0.34f, 0.28f, 0.23f, 0.18f}, "INHARMONIC"}
};

// ============================================================================
// Smart 4-Voice Polyphonic MIDI Chord Latch (Zero Allocation, RT-Safe)
//   - 1 single note played -> tunes Fundamental F0 cleanly using active Voicing
//   - 2..4 simultaneous notes -> locks M1..M4 directly to played Piano-Roll chord!
//   - Chords latch after Note-Off until next Note-On cluster or Voicing tab click.
// ============================================================================
struct MidiChordTracker {
    uint8_t held[128]{};
    int held_count{0};
    int chord_notes[4]{48, 55, 60, 62};
    int chord_len{0};
    bool poly_chord_active{false};
    float pitch_bend_semi{0.0f};

    void reset() noexcept {
        for (int i = 0; i < 128; ++i) held[i] = 0;
        held_count = 0;
        chord_len = 0;
        poly_chord_active = false;
        pitch_bend_semi = 0.0f;
    }

    void clear_poly_chord() noexcept {
        poly_chord_active = false;
        chord_len = 0;
    }

    // Returns true if F0 single-note pitch should also update to `key`
    bool note_on(int key) noexcept {
        if (key < 12 || key > 108) return false;
        const bool starting_new_cluster = (held_count == 0);
        if (!held[key]) {
            held[key] = 1;
            ++held_count;
        }
        if (starting_new_cluster) {
            chord_notes[0] = key;
            chord_len = 1;
            poly_chord_active = false;
            return true;
        }
        // Rebuild up to 4 voices from currently held keys (supports legato voice-leading cleanly)
        int n = 0;
        for (int k = 12; k <= 108 && n < 4; ++k) {
            if (held[k]) chord_notes[n++] = k;
        }
        chord_len = n;
        poly_chord_active = (chord_len >= 2);
        return (chord_len > 0 && chord_notes[0] == key);
    }

    void note_off(int key) noexcept {
        if (key >= 0 && key < 128 && held[key]) {
            held[key] = 0;
            held_count = std::max(0, held_count - 1);
        }
    }

    // Fill 4 target modal frequencies (Hz) for L & R taps
    void compute_modal_freqs(float pitch_norm, int32_t voicing_idx,
                             float out_freq_l[4], float out_freq_r[4]) const noexcept {
        const float bend_ratio = std::exp2(pitch_bend_semi / 12.0f);
        if (poly_chord_active && chord_len >= 2) {
            int n[4]{};
            if (chord_len == 2) {
                n[0] = chord_notes[0];
                n[1] = chord_notes[1];
                n[2] = std::min(108, chord_notes[0] + 12);
                n[3] = std::min(108, chord_notes[1] + 12);
            } else if (chord_len == 3) {
                n[0] = chord_notes[0];
                n[1] = chord_notes[1];
                n[2] = chord_notes[2];
                n[3] = std::min(108, chord_notes[0] + 12);
            } else {
                n[0] = chord_notes[0];
                n[1] = chord_notes[1];
                n[2] = chord_notes[2];
                n[3] = chord_notes[3];
            }
            static constexpr float kDetuneR[4] = {1.0026f, 1.0022f, 0.9978f, 1.0030f};
            for (int t = 0; t < 4; ++t) {
                const float hz = midi_to_hz(static_cast<float>(n[t])) * bend_ratio;
                out_freq_l[t] = hz;
                out_freq_r[t] = hz * kDetuneR[t];
            }
        } else {
            const auto &vt = kVoicings[std::clamp(voicing_idx, 0, 3)];
            const float root_hz = pitch_norm_to_hz(pitch_norm) * bend_ratio;
            for (int t = 0; t < 4; ++t) {
                out_freq_l[t] = root_hz * vt.ratio_l[t];
                out_freq_r[t] = root_hz * vt.ratio_r[t];
            }
        }
    }
};

struct ResonanzTelemetry {
    std::atomic<float> pillar_env[4]{0.0f, 0.0f, 0.0f, 0.0f};
    std::atomic<float> active_freq[4]{138.6f, 207.7f, 277.4f, 311.3f};
    std::atomic<bool> poly_midi_active{false};
    std::atomic<int> chord_notes[4]{48, 55, 60, 62};
    std::atomic<int> chord_len{0};
    std::atomic<float> grain_env{0.0f};
    std::atomic<float> grain_phase0{0.0f};
    std::atomic<float> grain_phase1{0.5f};
    std::atomic<float> in_peak{0.0f};
    std::atomic<float> out_peak{0.0f};
};

// ============================================================================
// AethelResonanzDsp — 4-Tap Modal Comb Resonator + Reverse -1 Oct Grain Cloud
// Supports both Voicing Ratio Banks AND 4-Voice Polyphonic MIDI Chords!
// ============================================================================
class AethelResonanzDsp {
public:
    static constexpr uint32_t kCombSize  = 8192;
    static constexpr uint32_t kCombMask  = kCombSize - 1u;
    static constexpr uint32_t kGrainSize = 131072;
    static constexpr uint32_t kGrainMask = kGrainSize - 1u;

    AethelResonanzDsp() {
        m_comb_l.fill({});
        m_comb_r.fill({});
        m_gbuf_l.fill(0.0f);
        m_gbuf_r.fill(0.0f);
        reset();
    }

    void set_sample_rate(double sr) noexcept {
        m_sr = (sr >= 8000.0 && sr <= 192000.0 && std::isfinite(sr)) ? static_cast<float>(sr) : 48000.0f;
        m_env_decay = std::exp(-1.0f / std::max(1.0f, 0.045f * m_sr));
        m_freq_glide = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.018f * m_sr));
    }

    void reset() noexcept {
        for (int t = 0; t < 4; ++t) {
            m_comb_l[t].fill(0.0f);
            m_comb_r[t].fill(0.0f);
            m_lp_l[t] = 0.0f;
            m_lp_r[t] = 0.0f;
            m_pillar_peak[t] = 0.0f;
            m_sm_freq_l[t] = 138.6f * kVoicings[0].ratio_l[t];
            m_sm_freq_r[t] = 138.6f * kVoicings[0].ratio_r[t];
        }
        m_gbuf_l.fill(0.0f);
        m_gbuf_r.fill(0.0f);
        m_cwr = 0;
        m_gwr = 0;
        m_gfb_l = m_gfb_r = 0.0f;
        m_dc_xl = m_dc_yl = m_dc_xr = m_dc_yr = 0.0f;
        m_smear_hp_l = m_smear_hp_r = 0.0f;
        m_wet_side_lp1 = m_wet_side_lp2 = 0.0f;
        m_rng = 0x51A7E93Du;
        m_grains[0] = {0.0f, 0.0f, 0.0f, 1.0f};
        m_grains[1] = {0.0f, 0.0f, 0.5f, -0.5f};
        m_grain_peak = 0.0f;
        m_need_freq_snap = true;
    }

    // Convenience overload using Voicing ratios (used by LV2 & tests)
    inline void process_sample(float in_l, float in_r,
                               float pitch_norm, float res_norm, float damp_norm,
                               float smear_norm, float drive_norm, float mix_norm,
                               int32_t voicing_idx,
                               float &out_l, float &out_r) noexcept {
        const auto &vt = kVoicings[std::clamp(voicing_idx, 0, 3)];
        const float root_hz = pitch_norm_to_hz(pitch_norm);
        float fl[4], fr[4];
        for (int t = 0; t < 4; ++t) {
            fl[t] = root_hz * vt.ratio_l[t];
            fr[t] = root_hz * vt.ratio_r[t];
        }
        process_sample_freqs(in_l, in_r, fl, fr, vt.gain,
                             res_norm, damp_norm, smear_norm, drive_norm, mix_norm,
                             out_l, out_r);
    }

    // Full arbitrary 4-frequency modal core (drives both Voicing ratios & Polyphonic MIDI Chords!)
    inline void process_sample_freqs(float in_l, float in_r,
                                     const float target_freq_l[4], const float target_freq_r[4],
                                     const float tap_gain[4],
                                     float res_norm, float damp_norm,
                                     float smear_norm, float drive_norm, float mix_norm,
                                     float &out_l, float &out_r) noexcept {
        if (!std::isfinite(in_l)) in_l = 0.0f;
        if (!std::isfinite(in_r)) in_r = 0.0f;

        const float rn = std::clamp(res_norm, 0.0f, 1.0f);
        const float fb = 0.22f + std::pow(rn, 0.78f) * 0.745f;
        const float dn = std::clamp(damp_norm, 0.0f, 1.0f);
        const float damp = 0.055f + dn * dn * 0.55f;
        const float smear = std::clamp(smear_norm, 0.0f, 1.0f);
        const float drv_n = std::clamp(drive_norm, 0.0f, 1.0f);
        const float drive = 1.0f + drv_n * 3.0f;
        const float wet = std::clamp(mix_norm, 0.0f, 1.0f);
        const float dry = 1.0f - wet * 0.72f;

        if (m_need_freq_snap) {
            for (int t = 0; t < 4; ++t) {
                m_sm_freq_l[t] = std::clamp(target_freq_l[t], 24.0f, m_sr * 0.24f);
                m_sm_freq_r[t] = std::clamp(target_freq_r[t], 24.0f, m_sr * 0.24f);
            }
            m_need_freq_snap = false;
        }

        // Stage 1: 4-Tap Tuned Modal Comb-Resonator Bank
        float comb_sum_l = 0.0f;
        float comb_sum_r = 0.0f;
        for (int t = 0; t < 4; ++t) {
            const float tfl = std::clamp(target_freq_l[t], 24.0f, m_sr * 0.24f);
            const float tfr = std::clamp(target_freq_r[t], 24.0f, m_sr * 0.24f);
            m_sm_freq_l[t] += m_freq_glide * (tfl - m_sm_freq_l[t]);
            m_sm_freq_r[t] += m_freq_glide * (tfr - m_sm_freq_r[t]);

            const float dl = m_sr / m_sm_freq_l[t];
            const float dr = m_sr / m_sm_freq_r[t];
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

            const float gt = tap_gain[t];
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

        // Stage 3: High-Pass Stereo Grain Smear @ 160 Hz (keeps bass clean!) + Asymmetric Console Warmth + DC Block
        const float c_shp = 1.0f - std::exp(-6.2831853f * 160.0f / std::max(8000.0f, m_sr));
        m_smear_hp_l = flush_denorm(m_smear_hp_l + c_shp * (gl - m_smear_hp_l));
        m_smear_hp_r = flush_denorm(m_smear_hp_r + c_shp * (gr - m_smear_hp_r));
        const float clean_gl = gl - m_smear_hp_l;
        const float clean_gr = gr - m_smear_hp_r;

        float sculpt_l = comb_sum_l * (1.0f - smear * 0.42f) + clean_gl * (smear * 0.78f);
        float sculpt_r = comb_sum_r * (1.0f - smear * 0.42f) + clean_gr * (smear * 0.78f);

        const float norm_d = 1.0f / (0.62f + 0.38f * drive);
        sculpt_l = (std::tanh((sculpt_l + 0.035f * drv_n) * drive) - std::tanh(0.035f * drv_n * drive)) * norm_d;
        sculpt_r = (std::tanh((sculpt_r - 0.035f * drv_n) * drive) + std::tanh(0.035f * drv_n * drive)) * norm_d;

        float dcl = sculpt_l - m_dc_xl + 0.9975f * m_dc_yl;
        m_dc_xl = sculpt_l;
        m_dc_yl = flush_denorm(dcl);
        float dcr = sculpt_r - m_dc_xr + 0.9975f * m_dc_yr;
        m_dc_xr = sculpt_r;
        m_dc_yr = flush_denorm(dcr);

        // Wet Sub Mono-Maker (2-pole 12 dB/oct Side HPF @ 145 Hz): resonator lows stay centered, shimmer stays wide!
        const float w_mid  = 0.5f * (dcl + dcr);
        const float w_side = 0.5f * (dcl - dcr);
        const float c_wm = 1.0f - std::exp(-6.2831853f * 145.0f / std::max(8000.0f, m_sr));
        m_wet_side_lp1 = flush_denorm(m_wet_side_lp1 + c_wm * (w_side - m_wet_side_lp1));
        const float whp1 = w_side - m_wet_side_lp1;
        m_wet_side_lp2 = flush_denorm(m_wet_side_lp2 + c_wm * (whp1 - m_wet_side_lp2));
        const float w_clean_side = whp1 - m_wet_side_lp2;
        dcl = w_mid + w_clean_side;
        dcr = w_mid - w_clean_side;

        float s_l = in_l * dry + dcl * wet;
        float s_r = in_r * dry + dcr * wet;
        if (!std::isfinite(s_l) || !std::isfinite(s_r)) {
            reset();
            s_l = s_r = 0.0f;
        } else if (wet > 0.001f) {
            auto soft_ceil = [](float x) noexcept -> float {
                const float a = std::abs(x);
                if (a <= 0.88f) return x;
                return std::copysign(0.88f + 0.086f * std::tanh((a - 0.88f) / 0.086f), x);
            };
            s_l = soft_ceil(s_l);
            s_r = soft_ceil(s_r);
        }
        out_l = s_l;
        out_r = s_r;
    }

    void publish_telemetry(ResonanzTelemetry &tel, const MidiChordTracker &midi,
                           float blk_in_pk, float blk_out_pk) const noexcept {
        for (int t = 0; t < 4; ++t) {
            tel.pillar_env[t].store(m_pillar_peak[t], std::memory_order_relaxed);
            tel.active_freq[t].store(m_sm_freq_l[t], std::memory_order_relaxed);
            tel.chord_notes[t].store(midi.chord_notes[t], std::memory_order_relaxed);
        }
        tel.poly_midi_active.store(midi.poly_chord_active, std::memory_order_relaxed);
        tel.chord_len.store(midi.chord_len, std::memory_order_relaxed);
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
    float m_freq_glide{0.00116f};
    bool m_need_freq_snap{true};

    std::array<std::array<float, kCombSize>, 4> m_comb_l;
    std::array<std::array<float, kCombSize>, 4> m_comb_r;
    float m_lp_l[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float m_lp_r[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float m_sm_freq_l[4]{138.6f, 207.7f, 277.4f, 311.3f};
    float m_sm_freq_r[4]{138.9f, 208.2f, 276.8f, 312.2f};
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
    float m_smear_hp_l{0.0f}, m_smear_hp_r{0.0f};
    float m_wet_side_lp1{0.0f}, m_wet_side_lp2{0.0f};
};

} // namespace aethel_resonanz
