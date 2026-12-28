#include <cassert>
#include <cmath>
#include <cstdio>
#include "plugins/aethel_beton/aethel_beton_dsp.hpp"

using namespace aethel_beton;

static float measure_delta(int voicing,
                           float p1, float r1, float d1, float s1, float dr1, float m1,
                           float p2, float r2, float d2, float s2, float dr2, float m2) {
    AethelBetonDsp a, b;
    a.set_sample_rate(48000.0);
    b.set_sample_rate(48000.0);
    double d_sq = 0.0, r_sq = 0.0;
    for (int i = 0; i < 48000; ++i) {
        const float t = i / 48000.0f;
        float x = 0.0f;
        if (t >= 0.02f && t < 0.08f) {
            x = 0.7f * std::exp(-(t - 0.02f) * 45.0f) * std::sin(i * 0.17f + std::sin(i * 0.91f));
        }
        float al = 0, ar = 0, bl = 0, br = 0;
        a.process_sample(x, x, p1, r1, d1, s1, dr1, m1, voicing, al, ar);
        b.process_sample(x, x, p2, r2, d2, s2, dr2, m2, voicing, bl, br);
        assert(std::isfinite(al) && std::isfinite(ar) && std::isfinite(bl) && std::isfinite(br));
        assert(std::abs(al) < 4.0f && std::abs(bl) < 4.0f);
        d_sq += (al - bl) * (al - bl);
        r_sq += al * al + 1e-12;
    }
    return static_cast<float>(std::sqrt(d_sq / r_sq));
}

int main() {
    // 1. All 6 continuous params must audibly affect output in all 4 voicings
    for (int v = 0; v < 4; ++v) {
        const float d_pit = measure_delta(v, 0.1f, 0.7f, 0.4f, 0.4f, 0.3f, 0.8f, 0.9f, 0.7f, 0.4f, 0.4f, 0.3f, 0.8f);
        const float d_res = measure_delta(v, 0.4f, 0.1f, 0.4f, 0.4f, 0.3f, 0.8f, 0.4f, 0.95f, 0.4f, 0.4f, 0.3f, 0.8f);
        const float d_dmp = measure_delta(v, 0.4f, 0.7f, 0.05f, 0.4f, 0.3f, 0.8f, 0.4f, 0.7f, 0.95f, 0.4f, 0.3f, 0.8f);
        const float d_smr = measure_delta(v, 0.4f, 0.7f, 0.4f, 0.0f, 0.3f, 0.8f, 0.4f, 0.7f, 0.4f, 1.0f, 0.3f, 0.8f);
        const float d_drv = measure_delta(v, 0.4f, 0.7f, 0.4f, 0.4f, 0.0f, 0.8f, 0.4f, 0.7f, 0.4f, 0.4f, 1.0f, 0.8f);
        const float d_mix = measure_delta(v, 0.4f, 0.7f, 0.4f, 0.4f, 0.3f, 0.0f, 0.4f, 0.7f, 0.4f, 0.4f, 0.3f, 1.0f);
        if (d_pit < 0.2f || d_res < 0.2f || d_dmp < 0.15f || d_smr < 0.2f || d_drv < 0.1f || d_mix < 0.3f) {
            std::fprintf(stderr, "FAIL voicing %d: pit=%.3f res=%.3f dmp=%.3f smr=%.3f drv=%.3f mix=%.3f\n",
                         v, d_pit, d_res, d_dmp, d_smr, d_drv, d_mix);
            return 1;
        }
    }

    // 2. Voicing changes must audibly alter chamber resonance
    AethelBetonDsp v0, v3;
    v0.set_sample_rate(48000.0); v3.set_sample_rate(48000.0);
    double vdiff = 0.0, vref = 0.0;
    for (int i = 0; i < 24000; ++i) {
        float x = (i < 500) ? (0.6f * std::sin(i * 0.23f)) : 0.0f;
        float a0, b0, a3, b3;
        v0.process_sample(x, x, 0.4f, 0.85f, 0.5f, 0.3f, 0.3f, 1.0f, 0, a0, b0);
        v3.process_sample(x, x, 0.4f, 0.85f, 0.5f, 0.3f, 0.3f, 1.0f, 3, a3, b3);
        vdiff += (a0 - a3) * (a0 - a3);
        vref += a0 * a0 + 1e-12;
    }
    if (std::sqrt(vdiff / vref) < 0.25) {
        std::fprintf(stderr, "FAIL voicing separation too weak\n");
        return 1;
    }

    // 3. Stability stress test: 100% resonance + 100% smear + 100% drive for 3 seconds must remain finite & bounded
    AethelBetonDsp stress;
    stress.set_sample_rate(48000.0);
    float peak = 0.0f;
    for (int i = 0; i < 48000 * 3; ++i) {
        float x = 0.9f * std::sin(i * 0.03f);
        float ol, or_;
        stress.process_sample(x, x, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 3, ol, or_);
        assert(std::isfinite(ol) && std::isfinite(or_));
        peak = std::max(peak, std::max(std::abs(ol), std::abs(or_)));
    }
    if (peak > 2.5f) {
        std::fprintf(stderr, "FAIL stability stress peak=%.3f\n", peak);
        return 1;
    }

    std::printf("[PASS] Aethel BETON DSP & parameter matrix verified (4 voicings x 7 params, stress peak=%.3f).\n", peak);
    return 0;
}
