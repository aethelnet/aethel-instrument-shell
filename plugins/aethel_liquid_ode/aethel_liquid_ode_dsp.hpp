#pragma once

#include "audio_core/dsp/liquid_ode.hpp"
#include "audio_core/dsp/liquid_vactrol.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace aethel_plugin {

enum ParamIds : uint32_t {
    pid_CUTOFF = 0,
    pid_DRIVE = 1,
    pid_MODE = 2,
    pid_VISCOSITY = 3,
    pid_MEMORY = 4,
    pid_MIX = 5,
    pid_OUTPUT_TRIM = 6
};

constexpr uint32_t kParamCount = 7;

enum FilterMode : int32_t {
    MODE_LOWPASS = 0,
    MODE_HIGHPASS = 1,
    MODE_BANDPASS = 2,
    MODE_BUCHLA_LPG = 3
};

struct ParamRange {
    float min_v;
    float max_v;
    float def_v;
};

constexpr ParamRange kParamRanges[kParamCount] = {
    {20.0f, 20000.0f, 1000.0f}, // pid_CUTOFF
    {0.1f, 10.0f, 1.0f},        // pid_DRIVE
    {0.0f, 3.0f, 0.0f},         // pid_MODE
    {0.1f, 5.0f, 1.0f},         // pid_VISCOSITY
    {0.0f, 1.0f, 0.5f},         // pid_MEMORY
    {0.0f, 1.0f, 1.0f},         // pid_MIX
    {-24.0f, 24.0f, 0.0f}       // pid_OUTPUT_TRIM
};

inline float clamp_param(uint32_t id, double val) noexcept {
    if (id >= kParamCount || !std::isfinite(val)) {
        return (id < kParamCount) ? kParamRanges[id].def_v : 0.0f;
    }
    const auto &r = kParamRanges[id];
    if (id == pid_MODE) {
        return static_cast<float>(std::clamp(static_cast<int32_t>(std::round(val)), 0, 3));
    }
    return std::clamp(static_cast<float>(val), r.min_v, r.max_v);
}

// Logarithmic normalized (0..1) <-> physical parameter mapping for smooth
// DAW generic sliders & octave-accurate CLAP modulation (VST3 / CLAP / AUv2).
inline float norm_to_log(double norm, float min_v, float max_v) noexcept {
    const double n = std::isfinite(norm) ? std::clamp(norm, 0.0, 1.0) : 0.5;
    return std::clamp(static_cast<float>(min_v * std::pow(static_cast<double>(max_v) / min_v, n)), min_v, max_v);
}

inline double log_to_norm(double phys, float min_v, float max_v) noexcept {
    const double p = std::isfinite(phys) ? std::clamp(phys, static_cast<double>(min_v), static_cast<double>(max_v))
                                         : static_cast<double>(min_v);
    return std::clamp(std::log(p / min_v) / std::log(static_cast<double>(max_v) / min_v), 0.0, 1.0);
}

inline float norm_to_cutoff(double n) noexcept {
    return norm_to_log(n, kParamRanges[pid_CUTOFF].min_v, kParamRanges[pid_CUTOFF].max_v);
}
inline double cutoff_to_norm(double hz) noexcept {
    return log_to_norm(hz, kParamRanges[pid_CUTOFF].min_v, kParamRanges[pid_CUTOFF].max_v);
}
inline float norm_to_drive(double n) noexcept {
    return norm_to_log(n, kParamRanges[pid_DRIVE].min_v, kParamRanges[pid_DRIVE].max_v);
}
inline double drive_to_norm(double drv) noexcept {
    return log_to_norm(drv, kParamRanges[pid_DRIVE].min_v, kParamRanges[pid_DRIVE].max_v);
}
inline float norm_to_viscosity(double n) noexcept {
    return norm_to_log(n, kParamRanges[pid_VISCOSITY].min_v, kParamRanges[pid_VISCOSITY].max_v);
}
inline double viscosity_to_norm(double visc) noexcept {
    return log_to_norm(visc, kParamRanges[pid_VISCOSITY].min_v, kParamRanges[pid_VISCOSITY].max_v);
}

// ============================================================================
// AethelLiquidOdeDsp: Shared Zero-Allocation Continuous-Time ODE & Vactrol Core
// Used identically by CLAP, VST3 (clap-wrapper), and native LV2 plugin targets.
//
// Vactrol Control Architecture:
// - Transient-flux + body optical exciter prevents steady audio from pinning
//   the CdS photocell flat at 1.0 while ensuring crisp LED strike response.
// - In Modes 0/1/2 (Lowpass / Highpass / Bandpass):
//     Vactrol Trap Memory (0%..100%) drives dynamic CdS optical filter bloom
//     with genuine asymmetric fast-attack / dark-memory release ballistics.
//     At 0%, the ODE filter is purely static; turning it up sweeps the ODE
//     cutoff organically on transients and holds a sticky optical tail.
// - In Mode 3 (Buchla 292 LPG):
//     All controls are live:
//       * Cutoff sets the woody closed-to-open LPG frequency window
//       * Drive controls LED strike intensity, LPG resonance ping, & warmth
//       * Viscosity / Tau scales the CdS optical release inertia
//       * Vactrol Trap Memory controls both base decay and deep trap retention
// ============================================================================
class AethelLiquidOdeDsp {
public:
    void set_sample_rate(double sr) noexcept {
        m_sample_rate = (sr > 1.0 && std::isfinite(sr)) ? static_cast<float>(sr) : 48000.0f;
        m_ode_hi_l.set_sample_rate(m_sample_rate);
        m_ode_hi_r.set_sample_rate(m_sample_rate);
        m_ode_lo_l.set_sample_rate(m_sample_rate);
        m_ode_lo_r.set_sample_rate(m_sample_rate);
        m_cell_l.set_sample_rate(m_sample_rate);
        m_cell_r.set_sample_rate(m_sample_rate);

        m_env_att_fast = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.0015f * m_sample_rate));
        m_env_rel_fast = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.0250f * m_sample_rate));
        m_env_slow_c   = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.1400f * m_sample_rate));
    }

    void reset() noexcept {
        m_ode_hi_l.reset();
        m_ode_hi_r.reset();
        m_ode_lo_l.reset();
        m_ode_lo_r.reset();
        m_cell_l.reset();
        m_cell_r.reset();
        m_lpg_svf_l.reset();
        m_lpg_svf_r.reset();
        m_env_fast_l = 0.0f;
        m_env_fast_r = 0.0f;
        m_env_slow_l = 0.0f;
        m_env_slow_r = 0.0f;
    }

    inline void process_sample(float in_l, float in_r,
                               float eff_cutoff, float eff_drive, int32_t eff_mode,
                               float eff_viscosity, float eff_memory,
                               float eff_mix, float eff_trim_gain,
                               float &out_l, float &out_r) noexcept {
        if (!std::isfinite(in_l)) in_l = 0.0f;
        if (!std::isfinite(in_r)) in_r = 0.0f;

        const float sr = m_sample_rate;
        const float nyquist_guard = sr * 0.485f;
        const float drive = std::clamp(eff_drive, 0.1f, 10.0f);
        const float drive_norm = std::clamp(std::log(drive / 0.1f) / std::log(100.0f), 0.0f, 1.0f);
        const float mem = std::clamp(eff_memory, 0.0f, 1.0f);
        const float visc = std::clamp(eff_viscosity, 0.1f, 5.0f);

        // 1. Optical Exciter: transient-flux + body envelope so steady signals breathe
        const float al = std::abs(in_l);
        const float ar = std::abs(in_r);

        m_env_fast_l += ((al > m_env_fast_l) ? m_env_att_fast : m_env_rel_fast) * (al - m_env_fast_l);
        m_env_fast_r += ((ar > m_env_fast_r) ? m_env_att_fast : m_env_rel_fast) * (ar - m_env_fast_r);
        m_env_slow_l += m_env_slow_c * (al - m_env_slow_l);
        m_env_slow_r += m_env_slow_c * (ar - m_env_slow_r);

        if (m_env_fast_l < 1e-15f) m_env_fast_l = 0.0f;
        if (m_env_fast_r < 1e-15f) m_env_fast_r = 0.0f;
        if (m_env_slow_l < 1e-15f) m_env_slow_l = 0.0f;
        if (m_env_slow_r < 1e-15f) m_env_slow_r = 0.0f;

        const float flux_l = std::max(0.0f, m_env_fast_l - 0.72f * m_env_slow_l);
        const float flux_r = std::max(0.0f, m_env_fast_r - 0.72f * m_env_slow_r);

        const float exc_gain = 0.90f + 2.40f * drive_norm;
        const float raw_l = (2.80f * flux_l + 0.22f * m_env_fast_l) * exc_gain;
        const float raw_r = (2.80f * flux_r + 0.22f * m_env_fast_r) * exc_gain;

        // 70% stereo optical coupling preserves stereo width without wild L/R pumping
        const float max_raw = std::max(raw_l, raw_r);
        const float lum_l = 1.35f * std::tanh(raw_l + 0.70f * (max_raw - raw_l));
        const float lum_r = 1.35f * std::tanh(raw_r + 0.70f * (max_raw - raw_r));

        // 2. Step CdS Vactrol Photocell + Semiconductor Dark-Memory Traps
        // Viscosity / Tau (>1.0 = thicker/slower liquid, <1.0 = thinner/snappier)
        const bool is_lpg = (eff_mode == MODE_BUCHLA_LPG);
        const float attack_ms = std::clamp(
            (is_lpg ? 1.2f : 2.0f) * (0.45f + 0.55f * std::sqrt(visc)),
            0.3f, 20.0f);
        const float mem2 = mem * mem;
        const float rel_fast_ms = std::clamp(
            (is_lpg ? (15.0f * std::exp2(3.2f * mem)) : (20.0f * std::exp2(3.0f * mem))) * visc,
            5.0f, 200.0f);
        const float rel_slow_ms = std::clamp(
            (is_lpg ? (200.0f + 2400.0f * mem2) : (220.0f + 2000.0f * mem2)) * visc,
            200.0f, 5000.0f);

        m_cell_l.set_attack_ms(attack_ms);
        m_cell_r.set_attack_ms(attack_ms);
        m_cell_l.set_release_fast_ms(rel_fast_ms);
        m_cell_r.set_release_fast_ms(rel_fast_ms);
        m_cell_l.set_release_slow_ms(rel_slow_ms);
        m_cell_r.set_release_slow_ms(rel_slow_ms);
        m_cell_l.set_trap_charge_ms(is_lpg ? 45.0f : 55.0f);
        m_cell_r.set_trap_charge_ms(is_lpg ? 45.0f : 55.0f);
        m_cell_l.set_trap_discharge_ms(is_lpg ? 1100.0f : 900.0f);
        m_cell_r.set_trap_discharge_ms(is_lpg ? 1100.0f : 900.0f);
        m_cell_l.set_memory_depth(mem);
        m_cell_r.set_memory_depth(mem);

        const float cond_l = m_cell_l.step(lum_l);
        const float cond_r = m_cell_r.step(lum_r);
        const float trap_l = m_cell_l.trap_charge();
        const float trap_r = m_cell_r.trap_charge();

        float proc_l = in_l;
        float proc_r = in_r;

        if (is_lpg) {
            // Mode 3: West-Coast Buchla 292 Low-Pass Gate (simultaneous exponential SVF + VCA)
            // Higher Viscosity dampens the top ceiling slightly while lengthening the optical tail.
            const float visc_damp = std::pow(visc, -0.25f);
            const float fc_floor = std::clamp(eff_cutoff * (0.09f + 0.16f * mem) * visc_damp, 25.0f, 2200.0f);
            const float fc_ceil = std::clamp(std::max(eff_cutoff * 4.0f * visc_damp, 1400.0f), fc_floor + 120.0f, nyquist_guard);
            const float fc_ratio = fc_ceil / fc_floor;

            const float open_l = std::clamp(std::pow(std::clamp(cond_l, 0.0f, 1.15f), 1.25f) + 0.25f * mem2 * trap_l,
                                            0.0f, 1.0f);
            const float open_r = std::clamp(std::pow(std::clamp(cond_r, 0.0f, 1.15f), 1.25f) + 0.25f * mem2 * trap_r,
                                            0.0f, 1.0f);

            const float fc_l = std::clamp(fc_floor * std::pow(fc_ratio, open_l), 25.0f, nyquist_guard);
            const float fc_r = std::clamp(fc_floor * std::pow(fc_ratio, open_r), 25.0f, nyquist_guard);

            const float q_lpg = 0.72f + (drive_norm * 3.6f) + (mem * 0.55f);

            // Unity-compensated West-Coast input saturation
            const float sat_g = 0.75f + 1.45f * drive_norm;
            const float sat_inv = 1.0f / std::tanh(sat_g);
            const float sat_l = std::tanh(in_l * sat_g) * sat_inv;
            const float sat_r = std::tanh(in_r * sat_g) * sat_inv;

            const float lp_l = m_lpg_svf_l.process_lp(sat_l, fc_l, q_lpg, sr);
            const float lp_r = m_lpg_svf_r.process_lp(sat_r, fc_r, q_lpg, sr);

            // Combined VCF/VCA envelope with subtle closed woody floor (-18 dB) & soft resonant ceiling
            const float raw_out_l = lp_l * (0.12f + 0.88f * open_l) * 1.10f;
            const float raw_out_r = lp_r * (0.12f + 0.88f * open_r) * 1.10f;
            proc_l = std::tanh(raw_out_l * 0.85f) / 0.85f;
            proc_r = std::tanh(raw_out_r * 0.85f) / 0.85f;
        } else {
            // Modes 0/1/2: Liquid ODE Multimode Filter + Optical Vactrol Envelope Bloom
            // True physical Tau scaling: tau_eff = tau * visc => fc_eff = fc / visc.
            // At visc == 1.0, Cutoff is exact Hz; higher viscosity = thicker/slower ODE inertia.
            const float base_fc = std::clamp(eff_cutoff / visc, 15.0f, nyquist_guard);
            const float vact_env_l = std::clamp(cond_l + 0.45f * trap_l, 0.0f, 1.6f);
            const float vact_env_r = std::clamp(cond_r + 0.45f * trap_r, 0.0f, 1.6f);

            float fc_l = base_fc;
            float fc_r = base_fc;
            if (mem > 1e-4f) {
                if (eff_mode == MODE_HIGHPASS) {
                    // Transients open HP downward so punchy lows bloom through optically
                    fc_l = std::clamp(base_fc * std::exp2(-mem * 2.2f * vact_env_l), 15.0f, nyquist_guard);
                    fc_r = std::clamp(base_fc * std::exp2(-mem * 2.2f * vact_env_r), 15.0f, nyquist_guard);
                } else if (eff_mode == MODE_BANDPASS) {
                    fc_l = std::clamp(base_fc * std::exp2(mem * 2.2f * vact_env_l), 20.0f, nyquist_guard);
                    fc_r = std::clamp(base_fc * std::exp2(mem * 2.2f * vact_env_r), 20.0f, nyquist_guard);
                } else {
                    // Lowpass: transients bloom cutoff upward with CdS dark-memory tail
                    fc_l = std::clamp(base_fc * std::exp2(mem * 2.6f * vact_env_l), 15.0f, nyquist_guard);
                    fc_r = std::clamp(base_fc * std::exp2(mem * 2.6f * vact_env_r), 15.0f, nyquist_guard);
                }
            }

            // RMS-compensated nonlinear ODE excitation (preserves loudness across 0.1x..10x Drive
            // and guarantees exact 0.0000 DC rejection in complementary Highpass & Bandpass modes!)
            const float dyn_drive_l = std::clamp(drive * (1.0f + 0.45f * mem * cond_l), 0.1f, 12.0f);
            const float dyn_drive_r = std::clamp(drive * (1.0f + 0.45f * mem * cond_r), 0.1f, 12.0f);
            constexpr float kRefLevel = 0.35f;
            const float presence_l = 1.0f + 0.25f * drive_norm;
            const float norm_l = (kRefLevel / std::tanh(kRefLevel * dyn_drive_l)) * presence_l;
            const float norm_r = (kRefLevel / std::tanh(kRefLevel * dyn_drive_r)) * presence_l;
            const float u_l = std::tanh(in_l * dyn_drive_l) * norm_l;
            const float u_r = std::tanh(in_r * dyn_drive_r) * norm_r;

            switch (eff_mode) {
                case MODE_HIGHPASS: {
                    m_ode_hi_l.set_cutoff(fc_l);
                    m_ode_hi_r.set_cutoff(fc_r);
                    const float lp_l = m_ode_hi_l.process_sample_linear(u_l);
                    const float lp_r = m_ode_hi_r.process_sample_linear(u_r);
                    // Bit-exact phase-complementary highpass of the saturated ODE input (0.000 DC leak!)
                    proc_l = u_l - lp_l;
                    proc_r = u_r - lp_r;
                    break;
                }
                case MODE_BANDPASS: {
                    m_ode_hi_l.set_cutoff(std::min(fc_l * 2.0f, nyquist_guard));
                    m_ode_lo_l.set_cutoff(std::max(20.0f, fc_l * 0.5f));
                    m_ode_hi_r.set_cutoff(std::min(fc_r * 2.0f, nyquist_guard));
                    m_ode_lo_r.set_cutoff(std::max(20.0f, fc_r * 0.5f));
                    // 1.75x makeup balances 2-octave subtractive BP with LP/HP loudness
                    proc_l = (m_ode_hi_l.process_sample_linear(u_l) - m_ode_lo_l.process_sample_linear(u_l)) * 1.75f;
                    proc_r = (m_ode_hi_r.process_sample_linear(u_r) - m_ode_lo_r.process_sample_linear(u_r)) * 1.75f;
                    break;
                }
                case MODE_LOWPASS:
                default: {
                    m_ode_hi_l.set_cutoff(fc_l);
                    m_ode_hi_r.set_cutoff(fc_r);
                    proc_l = m_ode_hi_l.process_sample_linear(u_l);
                    proc_r = m_ode_hi_r.process_sample_linear(u_r);
                    break;
                }
            }
        }

        const float wet = std::clamp(eff_mix, 0.0f, 1.0f);
        const float dry = 1.0f - wet;
        float s_out_l = ((dry * in_l) + (wet * proc_l)) * eff_trim_gain;
        float s_out_r = ((dry * in_r) + (wet * proc_r)) * eff_trim_gain;

        if (!std::isfinite(s_out_l) || !std::isfinite(s_out_r)) {
            reset();
            s_out_l = 0.0f;
            s_out_r = 0.0f;
        } else {
            // Transparent C1 Console Headroom Ceiling (bit-exact below 0.88, smooth saturation up to 0.985 = -0.13 dBFS)
            // Lets you drive hot input gain or +Trim into Liquid ODE without harsh digital clipping!
            auto soft_ceil = [](float x) noexcept -> float {
                const float a = std::abs(x);
                if (a <= 0.88f) return x;
                return std::copysign(0.88f + 0.105f * std::tanh((a - 0.88f) / 0.105f), x);
            };
            s_out_l = soft_ceil(s_out_l);
            s_out_r = soft_ceil(s_out_r);
            if (std::abs(s_out_l) < 1e-18f) s_out_l = 0.0f;
            if (std::abs(s_out_r) < 1e-18f) s_out_r = 0.0f;
        }

        out_l = s_out_l;
        out_r = s_out_r;
    }

    [[nodiscard]] float conductance_l() const noexcept { return m_cell_l.conductance(); }
    [[nodiscard]] float trap_charge_l() const noexcept { return m_cell_l.trap_charge(); }

private:
    float m_sample_rate{48000.0f};
    float m_env_att_fast{0.0138f};
    float m_env_rel_fast{0.00083f};
    float m_env_slow_c{0.00015f};

    float m_env_fast_l{0.0f};
    float m_env_fast_r{0.0f};
    float m_env_slow_l{0.0f};
    float m_env_slow_r{0.0f};

    audio_core::dsp::LiquidOdeIntegrator m_ode_hi_l;
    audio_core::dsp::LiquidOdeIntegrator m_ode_hi_r;
    audio_core::dsp::LiquidOdeIntegrator m_ode_lo_l;
    audio_core::dsp::LiquidOdeIntegrator m_ode_lo_r;
    audio_core::dsp::LiquidVactrolCell m_cell_l;
    audio_core::dsp::LiquidVactrolCell m_cell_r;
    audio_core::dsp::VactrolSvf m_lpg_svf_l;
    audio_core::dsp::VactrolSvf m_lpg_svf_r;
};

} // namespace aethel_plugin
