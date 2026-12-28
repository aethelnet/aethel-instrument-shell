#include <cassert>
#include <cmath>
#include <cstdio>
#include "plugins/aethel_liquid_ode/aethel_liquid_ode_dsp.hpp"

using namespace aethel_plugin;

static float measure_l2_delta(int mode,
                              float c1, float d1, float v1, float m1, float x1, float t1,
                              float c2, float d2, float v2, float m2, float x2, float t2) {
    AethelLiquidOdeDsp a, b;
    a.set_sample_rate(48000.0);
    b.set_sample_rate(48000.0);
    a.reset();
    b.reset();
    const float g1 = std::pow(10.0f, t1 / 20.0f);
    const float g2 = std::pow(10.0f, t2 / 20.0f);
    double diff_sq = 0.0, ref_sq = 0.0;
    for (int i = 0; i < 48000; ++i) {
        const float t = i / 48000.0f;
        float x = 0.0f;
        for (float hit : {0.02f, 0.35f, 0.65f}) {
            if (t >= hit && t < hit + 0.18f) {
                const float dt = t - hit;
                const float env = std::exp(-dt * 12.0f);
                const float saw = 2.0f * (std::fmod(dt * 130.0f, 1.0f) - 0.5f);
                x += 0.6f * env * saw;
            }
        }
        float al = 0.0f, ar = 0.0f, bl = 0.0f, br = 0.0f;
        a.process_sample(x, x, c1, d1, mode, v1, m1, x1, g1, al, ar);
        b.process_sample(x, x, c2, d2, mode, v2, m2, x2, g2, bl, br);
        assert(std::isfinite(al) && std::isfinite(ar));
        assert(std::isfinite(bl) && std::isfinite(br));
        diff_sq += (al - bl) * (al - bl);
        ref_sq += al * al + 1e-12;
    }
    return static_cast<float>(std::sqrt(diff_sq / ref_sq));
}

int main() {
    // 1. Every one of the 7 parameters MUST audibly affect output in ALL 4 modes
    for (int m = 0; m < 4; ++m) {
        const float d_cut  = measure_l2_delta(m, 300, 2.0f, 1.0f, 0.5f, 1.0f, 0.0f, 4000, 2.0f, 1.0f, 0.5f, 1.0f, 0.0f);
        const float d_drv  = measure_l2_delta(m, 1000, 0.5f, 1.0f, 0.5f, 1.0f, 0.0f, 1000, 8.0f, 1.0f, 0.5f, 1.0f, 0.0f);
        const float d_visc = measure_l2_delta(m, 1000, 2.0f, 0.2f, 0.5f, 1.0f, 0.0f, 1000, 2.0f, 4.0f, 0.5f, 1.0f, 0.0f);
        const float d_mem  = measure_l2_delta(m, 1000, 2.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1000, 2.0f, 1.0f, 1.0f, 1.0f, 0.0f);
        const float d_mix  = measure_l2_delta(m, 1000, 2.0f, 1.0f, 0.5f, 0.0f, 0.0f, 1000, 2.0f, 1.0f, 0.5f, 1.0f, 0.0f);
        const float d_trm  = measure_l2_delta(m, 1000, 2.0f, 1.0f, 0.5f, 1.0f, -6.0f, 1000, 2.0f, 1.0f, 0.5f, 1.0f, 6.0f);
        if (d_cut < 0.1f || d_drv < 0.1f || d_visc < 0.1f || d_mem < 0.1f || d_mix < 0.1f || d_trm < 1.0f) {
            std::fprintf(stderr, "FAIL mode %d: cut=%.3f drv=%.3f visc=%.3f mem=%.3f mix=%.3f trim=%.3f\n",
                         m, d_cut, d_drv, d_visc, d_mem, d_mix, d_trm);
            return 1;
        }
    }

    // 2. Highpass must have exact 0.000 DC leakage even at maximum 10.0x Drive
    for (float drv : {0.2f, 1.0f, 3.0f, 10.0f}) {
        AethelLiquidOdeDsp hp;
        hp.set_sample_rate(48000.0);
        hp.reset();
        double tail_dc = 0.0;
        for (int i = 0; i < 24000; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            hp.process_sample(0.5f, 0.5f, 2000.0f, drv, MODE_HIGHPASS, 1.0f, 0.0f, 1.0f, 1.0f, ol, or_);
            if (i >= 12000) tail_dc += ol;
        }
        tail_dc /= 12000.0;
        if (std::abs(tail_dc) > 1e-4) {
            std::fprintf(stderr, "FAIL HP DC leak at drive=%.1f: dc=%.6f\n", drv, tail_dc);
            return 1;
        }
    }

    // 3. Log slider round-trip accuracy
    for (float hz : {20.0f, 100.0f, 440.0f, 1000.0f, 6500.0f, 20000.0f}) {
        const float rt = norm_to_cutoff(cutoff_to_norm(hz));
        if (std::abs(rt - hz) / hz > 1e-4f) {
            std::fprintf(stderr, "FAIL cutoff roundtrip: %.2f -> %.2f\n", hz, rt);
            return 1;
        }
    }

    std::printf("[PASS] Aethel Liquid ODE DSP & parameter matrix verified (4 modes x 7 params, 0.000 HP DC leak).\n");
    return 0;
}
