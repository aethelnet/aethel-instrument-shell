#include "plugins/aethel_zerfall/aethel_zerfall_dsp.hpp"

#include <cassert>
#include <cmath>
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

    std::printf("[PASS] Aethel ZERFALL DSP & 4 topologies x 7 params verified (Berlin Tape / SP-1200 / Buchla / Full).\n");
    return 0;
}
