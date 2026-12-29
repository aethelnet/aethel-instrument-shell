#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace aethel_koerper {

static constexpr float kPi = 3.14159265358979323846f;
static constexpr float kTwoPi = 6.28318530717958647692f;
static constexpr int kMaxVoices = 8;
static constexpr int kMaxDelayLen = 4096; // Supports down to ~24 Hz even at 96 kHz (2x HQ)

// 13 Parameters arranged cleanly in 3 Architectural Columns x 4 Rows + 4-Mode Topology Bar:
//   Col 0 (CORE A):  P1 FM_INDEX,  P4 FM_RATIO,    P7 WAVEFOLD,    P10 CORE_BLEND
//   Col 1 (CORE B):  P2 BODY_DECAY,P5 MATERIAL,    P8 ODE_CUTOFF,  P11 ODE_DRIVE
//   Col 2 (MATRIX):  P3 VACTROL,   P6 CHAOS_DEPTH, P9 CHAOS_RATE,  P12 BERLIN_STAGE
enum ParamId : uint32_t {
    pid_FM_INDEX     = 0,  // P1: Through-Zero Linear FM Index
    pid_BODY_DECAY   = 1,  // P2: Waveguide & Modal Corpus T60 Decay
    pid_VACTROL_ENV  = 2,  // P3: Macro Envelope + CdS Vactrol Optical Ring
    pid_FM_RATIO     = 3,  // P4: Harmonic/Crystal Modulator Ratio (0.5:1 .. 7:1)
    pid_MATERIAL     = 4,  // P5: Corpus Material (Wood/Skin -> Steel -> Glass Dispersion)
    pid_CHAOS_DEPTH  = 5,  // P6: 3D Lorenz Strange Attractor Modulation Depth
    pid_WAVEFOLD     = 6,  // P7: Buchla 259 Multi-Stage Wavefolder + Self-FM
    pid_ODE_CUTOFF   = 7,  // P8: Per-Voice Polyphonic Liquid-ODE / Vactrol LPG Cutoff
    pid_CHAOS_RATE   = 8,  // P9: Lorenz Differential Equation Integration Speed
    pid_CORE_BLEND   = 9,  // P10: Core A Direct <-> Core A-into-KÖRPER Injection
    pid_ODE_DRIVE    = 10, // P11: Per-Voice Nonlinear ODE Saturation & Resonance
    pid_BERLIN_STAGE = 11, // P12: Built-in RESONANZ Reverse-Grain + ZERFALL Analog Tape
    pid_TOPOLOGY     = 12, // Mode Bar: 0..3
    kParamCount      = 13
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
    {0.0, 1.0, 0.56}, // P1  FM INDEX
    {0.0, 1.0, 0.66}, // P2  BODY DECAY
    {0.0, 1.0, 0.52}, // P3  VACTROL ENV
    {0.0, 1.0, 0.43}, // P4  FM RATIO (2.00:1)
    {0.0, 1.0, 0.44}, // P5  MATERIAL / DISP
    {0.0, 1.0, 0.34}, // P6  CHAOS DEPTH
    {0.0, 1.0, 0.38}, // P7  BUCHLA FOLD
    {0.0, 1.0, 0.64}, // P8  ODE LPG CUTOFF
    {0.0, 1.0, 0.42}, // P9  CHAOS RATE
    {0.0, 1.0, 0.62}, // P10 CORE A -> BODY
    {0.0, 1.0, 0.42}, // P11 ODE DRIVE / RES
    {0.0, 1.0, 0.44}, // P12 BERLIN STAGE
    {0.0, 3.0, 0.0}   // TOPOLOGY (01 HYBRID EXCITE)
};

static constexpr const char *kTopologyLabels[4] = {
    "HYBRID EXCITE", "DUAL PARALLEL", "WEST-COAST LPG", "CHAOS MONOLITH"
};

static constexpr float kHarmonicRatios[8] = {
    0.50f, 1.00f, 1.50f, 2.00f, 3.00f, 4.00f, 5.00f, 7.00f
};
static constexpr float kCrystalRatios[8] = {
    0.7071f, 1.4142f, 1.6180f, 2.4142f, 2.7560f, 3.4142f, 4.6180f, 5.8284f
};

static inline float clamp_param(uint32_t id, double v) noexcept {
    if (id >= kParamCount || !std::isfinite(v)) return 0.0f;
    return static_cast<float>(std::clamp(v, kParamRanges[id].min_v, kParamRanges[id].max_v));
}

static inline float compute_fm_ratio(float p_ratio, int32_t topology) noexcept {
    const float u = std::clamp(p_ratio, 0.0f, 1.0f) * 7.0f;
    const int idx = std::min(6, static_cast<int>(std::floor(u)));
    const float frac = u - static_cast<float>(idx);
    float warped = 0.0f;
    if (frac <= 0.045f) warped = 0.0f;
    else if (frac >= 0.955f) warped = 1.0f;
    else {
        const float t = (frac - 0.045f) / 0.910f;
        const float c = 2.0f * t - 1.0f;
        warped = 0.5f + 0.5f * std::copysign(std::pow(std::abs(c), 1.55f), c);
    }
    const float *tbl = (topology == 3) ? kCrystalRatios : kHarmonicRatios;
    return tbl[idx] + (tbl[idx + 1] - tbl[idx]) * warped;
}

static inline float cutoff_param_to_hz(float u) noexcept {
    return 65.0f * std::pow(275.0f, std::clamp(u, 0.0f, 1.0f)); // 65 Hz .. 17.8 kHz
}

static inline void format_midi_note(int key, char *buf, size_t sz) noexcept {
    static constexpr const char *kNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int k = std::clamp(key, 0, 127);
    std::snprintf(buf, sz, "%s%d", kNames[k % 12], (k / 12) - 1);
}

// ============================================================================
// Telemetry Snapshot (Audio -> Lock-Free CAD UI)
// ============================================================================
struct KoerperTelemetry {
    static constexpr int kChaosTrail = 96;
    std::atomic<float> out_l_peak{0.0f};
    std::atomic<float> out_r_peak{0.0f};
    std::atomic<int>   active_voices{0};
    std::atomic<int>   active_notes[kMaxVoices]{};
    std::atomic<float> wave[128]{};
    std::atomic<float> env_core_a{0.0f};
    std::atomic<float> env_body{0.0f};
    std::atomic<float> env_lpg{0.0f};
    std::atomic<float> chaos_x_live{0.0f};
    std::atomic<float> chaos_y_live{0.0f};
    std::atomic<float> chaos_z_live{0.0f};
    std::atomic<int>   chaos_write{0};
    std::atomic<float> chaos_trail_x[kChaosTrail]{};
    std::atomic<float> chaos_trail_z[kChaosTrail]{};

    KoerperTelemetry() {
        for (int i = 0; i < kMaxVoices; ++i) active_notes[i].store(-1, std::memory_order_relaxed);
        for (int i = 0; i < 128; ++i) wave[i].store(0.0f, std::memory_order_relaxed);
        for (int i = 0; i < kChaosTrail; ++i) {
            chaos_trail_x[i].store(0.0f, std::memory_order_relaxed);
            chaos_trail_z[i].store(0.0f, std::memory_order_relaxed);
        }
    }
};

// ============================================================================
// Real-Time 3D Lorenz Strange Attractor (RK2 Midpoint Integrator)
//   dx/dt = 10*(y - x),  dy/dt = x*(28 - z) - y,  dz/dt = x*y - (8/3)*z
// Unconditionally bounded, smooth, non-repeating organic chaos!
// ============================================================================
class LorenzAttractor {
public:
    void reset() noexcept {
        m_x = 0.85;
        m_y = 1.15;
        m_z = 24.5;
        m_nx = m_ny = m_nz = 0.0f;
    }

    inline void step(float rate01, double sr) noexcept {
        // Integration speed from glacial 0.08x to lively 18x chaos
        const double speed = 0.14 * std::pow(95.0, static_cast<double>(std::clamp(rate01, 0.0f, 1.0f)));
        const double dt = std::min(0.0035, speed / std::max(1000.0, sr));

        constexpr double sigma = 10.0;
        constexpr double rho   = 28.0;
        constexpr double beta  = 8.0 / 3.0;

        // RK2 Midpoint step for clean phase-portrait stability
        const double k1x = sigma * (m_y - m_x);
        const double k1y = m_x * (rho - m_z) - m_y;
        const double k1z = m_x * m_y - beta * m_z;

        const double mx = m_x + 0.5 * dt * k1x;
        const double my = m_y + 0.5 * dt * k1y;
        const double mz = m_z + 0.5 * dt * k1z;

        m_x += dt * (sigma * (my - mx));
        m_y += dt * (mx * (rho - mz) - my);
        m_z += dt * (mx * my - beta * mz);

        if (!std::isfinite(m_x) || !std::isfinite(m_y) || !std::isfinite(m_z) ||
            std::abs(m_x) > 80.0 || std::abs(m_y) > 80.0 || std::abs(m_z) > 100.0) {
            reset();
        }

        // Normalize Lorenz butterfly range smoothly to [-1 .. +1]
        m_nx = std::clamp(static_cast<float>(m_x / 20.0), -1.0f, 1.0f);
        m_ny = std::clamp(static_cast<float>(m_y / 25.0), -1.0f, 1.0f);
        m_nz = std::clamp(static_cast<float>((m_z - 25.0) / 18.0), -1.0f, 1.0f);
    }

    [[nodiscard]] float nx() const noexcept { return m_nx; }
    [[nodiscard]] float ny() const noexcept { return m_ny; }
    [[nodiscard]] float nz() const noexcept { return m_nz; }

private:
    double m_x{0.85}, m_y{1.15}, m_z{24.5};
    float m_nx{0.0f}, m_ny{0.0f}, m_nz{0.0f};
};

// ============================================================================
// Single KÖRPER Hybrid Voice:
//   [Core A: TZFM + Buchla 259 Wavefolder]
//        │  (Direct Exciter Injection or Parallel)
//        ▼
//   [Core B: Pitch-Exact Dispersive Waveguide + 3-Mode Resonant Body]
//        │
//        ▼
//   [Per-Voice Polyphonic Tustin Liquid-ODE Filter & CdS Vactrol LPG]
// ============================================================================
class KoerperVoice {
public:
    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1000.0 && std::isfinite(sr)) ? sr : 48000.0;
        m_inv_sr = 1.0 / m_sr;
    }

    void reset() noexcept {
        m_active = false;
        m_gate = false;
        m_sustained = false;
        m_panic = false;
        m_midi_key = -1;
        m_note_id = -1;
        m_age = 0;
        m_car_phi = m_mod1_phi = m_mod2_phi = m_sub_phi = 0.0;
        m_mod_prev1 = m_mod_prev2 = m_mod2_prev = 0.0f;
        m_tz_dc_x = m_tz_dc_y = 0.0f;
        m_wg_write = 0;
        m_wg_lp = 0.0f;
        m_ap1_x = m_ap1_y = m_ap2_x = m_ap2_y = 0.0f;
        m_wg_dc_x = m_wg_dc_y = 0.0f;
        m_exc_env = 0.0f;
        m_amp_env = m_vac_fast = m_vac_slow = 0.0f;
        m_amp_stage = EnvStage::Idle;
        m_ode_ic1 = m_ode_ic2 = 0.0f;
        for (int k = 0; k < 3; ++k) { m_m1[k] = m_m2[k] = 0.0f; }
        std::memset(m_wg_buf, 0, sizeof(m_wg_buf));
    }

    void note_on(int midi_key, float velocity, int32_t note_id,
                 float detune_cents, float pan_pos, uint64_t age,
                 bool legato_glide, uint32_t seed) noexcept {
        const double target_hz = 440.0 * std::pow(2.0, (static_cast<double>(midi_key) - 69.0) / 12.0);
        m_midi_key = midi_key;
        m_note_id = note_id;
        m_vel = std::clamp(velocity, 0.06f, 1.0f);
        m_detune_ratio = std::pow(2.0, static_cast<double>(detune_cents) / 1200.0);
        m_pan = std::clamp(pan_pos, -1.0f, 1.0f);
        m_age = age;
        m_gate = true;
        m_sustained = false;
        m_panic = false;
        m_active = true;
        m_target_hz = target_hz;
        m_rng = 0x9E3779B9u ^ (seed * 2654435761u) ^ static_cast<uint32_t>(midi_key * 97);

        if (!legato_glide || m_cur_hz <= 1.0) {
            m_cur_hz = target_hz;
            m_car_phi = 0.0;
            m_mod1_phi = 0.0;
            m_mod2_phi = 0.125 * static_cast<double>(seed & 3u);
            m_sub_phi = 0.0;
            m_mod_prev1 = m_mod_prev2 = m_mod2_prev = 0.0f;
            m_tz_dc_x = m_tz_dc_y = 0.0f;
            // Clear waveguide gently for clean pitch onset without clicks
            std::memset(m_wg_buf, 0, sizeof(m_wg_buf));
            m_wg_lp = 0.0f;
            m_ap1_x = m_ap1_y = m_ap2_x = m_ap2_y = 0.0f;
            m_wg_dc_x = m_wg_dc_y = 0.0f;
        }

        m_amp_stage = EnvStage::Attack;
        m_exc_env = 1.0f;
        m_vac_fast = std::max(m_vac_fast, 0.15f);
        m_vac_slow = std::max(m_vac_slow, 0.08f);
    }

    void note_off(bool pedal_down) noexcept {
        if (pedal_down) { m_sustained = true; return; }
        m_gate = false;
        m_sustained = false;
        m_amp_stage = EnvStage::Release;
    }

    void release_sustain() noexcept {
        if (m_sustained) {
            m_sustained = false;
            m_gate = false;
            m_amp_stage = EnvStage::Release;
        }
    }

    void force_release() noexcept {
        m_gate = false;
        m_sustained = false;
        m_panic = true;
        m_exc_env = 0.0f;
        m_amp_stage = EnvStage::Release;
    }

    [[nodiscard]] bool active() const noexcept { return m_active; }
    [[nodiscard]] bool gate() const noexcept { return m_gate; }
    [[nodiscard]] int midi_key() const noexcept { return m_midi_key; }
    [[nodiscard]] int32_t note_id() const noexcept { return m_note_id; }
    [[nodiscard]] uint64_t age() const noexcept { return m_age; }
    [[nodiscard]] float core_a_env() const noexcept { return m_last_core_a; }
    [[nodiscard]] float body_env() const noexcept { return m_last_body; }
    [[nodiscard]] float lpg_env() const noexcept { return m_last_lpg; }

    inline void process_sample(const float p[12], int32_t topology,
                               float pitch_bend_ratio, float mod_wheel, float aftertouch,
                               float cx, float cy, float cz,
                               float &out_l, float &out_r) noexcept {
        if (!m_active) {
            out_l = out_r = 0.0f;
            m_last_core_a = m_last_body = m_last_lpg = 0.0f;
            return;
        }

        const float sr = static_cast<float>(m_sr);
        const float p_index   = p[pid_FM_INDEX];
        const float p_decay   = p[pid_BODY_DECAY];
        const float p_vac     = p[pid_VACTROL_ENV];
        const float p_ratio   = p[pid_FM_RATIO];
        const float p_mat     = p[pid_MATERIAL];
        const float p_chaos   = p[pid_CHAOS_DEPTH];
        const float p_fold    = p[pid_WAVEFOLD];
        const float p_cut     = p[pid_ODE_CUTOFF];
        const float p_blend   = p[pid_CORE_BLEND];
        const float p_drive   = p[pid_ODE_DRIVE];

        // ------------------------------------------------------------------
        // 1. Macro Envelope + Organic Buchla 292 CdS Vactrol Dual-Decay Ring
        // ------------------------------------------------------------------
        const float att_ms = (p_vac < 0.62f)
            ? (0.55f + p_vac * 5.0f)
            : (3.65f + std::pow((p_vac - 0.62f) / 0.38f, 2.0f) * 380.0f);
        const float dec_ms = 38.0f * std::pow(145.0f, p_vac);
        const float rel_ms = 48.0f * std::pow(75.0f, p_vac);
        const float sus_lvl = (p_vac < 0.25f)
            ? (0.05f + p_vac * 0.45f)
            : std::clamp(0.16f + (p_vac - 0.25f) * 0.86f, 0.16f, 0.88f);

        const float c_att = 1.0f - std::exp(-1.0f / std::max(1.0f, att_ms * 0.001f * sr));
        const float c_dec = 1.0f - std::exp(-1.0f / std::max(1.0f, dec_ms * 0.001f * sr));
        const float c_rel = 1.0f - std::exp(-1.0f / std::max(1.0f, rel_ms * 0.001f * sr));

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
        }

        // CdS Vactrol optical persistence: fast initial fall + luminous slow residual tail!
        // On explicit PANIC (all_notes_off), cleanly damp both envelopes in 8 ms!
        const float v_up   = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.0022f * sr));
        const float v_fast = 1.0f - std::exp(-1.0f / std::max(1.0f, (m_panic ? 0.006f : (0.022f + 0.12f * p_vac)) * sr));
        const float v_slow = 1.0f - std::exp(-1.0f / std::max(1.0f, (m_panic ? 0.008f : (0.140f + 0.85f * p_vac)) * sr));
        const float vac_in = m_panic ? 0.0f : (m_amp_env * (0.55f + 0.45f * m_vel));
        m_vac_fast += ((vac_in > m_vac_fast) ? v_up : v_fast) * (vac_in - m_vac_fast);
        m_vac_slow += ((vac_in > m_vac_slow) ? v_up : v_slow) * (vac_in - m_vac_slow);
        const float vactrol = 0.64f * m_vac_fast + 0.36f * m_vac_slow;

        // Crisp exciter strike envelope (10..45 ms pulse that injects Core A into Waveguide!)
        const float exc_ms = (topology == 3) ? 180.0f : (9.0f + p_vac * 36.0f);
        m_exc_env *= std::exp(-1.0f / std::max(1.0f, exc_ms * 0.001f * sr));

        // Voice auto-sleep only once BOTH amp/vactrol AND waveguide energy have died cleanly
        if (m_amp_stage == EnvStage::Release && vactrol < 1.8e-4f && m_last_body < 1.8e-4f) {
            m_active = false;
            out_l = out_r = 0.0f;
            return;
        }

        // ------------------------------------------------------------------
        // 2. Pitch Glide + Zero-Mean Chaos Micro-Pitch (only in Chaos Monolith)
        // ------------------------------------------------------------------
        const float glide_c = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.016f * sr));
        m_cur_hz += static_cast<double>(glide_c) * (m_target_hz - m_cur_hz);
        const float chaos_cents = (topology == 3) ? (p_chaos * 9.0f * cx) : 0.0f;
        const double f_car = std::clamp(
            m_cur_hz * m_detune_ratio * static_cast<double>(pitch_bend_ratio) *
                std::pow(2.0, static_cast<double>(chaos_cents) / 1200.0),
            20.0, m_sr * 0.38);

        // ------------------------------------------------------------------
        // 3. CORE A: Through-Zero Linear FM + Buchla 259 Multi-Stage Wavefolder
        // ------------------------------------------------------------------
        const float ratio = compute_fm_ratio(p_ratio, topology);
        const double f_mod1 = std::min(f_car * static_cast<double>(ratio), m_sr * 0.44);
        const double f_mod2 = std::min(f_mod1 * 1.41421356, m_sr * 0.44);

        m_mod1_phi += f_mod1 * m_inv_sr; if (m_mod1_phi >= 1.0) m_mod1_phi -= 1.0;
        m_mod2_phi += f_mod2 * m_inv_sr; if (m_mod2_phi >= 1.0) m_mod2_phi -= 1.0;
        m_sub_phi  += (f_car * 0.5) * m_inv_sr; if (m_sub_phi >= 1.0) m_sub_phi -= 1.0;

        // Chaos X modulates FM index & fold organically!
        const float mod_idx = std::clamp(p_index + p_chaos * 0.42f * cx + mod_wheel * 0.45f + aftertouch * 0.35f, 0.0f, 1.40f);
        const float mod_fld = std::clamp(p_fold  + p_chaos * 0.30f * cz, 0.0f, 1.25f);

        const float fb_avg = 0.5f * (m_mod_prev1 + m_mod_prev2);
        const float op2 = std::sin(kTwoPi * static_cast<float>(m_mod2_phi) + (topology == 3 ? 0.85f * m_mod_prev1 : 0.0f));
        const float raw_mod = std::sin(kTwoPi * static_cast<float>(m_mod1_phi)
                                       + mod_fld * 1.35f * fb_avg
                                       + (topology == 3 ? (0.75f * mod_idx * op2) : 0.0f));
        m_mod_prev2 = m_mod_prev1;
        m_mod_prev1 = raw_mod;
        m_mod2_prev = op2;

        // Fast-settling zero-mean DC block on TZFM modulator -> < 0.5 cents pitch lock!
        const float dc_mod = raw_mod - m_tz_dc_x + 0.9940f * m_tz_dc_y;
        m_tz_dc_x = raw_mod;
        m_tz_dc_y = dc_mod;

        const float tz_env = (topology == 3) ? (0.45f + 0.55f * vactrol) : (0.18f + 0.82f * vactrol);
        const float tz_depth = mod_idx * tz_env * 4.5f;
        const double dphi = (f_car * m_inv_sr) * (1.0 + static_cast<double>(tz_depth * dc_mod));
        m_car_phi += dphi;
        m_car_phi -= std::floor(m_car_phi); // Symmetric Through-Zero wrap!

        float core_a = std::sin(kTwoPi * static_cast<float>(m_car_phi));
        // Multi-stage Buchla 259 Wavefolder
        if (mod_fld > 0.01f) {
            const float fg = 1.0f + mod_fld * 4.0f;
            const float folded = 0.68f * std::sin(core_a * fg) + 0.32f * std::sin(core_a * fg * 0.5f);
            core_a = core_a + std::min(1.0f, mod_fld * 1.35f) * (folded - core_a);
        }
        // In West-Coast LPG mode, add rock-solid -1 octave sub-sine anchor!
        if (topology == 2) {
            const float sub_s = std::sin(kTwoPi * static_cast<float>(m_sub_phi));
            core_a = 0.72f * core_a + 0.34f * sub_s;
        }
        m_last_core_a = std::abs(core_a) * vactrol;

        // ------------------------------------------------------------------
        // 4. CORE B: Pitch-Exact Dispersive Waveguide + 3-Mode Resonant KÖRPER
        // ------------------------------------------------------------------
        float core_b = 0.0f;
        if (topology != 2) {
            const float eff_mat = std::clamp(p_mat + p_chaos * 0.25f * cz, 0.0f, 1.0f);
            // Loop 1-pole damping coefficient: Wood/Skin (mat=0 -> heavy damping) to Glass (mat=1 -> bright)
            const float damp_fc = 650.0f * std::pow(26.0f, eff_mat);
            const float a_lp = std::clamp(1.0f - std::exp(-kTwoPi * std::min(damp_fc, sr * 0.42f) / sr), 0.08f, 0.96f);

            // 2-stage stiffness dispersion allpass (0 = pure harmonic string -> 0.52 = glass/metal plate!)
            const float ap_c = (eff_mat > 0.35f) ? ((eff_mat - 0.35f) / 0.65f * 0.50f) : 0.0f;

            // Exact loop phase-delay compensation for 0.00-cent tuning across A2..A5!
            const double w = kTwoPi * f_car / m_sr;
            const double cos_w = std::cos(w);
            const double sin_w = std::sin(w);
            // 1-pole LP phase delay: H(z) = a / (1 - (1-a) z^-1)
            const double lp_re = 1.0 - (1.0 - static_cast<double>(a_lp)) * cos_w;
            const double lp_im = (1.0 - static_cast<double>(a_lp)) * sin_w;
            const double lp_delay = std::atan2(lp_im, lp_re) / std::max(1e-9, w);

            // 2x 1st-order Allpass phase delay: A(z) = (c + z^-1) / (1 + c z^-1)
            double ap_delay = 0.0;
            if (ap_c > 1e-4f) {
                const double c = static_cast<double>(ap_c);
                const double ph_ap = -std::atan2((1.0 - c * c) * sin_w, 2.0 * c + (1.0 + c * c) * cos_w);
                ap_delay = 2.0 * (ph_ap / std::max(1e-9, w));
            }

            const double raw_period = m_sr / f_car;
            const double delay_smp = std::clamp(raw_period - lp_delay - ap_delay, 2.0, static_cast<double>(kMaxDelayLen - 4));

            // Cubic Hermite fractional-delay read (ultra-clean high-octave precision!)
            const int d_int = static_cast<int>(std::floor(delay_smp));
            const float frac = static_cast<float>(delay_smp - static_cast<double>(d_int));
            const auto rd = [&](int off) noexcept -> float {
                return m_wg_buf[(m_wg_write - off) & (kMaxDelayLen - 1)];
            };
            const float ym1 = rd(d_int - 1);
            const float y0  = rd(d_int);
            const float y1  = rd(d_int + 1);
            const float y2  = rd(d_int + 2);
            const float c0 = y0;
            const float c1 = 0.5f * (y1 - ym1);
            const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
            const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
            const float delayed = ((c3 * frac + c2) * frac + c1) * frac + c0;

            // Loop lowpass damping
            m_wg_lp += a_lp * (delayed - m_wg_lp);
            float loop_sig = m_wg_lp;

            // 2-stage dispersion allpass (turns string into glassy/metallic body!)
            if (ap_c > 1e-4f) {
                const float y_ap1 = ap_c * loop_sig + m_ap1_x - ap_c * m_ap1_y;
                m_ap1_x = loop_sig; m_ap1_y = y_ap1;
                const float y_ap2 = ap_c * y_ap1 + m_ap2_x - ap_c * m_ap2_y;
                m_ap2_x = y_ap1; m_ap2_y = y_ap2;
                loop_sig = y_ap2;
            }

            // Pitch-compensated T60 feedback gain (0.14s .. 8.5s), rapid 8ms damp on PANIC
            const float t60 = m_panic ? 0.015f : (m_gate
                ? (0.16f * std::pow(55.0f, p_decay))
                : (0.08f * std::pow(35.0f, p_decay)));
            const float g_fb = std::clamp(std::pow(0.001f, static_cast<float>(raw_period / (t60 * m_sr))), 0.65f, 0.9988f);

            // Exciter injection:
            //   - Mode 0 (HYBRID EXCITE): Core A (TZFM + Wavefolder) shoots directly into Waveguide!
            //   - Mode 1 (DUAL PARALLEL): crisp mallet/noise transient strikes independent physical string!
            //   - Mode 3 (CHAOS MONOLITH): continuous Helmholtz bowed stick-slip + Core A cross-excitation!
            float inject = 0.0f;
            if (topology == 0) {
                const float strike_g = 0.62f * m_exc_env * (0.35f + 0.65f * m_vel);
                const float cont_g   = m_gate ? ((0.055f + 0.035f * p_blend) * vactrol) : 0.0f;
                inject = core_a * (strike_g + cont_g);
            } else if (topology == 1) {
                m_rng = m_rng * 1664525u + 1013904223u;
                const float wn = (static_cast<float>((m_rng >> 8) & 0xFFFFFFu) / 8388608.0f) - 1.0f;
                inject = (0.55f * wn + 0.45f * core_a) * m_exc_env * m_vel * 0.72f;
            } else {
                // Mode 3: Continuous Stribeck Helmholtz stick-slip bow driven by Core A + Chaos!
                const float bow_v = m_gate ? (0.42f + 0.36f * m_vel) : 0.0f;
                const float dv = bow_v - loop_sig;
                const float stick = dv * std::exp(-4.5f * dv * dv);
                inject = (0.34f * stick + 0.14f * core_a * (0.35f + 0.65f * m_exc_env)) * (m_gate ? 1.0f : 0.0f);
            }

            // Soft limiter inside loop prevents blowup while preserving natural overtone bloom
            const float next_wg = std::tanh(loop_sig * g_fb + inject);
            m_wg_buf[m_wg_write] = next_wg;
            m_wg_write = (m_wg_write + 1) & (kMaxDelayLen - 1);

            // DC blocker STRICTLY OUTSIDE resonant loop (zero pitch shift!)
            const float wg_clean = next_wg - m_wg_dc_x + 0.9975f * m_wg_dc_y;
            m_wg_dc_x = next_wg;
            m_wg_dc_y = wg_clean;

            // 3-Mode Acoustic Corpus Cavity (wooden chest / steel tank / glass dome tuned to material!)
            static constexpr float kBodyHz[3] = {148.0f, 392.0f, 940.0f};
            float body_res = 0.0f;
            const float mat_shift = 0.78f + 1.15f * eff_mat;
            for (int k = 0; k < 3; ++k) {
                const float bf = std::min(kBodyHz[k] * mat_shift, sr * 0.35f);
                const float bg = std::tan(kPi * bf / sr);
                const float bk = 0.24f; // Resonant corpus Q ~ 4.2
                const float ba1 = 1.0f / (1.0f + bg * (bg + bk));
                const float ba2 = bg * ba1;
                const float ba3 = bg * ba2;
                const float bv3 = wg_clean - m_m2[k];
                const float bv1 = ba1 * m_m1[k] + ba2 * bv3;
                const float bv2 = m_m2[k] + ba2 * m_m1[k] + ba3 * bv3;
                m_m1[k] = 2.0f * bv1 - m_m1[k];
                m_m2[k] = 2.0f * bv2 - m_m2[k];
                body_res += bv1 * (0.28f - 0.05f * k);
            }
            core_b = wg_clean + (0.20f + 0.55f * p_decay) * body_res;
        }
        m_last_body = std::abs(core_b);

        // ------------------------------------------------------------------
        // 5. Combine Core A & Core B per Topology + P10 CORE_BLEND
        // ------------------------------------------------------------------
        float pre_flt = 0.0f;
        if (topology == 0) {
            // Hybrid Excite: 0% = direct Core A -> 100% = pure Core A-excited KÖRPER waveguide!
            pre_flt = (1.0f - p_blend) * core_a * vactrol + p_blend * core_b * (0.35f + 0.65f * vactrol);
        } else if (topology == 1) {
            // Dual Parallel: both Core A & Core B layered boldly!
            const float a_w = std::cos(p_blend * kPi * 0.5f);
            const float b_w = std::sin(p_blend * kPi * 0.5f);
            pre_flt = a_w * core_a * vactrol + b_w * core_b * (0.45f + 0.55f * vactrol);
        } else if (topology == 2) {
            // West-Coast LPG: pure Core A + extra Buchla fold intensity from P10
            const float extra = 1.0f + p_blend * 1.4f;
            pre_flt = std::tanh(core_a * extra) * vactrol;
        } else {
            // Chaos Monolith: rich blend of cross-FM + continuous bowed corpus
            pre_flt = (1.0f - p_blend * 0.72f) * core_a * vactrol + (0.35f + 0.65f * p_blend) * core_b;
        }

        // ------------------------------------------------------------------
        // 6. Per-Voice Polyphonic Tustin Nonlinear Liquid-ODE / Vactrol LPG!
        // ------------------------------------------------------------------
        // Cutoff swept by P8 ODE_CUTOFF + CdS Vactrol optical envelope + Lorenz Chaos Y + key tracking!
        const float env_mod = (topology == 2) ? (vactrol * 0.78f) : (vactrol * 0.42f);
        const float cut_norm = std::clamp(p_cut * 0.76f + env_mod * (0.28f + 0.55f * p_cut)
                                          + p_chaos * 0.28f * cy + aftertouch * 0.25f, 0.0f, 1.0f);
        const float key_tr = std::pow(static_cast<float>(f_car) / 261.63f, 0.48f);
        const float fc = std::clamp(cutoff_param_to_hz(cut_norm) * (0.62f + 0.38f * key_tr),
                                    45.0f, static_cast<float>(m_sr * 0.42));

        // Nonlinear ODE saturation & resonant Q driven by P11 ODE_DRIVE
        const float drv_in = 1.0f + p_drive * 2.8f;
        const float x_ode = std::tanh(pre_flt * drv_in) / std::tanh(drv_in);
        const float q_val = 0.68f + p_drive * p_drive * 5.8f; // Smooth warm to singing self-osc!
        const float k_ode = 1.0f / q_val;
        const float g_ode = std::tan(kPi * fc / sr);
        const float a1 = 1.0f / (1.0f + g_ode * (g_ode + k_ode));
        const float a2 = g_ode * a1;
        const float a3 = g_ode * a2;

        const float v3 = x_ode - m_ode_ic2;
        const float v1 = a1 * m_ode_ic1 + a2 * v3;
        const float v2 = m_ode_ic2 + a2 * m_ode_ic1 + a3 * v3;
        // Nonlinear saturating integrator state (gives genuine analog Liquid-ODE liquid squish!)
        const float sat = 1.0f + p_drive * 1.15f;
        m_ode_ic1 = std::tanh((2.0f * v1 - m_ode_ic1) * sat) / sat;
        m_ode_ic2 = std::tanh((2.0f * v2 - m_ode_ic2) * sat) / sat;

        // Subtle LPG VCA coupling in West-Coast mode makes notes ring like physical Buchla 292!
        const float lpg_vca = (topology == 2) ? (0.12f + 0.88f * vactrol) : 1.0f;
        const float voice_out = v2 * lpg_vca * (0.34f + 0.66f * m_vel) * 0.44f;
        m_last_lpg = std::abs(voice_out);

        // Equal-power stereo pan + subtle Lorenz Z spatial animation
        const float pan = std::clamp(m_pan + p_chaos * 0.35f * cz, -1.0f, 1.0f);
        const float ang = (pan + 1.0f) * (kPi * 0.25f);
        out_l = voice_out * std::cos(ang) * 1.41421356f;
        out_r = voice_out * std::sin(ang) * 1.41421356f;
    }

private:
    enum class EnvStage : uint8_t { Idle = 0, Attack = 1, Decay = 2, Release = 3 };

    double m_sr{48000.0}, m_inv_sr{1.0 / 48000.0};
    bool m_active{false}, m_gate{false}, m_sustained{false}, m_panic{false};
    int m_midi_key{-1};
    int32_t m_note_id{-1};
    uint64_t m_age{0};
    float m_vel{0.8f}, m_pan{0.0f};
    double m_target_hz{261.63}, m_cur_hz{261.63}, m_detune_ratio{1.0};
    uint32_t m_rng{0x12345678u};

    // Core A state
    double m_car_phi{0.0}, m_mod1_phi{0.0}, m_mod2_phi{0.0}, m_sub_phi{0.0};
    float m_mod_prev1{0.0f}, m_mod_prev2{0.0f}, m_mod2_prev{0.0f};
    float m_tz_dc_x{0.0f}, m_tz_dc_y{0.0f};

    // Core B waveguide + modal body state
    float m_wg_buf[kMaxDelayLen]{};
    int m_wg_write{0};
    float m_wg_lp{0.0f};
    float m_ap1_x{0.0f}, m_ap1_y{0.0f}, m_ap2_x{0.0f}, m_ap2_y{0.0f};
    float m_wg_dc_x{0.0f}, m_wg_dc_y{0.0f};
    float m_m1[3]{}, m_m2[3]{};

    // Envelopes & Liquid ODE filter state
    EnvStage m_amp_stage{EnvStage::Idle};
    float m_amp_env{0.0f}, m_vac_fast{0.0f}, m_vac_slow{0.0f}, m_exc_env{0.0f};
    float m_ode_ic1{0.0f}, m_ode_ic2{0.0f};
    float m_last_core_a{0.0f}, m_last_body{0.0f}, m_last_lpg{0.0f};
};

// ============================================================================
// Built-In Berlin Stage: Stereo RESONANZ Reverse-Grain Cloud + ZERFALL Tape
// ============================================================================
class BerlinMasterStage {
public:
    static constexpr int kBufMask = 32767; // 32768 samples (~682 ms @ 48 kHz)

    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1000.0 && std::isfinite(sr)) ? sr : 48000.0;
    }

    void reset() noexcept {
        std::memset(m_buf_l, 0, sizeof(m_buf_l));
        std::memset(m_buf_r, 0, sizeof(m_buf_r));
        m_w = 0;
        m_g_phase = 0.0f;
        m_wow_phi = 0.0f;
        m_lp_l = m_lp_r = 0.0f;
    }

    inline void process_sample(float in_l, float in_r, float stage_amt,
                               float &out_l, float &out_r) noexcept {
        const float amt = std::clamp(stage_amt, 0.0f, 1.0f);
        m_buf_l[m_w] = in_l;
        m_buf_r[m_w] = in_r;

        // 1. Stereo ZERFALL Analog Tape Wow/Flutter Modulation Delay
        m_wow_phi += kTwoPi * 0.62f / static_cast<float>(m_sr);
        if (m_wow_phi >= kTwoPi) m_wow_phi -= kTwoPi;
        const float wow_l = 12.0f + amt * 28.0f * (0.5f + 0.5f * std::sin(m_wow_phi));
        const float wow_r = 16.0f + amt * 31.0f * (0.5f + 0.5f * std::cos(m_wow_phi * 1.13f));

        auto read_lin = [&](const float *buf, float delay) noexcept -> float {
            const float rpos = static_cast<float>(m_w) - delay;
            const int i0 = static_cast<int>(std::floor(rpos));
            const float f = rpos - static_cast<float>(i0);
            const float s0 = buf[i0 & kBufMask];
            const float s1 = buf[(i0 + 1) & kBufMask];
            return s0 + f * (s1 - s0);
        };

        const float tape_l = read_lin(m_buf_l, wow_l);
        const float tape_r = read_lin(m_buf_r, wow_r);

        // 2. Stereo RESONANZ Dual-Overlap Reverse-Grain Atmospheric Cloud
        const float grain_len = static_cast<float>(std::min(14000.0, m_sr * 0.24));
        m_g_phase += 1.0f / grain_len;
        if (m_g_phase >= 1.0f) m_g_phase -= 1.0f;

        const float p0 = m_g_phase;
        const float p1 = (m_g_phase + 0.5f >= 1.0f) ? (m_g_phase - 0.5f) : (m_g_phase + 0.5f);
        const float w0 = 0.5f - 0.5f * std::cos(kTwoPi * p0);
        const float w1 = 0.5f - 0.5f * std::cos(kTwoPi * p1);

        // Reverse playback tap sweeps backwards across grain buffer!
        const float d0 = 400.0f + (1.0f - p0) * grain_len;
        const float d1 = 400.0f + (1.0f - p1) * grain_len;
        // Cross-channel stereo ping-pong for wide Berlin cathedral depth
        const float gr_l = w0 * read_lin(m_buf_r, d0) + w1 * read_lin(m_buf_r, d1);
        const float gr_r = w0 * read_lin(m_buf_l, d0 * 1.07f) + w1 * read_lin(m_buf_l, d1 * 1.07f);

        // Warm 4.2 kHz tape HF damp on grain cloud so it sits lushly behind dry notes
        const float c_lp = 1.0f - std::exp(-kTwoPi * 4200.0f / static_cast<float>(m_sr));
        m_lp_l += c_lp * (gr_l - m_lp_l);
        m_lp_r += c_lp * (gr_r - m_lp_r);

        // Mild feedback into delay buffer creates evolving cavernous space at high STAGE
        const float fb = amt * 0.24f;
        m_buf_l[m_w] = std::tanh(in_l + m_lp_r * fb);
        m_buf_r[m_w] = std::tanh(in_r + m_lp_l * fb);
        m_w = (m_w + 1) & kBufMask;

        const float cloud_mix = amt * amt * 0.42f;
        const float dry_l = (amt > 0.01f) ? (in_l + amt * 0.45f * (tape_l - in_l)) : in_l;
        const float dry_r = (amt > 0.01f) ? (in_r + amt * 0.45f * (tape_r - in_r)) : in_r;

        // Berlin analog tape warmth saturation
        const float sat = 1.0f + amt * 0.85f;
        out_l = std::tanh((dry_l + cloud_mix * m_lp_l) * sat) / std::tanh(sat);
        out_r = std::tanh((dry_r + cloud_mix * m_lp_r) * sat) / std::tanh(sat);
    }

private:
    double m_sr{48000.0};
    float m_buf_l[32768]{};
    float m_buf_r[32768]{};
    int m_w{0};
    float m_g_phase{0.0f}, m_wow_phi{0.0f};
    float m_lp_l{0.0f}, m_lp_r{0.0f};
};

// ============================================================================
// AethelKoerperDsp — Flagship 8-Voice Hybrid Berlin Synthesizer Engine
// ============================================================================
class AethelKoerperDsp {
public:
    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1000.0 && std::isfinite(sr)) ? sr : 48000.0;
        for (auto &v : m_voices) v.set_sample_rate(m_sr);
        m_stage.set_sample_rate(m_sr);
    }

    void reset() noexcept {
        for (auto &v : m_voices) v.reset();
        m_lorenz.reset();
        m_stage.reset();
        m_age_counter = 0;
        m_pitch_bend_st = 0.0f;
        m_mod_wheel = 0.0f;
        m_aftertouch = 0.0f;
        m_sustain_pedal = false;
        m_test_release_smp = 0;
        m_dc_xl = m_dc_yl = m_dc_xr = m_dc_yr = 0.0f;
        m_meter_l = m_meter_r = 0.0f;
        m_e_core_a = m_e_body = m_e_lpg = 0.0f;
        m_scope_pos = m_scope_holdoff = m_scope_wait = 0;
        m_scope_prev = 0.0f;
        m_scope_capturing = m_scope_ready = false;
        m_chaos_accum = 0;
        std::memset(m_scope_buf, 0, sizeof(m_scope_buf));
    }

    void set_pitch_bend(float st) noexcept { m_pitch_bend_st = std::clamp(st, -12.0f, 12.0f); }
    void set_mod_wheel(float v) noexcept   { m_mod_wheel = std::clamp(v, 0.0f, 1.0f); }
    void set_aftertouch(float v) noexcept  { m_aftertouch = std::clamp(v, 0.0f, 1.0f); }

    void set_sustain_pedal(bool down) noexcept {
        m_sustain_pedal = down;
        if (!down) for (auto &v : m_voices) v.release_sustain();
    }

    void all_notes_off() noexcept {
        m_sustain_pedal = false;
        m_test_release_smp = 0;
        for (auto &v : m_voices) v.force_release();
    }

    void note_on(int midi_key, float velocity, int32_t note_id, VoiceAllocMode alloc) noexcept {
        const int key = std::clamp(midi_key, 12, 115);
        const float vel = std::clamp(velocity, 0.06f, 1.0f);

        if (alloc == VoiceAllocMode::Mono) {
            const bool legato = m_voices[0].active() && m_voices[0].gate();
            for (int i = 1; i < kMaxVoices; ++i) m_voices[i].force_release();
            const uint64_t age = ++m_age_counter;
            m_voices[0].note_on(key, vel, note_id, 0.0f, 0.0f, age, legato, static_cast<uint32_t>(age));
            return;
        }
        if (alloc == VoiceAllocMode::Uni2) {
            const int v0 = alloc_voice();
            const uint64_t age0 = ++m_age_counter;
            m_voices[v0].note_on(key, vel, note_id, -8.5f, -0.80f, age0, false, static_cast<uint32_t>(age0));
            const int v1 = alloc_voice();
            const uint64_t age1 = ++m_age_counter;
            m_voices[v1].note_on(key, vel, note_id, +8.5f, +0.80f, age1, false, static_cast<uint32_t>(age1 + 11u));
            return;
        }

        const int vi = alloc_voice();
        const uint64_t age = ++m_age_counter;
        static constexpr float kPans[8] = {-0.58f, +0.58f, -0.24f, +0.24f, -0.78f, +0.78f, -0.10f, +0.10f};
        m_voices[vi].note_on(key, vel, note_id, 0.0f, kPans[vi & 7], age, false, static_cast<uint32_t>(age + vi * 17));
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

    // Dark Berlin Dmin9 + Sub Fifth audition chord!
    void trigger_test_chord() noexcept {
        all_notes_off();
        static constexpr int kChord[4] = {38, 50, 57, 60}; // D2, D3, A3, C4
        for (int i = 0; i < 4; ++i) {
            note_on(kChord[i], 0.84f - 0.05f * i, -1, VoiceAllocMode::Poly8);
        }
        m_test_release_smp = static_cast<int>(m_sr * 0.72);
    }

    [[nodiscard]] int active_voice_count() const noexcept {
        int c = 0;
        for (const auto &v : m_voices) if (v.active()) ++c;
        return c;
    }

    inline void process_sample(const float p[12], int32_t topology, VoiceAllocMode,
                               KoerperTelemetry *tel_for_trail,
                               float &out_l, float &out_r) noexcept {
        if (m_test_release_smp > 0 && --m_test_release_smp == 0) {
            for (auto &v : m_voices) v.note_off(false);
        }

        // 1. Advance Real-Time 3D Lorenz Strange Attractor
        m_lorenz.step(p[pid_CHAOS_RATE], m_sr);
        const float cx = m_lorenz.nx();
        const float cy = m_lorenz.ny();
        const float cz = m_lorenz.nz();

        // Push butterfly phase-portrait point at ~60 Hz
        const int chaos_hop = std::max(256, static_cast<int>(m_sr / 60.0));
        if (++m_chaos_accum >= chaos_hop) {
            m_chaos_accum = 0;
            if (tel_for_trail) {
                const int wi = tel_for_trail->chaos_write.load(std::memory_order_relaxed);
                tel_for_trail->chaos_trail_x[wi].store(cx, std::memory_order_relaxed);
                tel_for_trail->chaos_trail_z[wi].store(cz, std::memory_order_relaxed);
                tel_for_trail->chaos_write.store((wi + 1) % KoerperTelemetry::kChaosTrail, std::memory_order_relaxed);
            }
        }

        // 2. Sum 8 Polyphonic Hybrid Voices
        const float bend_ratio = (std::abs(m_pitch_bend_st) > 1e-4f)
            ? std::pow(2.0f, m_pitch_bend_st / 12.0f) : 1.0f;
        float sum_l = 0.0f, sum_r = 0.0f;
        float ca = 0.0f, cb = 0.0f, cl = 0.0f;
        for (auto &v : m_voices) {
            if (!v.active()) continue;
            float vl = 0.0f, vr = 0.0f;
            v.process_sample(p, topology, bend_ratio, m_mod_wheel, m_aftertouch, cx, cy, cz, vl, vr);
            sum_l += vl;
            sum_r += vr;
            ca = std::max(ca, v.core_a_env());
            cb = std::max(cb, v.body_env());
            cl = std::max(cl, v.lpg_env());
        }
        m_e_core_a = std::max(ca, m_e_core_a * 0.9992f);
        m_e_body   = std::max(cb, m_e_body   * 0.9992f);
        m_e_lpg    = std::max(cl, m_e_lpg    * 0.9992f);

        // 3. Built-in Berlin Stage (RESONANZ Reverse-Grain + ZERFALL Tape)
        float st_l = sum_l, st_r = sum_r;
        m_stage.process_sample(sum_l, sum_r, p[pid_BERLIN_STAGE], st_l, st_r);

        // Master 15 Hz DC blocker + headroom guard
        const float dc_a = 0.998f;
        const float bl = st_l - m_dc_xl + dc_a * m_dc_yl; m_dc_xl = st_l; m_dc_yl = bl;
        const float br = st_r - m_dc_xr + dc_a * m_dc_yr; m_dc_xr = st_r; m_dc_yr = br;

        out_l = std::isfinite(bl) ? std::clamp(bl, -0.98f, 0.98f) : 0.0f;
        out_r = std::isfinite(br) ? std::clamp(br, -0.98f, 0.98f) : 0.0f;

        // 4. Phase-locked 4x-decimated oscilloscope capture (128 pts = 512 samples = 10.6 ms -> full bass/chord cycles!)
        const float mono = 0.5f * (out_l + out_r);
        if (!m_scope_capturing) {
            if (m_scope_holdoff > 0) --m_scope_holdoff;
            else if ((m_scope_prev <= 0.0f && mono > 0.0f) || m_scope_wait > 1024) {
                m_scope_capturing = true;
                m_scope_pos = 0;
                m_scope_sub = 0;
                m_scope_wait = 0;
            } else ++m_scope_wait;
        }
        if (m_scope_capturing) {
            if (m_scope_sub == 0) {
                m_scope_buf[m_scope_pos++] = mono;
                if (m_scope_pos >= 128) {
                    m_scope_capturing = false;
                    m_scope_holdoff = std::max(128, static_cast<int>(m_sr / 75.0));
                    m_scope_ready = true;
                }
            }
            m_scope_sub = (m_scope_sub + 1) & 3;
        }
        m_scope_prev = mono;
    }

    void publish_telemetry(KoerperTelemetry &tel, float pk_l, float pk_r) noexcept {
        m_meter_l = std::max(pk_l, m_meter_l * 0.88f);
        m_meter_r = std::max(pk_r, m_meter_r * 0.88f);
        tel.out_l_peak.store(m_meter_l, std::memory_order_relaxed);
        tel.out_r_peak.store(m_meter_r, std::memory_order_relaxed);
        tel.env_core_a.store(std::clamp(m_e_core_a, 0.0f, 1.0f), std::memory_order_relaxed);
        tel.env_body.store(std::clamp(m_e_body, 0.0f, 1.0f), std::memory_order_relaxed);
        tel.env_lpg.store(std::clamp(m_e_lpg * 2.2f, 0.0f, 1.0f), std::memory_order_relaxed);
        tel.chaos_x_live.store(m_lorenz.nx(), std::memory_order_relaxed);
        tel.chaos_y_live.store(m_lorenz.ny(), std::memory_order_relaxed);
        tel.chaos_z_live.store(m_lorenz.nz(), std::memory_order_relaxed);

        int count = 0;
        for (int i = 0; i < kMaxVoices; ++i) {
            if (m_voices[i].active()) {
                tel.active_notes[count].store(m_voices[i].midi_key(), std::memory_order_relaxed);
                ++count;
            }
        }
        for (int i = count; i < kMaxVoices; ++i) tel.active_notes[i].store(-1, std::memory_order_relaxed);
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
        for (int i = 0; i < kMaxVoices; ++i) if (!m_voices[i].active()) return i;
        int best = -1;
        uint64_t oldest = UINT64_MAX;
        for (int i = 0; i < kMaxVoices; ++i) {
            if (!m_voices[i].gate() && m_voices[i].age() < oldest) { oldest = m_voices[i].age(); best = i; }
        }
        if (best >= 0) return best;
        best = 0; oldest = m_voices[0].age();
        for (int i = 1; i < kMaxVoices; ++i) {
            if (m_voices[i].age() < oldest) { oldest = m_voices[i].age(); best = i; }
        }
        return best;
    }

    double m_sr{48000.0};
    KoerperVoice m_voices[kMaxVoices]{};
    LorenzAttractor m_lorenz{};
    BerlinMasterStage m_stage{};

    uint64_t m_age_counter{0};
    float m_pitch_bend_st{0.0f}, m_mod_wheel{0.0f}, m_aftertouch{0.0f};
    bool m_sustain_pedal{false};
    int m_test_release_smp{0};

    float m_dc_xl{0.0f}, m_dc_yl{0.0f}, m_dc_xr{0.0f}, m_dc_yr{0.0f};
    float m_meter_l{0.0f}, m_meter_r{0.0f};
    float m_e_core_a{0.0f}, m_e_body{0.0f}, m_e_lpg{0.0f};

    float m_scope_buf[128]{};
    int m_scope_pos{0}, m_scope_sub{0}, m_scope_holdoff{0}, m_scope_wait{0}, m_chaos_accum{0};
    float m_scope_prev{0.0f};
    bool m_scope_capturing{false}, m_scope_ready{false};
};

} // namespace aethel_koerper
