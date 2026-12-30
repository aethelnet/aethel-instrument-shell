#include "plugins/aethel_zerfall/aethel_zerfall_dsp.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>

using namespace aethel_zerfall;

static float run_block(AethelZerfallDsp &dsp,
                       float drive, float crush, float wobble,
                       float filter, float noise, float mix,
                       int32_t topo, int frames = 4096) {
    dsp.set_sample_rate(48000.0);
    dsp.reset();
    float sum_sq = 0.0f;
    float dc_sum = 0.0f;
    for (int i = 0; i < frames; ++i) {
        const float x = 0.45f * std::sin(6.2831853f * 165.0f * static_cast<float>(i) / 48000.0f)
                      + 0.20f * std::sin(6.2831853f * 1320.0f * static_cast<float>(i) / 48000.0f);
        float yl = 0.0f, yr = 0.0f;
        dsp.process_sample(x, x, drive, crush, wobble, filter, noise, mix, topo, yl, yr);
        assert(std::isfinite(yl) && std::isfinite(yr));
        assert(std::abs(yl) < 4.0f && std::abs(yr) < 4.0f);
        if (i >= frames / 2) {
            sum_sq += 0.5f * (yl * yl + yr * yr);
            dc_sum += 0.5f * (yl + yr);
        }
    }
    const float dc = std::abs(dc_sum / static_cast<float>(frames / 2));
    assert(dc < 0.06f);
    return std::sqrt(sum_sq / static_cast<float>(frames / 2));
}

int main() {
    AethelZerfallDsp dsp;

    // 1. Verify all 4 topologies stay finite, bounded, low-DC, and non-silent
    for (int32_t t = 0; t < 4; ++t) {
        const float rms = run_block(dsp, 0.55f, 0.35f, 0.35f, 0.68f, 0.25f, 0.90f, t);
        assert(rms > 0.08f && rms < 1.2f);
    }

    // 2. Verify every single parameter audibly changes output
    auto diff_run = [&](float d0, float c0, float w0, float f0, float n0, float m0, int32_t t0,
                        float d1, float c1, float w1, float f1, float n1, float m1, int32_t t1) -> float {
        AethelZerfallDsp a, b;
        a.set_sample_rate(48000.0); a.reset();
        b.set_sample_rate(48000.0); b.reset();
        float acc = 0.0f;
        for (int i = 0; i < 4096; ++i) {
            const float x = 0.45f * std::sin(6.2831853f * 220.0f * static_cast<float>(i) / 48000.0f)
                          + 0.25f * std::sin(6.2831853f * 2800.0f * static_cast<float>(i) / 48000.0f);
            float al, ar, bl, br;
            a.process_sample(x, x, d0, c0, w0, f0, n0, m0, t0, al, ar);
            b.process_sample(x, x, d1, c1, w1, f1, n1, m1, t1, bl, br);
            acc += std::abs(al - bl) + std::abs(ar - br);
        }
        return acc / 8192.0f;
    };

    assert(diff_run(0.05f, 0.25f, 0.2f, 0.7f, 0.1f, 0.9f, 3,  0.85f, 0.25f, 0.2f, 0.7f, 0.1f, 0.9f, 3) > 0.02f); // Drive/Fold
    assert(diff_run(0.35f, 0.00f, 0.2f, 0.7f, 0.1f, 0.9f, 3,  0.35f, 0.65f, 0.2f, 0.7f, 0.1f, 0.9f, 3) > 0.02f); // DAC Crush
    assert(diff_run(0.35f, 0.25f, 0.0f, 0.7f, 0.1f, 0.9f, 3,  0.35f, 0.25f, 0.8f, 0.7f, 0.1f, 0.9f, 3) > 0.02f); // Wow/Flutter
    assert(diff_run(0.35f, 0.25f, 0.2f, 0.15f,0.1f, 0.9f, 3,  0.35f, 0.25f, 0.2f, 0.95f,0.1f, 0.9f, 3) > 0.02f); // Head Filter
    assert(diff_run(0.35f, 0.00f, 0.0f, 0.7f, 0.0f, 1.0f, 0,  0.35f, 0.00f, 0.0f, 0.7f, 0.9f, 1.0f, 0) > 0.002f);// Hiss/Dust
    assert(diff_run(0.65f, 0.45f, 0.3f, 0.5f, 0.2f, 0.0f, 3,  0.65f, 0.45f, 0.3f, 0.5f, 0.2f, 1.0f, 3) > 0.05f); // Mix
    assert(diff_run(0.65f, 0.45f, 0.2f, 0.7f, 0.1f, 0.9f, 0,  0.65f, 0.45f, 0.2f, 0.7f, 0.1f, 0.9f, 2) > 0.02f); // Topology

    // 3. Verify dry bypass at Mix=0 is bit-exact
    dsp.reset();
    float yl = 0.0f, yr = 0.0f;
    dsp.process_sample(0.42f, -0.37f, 0.8f, 0.8f, 0.5f, 0.4f, 0.5f, 0.0f, 3, yl, yr);
    assert(std::abs(yl - 0.42f) < 1e-6f && std::abs(yr - (-0.37f)) < 1e-6f);

    // 4. Verify signal-gated Tape Hiss + TPDF Dither auto-mute to exact 0.0000 on silence across ALL 4 topologies!
    for (int32_t t = 0; t < 4; ++t) {
        dsp.reset();
        for (int i = 0; i < 4096; ++i) {
            dsp.process_sample(0.0f, 0.0f, 0.70f, 0.60f, 0.40f, 0.72f, 0.90f, 1.0f, t, yl, yr);
            assert(std::abs(yl) < 1e-6f && std::abs(yr) < 1e-6f);
        }
    }

    // 5. Verify gate opens on audio and smoothly returns to exact silence when transport stops
    dsp.reset();
    float active_peak = 0.0f;
    for (int i = 0; i < 4096; ++i) {
        const float x = 0.35f * std::sin(6.2831853f * 330.0f * static_cast<float>(i) / 48000.0f);
        dsp.process_sample(x, x, 0.55f, 0.35f, 0.30f, 0.72f, 0.75f, 1.0f, 3, yl, yr);
        active_peak = std::max(active_peak, std::max(std::abs(yl), std::abs(yr)));
    }
    assert(active_peak > 0.08f);
    float tail_peak = 0.0f;
    for (int i = 0; i < 96000; ++i) { // 2.0 sec silence after stop
        dsp.process_sample(0.0f, 0.0f, 0.55f, 0.35f, 0.30f, 0.72f, 0.75f, 1.0f, 3, yl, yr);
        if (i >= 95000) tail_peak = std::max(tail_peak, std::max(std::abs(yl), std::abs(yr)));
    }
    assert(tail_peak < 1e-5f);

    // 6. Hot-Input Safe Ceiling & Bass-Safe Azimuth Wobble Audit (+9 dB drive & 80% Wobble!)
    {
        dsp.set_sample_rate(48000.0);
        dsp.reset();
        float hot_pk = 0.0f;
        double lo_mid_sq = 0.0, lo_side_sq = 0.0;
        for (int i = 0; i < 16000; ++i) {
            const float t = static_cast<float>(i) / 48000.0f;
            const float x = 2.2f * std::sin(6.2831853f * 75.0f * t) + 0.8f * std::sin(6.2831853f * 1800.0f * t);
            dsp.process_sample(x, x, 0.65f, 0.25f, 0.80f, 0.72f, 0.10f, 0.85f, 3, yl, yr);
            hot_pk = std::max(hot_pk, std::max(std::abs(yl), std::abs(yr)));
        }
        dsp.reset();
        for (int i = 0; i < 12000; ++i) {
            const float t = static_cast<float>(i) / 48000.0f;
            const float sub = 0.55f * std::sin(6.2831853f * 75.0f * t);
            dsp.process_sample(sub, sub, 0.35f, 0.0f, 0.85f, 0.80f, 0.0f, 1.0f, 0, yl, yr);
            if (i >= 4000) {
                const float m = 0.5f * (yl + yr);
                const float s = 0.5f * (yl - yr);
                lo_mid_sq += m * m;
                lo_side_sq += s * s;
            }
        }
        const double sm = std::sqrt(lo_side_sq / (lo_mid_sq + 1e-12));
        std::printf("  [Hot+Bass-Safe Audit] +9dB hot_pk=%.3f (<=0.97) | 75Hz Wobble Side/Mid=%.4f (mono-locked)\n", hot_pk, sm);
        assert(hot_pk <= 0.97f);
        assert(sm < 0.15);
    }

    std::printf("[PASS] Aethel ZERFALL DSP, 4 topologies x 7 params & silence-gated tape hiss/dither verified.\n");
    return 0;
}
