#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace aethel_glassfm {

static constexpr float kPi = 3.14159265358979323846f;
static constexpr float kTwoPi = 6.28318530717958647692f;
static constexpr int kMaxVoices = 8;

enum ParamId : uint32_t {
    pid_INDEX    = 0, // 0..1 FM Modulation Index / Phase Distortion Depth
    pid_RATIO    = 1, // 0..1 Modulator Harmonic Ratio (0.5:1 .. 7:1 w/ musical detents)
    pid_DECAY    = 2, // 0..1 Macro Envelope (Perc Pluck -> Glass Keys -> Swell Pad)
    pid_FOLD     = 3, // 0..1 Operator Self-Feedback & Buchla Wavefolder
    pid_TONE     = 4, // 0..1 Polyphonic Liquid LP -> Glass Brilliance Shelf
    pid_DRIFT    = 5, // 0..1 Analog Phase Drift, Stereo Width & Console Warmth
    pid_TOPOLOGY = 6, // 0..3 (GLASS BELL / TZFM BASS / PHASE FOLD / METALLIC DRONE)
    kParamCount  = 7
};

enum class VoiceAllocMode : int32_t {
    Poly8 = 0,
    Mono  = 1,
    Uni2  = 2
};

struct ParamRange {
    double min_v, max_v, def_v;
};

static constexpr ParamRange kParamRanges[kParamCount] = {
    {0.0, 1.0, 0.54}, // FM INDEX (54%)
    {0.0, 1.0, 0.43}, // RATIO (2.00:1 glass octave)
    {0.0, 1.0, 0.52}, // ENV DECAY (52%)
    {0.0, 1.0, 0.28}, // FEEDBACK / FOLD (28%)
    {0.0, 1.0, 0.66}, // TONE / BODY (66%)
    {0.0, 1.0, 0.44}, // DRIFT / STEREO (44%)
    {0.0, 3.0, 0.0}   // TOPOLOGY (01 GLASS BELL)
};

static constexpr const char *kTopologyLabels[4] = {
    "GLASS BELL", "TZFM BASS", "PHASE FOLD", "METALLIC DRONE"
};

static constexpr float kHarmonicRatios[8] = {
    0.50f, 1.00f, 1.50f, 2.00f, 3.00f, 4.00f, 5.00f, 7.00f
};

static constexpr float kMetallicRatios[8] = {
    0.7071f, 1.4142f, 1.6180f, 2.4142f, 2.7560f, 3.4142f, 4.6180f, 5.8284f
};

static inline float clamp_param(uint32_t id, double v) noexcept {
    if (id >= kParamCount || !std::isfinite(v)) return 0.0f;
    return static_cast<float>(std::clamp(v, kParamRanges[id].min_v, kParamRanges[id].max_v));
}

// Smooth musical-detent harmonic ratio mapping (gentle gravity around pure ratios,
// continuous glassy shimmer in between)
static inline float compute_fm_ratio(float p_ratio, int32_t topology) noexcept {
    const float u = std::clamp(p_ratio, 0.0f, 1.0f) * 7.0f;
    const int idx = std::min(6, static_cast<int>(std::floor(u)));
    const float frac = u - static_cast<float>(idx);
    // Smooth musical detent: pure integer ratios lock cleanly within +/-4% of each notch,
    // while sweeping smoothly between notches for glassy detuned beating!
    float warped = 0.0f;
    if (frac <= 0.045f) {
        warped = 0.0f;
    } else if (frac >= 0.955f) {
        warped = 1.0f;
    } else {
        const float t = (frac - 0.045f) / 0.910f;
        const float centered = 2.0f * t - 1.0f;
        warped = 0.5f + 0.5f * std::copysign(std::pow(std::abs(centered), 1.55f), centered);
    }
    const float *tbl = (topology == 3) ? kMetallicRatios : kHarmonicRatios;
    return tbl[idx] + (tbl[idx + 1] - tbl[idx]) * warped;
}

static inline void format_midi_note(int key, char *buf, size_t sz) noexcept {
    static constexpr const char *kNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int k = std::clamp(key, 0, 127);
    std::snprintf(buf, sz, "%s%d", kNames[k % 12], (k / 12) - 1);
}

struct GlassFmTelemetry {
    std::atomic<float> out_l_peak{0.0f};
    std::atomic<float> out_r_peak{0.0f};
    std::atomic<int>   active_voices{0};
    std::atomic<int>   active_notes[kMaxVoices]{};
    std::atomic<float> wave[128]{};
    std::atomic<float> mod_index_live{0.0f};

    GlassFmTelemetry() {
        for (int i = 0; i < kMaxVoices; ++i) active_notes[i].store(-1, std::memory_order_relaxed);
        for (int i = 0; i < 128; ++i) wave[i].store(0.0f, std::memory_order_relaxed);
    }
};

// ============================================================================
// Single 8-Voice Through-Zero FM / Phase-Distortion / Wavefolder Voice
// ============================================================================
class GlassFmVoice {
public:
    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1000.0 && std::isfinite(sr)) ? sr : 48000.0;
        m_inv_sr = 1.0 / m_sr;
    }

    void reset() noexcept {
        m_active = false;
        m_gate = false;
        m_sustained = false;
        m_midi_key = -1;
        m_note_id = -1;
        m_age = 0;
        m_car_phi = m_mod1_phi = m_mod2_phi = m_sub_phi = 0.0;
        m_mod1_prev1 = m_mod1_prev2 = 0.0f;
        m_mod2_prev = 0.0f;
        m_tz_dc_x = m_tz_dc_y = 0.0f;
        m_amp_env = m_idx_env = 0.0f;
        m_amp_stage = EnvStage::Idle;
        m_lp1_l = m_lp2_l = m_lp1_r = m_lp2_r = 0.0f;
        m_shelf_l = m_shelf_r = 0.0f;
    }

    void note_on(int midi_key, float velocity, int32_t note_id,
                 float detune_cents, float pan_pos, uint64_t age,
                 bool legato_glide, uint32_t seed) noexcept {
        const double target_hz = 440.0 * std::pow(2.0, (static_cast<double>(midi_key) - 69.0) / 12.0);
        m_midi_key = midi_key;
        m_note_id = note_id;
        m_vel = std::clamp(velocity, 0.05f, 1.0f);
        m_detune_ratio = std::pow(2.0, static_cast<double>(detune_cents) / 1200.0);
        m_pan = std::clamp(pan_pos, -1.0f, 1.0f);
        m_age = age;
        m_gate = true;
        m_sustained = false;
        m_active = true;
        m_target_hz = target_hz;
        m_drift_rate = 0.27f + 0.19f * static_cast<float>((seed % 11u)) / 10.0f;

        if (!legato_glide || m_cur_hz <= 1.0) {
            m_cur_hz = target_hz;
            // Clean phase start with tiny deterministic micro-offset per voice to avoid unison comb pop
            m_car_phi = 0.0;
            m_mod1_phi = 0.0;
            m_mod2_phi = 0.125 * static_cast<double>(seed & 3u);
            m_sub_phi = 0.0;
            m_mod1_prev1 = m_mod1_prev2 = m_mod2_prev = 0.0f;
            m_tz_dc_x = m_tz_dc_y = 0.0f;
            m_drift_phi = static_cast<float>(seed & 255u) * (kTwoPi / 256.0f);
        }

        // Retrigger envelopes smoothly from current level (zero click on voice steal!)
        m_amp_stage = EnvStage::Attack;
        m_idx_env = std::max(m_idx_env, 0.05f);
        m_idx_stage = EnvStage::Attack;
    }

    void note_off(bool pedal_down) noexcept {
        if (pedal_down) {
            m_sustained = true;
            return;
        }
        m_gate = false;
        m_sustained = false;
        m_amp_stage = EnvStage::Release;
        m_idx_stage = EnvStage::Release;
    }

    void release_sustain() noexcept {
        if (m_sustained) {
            m_sustained = false;
            m_gate = false;
            m_amp_stage = EnvStage::Release;
            m_idx_stage = EnvStage::Release;
        }
    }

    void force_release() noexcept {
        m_gate = false;
        m_sustained = false;
        m_amp_stage = EnvStage::Release;
        m_idx_stage = EnvStage::Release;
    }

    [[nodiscard]] bool active() const noexcept { return m_active; }
    [[nodiscard]] bool gate() const noexcept { return m_gate; }
    [[nodiscard]] int midi_key() const noexcept { return m_midi_key; }
    [[nodiscard]] int32_t note_id() const noexcept { return m_note_id; }
    [[nodiscard]] uint64_t age() const noexcept { return m_age; }
    [[nodiscard]] float amp_level() const noexcept { return m_amp_env; }
    [[nodiscard]] float idx_level() const noexcept { return m_idx_env; }

    inline void process_sample(float p_index, float p_ratio, float p_decay,
                               float p_fold, float p_tone, float p_drift,
                               int32_t topology, float pitch_bend_ratio,
                               float mod_wheel, float &out_l, float &out_r) noexcept {
        if (!m_active) {
            out_l = out_r = 0.0f;
            return;
        }

        const float sr = static_cast<float>(m_sr);

        // 1. Macro Envelope (coherently couples Perc Pluck -> Glass Keys -> Swell Pad)
        const float d = std::clamp(p_decay, 0.0f, 1.0f);
        // Attack: crisp 0.7 ms up to d=0.60, then blooming glass swell up to 340 ms at d=1.0
        const float att_ms = (d < 0.62f)
            ? (0.6f + d * 6.5f)
            : (4.6f + std::pow((d - 0.62f) / 0.38f, 2.0f) * 340.0f);
        const float dec_ms = 35.0f * std::pow(160.0f, d);       // 35 ms .. 5.6 s
        const float rel_ms = 42.0f * std::pow(68.0f, d);        // 42 ms .. 2.85 s
        const float sus_lvl = (d < 0.25f)
            ? (0.04f + d * 0.45f)
            : std::clamp(0.15f + (d - 0.25f) * 0.85f, 0.15f, 0.82f);

        const float c_att = 1.0f - std::exp(-1.0f / std::max(1.0f, att_ms * 0.001f * sr));
        const float c_dec = 1.0f - std::exp(-1.0f / std::max(1.0f, dec_ms * 0.001f * sr));
        const float c_rel = 1.0f - std::exp(-1.0f / std::max(1.0f, rel_ms * 0.001f * sr));

        // Amp envelope
        if (m_amp_stage == EnvStage::Attack) {
            m_amp_env += c_att * (1.06f - m_amp_env);
            if (m_amp_env >= 1.0f) {
                m_amp_env = 1.0f;
                m_amp_stage = EnvStage::Decay;
            }
        } else if (m_amp_stage == EnvStage::Decay) {
            m_amp_env += c_dec * (sus_lvl - m_amp_env);
        } else if (m_amp_stage == EnvStage::Release) {
            m_amp_env += c_rel * (0.0f - m_amp_env);
            if (m_amp_env < 1e-4f) {
                m_amp_env = 0.0f;
                m_active = false;
                out_l = out_r = 0.0f;
                return;
            }
        }

        // Modulation Index envelope (snappier decay for classic sparkling glass attack!)
        const float idx_att_c = 1.0f - std::exp(-1.0f / std::max(1.0f, (att_ms * 0.55f + 0.35f) * 0.001f * sr));
        const float idx_dec_c = 1.0f - std::exp(-1.0f / std::max(1.0f, (dec_ms * 0.42f + 18.0f) * 0.001f * sr));
        const float idx_sus = (topology == 3) ? (0.48f + 0.40f * d) : (0.14f + 0.38f * d);
        if (m_idx_stage == EnvStage::Attack) {
            m_idx_env += idx_att_c * (1.08f - m_idx_env);
            if (m_idx_env >= 1.0f) {
                m_idx_env = 1.0f;
                m_idx_stage = EnvStage::Decay;
            }
        } else if (m_idx_stage == EnvStage::Decay) {
            m_idx_env += idx_dec_c * (idx_sus - m_idx_env);
        } else {
            m_idx_env += c_rel * (0.0f - m_idx_env);
        }

        // 2. Pitch Glide + Slow Per-Voice Analog Drift (strictly zero-mean!)
        const float glide_c = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.018f * sr));
        m_cur_hz += static_cast<double>(glide_c) * (m_target_hz - m_cur_hz);

        m_drift_phi += kTwoPi * m_drift_rate * static_cast<float>(m_inv_sr);
        if (m_drift_phi >= kTwoPi) m_drift_phi -= kTwoPi;
        const float drift_cents = p_drift * 5.5f * std::sin(m_drift_phi);
        const double drift_mul = (p_drift > 1e-4f) ? std::pow(2.0, static_cast<double>(drift_cents) / 1200.0) : 1.0;

        const double f_car = std::clamp(m_cur_hz * m_detune_ratio * static_cast<double>(pitch_bend_ratio) * drift_mul,
                                        16.0, m_sr * 0.40);
        const float ratio = compute_fm_ratio(p_ratio, topology);
        const double f_mod1 = std::min(f_car * static_cast<double>(ratio), m_sr * 0.44);

        // Effective FM index (velocity-sensitive + mod wheel + index envelope)
        const float vel_scale = 0.45f + 0.55f * m_vel;
        const float eff_idx = std::clamp(p_index + mod_wheel * 0.45f, 0.0f, 1.35f) * vel_scale;
        const float env_idx = eff_idx * (0.18f + 0.82f * m_idx_env);

        // Stereo carrier phase offset controlled by DRIFT / STEREO
        const float st_phase = p_drift * 0.28f;

        float sig_l = 0.0f, sig_r = 0.0f;

        if (topology == 0) {
            // ----------------------------------------------------------------
            // 01 GLASS BELL — 3-Op Crystalline Stack (Mod2 -> Mod1 -> Carrier)
            // ----------------------------------------------------------------
            const double f_mod2 = std::min(f_mod1 * 2.0 + 0.65 * static_cast<double>(p_drift), m_sr * 0.45);
            m_mod2_phi += f_mod2 * m_inv_sr;
            if (m_mod2_phi >= 1.0) m_mod2_phi -= 1.0;
            m_mod1_phi += f_mod1 * m_inv_sr;
            if (m_mod1_phi >= 1.0) m_mod1_phi -= 1.0;
            m_car_phi += f_car * m_inv_sr;
            if (m_car_phi >= 1.0) m_car_phi -= 1.0;

            const float op3 = std::sin(kTwoPi * static_cast<float>(m_mod2_phi));
            const float op3_idx = (0.35f + 2.4f * p_fold) * m_idx_env * eff_idx;
            // DX-style 2-sample averaged self-feedback (stable metallic shimmer!)
            const float fb_avg = 0.5f * (m_mod1_prev1 + m_mod1_prev2);
            const float op2 = std::sin(kTwoPi * static_cast<float>(m_mod1_phi)
                                       + op3_idx * op3
                                       + p_fold * 1.15f * fb_avg);
            m_mod1_prev2 = m_mod1_prev1;
            m_mod1_prev1 = op2;

            const float pm_depth = env_idx * 5.2f;
            const float c_ang = kTwoPi * static_cast<float>(m_car_phi);
            sig_l = std::sin(c_ang + pm_depth * op2);
            sig_r = std::sin(c_ang + st_phase + pm_depth * (op2 * (1.0f - 0.14f * p_drift) + 0.14f * p_drift * op3));
            // Subtle glass wavefolder shimmer on high fold
            if (p_fold > 0.35f) {
                const float fw = (p_fold - 0.35f) / 0.65f;
                sig_l = (1.0f - 0.35f * fw) * sig_l + 0.35f * fw * std::sin(sig_l * (1.5f + 1.8f * fw));
                sig_r = (1.0f - 0.35f * fw) * sig_r + 0.35f * fw * std::sin(sig_r * (1.5f + 1.8f * fw));
            }
        } else if (topology == 1) {
            // ----------------------------------------------------------------
            // 02 TZFM BASS — True Through-Zero Linear FM + Sub-Octave Anchor
            // ----------------------------------------------------------------
            m_mod1_phi += f_mod1 * m_inv_sr;
            if (m_mod1_phi >= 1.0) m_mod1_phi -= 1.0;
            m_sub_phi += (f_car * 0.5) * m_inv_sr;
            if (m_sub_phi >= 1.0) m_sub_phi -= 1.0;

            // Self-feedback modulator shaped & DC-blocked so time-average == 0.0000
            const float fb_avg = 0.5f * (m_mod1_prev1 + m_mod1_prev2);
            const float raw_mod = std::sin(kTwoPi * static_cast<float>(m_mod1_phi) + p_fold * 1.45f * fb_avg);
            m_mod1_prev2 = m_mod1_prev1;
            m_mod1_prev1 = raw_mod;

            // Exact zero-mean modulator guarantees 0.00 cents pitch lock across all indices!
            const float dc_mod = raw_mod - m_tz_dc_x + 0.9985f * m_tz_dc_y;
            m_tz_dc_x = raw_mod;
            m_tz_dc_y = dc_mod;

            // Instantaneous frequency goes NEGATIVE through zero when tz_depth > 1.0!
            const float tz_depth = env_idx * 4.6f;
            const double dphi = (f_car * m_inv_sr) * (1.0 + static_cast<double>(tz_depth * dc_mod));
            m_car_phi += dphi;
            m_car_phi -= std::floor(m_car_phi); // Symmetric wrap handles negative dphi cleanly!

            const float c_ang = kTwoPi * static_cast<float>(m_car_phi);
            const float sub_s = std::sin(kTwoPi * static_cast<float>(m_sub_phi));
            const float sub_mix = 0.24f + 0.16f * (1.0f - p_tone);

            const float fold_gain = 1.0f + p_fold * 2.2f;
            float fl = std::sin(c_ang) * fold_gain;
            float fr = std::sin(c_ang + st_phase * 0.75f) * fold_gain;
            fl = (p_fold > 0.02f) ? (0.65f * std::sin(fl) + 0.35f * std::tanh(fl)) : fl;
            fr = (p_fold > 0.02f) ? (0.65f * std::sin(fr) + 0.35f * std::tanh(fr)) : fr;

            sig_l = (1.0f - sub_mix) * fl + sub_mix * sub_s;
            sig_r = (1.0f - sub_mix) * fr + sub_mix * sub_s;
        } else if (topology == 2) {
            // ----------------------------------------------------------------
            // 03 PHASE FOLD — Casio CZ Resonant Phase Distortion + Buchla Wavefolder
            // ----------------------------------------------------------------
            m_car_phi += f_car * m_inv_sr;
            if (m_car_phi >= 1.0) m_car_phi -= 1.0;

            const float phi = static_cast<float>(m_car_phi);
            // Smooth resonant PD bend knee (0.5 = pure sine -> 0.06 = sharp resonant saw/spike)
            const float knee = std::clamp(0.50f - env_idx * 0.43f, 0.06f, 0.50f);
            const float pd_phi = (phi < knee)
                ? (0.5f * phi / knee)
                : (0.5f + 0.5f * (phi - knee) / (1.0f - knee));

            // Windowed resonant harmonic wave synced to carrier cycle (CZ-style resonant formant!)
            const float res_harm = std::max(1.0f, ratio * (1.0f + 1.4f * env_idx));
            const float win = 0.5f * (1.0f - std::cos(kTwoPi * phi));
            const float res_wave = std::sin(kTwoPi * phi * res_harm) * win;
            const float base_l = std::cos(kTwoPi * pd_phi) * -1.0f;
            const float base_r = std::cos(kTwoPi * pd_phi + st_phase) * -1.0f;

            const float mix_res = std::clamp(env_idx * 0.58f, 0.0f, 0.65f);
            float xl = (1.0f - mix_res) * base_l + mix_res * res_wave;
            float xr = (1.0f - mix_res) * base_r + mix_res * res_wave;

            // Multi-stage Buchla 259 sine-wavefolder driven by P4 FEEDBACK / FOLD
            const float fg = 1.0f + p_fold * 4.2f;
            xl = std::sin(xl * fg) * 0.72f + std::sin(xl * fg * 0.5f) * 0.28f;
            xr = std::sin(xr * fg) * 0.72f + std::sin(xr * fg * 0.5f) * 0.28f;
            sig_l = xl;
            sig_r = xr;
        } else {
            // ----------------------------------------------------------------
            // 04 METALLIC DRONE — Cross-Coupled Inharmonic Crystal FM Pair
            // ----------------------------------------------------------------
            const double f_mod2 = std::min(f_car * (static_cast<double>(ratio) * 1.41421356 + 0.004 * p_drift), m_sr * 0.45);
            m_car_phi  += f_car  * m_inv_sr; if (m_car_phi  >= 1.0) m_car_phi  -= 1.0;
            m_mod1_phi += f_mod1 * m_inv_sr; if (m_mod1_phi >= 1.0) m_mod1_phi -= 1.0;
            m_mod2_phi += f_mod2 * m_inv_sr; if (m_mod2_phi >= 1.0) m_mod2_phi -= 1.0;

            // Cross-coupled 2-sample-averaged feedback matrix (rich crystalline sidebands, unconditionally bounded!)
            const float fb1 = 0.5f * (m_mod1_prev1 + m_mod1_prev2);
            const float fb2 = m_mod2_prev;
            const float cross_g = (0.45f + 1.65f * p_fold) * (0.35f + 0.65f * m_idx_env);

            const float op_a = std::sin(kTwoPi * static_cast<float>(m_mod1_phi) + cross_g * fb2);
            const float op_b = std::sin(kTwoPi * static_cast<float>(m_mod2_phi) + cross_g * 0.85f * fb1);
            m_mod1_prev2 = m_mod1_prev1;
            m_mod1_prev1 = op_a;
            m_mod2_prev  = op_b;

            const float pm = env_idx * 4.4f;
            const float c_ang = kTwoPi * static_cast<float>(m_car_phi);
            // Opposite stereo operator weighting yields wide holographic crystal cloud
            sig_l = std::sin(c_ang + pm * (0.72f * op_a + 0.28f * op_b));
            sig_r = std::sin(c_ang + st_phase + pm * (0.28f * op_a + 0.72f * op_b));
        }

        // 3. Polyphonic 2-Pole Liquid Low-Pass + Glass Brilliance Shelf (P5 TONE)
        const float tn = std::clamp(p_tone, 0.0f, 1.0f);
        // Key-tracked musical cutoff: 220 Hz .. 17 kHz across TONE 0..0.75
        const float lp_u = std::clamp(tn / 0.72f, 0.0f, 1.0f);
        const float base_cut = 190.0f * std::pow(88.0f, lp_u);
        const float key_track = std::pow(static_cast<float>(f_car) / 261.63f, 0.52f);
        const float fc = std::clamp(base_cut * (0.55f + 0.45f * key_track) * (0.75f + 0.45f * m_idx_env),
                                    90.0f, static_cast<float>(m_sr * 0.43));
        const float g_lp = std::tan(kPi * fc / sr);
        const float a_lp = g_lp / (1.0f + g_lp);

        // Cascade 2-pole TPT LP
        const float v1l = (sig_l - m_lp1_l) * a_lp; const float y1l = v1l + m_lp1_l; m_lp1_l = y1l + v1l;
        const float v2l = (y1l   - m_lp2_l) * a_lp; const float y2l = v2l + m_lp2_l; m_lp2_l = y2l + v2l;
        const float v1r = (sig_r - m_lp1_r) * a_lp; const float y1r = v1r + m_lp1_r; m_lp1_r = y1r + v1r;
        const float v2r = (y1r   - m_lp2_r) * a_lp; const float y2r = v2r + m_lp2_r; m_lp2_r = y2r + v2r;

        // Above TONE = 55%, add crisp glass air brilliance high-shelf above 3.2 kHz
        const float air = std::clamp((tn - 0.55f) / 0.45f, 0.0f, 1.0f);
        const float g_sh = std::tan(kPi * std::min(3200.0f, sr * 0.35f) / sr);
        const float a_sh = g_sh / (1.0f + g_sh);
        const float vsl = (y2l - m_shelf_l) * a_sh; const float lsl = vsl + m_shelf_l; m_shelf_l = lsl + vsl;
        const float vsr = (y2r - m_shelf_r) * a_sh; const float lsr = vsr + m_shelf_r; m_shelf_r = lsr + vsr;

        const float air_boost = air * 1.15f;
        const float fl = y2l + air_boost * (y2l - lsl);
        const float fr = y2r + air_boost * (y2r - lsr);

        // 4. Amp Envelope + Velocity + Equal-Power Stereo Pan
        const float gain = m_amp_env * (0.28f + 0.72f * m_vel) * 0.36f;
        const float pan_ang = (m_pan * p_drift * 0.55f + 1.0f) * (kPi * 0.25f);
        const float gl = std::cos(pan_ang) * 1.41421356f * gain;
        const float gr = std::sin(pan_ang) * 1.41421356f * gain;

        out_l = fl * gl;
        out_r = fr * gr;
    }

private:
    enum class EnvStage : uint8_t { Idle = 0, Attack = 1, Decay = 2, Release = 3 };

    double m_sr{48000.0};
    double m_inv_sr{1.0 / 48000.0};

    bool m_active{false}, m_gate{false}, m_sustained{false};
    int m_midi_key{-1};
    int32_t m_note_id{-1};
    uint64_t m_age{0};
    float m_vel{0.8f};
    float m_pan{0.0f};
    double m_target_hz{261.63}, m_cur_hz{261.63}, m_detune_ratio{1.0};

    double m_car_phi{0.0}, m_mod1_phi{0.0}, m_mod2_phi{0.0}, m_sub_phi{0.0};
    float m_mod1_prev1{0.0f}, m_mod1_prev2{0.0f}, m_mod2_prev{0.0f};
    float m_tz_dc_x{0.0f}, m_tz_dc_y{0.0f};
    float m_drift_phi{0.0f}, m_drift_rate{0.31f};

    EnvStage m_amp_stage{EnvStage::Idle};
    EnvStage m_idx_stage{EnvStage::Idle};
    float m_amp_env{0.0f}, m_idx_env{0.0f};

    float m_lp1_l{0.0f}, m_lp2_l{0.0f}, m_lp1_r{0.0f}, m_lp2_r{0.0f};
    float m_shelf_l{0.0f}, m_shelf_r{0.0f};
};

// ============================================================================
// AethelGlassFmDsp — 8-Voice Polyphonic Through-Zero Linear FM Synthesizer
// ============================================================================
class AethelGlassFmDsp {
public:
    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1000.0 && std::isfinite(sr)) ? sr : 48000.0;
        for (auto &v : m_voices) v.set_sample_rate(m_sr);
    }

    void reset() noexcept {
        for (auto &v : m_voices) v.reset();
        m_age_counter = 0;
        m_pitch_bend_st = 0.0f;
        m_mod_wheel = 0.0f;
        m_sustain_pedal = false;
        m_dc_xl = m_dc_yl = m_dc_xr = m_dc_yr = 0.0f;
        m_meter_l = m_meter_r = 0.0f;
        m_test_release_smp = 0;
        m_scope_pos = 0;
        m_scope_capturing = false;
        m_scope_prev = 0.0f;
        m_scope_holdoff = 0;
        std::memset(m_scope_buf, 0, sizeof(m_scope_buf));
    }

    void set_pitch_bend(float semitones) noexcept {
        m_pitch_bend_st = std::clamp(semitones, -12.0f, 12.0f);
    }

    void set_mod_wheel(float v) noexcept {
        m_mod_wheel = std::clamp(v, 0.0f, 1.0f);
    }

    void set_sustain_pedal(bool down) noexcept {
        m_sustain_pedal = down;
        if (!down) {
            for (auto &v : m_voices) v.release_sustain();
        }
    }

    void all_notes_off() noexcept {
        m_sustain_pedal = false;
        m_test_release_smp = 0;
        for (auto &v : m_voices) v.force_release();
    }

    void note_on(int midi_key, float velocity, int32_t note_id, VoiceAllocMode alloc) noexcept {
        const int key = std::clamp(midi_key, 12, 115);
        const float vel = std::clamp(velocity, 0.05f, 1.0f);

        if (alloc == VoiceAllocMode::Mono) {
            const bool legato = m_voices[0].active() && m_voices[0].gate();
            for (int i = 1; i < kMaxVoices; ++i) m_voices[i].force_release();
            const uint64_t age = ++m_age_counter;
            m_voices[0].note_on(key, vel, note_id, 0.0f, 0.0f, age, legato, static_cast<uint32_t>(age));
            return;
        }

        if (alloc == VoiceAllocMode::Uni2) {
            // Stereo 2-voice unison pair (±7.5 cents, hard stereo spread)
            const int v0 = alloc_voice();
            const uint64_t age0 = ++m_age_counter;
            m_voices[v0].note_on(key, vel, note_id, -7.5f, -0.78f, age0, false, static_cast<uint32_t>(age0));
            const int v1 = alloc_voice();
            const uint64_t age1 = ++m_age_counter;
            m_voices[v1].note_on(key, vel, note_id, +7.5f, +0.78f, age1, false, static_cast<uint32_t>(age1 + 7u));
            return;
        }

        // Poly8: subtle organic stereo pan distribution across voice index
        const int vi = alloc_voice();
        const uint64_t age = ++m_age_counter;
        static constexpr float kVoicePans[8] = {-0.55f, +0.55f, -0.25f, +0.25f, -0.75f, +0.75f, -0.10f, +0.10f};
        m_voices[vi].note_on(key, vel, note_id, 0.0f, kVoicePans[vi & 7], age, false, static_cast<uint32_t>(age + vi * 13));
    }

    void note_off(int midi_key, int32_t note_id) noexcept {
        for (auto &v : m_voices) {
            if (!v.active()) continue;
            const bool match_id = (note_id >= 0 && v.note_id() == note_id);
            const bool match_key = (midi_key >= 0 && v.midi_key() == midi_key);
            if (match_id || (note_id < 0 && match_key) || (match_key && v.note_id() < 0)) {
                v.note_off(m_sustain_pedal);
            }
        }
    }

    // Lush Berlin Dmin9 glass chord audition (auto-releases after 0.65s)
    void trigger_test_chord() noexcept {
        all_notes_off();
        static constexpr int kChord[4] = {50, 57, 60, 64}; // D3, A3, C4, E4 (Dmin9)
        for (int i = 0; i < 4; ++i) {
            note_on(kChord[i], 0.78f - 0.05f * i, -1, VoiceAllocMode::Poly8);
        }
        m_test_release_smp = static_cast<int>(m_sr * 0.68);
    }

    [[nodiscard]] int active_voice_count() const noexcept {
        int c = 0;
        for (const auto &v : m_voices) if (v.active()) ++c;
        return c;
    }

    inline void process_sample(float p_index, float p_ratio, float p_decay,
                               float p_fold, float p_tone, float p_drift,
                               int32_t topology, VoiceAllocMode,
                               float &out_l, float &out_r) noexcept {
        // Auto-release test chord cleanly
        if (m_test_release_smp > 0) {
            if (--m_test_release_smp == 0) {
                for (auto &v : m_voices) v.note_off(false);
            }
        }

        const float bend_ratio = (std::abs(m_pitch_bend_st) > 1e-4f)
            ? std::pow(2.0f, m_pitch_bend_st / 12.0f)
            : 1.0f;

        float sum_l = 0.0f, sum_r = 0.0f;
        float max_idx_env = 0.0f;
        for (auto &v : m_voices) {
            if (!v.active()) continue;
            float vl = 0.0f, vr = 0.0f;
            v.process_sample(p_index, p_ratio, p_decay, p_fold, p_tone, p_drift,
                             topology, bend_ratio, m_mod_wheel, vl, vr);
            sum_l += vl;
            sum_r += vr;
            max_idx_env = std::max(max_idx_env, v.idx_level());
        }
        m_live_idx = max_idx_env * p_index;

        // 15 Hz DC blocker on master bus (catches asymmetric wavefolder DC)
        const float dc_a = 0.998f;
        const float bl = sum_l - m_dc_xl + dc_a * m_dc_yl; m_dc_xl = sum_l; m_dc_yl = bl;
        const float br = sum_r - m_dc_xr + dc_a * m_dc_yr; m_dc_xr = sum_r; m_dc_yr = br;

        // Warm Berlin console saturation + headroom guard
        const float drv = 1.0f + p_drift * 0.55f;
        const float ol = std::tanh(bl * drv) / std::tanh(drv);
        const float or_ = std::tanh(br * drv) / std::tanh(drv);

        out_l = std::isfinite(ol) ? std::clamp(ol, -0.98f, 0.98f) : 0.0f;
        out_r = std::isfinite(or_) ? std::clamp(or_, -0.98f, 0.98f) : 0.0f;

        // Zero-crossing phase-locked oscilloscope capture (128 samples)
        const float mono = 0.5f * (out_l + out_r);
        if (!m_scope_capturing) {
            if (m_scope_holdoff > 0) {
                --m_scope_holdoff;
            } else if ((m_scope_prev <= 0.0f && mono > 0.0f) || m_scope_wait > 1024) {
                m_scope_capturing = true;
                m_scope_pos = 0;
                m_scope_wait = 0;
            } else {
                ++m_scope_wait;
            }
        }
        if (m_scope_capturing) {
            m_scope_buf[m_scope_pos++] = mono;
            if (m_scope_pos >= 128) {
                m_scope_capturing = false;
                m_scope_holdoff = std::max(128, static_cast<int>(m_sr / 90.0));
                m_scope_ready = true;
            }
        }
        m_scope_prev = mono;
    }

    void publish_telemetry(GlassFmTelemetry &tel, float pk_l, float pk_r) noexcept {
        m_meter_l = std::max(pk_l, m_meter_l * 0.88f);
        m_meter_r = std::max(pk_r, m_meter_r * 0.88f);
        tel.out_l_peak.store(m_meter_l, std::memory_order_relaxed);
        tel.out_r_peak.store(m_meter_r, std::memory_order_relaxed);
        tel.mod_index_live.store(m_live_idx, std::memory_order_relaxed);

        int count = 0;
        for (int i = 0; i < kMaxVoices; ++i) {
            if (m_voices[i].active()) {
                tel.active_notes[count].store(m_voices[i].midi_key(), std::memory_order_relaxed);
                ++count;
            }
        }
        for (int i = count; i < kMaxVoices; ++i) {
            tel.active_notes[i].store(-1, std::memory_order_relaxed);
        }
        tel.active_voices.store(count, std::memory_order_relaxed);

        if (m_scope_ready || count == 0) {
            for (int i = 0; i < 128; ++i) {
                tel.wave[i].store(count == 0 ? 0.0f : m_scope_buf[i], std::memory_order_relaxed);
            }
            m_scope_ready = false;
        }
    }

private:
    int alloc_voice() noexcept {
        // 1. Prefer inactive voice
        for (int i = 0; i < kMaxVoices; ++i) {
            if (!m_voices[i].active()) return i;
        }
        // 2. Prefer oldest releasing voice
        int best = -1;
        uint64_t oldest = UINT64_MAX;
        for (int i = 0; i < kMaxVoices; ++i) {
            if (!m_voices[i].gate() && m_voices[i].age() < oldest) {
                oldest = m_voices[i].age();
                best = i;
            }
        }
        if (best >= 0) return best;
        // 3. Steal oldest voice
        best = 0;
        oldest = m_voices[0].age();
        for (int i = 1; i < kMaxVoices; ++i) {
            if (m_voices[i].age() < oldest) {
                oldest = m_voices[i].age();
                best = i;
            }
        }
        return best;
    }

    double m_sr{48000.0};
    GlassFmVoice m_voices[kMaxVoices]{};
    uint64_t m_age_counter{0};
    float m_pitch_bend_st{0.0f};
    float m_mod_wheel{0.0f};
    bool m_sustain_pedal{false};
    int m_test_release_smp{0};

    float m_dc_xl{0.0f}, m_dc_yl{0.0f}, m_dc_xr{0.0f}, m_dc_yr{0.0f};
    float m_meter_l{0.0f}, m_meter_r{0.0f};
    float m_live_idx{0.0f};

    float m_scope_buf[128]{};
    int m_scope_pos{0};
    int m_scope_holdoff{0};
    int m_scope_wait{0};
    float m_scope_prev{0.0f};
    bool m_scope_capturing{false};
    bool m_scope_ready{false};
};

} // namespace aethel_glassfm
