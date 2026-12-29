#include <cassert>
#include <cmath>
#include <cstdio>
#include "plugins/aethel_cad_ui/aethel_dsp_shell.hpp"

using namespace aethel_dsp;

int main() {
    StereoDspShell shell;
    shell.set_base_sample_rate(48000.0);

    // 1. Mid/Side orthogonality & unity on identity DSP
    for (auto r : {RoutingMode::Stereo, RoutingMode::Mid, RoutingMode::Side}) {
        float ol = 0, or_ = 0;
        shell.process_frame(0.7f, -0.3f, r, false, false,
                            [](float xl, float xr, float &yl, float &yr) { yl = xl; yr = xr; },
                            ol, or_);
        assert(std::abs(ol - 0.7f) < 1e-5f && std::abs(or_ - (-0.3f)) < 1e-5f);
    }

    // 2. Mid-only processing leaves Side bit-exact untouched; Side-only leaves Mid untouched!
    {
        // Gain=0 on processed channel -> Mid mode kills Mid (leaves Side), Side mode kills Side (leaves Mid)
        float ol = 0, or_ = 0;
        shell.process_frame(0.8f, 0.2f, RoutingMode::Mid, false, false,
                            [](float, float, float &yl, float &yr) { yl = 0.0f; yr = 0.0f; },
                            ol, or_);
        // Side of (0.8, 0.2) is +0.3 -> (+0.3, -0.3)
        assert(std::abs(ol - 0.3f) < 1e-5f && std::abs(or_ - (-0.3f)) < 1e-5f);

        shell.process_frame(0.8f, 0.2f, RoutingMode::Side, false, false,
                            [](float, float, float &yl, float &yr) { yl = 0.0f; yr = 0.0f; },
                            ol, or_);
        // Mid of (0.8, 0.2) is +0.5 -> (+0.5, +0.5)
        assert(std::abs(ol - 0.5f) < 1e-5f && std::abs(or_ - 0.5f) < 1e-5f);
    }

    // 3. Delta Listen = exact Wet - Dry
    {
        float ol = 0, or_ = 0;
        shell.process_frame(0.4f, -0.2f, RoutingMode::Stereo, false, true,
                            [](float xl, float xr, float &yl, float &yr) { yl = xl * 1.5f; yr = xr * 1.5f; },
                            ol, or_);
        assert(std::abs(ol - 0.2f) < 1e-5f && std::abs(or_ - (-0.1f)) < 1e-5f);
    }

    // 4. Bypass smoothly converges to exact Dry input
    {
        float ol = 0, or_ = 0;
        for (int i = 0; i < 4000; ++i) {
            shell.process_frame(0.5f, -0.5f, RoutingMode::Stereo, true, false,
                                [](float, float, float &yl, float &yr) { yl = 0.0f; yr = 0.0f; },
                                ol, or_);
        }
        assert(std::abs(ol - 0.5f) < 1e-4f && std::abs(or_ - (-0.5f)) < 1e-4f);
    }

    // 5. 2x Polyphase Allpass Oversampling passband unity check (1 kHz sine @ 48 kHz -> 96 kHz -> 48 kHz)
    {
        shell.reset();
        double active_sr = 48000.0;
        shell.sync_oversampling_rate(true, [&](double sr) { active_sr = sr; });
        assert(active_sr == 96000.0);
        double in_sq = 0.0, out_sq = 0.0;
        for (int i = 0; i < 4800; ++i) {
            float x = 0.5f * std::sin(2.0f * 3.14159265f * 1000.0f * i / 48000.0f);
            float ol = 0, or_ = 0;
            shell.process_frame(x, x, RoutingMode::Stereo, false, false,
                                [](float xl, float xr, float &yl, float &yr) { yl = xl; yr = xr; },
                                ol, or_);
            if (i >= 480) {
                in_sq += x * x;
                out_sq += ol * ol;
            }
        }
        const double gain_db = 10.0 * std::log10(out_sq / in_sq);
        if (std::abs(gain_db) > 0.05) {
            std::fprintf(stderr, "FAIL 2x OS passband gain_db=%.4f\n", gain_db);
            return 1;
        }

        // 5. Lookahead-Aligned M/S + Delta exactness (32-sample lookahead core -> untouched Side bit-exact!)
        shell.reset();
        shell.set_dry_delay(32);
        float core_ring[64]{};
        uint32_t core_wr = 0;
        float max_ms_err = 0.0f;
        for (int i = 0; i < 1024; ++i) {
            const float mid = 0.5f * std::sin(0.05f * i);
            const float side = 0.3f * std::cos(0.11f * i);
            const float il = mid + side, ir = mid - side;
            const float exp_side = (i >= 32) ? (0.3f * std::cos(0.11f * (i - 32))) : 0.0f;
            float ol = 0.0f, or_ = 0.0f;
            shell.process_frame(il, ir, RoutingMode::Mid, false, false,
                                [&](float xl, float, float &yl, float &yr) {
                                    core_ring[core_wr & 63u] = std::tanh(xl * 2.0f);
                                    const float d = core_ring[(core_wr + 64u - 32u) & 63u];
                                    ++core_wr;
                                    yl = d; yr = d;
                                }, ol, or_);
            if (i >= 64) {
                const float out_side = 0.5f * (ol - or_);
                max_ms_err = std::max(max_ms_err, std::abs(out_side - exp_side));
            }
        }
        assert(max_ms_err < 1e-6f);

        std::printf("[PASS] Aethel DSP Shell verified (M/S exact incl. LA=32, Delta exact, Bypass smooth, 2x Polyphase IIR %.4f dB).\n", gain_db);
    }
    return 0;
}
