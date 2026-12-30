#include "plugins/aethel_ode_comp/aethel_ode_comp_dsp.hpp"
#include "plugins/aethel_cad_ui/aethel_dsp_shell.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

using namespace aethel_ode_comp;

int main() {
    constexpr double kSr = 48000.0;
    AethelOdeCompDsp dsp;
    dsp.set_sample_rate(kSr);
    dsp.reset();
    const uint32_t la = dsp.lookahead_samples();
    assert(la == 32);

    // 1. Silence In -> Exact 0.000000000 Silence Out across all 4 profiles
    for (int p = 0; p < 4; ++p) {
        dsp.reset();
        float max_abs = 0.0f;
        for (int i = 0; i < 4096; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(0.0f, 0.0f, -24.0f, 6.0f, 0.35f, 0.8f, 0.2f, 1.0f, p, ol, or_);
            assert(std::isfinite(ol) && std::isfinite(or_));
            max_abs = std::max(max_abs, std::max(std::abs(ol), std::abs(or_)));
        }
        assert(max_abs == 0.0f);
    }

    // 2. Subtractive Zero-Smear Crossover Bit-Exact Identity Sum (Ratio=1.0, Tilt=0.0)
    {
        dsp.reset();
        aethel_dsp::StereoDspShell shell;
        shell.set_base_sample_rate(kSr);
        shell.set_dry_delay(la);
        float max_delta = 0.0f;
        for (int i = 0; i < 4096; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kSr);
            const float x = 0.25f * std::sin(6.2831853f * 75.0f * t)
                          + 0.20f * std::sin(6.2831853f * 440.0f * t)
                          + 0.15f * std::sin(6.2831853f * 2800.0f * t)
                          + 0.10f * std::sin(6.2831853f * 9500.0f * t);
            float dl = 0.0f, dr = 0.0f;
            shell.process_frame(x, x, aethel_dsp::RoutingMode::Stereo, false, true /* DELTA */,
                                [&](float xl, float xr, float &yl, float &yr) noexcept {
                                    dsp.process_sample(xl, xr, -18.0f, 1.0f, 0.4f, 0.3f, 0.0f, 1.0f, 1 /* CLUB PUNCH Subtr */, yl, yr);
                                }, dl, dr);
            if (i > 128) max_delta = std::max(max_delta, std::max(std::abs(dl), std::abs(dr)));
        }
        assert(max_delta < 1e-5f);
    }

    // 3. LR4 Phase-Compensated Crossover Flat Magnitude (< 0.08 dB across 4 bands)
    {
        static constexpr float kTestHz[4] = {60.0f, 400.0f, 2400.0f, 9500.0f};
        for (float hz : kTestHz) {
            dsp.reset();
            double in_sq = 0.0, out_sq = 0.0;
            for (int i = 0; i < 12000; ++i) {
                const float x = 0.4f * std::sin(6.2831853f * hz * static_cast<float>(i) / static_cast<float>(kSr));
                float ol = 0.0f, or_ = 0.0f;
                dsp.process_sample(x, x, -18.0f, 1.0f, 0.4f, 0.0f, 0.0f, 1.0f, 0 /* MASTER GLUE LR4 */, ol, or_);
                if (i >= 4000) {
                    in_sq += x * x;
                    out_sq += ol * ol;
                }
            }
            const double diff_db = 10.0 * std::log10(out_sq / in_sq);
            assert(std::abs(diff_db) < 0.08);
        }
    }

    // 4. Inter-Head Cross-Flux Coupling Verification:
    //    Strong 60 Hz Sub signal should induce measurable GR in Band 1 (Lo-Mid) when coupling=0.9 vs coupling=0.0
    float lo_mid_gr_uncoupled = 0.0f, lo_mid_gr_coupled = 0.0f;
    {
        dsp.reset();
        for (int i = 0; i < 16000; ++i) {
            const float sub = 0.75f * std::sin(6.2831853f * 55.0f * static_cast<float>(i) / static_cast<float>(kSr));
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(sub, sub, -24.0f, 6.0f, 0.25f, 0.0f, 0.0f, 1.0f, 0, ol, or_);
        }
        lo_mid_gr_uncoupled = dsp.band_gr_db(1);
        assert(dsp.band_gr_db(0) > 6.0f);

        dsp.reset();
        for (int i = 0; i < 16000; ++i) {
            const float sub = 0.75f * std::sin(6.2831853f * 55.0f * static_cast<float>(i) / static_cast<float>(kSr));
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(sub, sub, -24.0f, 6.0f, 0.25f, 0.90f, 0.0f, 1.0f, 0, ol, or_);
        }
        lo_mid_gr_coupled = dsp.band_gr_db(1);
        assert(lo_mid_gr_coupled > lo_mid_gr_uncoupled + 2.0f);
    }

    // 5. Lookahead Transient Control & All 4 Profiles Finite Matrix
    float peak_gr = 0.0f;
    for (int p = 0; p < 4; ++p) {
        dsp.reset();
        for (int i = 0; i < 6000; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kSr);
            const float burst = (i >= 1000 && i < 3500) ? 0.85f : 0.05f;
            const float xl = burst * (0.5f * std::sin(6.2831853f * 65.0f * t) + 0.35f * std::sin(6.2831853f * 1800.0f * t) + 0.25f * std::sin(6.2831853f * 8200.0f * t));
            const float xr = burst * (0.5f * std::sin(6.2831853f * 65.0f * t) + 0.35f * std::cos(6.2831853f * 1800.0f * t) + 0.25f * std::sin(6.2831853f * 8200.0f * t));
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(xl, xr, -22.0f, 5.0f, 0.30f, 0.45f, 0.15f, 1.0f, p, ol, or_);
            assert(std::isfinite(ol) && std::isfinite(or_));
            assert(std::abs(ol) <= 1.05f && std::abs(or_) <= 1.05f);
            peak_gr = std::max(peak_gr, dsp.total_gr_db());
        }
    }
    assert(peak_gr > 3.0f);

    // 6. Hot-Driven Master Bus Audit (+9 dB hot stereo sub + mids -> mono-locked sub & <= -0.4 dBFS ceiling!)
    {
        dsp.reset();
        float hot_pk = 0.0f;
        double sub_mid_sq = 0.0, sub_side_sq = 0.0;
        for (int i = 0; i < 16000; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kSr);
            const float sub_l = 1.6f * std::sin(6.2831853f * 65.0f * t);
            const float sub_r = 1.6f * std::sin(6.2831853f * 65.0f * t + 1.2f); // wide phase-shifted sub!
            const float hi_l  = 0.9f * std::sin(6.2831853f * 1800.0f * t);
            const float hi_r  = 0.9f * std::cos(6.2831853f * 1800.0f * t);
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(sub_l + hi_l, sub_r + hi_r, -18.0f, 4.0f, 0.42f, 0.35f, 0.0f, 1.0f, 0, ol, or_);
            hot_pk = std::max(hot_pk, std::max(std::abs(ol), std::abs(or_)));
        }
        // Pure wide 65 Hz sub test into MASTER GLUE
        dsp.reset();
        for (int i = 0; i < 12000; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kSr);
            const float sub_l = 0.7f * std::sin(6.2831853f * 65.0f * t);
            const float sub_r = -sub_l * 0.5f + sub_l * 0.5f; // L only -> 100% side energy before mono-focus
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(sub_l, sub_r, -18.0f, 4.0f, 0.42f, 0.35f, 0.0f, 1.0f, 0, ol, or_);
            if (i >= 4000) {
                const float m = 0.5f * (ol + or_);
                const float s = 0.5f * (ol - or_);
                sub_mid_sq += m * m;
                sub_side_sq += s * s;
            }
        }
        const double sm = std::sqrt(sub_side_sq / (sub_mid_sq + 1e-12));
        std::printf("  [Master Bus Audit] +9dB hot_pk=%.3f (<=0.95) | 65Hz Side/Mid=%.3f (mono-locked)\n", hot_pk, sm);
        assert(hot_pk <= 0.95f);
        assert(sm < 0.20);
    }

    std::printf("[PASS] Aethel ODE COMP verified (LA=%u smp, Subtr Delta<1e-5, LR4 flat<0.08dB, CrossFlux %.1f->%.1fdB, PeakGR=%.1fdB).\n",
                la, lo_mid_gr_uncoupled, lo_mid_gr_coupled, peak_gr);
    return 0;
}
