#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace aethel_dsp {

// ============================================================================
// AethelDspShell — Shared Pro-Plugin Audio Utility Wrapper (Zero Allocation)
//
// Automatically inherited by every Aethel Audio plugin (P01..P20):
//   1. Stereo / Mid / Side matrix processing (bit-exact unity on dry)
//   2. 1x / 2x Polyphase Allpass IIR Halfband Oversampling (>60 dB stopband,
//      zero block latency — no DAW PDC clicks when toggling HQ!)
//   3. Click-free 5 ms Bypass crossfade
//   4. Surgical Delta Listen (Delta = Wet - Dry isolated difference)
// ============================================================================

enum class RoutingMode : int32_t {
    Stereo = 0,
    Mid    = 1,
    Side   = 2
};

struct ShellParams {
    std::atomic<int32_t> routing{0}; // 0=ST, 1=MID, 2=SIDE
    std::atomic<bool> hq_2x{false};
    std::atomic<bool> bypass{false};
    std::atomic<bool> delta{false};
};

// 2-stage Polyphase Allpass IIR Halfband Filter (Order 8, >60 dB stopband, 0 block latency)
// Exact HIIR / Regalia-Mitra coefficients for 2x oversampling:
//   Branch A (even): a0 = 0.0798664262, a1 = 0.5453536510
//   Branch B (odd):  b0 = 0.2838293448, b1 = 0.8344118915
class PolyphaseHalfband2x {
public:
    void reset() noexcept {
        for (int i = 0; i < 2; ++i) {
            m_up_ax[i] = m_up_ay[i] = m_up_bx[i] = m_up_by[i] = 0.0f;
            m_dn_ax[i] = m_dn_ay[i] = m_dn_bx[i] = m_dn_by[i] = 0.0f;
        }
    }

    // Upsample 1 sample -> 2 samples at 2x sample rate
    inline void upsample(float x, float &y0, float &y1) noexcept {
        y0 = step_ap(x,  kA0, m_up_ax[0], m_up_ay[0]);
        y0 = step_ap(y0, kA1, m_up_ax[1], m_up_ay[1]);

        y1 = step_ap(x,  kB0, m_up_bx[0], m_up_by[0]);
        y1 = step_ap(y1, kB1, m_up_bx[1], m_up_by[1]);
    }

    // Downsample 2 samples at 2x rate -> 1 bandlimited sample at 1x rate
    inline float downsample(float x0, float x1) noexcept {
        float a = step_ap(x0, kA0, m_dn_ax[0], m_dn_ay[0]);
        a       = step_ap(a,  kA1, m_dn_ax[1], m_dn_ay[1]);

        float b = step_ap(x1, kB0, m_dn_bx[0], m_dn_by[0]);
        b       = step_ap(b,  kB1, m_dn_bx[1], m_dn_by[1]);
        return 0.5f * (a + b);
    }

private:
    static constexpr float kA0 = 0.0798664262f;
    static constexpr float kA1 = 0.5453536510f;
    static constexpr float kB0 = 0.2838293448f;
    static constexpr float kB1 = 0.8344118915f;

    static inline float step_ap(float x, float c, float &z_x, float &z_y) noexcept {
        float y = c * (x - z_y) + z_x;
        if (std::abs(y) < 1e-18f) y = 0.0f;
        z_x = x;
        z_y = y;
        return y;
    }

    float m_up_ax[2]{}, m_up_ay[2]{}, m_up_bx[2]{}, m_up_by[2]{};
    float m_dn_ax[2]{}, m_dn_ay[2]{}, m_dn_bx[2]{}, m_dn_by[2]{};
};

class StereoDspShell {
public:
    static constexpr uint32_t kMaxDryDelay = 256;

    void set_base_sample_rate(double sr) noexcept {
        m_base_sr = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
        m_byp_coeff = 1.0f - std::exp(-1.0f / std::max(1.0f, 0.005f * static_cast<float>(m_base_sr)));
        reset();
    }

    // Optional dry-path delay alignment (in base-rate samples) so lookahead plugins
    // keep bit-exact phase alignment for DELTA (Wet - Dry) and click-free BYP crossfade!
    void set_dry_delay(uint32_t samples) noexcept {
        m_dry_delay = std::min(samples, kMaxDryDelay - 1u);
    }

    void reset() noexcept {
        m_hb_l.reset();
        m_hb_r.reset();
        for (uint32_t i = 0; i < kMaxDryDelay; ++i) {
            m_dry_ring_l[i] = 0.0f;
            m_dry_ring_r[i] = 0.0f;
        }
        m_dry_wr = 0;
        m_byp_mix = 0.0f;
        m_active_2x = false;
    }

    // Call once per audio block before processing samples; returns true if DSP rate changed!
    template <typename SetRateFn>
    bool sync_oversampling_rate(bool want_2x, SetRateFn &&set_dsp_rate) noexcept {
        if (want_2x != m_active_2x) {
            m_active_2x = want_2x;
            m_hb_l.reset();
            m_hb_r.reset();
            set_dsp_rate(m_active_2x ? (m_base_sr * 2.0) : m_base_sr);
            return true;
        }
        return false;
    }

    [[nodiscard]] bool is_2x_active() const noexcept { return m_active_2x; }

    // Process one stereo frame with M/S routing, 1x/2x oversampling, click-free Bypass, & Delta Listen!
    // `core_fn(float in_l, float in_r, float &out_l, float &out_r)` executes the plugin's pure DSP.
    template <typename CoreFn>
    inline void process_frame(float in_l, float in_r,
                              RoutingMode routing, bool bypass, bool delta,
                              CoreFn &&core_fn,
                              float &out_l, float &out_r) noexcept {
        if (!std::isfinite(in_l)) in_l = 0.0f;
        if (!std::isfinite(in_r)) in_r = 0.0f;

        // 1. Run core DSP (either at 1x or 2x polyphase oversampled rate)
        auto run_routed = [&](float xl, float xr, float &yl, float &yr) noexcept {
            if (routing == RoutingMode::Stereo) {
                core_fn(xl, xr, yl, yr);
            } else if (routing == RoutingMode::Mid) {
                const float mid = 0.5f * (xl + xr);
                const float side = 0.5f * (xl - xr);
                float pm_l = 0.0f, pm_r = 0.0f;
                core_fn(mid, mid, pm_l, pm_r);
                const float pm = 0.5f * (pm_l + pm_r);
                yl = pm + side;
                yr = pm - side;
            } else { // RoutingMode::Side
                const float mid = 0.5f * (xl + xr);
                const float side = 0.5f * (xl - xr);
                float ps_l = 0.0f, ps_r = 0.0f;
                core_fn(side, side, ps_l, ps_r);
                const float ps = 0.5f * (ps_l + ps_r);
                yl = mid + ps;
                yr = mid - ps;
            }
        };

        float wet_l = 0.0f, wet_r = 0.0f;
        if (m_active_2x) {
            float ul0 = 0.0f, ul1 = 0.0f, ur0 = 0.0f, ur1 = 0.0f;
            m_hb_l.upsample(in_l, ul0, ul1);
            m_hb_r.upsample(in_r, ur0, ur1);

            float yl0 = 0.0f, yr0 = 0.0f, yl1 = 0.0f, yr1 = 0.0f;
            run_routed(ul0, ur0, yl0, yr0);
            run_routed(ul1, ur1, yl1, yr1);

            wet_l = m_hb_l.downsample(yl0, yl1);
            wet_r = m_hb_r.downsample(yr0, yr1);
        } else {
            run_routed(in_l, in_r, wet_l, wet_r);
        }

        // 2. Click-free Bypass & Surgical Delta Listen (Delta = Wet - Dry_aligned)
        float dry_l = in_l;
        float dry_r = in_r;
        if (m_dry_delay > 0u) {
            m_dry_ring_l[m_dry_wr] = in_l;
            m_dry_ring_r[m_dry_wr] = in_r;
            const uint32_t rd = (m_dry_wr + kMaxDryDelay - m_dry_delay) & (kMaxDryDelay - 1u);
            dry_l = m_dry_ring_l[rd];
            dry_r = m_dry_ring_r[rd];
            m_dry_wr = (m_dry_wr + 1u) & (kMaxDryDelay - 1u);
        }

        const float target_byp = bypass ? 1.0f : 0.0f;
        m_byp_mix += m_byp_coeff * (target_byp - m_byp_mix);

        const float active_l = delta ? (wet_l - dry_l) : wet_l;
        const float active_r = delta ? (wet_r - dry_r) : wet_r;

        out_l = active_l + m_byp_mix * (dry_l - active_l);
        out_r = active_r + m_byp_mix * (dry_r - active_r);
    }

private:
    double m_base_sr{48000.0};
    float m_byp_coeff{0.00416f};
    float m_byp_mix{0.0f};
    bool m_active_2x{false};
    uint32_t m_dry_delay{0};
    uint32_t m_dry_wr{0};
    float m_dry_ring_l[kMaxDryDelay]{};
    float m_dry_ring_r[kMaxDryDelay]{};
    PolyphaseHalfband2x m_hb_l;
    PolyphaseHalfband2x m_hb_r;
};

} // namespace aethel_dsp
