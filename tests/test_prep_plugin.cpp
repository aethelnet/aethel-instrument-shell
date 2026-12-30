#include "plugins/aethel_prep/aethel_prep_dsp.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>

using namespace aethel_prep;

int main() {
    AethelPrepDsp dsp;
    dsp.set_sample_rate(48000.0);

    // 1. Verify exact 0.0000 digital silence on silent input across all 4 profiles
    for (int32_t p = 0; p < 4; ++p) {
        dsp.reset();
        for (int i = 0; i < 2048; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(0.0f, 0.0f, 60.0f, 0.8f, 0.8f, 0.5f, 0.8f, 0.8f, p, ol, or_);
            assert(std::abs(ol) < 1e-6f && std::abs(or_) < 1e-6f);
        }
    }

    // 2. Verify Sub Mono-Maker collapses low-frequency side energy (< 80 Hz) while preserving 2 kHz stereo width!
    {
        dsp.reset();
        float low_side_sq = 0.0f, hi_side_sq = 0.0f;
        for (int i = 0; i < 8192; ++i) {
            const float t = static_cast<float>(i) / 48000.0f;
            // Pure out-of-phase 50 Hz side sub + pure out-of-phase 2000 Hz stereo high
            const float lo = 0.5f * std::sin(6.2831853f * 50.0f * t);
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(lo, -lo, 60.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0, ol, or_);
            if (i >= 4096) low_side_sq += 0.25f * (ol - or_) * (ol - or_);
        }
        dsp.reset();
        for (int i = 0; i < 8192; ++i) {
            const float t = static_cast<float>(i) / 48000.0f;
            const float hi = 0.5f * std::sin(6.2831853f * 2000.0f * t);
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(hi, -hi, 60.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0, ol, or_);
            if (i >= 4096) hi_side_sq += 0.25f * (ol - or_) * (ol - or_);
        }
        const float low_rms = std::sqrt(low_side_sq / 4096.0f);
        const float hi_rms  = std::sqrt(hi_side_sq / 4096.0f);
        std::printf("  [Sub Mono] 50Hz side RMS=%.4f (attenuated), 2kHz side RMS=%.4f (preserved)\n", low_rms, hi_rms);
        assert(low_rms < 0.08f && hi_rms > 0.30f);
    }

    // 3. Verify Dynamic Harshness Tamer actively attenuates harsh 4.6 kHz spike & Safety Clipper holds <= -0.3 dBFS
    {
        AethelPrepDsp off_dsp, on_dsp;
        off_dsp.set_sample_rate(48000.0); off_dsp.reset();
        on_dsp.set_sample_rate(48000.0);  on_dsp.reset();
        float sq_off = 0.0f, sq_on = 0.0f, pk_clip = 0.0f;
        for (int i = 0; i < 8192; ++i) {
            const float t = static_cast<float>(i) / 48000.0f;
            const float harsh = 0.65f * std::sin(6.2831853f * 4600.0f * t);
            float al, ar, bl, br;
            off_dsp.process_sample(harsh, harsh, 20.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0, al, ar);
            on_dsp.process_sample(harsh, harsh,  20.0f, 0.0f, 0.85f, 0.0f, 0.45f, 0.65f, 0, bl, br);
            assert(std::isfinite(bl) && std::isfinite(br));
            pk_clip = std::max(pk_clip, std::max(std::abs(bl), std::abs(br)));
            if (i >= 4096) {
                sq_off += al * al;
                sq_on  += bl * bl;
            }
        }
        const float r_off = std::sqrt(sq_off / 4096.0f);
        const float r_on  = std::sqrt(sq_on / 4096.0f);
        std::printf("  [Harsh+Clip] 4.6kHz raw RMS=%.3f -> repaired RMS=%.3f, peak=%.3f (<=0.97)\n", r_off, r_on, pk_clip);
        assert(r_on < r_off * 0.72f);
        assert(pk_clip <= 0.97f);
    }

    // 4. Verify every single parameter audibly modifies output across all 6 stages
    auto diff_run = [&](float s0, float m0, float h0, float t0, float c0, float k0, int32_t p0,
                        float s1, float m1, float h1, float t1, float c1, float k1, int32_t p1) -> float {
        AethelPrepDsp a, b;
        a.set_sample_rate(48000.0); a.reset();
        b.set_sample_rate(48000.0); b.reset();
        float acc = 0.0f;
        for (int i = 0; i < 4096; ++i) {
            const float t = static_cast<float>(i) / 48000.0f;
            const float x = 0.35f * std::sin(6.2831853f * 55.0f * t)
                          + 0.35f * std::sin(6.2831853f * 300.0f * t)
                          + 0.30f * std::sin(6.2831853f * 4200.0f * t);
            float al, ar, bl, br;
            a.process_sample(x, x * 0.8f, s0, m0, h0, t0, c0, k0, p0, al, ar);
            b.process_sample(x, x * 0.8f, s1, m1, h1, t1, c1, k1, p1, bl, br);
            acc += std::abs(al - bl) + std::abs(ar - br);
        }
        return acc / 8192.0f;
    };

    assert(diff_run(20, 0.2f, 0.2f, 0.0f, 0.2f, 0.2f, 0,  140, 0.2f, 0.2f, 0.0f, 0.2f, 0.2f, 0) > 0.02f); // Sub Clean
    assert(diff_run(32, 0.0f, 0.2f, 0.0f, 0.2f, 0.2f, 0,   32, 0.9f, 0.2f, 0.0f, 0.2f, 0.2f, 0) > 0.02f); // Mud Repair
    assert(diff_run(32, 0.2f, 0.0f, 0.0f, 0.2f, 0.2f, 0,   32, 0.2f, 0.9f, 0.0f, 0.2f, 0.2f, 0) > 0.02f); // Harsh Tame
    assert(diff_run(32, 0.2f, 0.2f,-0.8f, 0.2f, 0.2f, 0,   32, 0.2f, 0.2f,+0.8f, 0.2f, 0.2f, 0) > 0.04f); // Tilt / Air
    assert(diff_run(32, 0.2f, 0.2f, 0.0f, 0.0f, 0.2f, 0,   32, 0.2f, 0.2f, 0.0f, 0.9f, 0.2f, 0) > 0.02f); // ODE Control
    assert(diff_run(32, 0.2f, 0.2f, 0.0f, 0.2f, 0.0f, 0,   32, 0.2f, 0.2f, 0.0f, 0.2f, 0.9f, 0) > 0.01f); // Safe Clip
    assert(diff_run(32, 0.7f, 0.7f, 0.0f, 0.5f, 0.2f, 0,   32, 0.7f, 0.7f, 0.0f, 0.5f, 0.2f, 1) > 0.005f);// Profile

    // 5. Hot-Input Scale-Invariance & Safety Ceiling Audit (-18 dBFS vs +9 dBFS hot drive!)
    {
        AethelPrepDsp nom, hot;
        nom.set_sample_rate(48000.0); nom.reset();
        hot.set_sample_rate(48000.0); hot.reset();
        float hot_pk = 0.0f;
        for (int i = 0; i < 8192; ++i) {
            const float t = static_cast<float>(i) / 48000.0f;
            const float sig = 0.40f * std::sin(6.2831853f * 90.0f * t)
                            + 0.30f * std::sin(6.2831853f * 300.0f * t)
                            + 0.25f * std::sin(6.2831853f * 1600.0f * t)
                            + 0.18f * std::sin(6.2831853f * 4500.0f * t);
            float nl, nr, hl, hr;
            nom.process_sample(sig * 0.125f, sig * 0.125f, 32.0f, 0.55f, 0.55f, 0.1f, 0.35f, 0.40f, 3, nl, nr);
            hot.process_sample(sig * 2.50f,  sig * 2.50f,  32.0f, 0.55f, 0.55f, 0.1f, 0.35f, 0.40f, 3, hl, hr);
            hot_pk = std::max(hot_pk, std::max(std::abs(hl), std::abs(hr)));
        }
        std::printf("  [Hot-Input Audit] nom mud=%.2fdB/harsh=%.2fdB vs +26dB hot mud=%.2fdB/harsh=%.2fdB | hot_pk=%.3f\n",
                    nom.last_mud_db(), nom.last_harsh_db(), hot.last_mud_db(), hot.last_harsh_db(), hot_pk);
        assert(std::abs(nom.last_mud_db() - hot.last_mud_db()) < 0.75f);
        assert(std::abs(nom.last_harsh_db() - hot.last_harsh_db()) < 0.75f);
        assert(hot_pk <= 0.97f);
    }

    std::printf("[PASS] Aethel PREP DSP (4 profiles x 6 surgical repair stages, Sub Mono-Maker, Dynamic Mud/Harsh, ODE + Safe Clip) verified.\n");
    return 0;
}
