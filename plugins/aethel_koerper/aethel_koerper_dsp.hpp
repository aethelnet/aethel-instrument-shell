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
static constexpr int kCorpusModes = 8;

// 13 Flagship Parameters arranged in 3 Architectural Columns x 4 Rows + 4-Mode Bar:
//   Col 0 (ANALOG SWARM):    P1 SWARM DETUNE,  P4 OSC MORPH,     P7 SYNC / FOLD,    P10 CORPUS MIX
//   Col 1 (KÖRPER + LADDER): P2 CORPUS Q/RING, P5 BODY MATERIAL, P8 ODE 24DB CUT,   P11 ODE DRIVE/RES
//   Col 2 (CHAOS + STAGE):   P3 VACTROL ENV,   P6 LORENZ CHAOS,  P9 CHAOS RATE,     P12 WAREHOUSE STAGE
enum ParamId : uint32_t {
    pid_SWARM        = 0,  // P1: 5-Osc Stereo Analog Supersaw / Reese Detune Spread
    pid_BODY_RING    = 1,  // P2: 8-Mode Physical Corpus Q / Resonance Ring
    pid_VACTROL_ENV  = 2,  // P3: Macro Envelope + Buchla CdS Vactrol Optical Decay
    pid_OSC_MORPH    = 3,  // P4: Sub-Heavy Saw -> PWM Square -> 5th/Oct Power Swarm
    pid_MATERIAL     = 4,  // P5: Wood Chest -> Concrete Bunker -> Steel Plate -> Dark Choir Formants
    pid_CHAOS_DEPTH  = 5,  // P6: 3D Lorenz Strange Attractor Modulation Depth
    pid_SYNC_FOLD    = 6,  // P7: PolyBLEP Hard-Sync Ratio Sweep + Analog Wavefolder Grit
    pid_ODE_CUTOFF   = 7,  // P8: Per-Voice 24 dB/oct Nonlinear Liquid-ODE Ladder Cutoff
    pid_CHAOS_RATE   = 8,  // P9: Lorenz Differential Equation Speed
    pid_CORPUS_MIX   = 9,  // P10: Direct Analog Swarm <-> 8-Mode Physical KÖRPER Injection
    pid_ODE_DRIVE    = 10, // P11: 4-Pole Transistor Ladder Saturation & Bass-Compensated Resonance
    pid_BERLIN_STAGE = 11, // P12: Stereo BBD Ensemble Chorus + Warehouse Cloud + ZERFALL Tape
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
    {0.0, 1.0, 0.52}, // P1  SWARM DETUNE
    {0.0, 1.0, 0.58}, // P2  CORPUS RING (Q)
    {0.0, 1.0, 0.46}, // P3  VACTROL ENV
    {0.0, 1.0, 0.34}, // P4  OSC MORPH
    {0.0, 1.0, 0.42}, // P5  BODY MATERIAL (Concrete/Steel)
    {0.0, 1.0, 0.32}, // P6  LORENZ CHAOS
    {0.0, 1.0, 0.18}, // P7  SYNC / FOLD
    {0.0, 1.0, 0.54}, // P8  ODE 24DB CUTOFF
    {0.0, 1.0, 0.44}, // P9  CHAOS RATE
    {0.0, 1.0, 0.58}, // P10 CORPUS MIX
    {0.0, 1.0, 0.34}, // P11 ODE DRIVE / RES
    {0.0, 1.0, 0.22}, // P12 WAREHOUSE STAGE (tight studio focus by default; crank up for cavernous space)
    {0.0, 3.0, 0.0}   // TOPOLOGY (01 CORPUS EXCITE)
};

static constexpr const char *kTopologyLabels[4] = {
    "CORPUS EXCITE", "REESE / SWARM", "ACID / LPG", "CHAOS MONOLITH"
};

static inline float clamp_param(uint32_t id, double v) noexcept {
    if (id >= kParamCount || !std::isfinite(v)) return 0.0f;
    return static_cast<float>(std::clamp(v, kParamRanges[id].min_v, kParamRanges[id].max_v));
}

static inline float cutoff_param_to_hz(float u) noexcept {
    return 48.0f * std::pow(360.0f, std::clamp(u, 0.0f, 1.0f)); // 48 Hz .. 17.3 kHz
}

static inline const char *material_zone_label(float m) noexcept {
    if (m < 0.18f) return "WOOD";
    if (m < 0.50f) return "CONCRETE";
    if (m < 0.82f) return "STEEL";
    return "CHOIR";
}

// Single Source of Truth for the 8-Mode Physical KÖRPER Acoustic Resonator Bank!
// Smoothly morphs: 0.00 = WOOD CHEST | 0.33 = CONCRETE BUNKER | 0.67 = STEEL PLATE | 1.00 = DARK CHOIR FORMANTS
static inline void eval_corpus_mode(int m, float f_base, float eff_mat, float vowel_mod,
                                    float &out_hz, float &out_gain, float &out_qmul) noexcept {
    // 0: WOOD CHEST (hollow marimba / cello timber cavity — warm hollow low-mids, fast HF absorption)
    static constexpr float kWoodRat[kCorpusModes]  = {1.00f, 1.50f, 2.00f, 2.76f, 3.98f, 5.40f, 6.80f, 8.20f};
    static constexpr float kWoodGain[kCorpusModes] = {1.38f, 1.08f, 0.72f, 0.88f, 0.44f, 0.18f, 0.08f, 0.04f};
    static constexpr float kWoodQMul[kCorpusModes] = {1.40f, 1.20f, 0.95f, 0.82f, 0.55f, 0.40f, 0.30f, 0.22f};

    // 1: CONCRETE BUNKER (brutalist Berlin tunnel / hollow dissonant slab cluster in 400-2200 Hz!)
    static constexpr float kConcRat[kCorpusModes]  = {1.41f, 1.87f, 2.49f, 3.26f, 4.21f, 5.42f, 6.89f, 8.65f};
    static constexpr float kConcGain[kCorpusModes] = {0.55f, 1.08f, 1.38f, 1.32f, 1.18f, 0.96f, 0.72f, 0.48f};
    static constexpr float kConcQMul[kCorpusModes] = {1.15f, 1.45f, 1.60f, 1.55f, 1.40f, 1.25f, 1.10f, 0.92f};

    // 2: TENSIONED STEEL PLATE (Chladni stiff-plate f_n ~ n^2 dispersion — shimmering industrial metal even on bass notes!)
    static constexpr float kSteelRat[kCorpusModes]  = {1.00f, 2.14f, 3.41f, 5.18f, 7.62f, 10.85f, 14.90f, 19.80f};
    static constexpr float kSteelGain[kCorpusModes] = {0.26f, 0.56f, 0.88f, 1.16f, 1.34f, 1.32f, 1.22f, 1.08f};
    static constexpr float kSteelQMul[kCorpusModes] = {0.65f, 1.15f, 1.60f, 2.05f, 2.45f, 2.75f, 2.90f, 2.95f};

    // 3: DARK CATHEDRAL CHOIR (Gothic vocal tract formants: OOH <-> AAH + 2.5kHz Singer's Formant!)
    static constexpr float kChoirOoHz[kCorpusModes] = {165.0f, 310.0f, 470.0f, 740.0f, 1040.0f, 2420.0f, 2950.0f, 3620.0f};
    static constexpr float kChoirAhHz[kCorpusModes] = {185.0f, 390.0f, 650.0f, 1120.0f, 1380.0f, 2600.0f, 3180.0f, 3850.0f};
    static constexpr float kChoirGain[kCorpusModes] = {0.36f, 1.15f, 1.18f, 1.32f, 1.12f, 1.28f, 0.96f, 0.60f};
    static constexpr float kChoirQMul[kCorpusModes] = {0.65f, 1.05f, 1.20f, 1.30f, 1.35f, 1.55f, 1.45f, 1.20f};

    const float mat3 = std::clamp(eff_mat, 0.0f, 1.0f) * 3.0f;
    const float v_u  = std::clamp(0.45f + 0.45f * vowel_mod, 0.0f, 1.0f);
    const float choir_hz = (kChoirOoHz[m] + v_u * (kChoirAhHz[m] - kChoirOoHz[m]))
                         * std::pow(std::max(30.0f, f_base) / 146.83f, 0.22f);

    if (mat3 < 1.0f) {
        const float u = mat3;
        out_hz   = f_base * (kWoodRat[m]  + u * (kConcRat[m]  - kWoodRat[m]));
        out_gain = kWoodGain[m] + u * (kConcGain[m] - kWoodGain[m]);
        out_qmul = kWoodQMul[m] + u * (kConcQMul[m] - kWoodQMul[m]);
    } else if (mat3 < 2.0f) {
        const float u = mat3 - 1.0f;
        out_hz   = f_base * (kConcRat[m]  + u * (kSteelRat[m]  - kConcRat[m]));
        out_gain = kConcGain[m] + u * (kSteelGain[m] - kConcGain[m]);
        out_qmul = kConcQMul[m] + u * (kSteelQMul[m] - kConcQMul[m]);
    } else {
        const float u = mat3 - 2.0f;
        const float f_steel = f_base * kSteelRat[m];
        out_hz   = f_steel + u * (choir_hz - f_steel);
        out_gain = kSteelGain[m] + u * (kChoirGain[m] - kSteelGain[m]);
        out_qmul = kSteelQMul[m] + u * (kChoirQMul[m] - kSteelQMul[m]);
    }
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
        const double speed = 0.16 * std::pow(95.0, static_cast<double>(std::clamp(rate01, 0.0f, 1.0f)));
        const double dt = std::min(0.0035, speed / std::max(1000.0, sr));

        constexpr double sigma = 10.0, rho = 28.0, beta = 8.0 / 3.0;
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
// Band-Limited PolyBLEP Helper (Zero Harsh Digital Aliasing!)
// ============================================================================
static inline float poly_blep(float t, float dt) noexcept {
    if (dt <= 1e-6f) return 0.0f;
    if (t < dt) {
        const float u = t / dt;
        return u + u - u * u - 1.0f;
    }
    if (t > 1.0f - dt) {
        const float u = (t - 1.0f) / dt;
        return u * u + u + u + 1.0f;
    }
    return 0.0f;
}

// ============================================================================
// Single KÖRPER Flagship Voice:
//   [Core A: 5-Osc PolyBLEP Analog Swarm + Hard-Sync Screamer + Sub-Octave]
//        │  (Direct or Excited into Physical Corpus)
//        ▼
//   [Core B: 8-Mode Physical Corpus Bank (Wood -> Concrete -> Steel -> Choir)]
//        │
//        ▼
//   [Per-Voice 4-Pole 24 dB/oct Saturating Liquid-ODE Ladder + Vactrol LPG]
// ============================================================================
class KoerperVoice {
public:
    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1000.0 && std::isfinite(sr)) ? sr : 48000.0;
        m_inv_sr = 1.0 / m_sr;
    }

    void reset() noexcept {
        m_active = m_gate = m_sustained = m_panic = false;
        m_midi_key = -1;
        m_note_id = -1;
        m_age = 0;
        for (int i = 0; i < 5; ++i) m_sw_phi[i] = 0.0f;
        m_sync_phi = m_sub_phi = 0.0f;
        for (int k = 0; k < kCorpusModes; ++k) { m_m1[k] = m_m2[k] = 0.0f; }
        for (int s = 0; s < 4; ++s) { m_lad_l[s] = m_lad_r[s] = 0.0f; }
        m_amp_env = m_vac_fast = m_vac_slow = m_flt_env = 0.0f;
        m_strike_env = m_strike_lp = m_prev_ca = m_body_lp_l = m_body_lp_r = 0.0f;
        m_rng = 0x9E3779B9u;
        m_amp_stage = EnvStage::Idle;
        m_last_core_a = m_last_body = m_last_lpg = 0.0f;
    }

    void note_on(int midi_key, float velocity, int32_t note_id,
                 float detune_cents, float pan_pos, uint64_t age,
                 bool legato_glide, uint32_t seed) noexcept {
        const double target_hz = 440.0 * std::pow(2.0, (static_cast<double>(midi_key) - 69.0) / 12.0);
        m_midi_key = midi_key;
        m_note_id = note_id;
        m_vel = std::clamp(velocity, 0.08f, 1.0f);
        m_detune_ratio = std::pow(2.0, static_cast<double>(detune_cents) / 1200.0);
        m_pan = std::clamp(pan_pos, -1.0f, 1.0f);
        m_age = age;
        m_gate = true;
        m_sustained = false;
        m_panic = false;
        m_active = true;
        m_target_hz = target_hz;
        m_rng = (seed * 747796405u) ^ static_cast<uint32_t>(midi_key * 2891336453u) ^ 0xA5A5A5A5u;
        if (m_rng == 0u) m_rng = 0x9E3779B9u;

        if (!legato_glide || m_cur_hz <= 1.0) {
            m_cur_hz = target_hz;
            // Analog free-running phase spread across the 5 swarm oscillators (zero robotic comb spike!)
            uint32_t h = seed * 2654435761u + static_cast<uint32_t>(midi_key * 131);
            m_sw_phi[0] = 0.0f; // Center oscillator phase-locked for punchy bass attack!
            for (int i = 1; i < 5; ++i) {
                h = h * 1664525u + 1013904223u;
                m_sw_phi[i] = static_cast<float>((h >> 8) & 0xFFFFu) / 65536.0f;
            }
            m_sync_phi = 0.0f;
            m_sub_phi = 0.0f;
            for (int k = 0; k < kCorpusModes; ++k) { m_m1[k] *= 0.25f; m_m2[k] *= 0.25f; }
            m_strike_env = 1.0f;
        } else {
            m_strike_env = std::max(m_strike_env, 0.45f);
        }

        m_amp_stage = EnvStage::Attack;
        m_flt_env = 1.0f;
        m_vac_fast = std::max(m_vac_fast, 0.12f);
        m_vac_slow = std::max(m_vac_slow, 0.06f);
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
        const float p_swarm  = p[pid_SWARM];
        const float p_ring   = p[pid_BODY_RING];
        const float p_vac    = p[pid_VACTROL_ENV];
        const float p_morph  = p[pid_OSC_MORPH];
        const float p_mat    = p[pid_MATERIAL];
        const float p_chaos  = p[pid_CHAOS_DEPTH];
        const float p_sync   = p[pid_SYNC_FOLD];
        const float p_cut    = p[pid_ODE_CUTOFF];
        const float p_cmix   = p[pid_CORPUS_MIX];
        const float p_drive  = p[pid_ODE_DRIVE];

        // ------------------------------------------------------------------
        // 1. Macro Envelope + Buchla 292 CdS Vactrol Optical Tail
        // ------------------------------------------------------------------
        const float att_ms = (p_vac < 0.62f)
            ? (0.5f + p_vac * 5.5f)
            : (3.9f + std::pow((p_vac - 0.62f) / 0.38f, 2.0f) * 420.0f);
        const float dec_ms = 36.0f * std::pow(150.0f, p_vac);
        const float rel_ms = m_panic ? 6.0f : (44.0f * std::pow(72.0f, p_vac));
        const float sus_lvl = (p_vac < 0.22f)
            ? (0.04f + p_vac * 0.55f)
            : std::clamp(0.16f + (p_vac - 0.22f) * 0.90f, 0.16f, 0.92f);

        const float c_att = 1.0f - std::exp(-1.0f / std::max(1.0f, att_ms * 0.001f * sr));
        const float c_dec = 1.0f - std::exp(-1.0f / std::max(1.0f, dec_ms * 0.001f * sr));
        const float c_rel = 1.0f - std::exp(-1.0f / std::max(1.0f, rel_ms * 0.001f * sr));

        if (m_amp_stage == EnvStage::Attack) {
            m_amp_env += c_att * (1.06f - m_amp_env);
            if (m_amp_env >= 1.0f) { m_amp_env = 1.0f; m_amp_stage = EnvStage::Decay; }
        } else if (m_amp_stage == EnvStage::Decay) {
            m_amp_env += c_dec * (sus_lvl - m_amp_env);
        } else {
            m_amp_env += c_rel * (0.0f - m_amp_env);
        }

        const float v_up   = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.0018f * sr));
        const float v_fast = 1.0f - std::exp(-1.0f / std::max(1.0f, (m_panic ? 0.005f : (0.018f + 0.10f * p_vac)) * sr));
        const float v_slow = 1.0f - std::exp(-1.0f / std::max(1.0f, (m_panic ? 0.007f : (0.120f + 0.72f * p_vac)) * sr));
        const float vac_in = m_panic ? 0.0f : (m_amp_env * (0.55f + 0.45f * m_vel));
        m_vac_fast += ((vac_in > m_vac_fast) ? v_up : v_fast) * (vac_in - m_vac_fast);
        m_vac_slow += ((vac_in > m_vac_slow) ? v_up : v_slow) * (vac_in - m_vac_slow);
        const float vactrol = 0.68f * m_vac_fast + 0.32f * m_vac_slow;

        // Snappy filter/sync pluck transient
        const float fenv_dec = 1.0f - std::exp(-1.0f / std::max(1.0f, (0.025f + p_vac * 0.42f) * sr));
        m_flt_env += fenv_dec * ((m_gate ? (sus_lvl * 0.45f) : 0.0f) - m_flt_env);

        if (m_amp_stage == EnvStage::Release && vactrol < 1.8e-4f && m_last_body < 2.2e-4f) {
            m_active = false;
            out_l = out_r = 0.0f;
            return;
        }

        // ------------------------------------------------------------------
        // 2. Pitch Glide + Chaos Pitch Drift (in Chaos Monolith only)
        // ------------------------------------------------------------------
        const float glide_c = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.015f * sr));
        m_cur_hz += static_cast<double>(glide_c) * (m_target_hz - m_cur_hz);
        const float chaos_cents = (topology == 3) ? (p_chaos * 14.0f * cx) : 0.0f;
        const double f0 = std::clamp(
            m_cur_hz * m_detune_ratio * static_cast<double>(pitch_bend_ratio) *
                std::pow(2.0, static_cast<double>(chaos_cents) / 1200.0),
            20.0, m_sr * 0.36);

        // ------------------------------------------------------------------
        // 3. CORE A: 5-Osc PolyBLEP Analog Swarm + Hard-Sync Screamer + Sub!
        //    (Zero FM overlap with S02 GLASS FM — pure Berlin analog weight!)
        // ------------------------------------------------------------------
        // Asymmetric JP-8000/Virus detune spread + mix-focused stereo panning (keeps phantom center tight!)
        static constexpr float kDetuneMul[5] = {0.0f, -0.44f, +0.46f, -1.00f, +1.03f};
        static constexpr float kSwarmPan[5]  = {0.0f, -0.34f, +0.34f, -0.68f, +0.68f};

        const float eff_swarm = std::clamp(p_swarm + p_chaos * 0.28f * cx, 0.0f, 1.0f);
        // Up to +/- 46 cents for huge Reese / Warehouse Supersaw!
        const float max_cents = (topology == 1 ? 48.0f : 36.0f) * eff_swarm * eff_swarm;

        // P4 OSC MORPH: 0..0.35 Sub-Saw -> 0.35..0.70 PWM Square -> 0.70..1.0 Fifth/Octave Swarm!
        const float pw = std::clamp(0.50f - 0.38f * std::sin(p_morph * kPi) + 0.14f * p_chaos * cy, 0.10f, 0.90f);
        const float sq_blend = (p_morph < 0.35f) ? 0.0f
            : ((p_morph < 0.65f) ? ((p_morph - 0.35f) / 0.30f) : (1.0f - (p_morph - 0.65f) / 0.35f * 0.55f));
        const float fifth_amt = std::clamp((p_morph - 0.62f) / 0.38f, 0.0f, 1.0f);

        float sw_l = 0.0f, sw_r = 0.0f;
        bool master_wrapped = false;
        const float side_w = 0.20f + 0.80f * std::min(1.0f, eff_swarm * 1.4f);

        for (int i = 0; i < 5; ++i) {
            // Voices 3 & 4 shift smoothly toward +7 semitones (perfect 5th = 1.4983x) or +12 st when OSC MORPH > 62%!
            double harm_mul = 1.0;
            if (fifth_amt > 0.01f) {
                if (i == 3) harm_mul = 1.0 + 0.498307 * static_cast<double>(fifth_amt); // +7 st Power Fifth!
                else if (i == 4) harm_mul = 1.0 + 1.0 * static_cast<double>(fifth_amt); // +12 st Octave!
            }
            const double d_rat = std::pow(2.0, static_cast<double>(kDetuneMul[i] * max_cents) / 1200.0);
            const float dt = static_cast<float>(std::min(0.45, (f0 * harm_mul * d_rat) * m_inv_sr));

            float phi = m_sw_phi[i] + dt;
            if (phi >= 1.0f) {
                phi -= 1.0f;
                if (i == 0) master_wrapped = true;
            }
            m_sw_phi[i] = phi;

            // Band-limited PolyBLEP Sawtooth
            float saw = (2.0f * phi - 1.0f) - poly_blep(phi, dt);
            // Band-limited PolyBLEP Variable PWM Pulse
            float sq = (phi < pw ? 1.0f : -1.0f) + poly_blep(phi, dt)
                       - poly_blep((phi - pw < 0.0f) ? (phi - pw + 1.0f) : (phi - pw), dt);
            const float osc = saw + sq_blend * (sq - saw);

            const float w = (i == 0) ? 1.0f : (side_w * 0.68f);
            const float pan = kSwarmPan[i] * eff_swarm;
            sw_l += osc * w * (1.0f - 0.5f * std::max(0.0f, pan));
            sw_r += osc * w * (1.0f + 0.5f * std::min(0.0f, pan));
        }
        const float sw_norm = 1.0f / std::sqrt(1.0f + 4.0f * (side_w * 0.72f) * (side_w * 0.72f));
        sw_l *= sw_norm * 1.15f;
        sw_r *= sw_norm * 1.15f;

        // Hard-Sync Screamer Slave Oscillator (P7 SYNC / FOLD + Envelope + Mod Wheel + Chaos X!)
        const float sync_amt = std::clamp(p_sync + mod_wheel * 0.40f + aftertouch * 0.30f + p_chaos * 0.32f * cx, 0.0f, 1.35f);
        const float sync_ratio = 1.0f + sync_amt * (1.8f + 5.2f * m_flt_env);
        const float dt_sync = static_cast<float>(std::min(0.46, (f0 * static_cast<double>(sync_ratio)) * m_inv_sr));
        if (master_wrapped) {
            m_sync_phi = m_sw_phi[0] * sync_ratio; // Sub-sample phase reset eliminates sync jitter!
            m_sync_phi -= std::floor(m_sync_phi);
        } else {
            m_sync_phi += dt_sync;
            if (m_sync_phi >= 1.0f) m_sync_phi -= 1.0f;
        }
        const float sync_osc = (2.0f * m_sync_phi - 1.0f) - poly_blep(m_sync_phi, dt_sync);

        // Blend Hard-Sync + Analog Wavefold grit cleanly into stereo Swarm
        const float sync_mix = std::clamp(p_sync * (topology == 2 ? 0.85f : 0.62f), 0.0f, 0.85f);
        float ca_l = (1.0f - sync_mix * 0.42f) * sw_l + sync_mix * 0.85f * sync_osc;
        float ca_r = (1.0f - sync_mix * 0.42f) * sw_r + sync_mix * 0.85f * sync_osc;

        if (p_sync > 0.25f) {
            const float fw = (p_sync - 0.25f) / 0.75f;
            const float fg = 1.0f + fw * (topology == 2 ? 3.8f : 2.2f);
            ca_l = (1.0f - 0.48f * fw) * ca_l + 0.48f * fw * std::sin(ca_l * fg);
            ca_r = (1.0f - 0.48f * fw) * ca_r + 0.48f * fw * std::sin(ca_r * fg);
        }

        // Focused Analog Sub-Octave + Fundamental Chest Anchor (scales cleanly by topology & morph so chords don't muddy!)
        const float dt_sub = static_cast<float>(std::min(0.45, (f0 * 0.5) * m_inv_sr));
        m_sub_phi += dt_sub;
        if (m_sub_phi >= 1.0f) m_sub_phi -= 1.0f;
        const float fund_sin = std::sin(kTwoPi * m_sw_phi[0]);
        const float sub_wave = 0.72f * std::sin(kTwoPi * m_sub_phi)
                             + 0.28f * ((m_sub_phi < 0.5f) ? (4.0f * m_sub_phi - 1.0f) : (3.0f - 4.0f * m_sub_phi));
        const float morph_lean = 1.0f - 0.65f * p_morph;
        const float cmix_lean  = 1.0f - 0.45f * p_cmix;
        const float sub_lvl = (topology == 1 || topology == 2)
            ? (0.34f + 0.18f * morph_lean)
            : ((0.18f + 0.16f * morph_lean) * cmix_lean);
        const float chest_anchor = sub_wave * sub_lvl + fund_sin * 0.26f;
        // Studio gain-staging: keep Core A nominal peak around 0 dBu (~0.9) so the 24dB Ladder breathes cleanly!
        ca_l = (ca_l + chest_anchor) * 0.62f;
        ca_r = (ca_r + chest_anchor) * 0.62f;

        const float ca_mono = 0.5f * (ca_l + ca_r);
        m_last_core_a = std::min(1.0f, std::abs(ca_mono) * 1.45f * vactrol);

        // ------------------------------------------------------------------
        // 4. Per-Voice 4-Pole (24 dB/oct) Saturating Liquid-ODE Transistor Ladder!
        //    Runs on Core A Analog Swarm FIRST so its lowpass NEVER chokes
        //    Steel Plate shimmer or Dark Choir vocal formants in Core B!
        // ------------------------------------------------------------------
        const float f_base = static_cast<float>(f0);
        const float env_amt = (topology == 2) ? (0.72f * vactrol + 0.30f * m_flt_env) : (0.34f * vactrol + 0.24f * m_flt_env);
        const float vel_cut = (m_vel - 0.65f) * 0.14f;
        const float cut_u = std::clamp(p_cut * 0.78f + env_amt * (0.24f + 0.56f * p_cut)
                                       + vel_cut + p_chaos * 0.28f * cy + aftertouch * 0.25f, 0.0f, 1.0f);
        const float key_tr = std::pow(f_base / 146.83f, 0.45f);
        const float fc = std::clamp(cutoff_param_to_hz(cut_u) * (0.65f + 0.35f * key_tr), 36.0f, sr * 0.41f);

        const float g_f = std::tan(kPi * fc / sr);
        const float G   = g_f / (1.0f + g_f);
        const float G2  = G * G;
        const float G3  = G2 * G;
        const float G4  = G2 * G2;

        // Resonance k_res: 0 .. 3.88 with FULL DC/sub-bass passband preservation!
        // Calibrated analog drive curve: crystal-clean below 40%, warm kiss around 35-55%, screaming overdrive > 65%!
        const float k_res = p_drive * p_drive * (topology == 2 ? 3.90f : 3.80f);
        const float drv   = 0.65f + 0.80f * p_drive + 2.15f * p_drive * p_drive;
        const float bass_comp = 1.0f + 0.90f * k_res; // 100% preserves 40-120 Hz club sub at high Resonance!

        auto process_ladder_4p = [&](float x, float s[4]) noexcept -> float {
            const float xin = std::tanh(x * drv) * (bass_comp / std::tanh(drv));
            const float S = G3 * s[0] + G2 * s[1] + G * s[2] + s[3];
            const float u = (xin - k_res * S) / (1.0f + k_res * G4);
            // Generous 1.85x internal analog headroom inside ladder poles so low/mid drive stays open & airy!
            float y = 1.85f * std::tanh(u * (1.0f / 1.85f));
            for (int st = 0; st < 4; ++st) {
                const float v = (y - s[st]) * G;
                y = v + s[st];
                s[st] = 1.85f * std::tanh((y + v) * (1.0f / 1.85f));
            }
            const float pd_hi = std::max(0.0f, (p_drive - 0.50f) / 0.50f);
            const float out_drv = 0.72f + 1.55f * pd_hi * pd_hi;
            return std::tanh(y * out_drv) / std::tanh(0.72f) * 0.72f;
        };

        float sw_pre_l = ca_l * vactrol;
        float sw_pre_r = ca_r * vactrol;
        if (topology == 2) {
            const float hot = 1.05f + p_cmix * 1.15f;
            sw_pre_l = std::tanh(ca_l * hot) * vactrol;
            sw_pre_r = std::tanh(ca_r * hot) * vactrol;
        }

        // Controlled resonance bass-floor compensation (keeps low end tight instead of sub-muddy!)
        const float sub_floor = sub_wave * vactrol * (0.04f + 0.08f * p_drive * p_drive);
        const float lad_l = process_ladder_4p(sw_pre_l, m_lad_l) + sub_floor;
        const float lad_r = process_ladder_4p(sw_pre_r, m_lad_r) + sub_floor;

        // ------------------------------------------------------------------
        // 5. CORE B: 8-Mode Physical KÖRPER Acoustic Resonator Bank!
        //    Uses +6 dB/oct Bridge/Lip Differentiator (flattens sawtooth 1/n
        //    roll-off into a 0 dB Dirac impulse train!) + True Physical Mallet
        //    Impulse Compensation so WOOD / CONCRETE / STEEL / CHOIR jump out
        //    with UNMISTAKABLE full-scale acoustic authority!
        // ------------------------------------------------------------------
        const float eff_mat = std::clamp(p_mat + p_chaos * 0.20f * cz, 0.0f, 1.0f);
        const float mat3    = eff_mat * 3.0f;
        const float wood_u  = std::clamp(1.0f - mat3, 0.0f, 1.0f);
        const float steel_u = std::clamp(1.0f - std::abs(mat3 - 2.0f), 0.0f, 1.0f);
        const float choir_u = std::clamp(mat3 - 2.0f, 0.0f, 1.0f);

        // Fast xorshift32 white noise for velocity-scaled physical mallet/hammer strike & choral air
        uint32_t rx = m_rng;
        rx ^= rx << 13; rx ^= rx >> 17; rx ^= rx << 5;
        m_rng = rx;
        const float wn = (static_cast<float>(rx & 0xFFFFu) * (1.0f / 32768.0f)) - 1.0f;

        // 7 ms percussive physical striker (wakes up ALL inharmonic Wood/Concrete/Steel modes!)
        const float strike_dec = std::exp(-1.0f / std::max(1.0f, (0.0065f + wood_u * 0.0045f) * sr));
        m_strike_env *= m_panic ? 0.75f : strike_dec;

        // Material-colored striker:
        //   WOOD = warm felt/timber knock (<1.2 kHz) | CONCRETE = gritty stone hit | STEEL = sharp metallic hammer ping!
        const float strike_fc = 900.0f + eff_mat * 4800.0f;
        const float c_st = 1.0f - std::exp(-kTwoPi * std::min(strike_fc, sr * 0.40f) / sr);
        m_strike_lp += c_st * (wn - m_strike_lp);
        const float strike_color = (mat3 < 1.0f)
            ? m_strike_lp * 1.85f                                        // Hollow woody mallet knock!
            : ((mat3 < 2.0f)
                ? (m_strike_lp * 0.85f + (wn - m_strike_lp) * 1.15f)     // Heavy Berlin concrete/girder impact!
                : ((wn - m_strike_lp) * 2.10f * (1.0f - 0.75f * choir_u) + m_strike_lp * 0.40f)); // Sharp steel hammer clang!

        // True impulse-compensated striker energy (offsets narrow bandpass BW/(sr/2) loss!)
        const float strike_burst = strike_color * m_strike_env * (2.6f + 2.8f * m_vel) * (1.0f - 0.82f * choir_u);

        // Subtle Vactrol-gated continuous bow/breath texture (gives Steel bowed shimmer & Choir airy breath!)
        const float air_amt = (0.04f + 0.14f * steel_u + 0.24f * choir_u) * (m_gate ? 1.0f : 0.25f);
        const float air_tex = (choir_u > 0.15f ? m_strike_lp : (wn - m_strike_lp)) * air_amt * vactrol;

        // +6 dB/oct Bridge/Lip Differentiator: cancels sawtooth -6 dB/oct roll-off so
        // Steel upper modes (2k-6k Hz) & Choir F2/F3 formants (1k-3k Hz) roar at FULL authority!
        const float ca_diff = (ca_mono - 0.94f * m_prev_ca) * 2.85f;
        m_prev_ca = ca_mono;
        const float lad_mono = 0.5f * (lad_l + lad_r);

        // Wood uses warm fundamental-rich Swarm; Concrete/Steel/Choir progressively engage full flat-spectrum Dirac exciter!
        const float flat_w = 0.22f + 0.78f * std::min(1.0f, mat3 * 0.55f);
        const float exc_in = m_panic ? 0.0f : (
            (ca_diff * flat_w + (ca_mono * (1.0f - 0.55f * flat_w) + lad_mono * 0.35f)) * vactrol * 1.15f
            + strike_burst * 0.78f
            + air_tex
        );

        const float base_q = m_panic ? 1.2f : (5.0f * std::pow(6.2f, p_ring)); // Q base: 5.0 .. 31.0
        float cb_l = 0.0f, cb_r = 0.0f;

        for (int m = 0; m < kCorpusModes; ++m) {
            float mf = f_base, mg = 0.5f, qmul = 1.0f;
            eval_corpus_mode(m, f_base, eff_mat, cy * (0.25f + 0.75f * p_chaos), mf, mg, qmul);
            mf = std::clamp(mf, 45.0f, sr * 0.41f);

            // Choir keeps authentic vocal formant Q (6..16) so vowels sing cleanly; Steel upper modes ring up to Q=48!
            const float q_max = 48.0f - 32.0f * choir_u;
            const float q_m = m_panic ? 1.2f : std::clamp(base_q * qmul, 2.5f, q_max);
            const float k_m = 1.0f / q_m;
            // True acoustic resonator gain: boosts narrow high-Q Steel & Vocal Formant modes so they cut cleanly!
            const float q_comp = 1.25f + 1.05f * std::sqrt(q_m / 4.0f);

            const float g  = std::tan(kPi * mf / sr);
            const float a1 = 1.0f / (1.0f + g * (g + k_m));
            const float a2 = g * a1;
            const float a3 = g * a2;
            const float v3 = exc_in - m_m2[m];
            const float v1 = a1 * m_m1[m] + a2 * v3;
            const float v2 = m_m2[m] + a2 * m_m1[m] + a3 * v3;
            m_m1[m] = 2.0f * v1 - m_m1[m];
            m_m2[m] = 2.0f * v2 - m_m2[m];

            const float mode_out = v1 * k_m * q_comp * mg * 0.64f;
            // Physically-accurate frequency-aware stereo radiation:
            // Low body modes (<260 Hz) radiate omnidirectionally (centered, tight mix punch);
            // Upper acoustic modes (>300 Hz) open smoothly into crisp physical stereo lobes!
            const float lobe = std::clamp((mf - 260.0f) / 600.0f, 0.0f, 1.0f) * 0.24f;
            if ((m & 1) == 0) {
                cb_l += mode_out * (1.0f + lobe);
                cb_r += mode_out * (1.0f - lobe);
            } else {
                cb_l += mode_out * (1.0f - lobe);
                cb_r += mode_out * (1.0f + lobe);
            }
        }

        // Material-specific acoustic damping (Wood warm & hollow, Concrete punchy tunnel mids, Steel & Choir wide open!)
        const float mat_air_hz = (mat3 < 1.0f) ? (1250.0f + mat3 * 4200.0f)
                               : ((mat3 < 2.0f) ? (5450.0f + (mat3 - 1.0f) * 8400.0f) : 13800.0f);
        const float body_fc = std::clamp(mat_air_hz * (0.32f + 0.92f * std::pow(p_cut, 0.45f)), 240.0f, sr * 0.42f);
        const float c_blp = 1.0f - std::exp(-kTwoPi * body_fc / sr);
        m_body_lp_l += c_blp * (cb_l - m_body_lp_l);
        m_body_lp_r += c_blp * (cb_r - m_body_lp_r);

        // Open console headroom on pure Physical KÖRPER output (clean dynamics, soft rounding only on hot strikes)
        cb_l = 1.12f * std::tanh(m_body_lp_l * 0.78f);
        cb_r = 1.12f * std::tanh(m_body_lp_r * 0.78f);
        m_last_body = std::min(1.0f, 0.5f * (std::abs(cb_l) + std::abs(cb_r)));

        // ------------------------------------------------------------------
        // 6. Topology Routing: Equal-Power Morph between Fat 24dB Ladder Swarm
        //    and Full-Scale Physical KÖRPER Body (Wood/Concrete/Steel/Choir)!
        // ------------------------------------------------------------------
        float yl = 0.0f, yr = 0.0f;
        const float body_carve = std::clamp(p_cmix * (0.94f + 0.06f * choir_u), 0.0f, 0.96f);
        if (topology == 0) {
            // 01 CORPUS EXCITE: At 0% = pure Analog Swarm; at 58% = 50/50 Hybrid; at 100% = PURE Physical KÖRPER!
            const float dry_w = 1.0f - body_carve;
            const float wet_w = 1.54f * p_cmix;
            yl = lad_l * dry_w + cb_l * wet_w;
            yr = lad_r * dry_w + cb_r * wet_w;
        } else if (topology == 1) {
            // 02 REESE / SWARM: Full-throttle Berghain Analog Swarm + Bold Parallel Corpus Halo!
            yl = lad_l * (1.06f - 0.42f * p_cmix) + cb_l * (1.24f * p_cmix);
            yr = lad_r * (1.06f - 0.42f * p_cmix) + cb_r * (1.24f * p_cmix);
        } else if (topology == 2) {
            // 03 ACID / LPG: Screaming Hard-Sync Ladder + Snappy Physical Acoustic Ring!
            yl = lad_l * (1.02f - 0.48f * p_cmix) + cb_l * (1.16f * p_cmix);
            yr = lad_r * (1.02f - 0.48f * p_cmix) + cb_r * (1.16f * p_cmix);
        } else {
            // 04 CHAOS MONOLITH: Saturated Swarm + Dense Resonant Industrial Corpus!
            const float dry_w = std::max(0.08f, 0.72f - 0.62f * p_cmix);
            const float wet_w = 0.58f + 1.20f * p_cmix;
            yl = std::tanh((lad_l * dry_w + cb_l * wet_w) * 1.18f);
            yr = std::tanh((lad_r * dry_w + cb_r * wet_w) * 1.18f);
        }

        // Warm transistor console drive (clean below 50% so Wood stays pure; roars & growls HARD 50% -> 100%!)
        const float pd_hi = std::max(0.0f, (p_drive - 0.50f) / 0.50f);
        const float post_drv = 1.0f + pd_hi * pd_hi * 4.8f;
        const float post_norm = 1.0f / std::tanh(post_drv);
        yl = std::tanh(yl * post_drv) * post_norm;
        yr = std::tanh(yr * post_drv) * post_norm;

        // Vactrol VCA coupling (in Acid/LPG mode makes notes bounce optically!)
        const float vca = (topology == 2) ? (0.10f + 0.90f * vactrol) : 1.0f;
        const float gain = vca * (0.44f + 0.56f * m_vel) * 0.72f;
        m_last_lpg = std::min(1.0f, 0.5f * (std::abs(yl) + std::abs(yr)) * vca);

        // Focused stereo voice positioning + restrained Lorenz Z drift (keeps mix center solid!)
        const float pan = std::clamp(m_pan + p_chaos * 0.12f * cz, -0.85f, 0.85f);
        const float ang = (pan + 1.0f) * (kPi * 0.25f);
        const float gl = std::cos(ang) * 1.41421356f * gain;
        const float gr = std::sin(ang) * 1.41421356f * gain;

        out_l = yl * gl;
        out_r = yr * gr;
    }

private:
    enum class EnvStage : uint8_t { Idle = 0, Attack = 1, Decay = 2, Release = 3 };

    double m_sr{48000.0}, m_inv_sr{1.0 / 48000.0};
    bool m_active{false}, m_gate{false}, m_sustained{false}, m_panic{false};
    int m_midi_key{-1};
    int32_t m_note_id{-1};
    uint64_t m_age{0};
    float m_vel{0.8f}, m_pan{0.0f};
    double m_target_hz{146.83}, m_cur_hz{146.83}, m_detune_ratio{1.0};

    // Core A Analog Swarm + Hard-Sync + Sub
    float m_sw_phi[5]{};
    float m_sync_phi{0.0f}, m_sub_phi{0.0f};

    // Core B 8-Mode Physical Corpus Resonators + Acoustic Striker/Damper
    float m_m1[kCorpusModes]{}, m_m2[kCorpusModes]{};
    uint32_t m_rng{0x9E3779B9u};
    float m_strike_env{0.0f}, m_strike_lp{0.0f}, m_prev_ca{0.0f};
    float m_body_lp_l{0.0f}, m_body_lp_r{0.0f};

    // Per-voice 4-Pole 24dB/oct Saturating Liquid-ODE Ladder (stereo!)
    float m_lad_l[4]{}, m_lad_r[4]{};

    // Envelopes
    EnvStage m_amp_stage{EnvStage::Idle};
    float m_amp_env{0.0f}, m_vac_fast{0.0f}, m_vac_slow{0.0f}, m_flt_env{0.0f};
    float m_last_core_a{0.0f}, m_last_body{0.0f}, m_last_lpg{0.0f};
};

// ============================================================================
// Built-In Berlin Warehouse Stage: Stereo BBD Ensemble Chorus + Diffusion + Tape
// ============================================================================
class BerlinWarehouseStage {
public:
    static constexpr int kBufMask = 32767;

    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1000.0 && std::isfinite(sr)) ? sr : 48000.0;
    }

    void reset() noexcept {
        std::memset(m_buf_l, 0, sizeof(m_buf_l));
        std::memset(m_buf_r, 0, sizeof(m_buf_r));
        m_w = 0;
        m_ch_phi = 0.0f;
        m_lp_l = m_lp_r = 0.0f;
        m_fx_lp_l = m_fx_lp_r = 0.0f;
        m_rev_lp_l = m_rev_lp_r = 0.0f;
        m_side_lp1 = m_side_lp2 = 0.0f;
    }

    inline void process_sample(float in_l, float in_r, float stage_amt,
                               float &out_l, float &out_r) noexcept {
        const float amt = std::clamp(stage_amt, 0.0f, 1.0f);
        const float sr = static_cast<float>(m_sr);

        // High-pass the FX send @ 220 Hz BEFORE chorus/diffusion so bass & sub NEVER wash out in stereo!
        const float c_fx_hp = 1.0f - std::exp(-kTwoPi * 220.0f / sr);
        m_fx_lp_l += c_fx_hp * (in_l - m_fx_lp_l);
        m_fx_lp_r += c_fx_hp * (in_r - m_fx_lp_r);
        const float send_l = in_l - m_fx_lp_l;
        const float send_r = in_r - m_fx_lp_r;

        // 1. Clean Stereo BBD Ensemble Chorus (runs on >220 Hz only — crystal width, zero bass mud!)
        m_ch_phi += kTwoPi * 0.44f / sr;
        if (m_ch_phi >= kTwoPi) m_ch_phi -= kTwoPi;
        const float lfo1 = std::sin(m_ch_phi);
        const float lfo2 = std::sin(m_ch_phi * 1.37f + 2.094f);
        const float sr_ms = sr * 0.001f;

        auto rd = [&](const float *buf, float d_smp) noexcept -> float {
            const float rp = static_cast<float>(m_w) - d_smp;
            const int i0 = static_cast<int>(std::floor(rp));
            const float f = rp - static_cast<float>(i0);
            return buf[i0 & kBufMask] + f * (buf[(i0 + 1) & kBufMask] - buf[i0 & kBufMask]);
        };

        const float ch_l = 0.5f * (rd(m_buf_l, (8.2f + 2.6f * lfo1) * sr_ms) + rd(m_buf_r, (12.4f - 2.3f * lfo2) * sr_ms));
        const float ch_r = 0.5f * (rd(m_buf_r, (8.9f - 2.6f * lfo1) * sr_ms) + rd(m_buf_l, (13.3f + 2.3f * lfo2) * sr_ms));

        // 2. Sculpted Berlin Concrete Warehouse Diffusion Taps (band-limited 320 Hz .. 4.4 kHz — sits cleanly in any mix!)
        const float diff_l = 0.34f * rd(m_buf_r, 41.0f * sr_ms) + 0.28f * rd(m_buf_l, 79.0f * sr_ms) + 0.20f * rd(m_buf_r, 131.0f * sr_ms);
        const float diff_r = 0.34f * rd(m_buf_l, 47.0f * sr_ms) + 0.28f * rd(m_buf_r, 89.0f * sr_ms) + 0.20f * rd(m_buf_l, 143.0f * sr_ms);

        const float c_lp = 1.0f - std::exp(-kTwoPi * 5600.0f / sr);
        m_lp_l += c_lp * (diff_l - m_lp_l);
        m_lp_r += c_lp * (diff_r - m_lp_r);

        const float c_rev_hp = 1.0f - std::exp(-kTwoPi * 300.0f / sr);
        m_rev_lp_l += c_rev_hp * (m_lp_l - m_rev_lp_l);
        m_rev_lp_r += c_rev_hp * (m_lp_r - m_rev_lp_r);
        const float space_l = m_lp_l - m_rev_lp_l;
        const float space_r = m_lp_r - m_rev_lp_r;

        // Clean high-passed cross-feedback prevents low-mid mud buildup in reverb tail
        const float fb = amt * 0.28f;
        m_buf_l[m_w] = std::tanh(send_l + space_r * fb);
        m_buf_r[m_w] = std::tanh(send_r + space_l * fb);
        m_w = (m_w + 1) & kBufMask;

        // Dry signal stays 100% punchy & front-of-mix; chorus & warehouse halo bloom cleanly above 220 Hz
        const float chorus_w = amt * 0.42f;
        const float space_w  = amt * amt * 0.56f;
        const float mix_l = in_l + ch_l * chorus_w + space_l * space_w;
        const float mix_r = in_r + ch_r * chorus_w + space_r * space_w;

        // 3. Mastering Elliptical Sub Mono-Maker (2-pole 12 dB/oct Side HPF @ 155 Hz):
        //    Locks sub & low-bass dead-center (zero stereo mud / zero mono-sum phase loss),
        //    while keeping upper mids & highs wide, dimensional, and crystal-clear in the mix!
        const float mid  = 0.5f * (mix_l + mix_r);
        const float side = 0.5f * (mix_l - mix_r);
        const float c_mono = 1.0f - std::exp(-kTwoPi * 155.0f / sr);
        m_side_lp1 += c_mono * (side - m_side_lp1);
        const float side_hp1 = side - m_side_lp1;
        m_side_lp2 += c_mono * (side_hp1 - m_side_lp2);
        const float clean_side = (side_hp1 - m_side_lp2) * 0.88f;

        const float foc_l = mid + clean_side;
        const float foc_r = mid - clean_side;

        // Open headroom console stage: preserves transients on single notes & chords instead of brickwalling!
        const float sat = 0.72f + amt * 0.38f;
        out_l = (std::tanh(foc_l * sat) / sat) * 0.86f;
        out_r = (std::tanh(foc_r * sat) / sat) * 0.86f;
    }

private:
    double m_sr{48000.0};
    float m_buf_l[32768]{};
    float m_buf_r[32768]{};
    int m_w{0};
    float m_ch_phi{0.0f}, m_lp_l{0.0f}, m_lp_r{0.0f};
    float m_fx_lp_l{0.0f}, m_fx_lp_r{0.0f};
    float m_rev_lp_l{0.0f}, m_rev_lp_r{0.0f};
    float m_side_lp1{0.0f}, m_side_lp2{0.0f};
};

// ============================================================================
// AethelKoerperDsp — Flagship 8-Voice Berlin Analog/Physical Hybrid Monster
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
        m_pitch_bend_st = m_mod_wheel = m_aftertouch = 0.0f;
        m_sustain_pedal = false;
        m_test_release_smp = 0;
        m_dc_xl = m_dc_yl = m_dc_xr = m_dc_yr = 0.0f;
        m_meter_l = m_meter_r = 0.0f;
        m_e_core_a = m_e_body = m_e_lpg = 0.0f;
        m_poly_norm = 1.0f;
        m_scope_pos = m_scope_sub = m_scope_holdoff = m_scope_wait = m_chaos_accum = 0;
        m_scope_prev = 0.0f;
        m_scope_capturing = m_scope_ready = false;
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
        const float vel = std::clamp(velocity, 0.08f, 1.0f);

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
            m_voices[v0].note_on(key, vel, note_id, -9.0f, -0.46f, age0, false, static_cast<uint32_t>(age0));
            const int v1 = alloc_voice();
            const uint64_t age1 = ++m_age_counter;
            m_voices[v1].note_on(key, vel, note_id, +9.0f, +0.46f, age1, false, static_cast<uint32_t>(age1 + 11u));
            return;
        }

        const int vi = alloc_voice();
        const uint64_t age = ++m_age_counter;
        static constexpr float kPans[8] = {-0.18f, +0.18f, -0.08f, +0.08f, -0.26f, +0.26f, -0.04f, +0.04f};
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

    // Massive Dark Berlin Dmin9 + Sub Fifth audition chord!
    void trigger_test_chord() noexcept {
        all_notes_off();
        static constexpr int kChord[4] = {38, 45, 50, 53}; // D2, A2, D3, F3 (massive dark Berghain chord!)
        for (int i = 0; i < 4; ++i) {
            note_on(kChord[i], 0.86f - 0.04f * i, -1, VoiceAllocMode::Poly8);
        }
        m_test_release_smp = static_cast<int>(m_sr * 0.78);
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

        // 2. Sum 8 Polyphonic Hybrid Voices with smooth chord headroom compensation
        const float bend_ratio = (std::abs(m_pitch_bend_st) > 1e-4f)
            ? std::pow(2.0f, m_pitch_bend_st / 12.0f) : 1.0f;
        float sum_l = 0.0f, sum_r = 0.0f;
        float ca = 0.0f, cb = 0.0f, cl = 0.0f;
        int n_active = 0;
        for (auto &v : m_voices) {
            if (!v.active()) continue;
            ++n_active;
            float vl = 0.0f, vr = 0.0f;
            v.process_sample(p, topology, bend_ratio, m_mod_wheel, m_aftertouch, cx, cy, cz, vl, vr);
            sum_l += vl;
            sum_r += vr;
            ca = std::max(ca, v.core_a_env());
            cb = std::max(cb, v.body_env());
            cl = std::max(cl, v.lpg_env());
        }
        const float target_norm = (n_active > 1) ? std::pow(static_cast<float>(n_active), -0.28f) : 1.0f;
        const float c_pn = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.025f * static_cast<float>(m_sr)));
        m_poly_norm += c_pn * (target_norm - m_poly_norm);
        sum_l *= m_poly_norm;
        sum_r *= m_poly_norm;
        m_e_core_a = std::max(ca, m_e_core_a * 0.9992f);
        m_e_body   = std::max(cb, m_e_body   * 0.9992f);
        m_e_lpg    = std::max(cl, m_e_lpg    * 0.9992f);

        // 3. Built-in Berlin Warehouse Stage (BBD Chorus + Concrete Diffusion + Tape)
        float st_l = sum_l, st_r = sum_r;
        m_stage.process_sample(sum_l, sum_r, p[pid_BERLIN_STAGE], st_l, st_r);

        // Master 15 Hz DC blocker + transparent C1 headroom ceiling (zero hard-clipping on 8-voice chords!)
        const float dc_a = 0.998f;
        const float bl = st_l - m_dc_xl + dc_a * m_dc_yl; m_dc_xl = st_l; m_dc_yl = bl;
        const float br = st_r - m_dc_xr + dc_a * m_dc_yr; m_dc_xr = st_r; m_dc_yr = br;

        auto soft_ceil = [](float x) noexcept -> float {
            if (!std::isfinite(x)) return 0.0f;
            const float ax = std::fabs(x);
            if (ax <= 0.84f) return x;
            const float s = (x >= 0.0f) ? 1.0f : -1.0f;
            return s * (0.84f + 0.12f * std::tanh((ax - 0.84f) / 0.12f));
        };
        out_l = soft_ceil(bl);
        out_r = soft_ceil(br);

        // 4. Phase-locked 4x-decimated oscilloscope capture (512 samples = 10.6 ms)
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
        tel.env_lpg.store(std::clamp(m_e_lpg * 1.8f, 0.0f, 1.0f), std::memory_order_relaxed);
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
    BerlinWarehouseStage m_stage{};

    uint64_t m_age_counter{0};
    float m_pitch_bend_st{0.0f}, m_mod_wheel{0.0f}, m_aftertouch{0.0f};
    bool m_sustain_pedal{false};
    int m_test_release_smp{0};

    float m_dc_xl{0.0f}, m_dc_yl{0.0f}, m_dc_xr{0.0f}, m_dc_yr{0.0f};
    float m_meter_l{0.0f}, m_meter_r{0.0f};
    float m_e_core_a{0.0f}, m_e_body{0.0f}, m_e_lpg{0.0f};
    float m_poly_norm{1.0f};

    float m_scope_buf[128]{};
    int m_scope_pos{0}, m_scope_sub{0}, m_scope_holdoff{0}, m_scope_wait{0}, m_chaos_accum{0};
    float m_scope_prev{0.0f};
    bool m_scope_capturing{false}, m_scope_ready{false};
};

} // namespace aethel_koerper
