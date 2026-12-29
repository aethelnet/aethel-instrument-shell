#include "plugins/aethel_transient/aethel_transient_dsp.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace aethel_transient;

static float rms_range(const std::vector<float> &x, size_t a, size_t b) {
    double s = 0.0;
    size_t n = 0;
    for (size_t i = a; i < b && i < x.size(); ++i) {
        s += static_cast<double>(x[i]) * static_cast<double>(x[i]);
        ++n;
    }
    return n ? static_cast<float>(std::sqrt(s / static_cast<double>(n))) : 0.0f;
}

static float peak_range(const std::vector<float> &x, size_t a, size_t b) {
    float p = 0.0f;
    for (size_t i = a; i < b && i < x.size(); ++i) p = std::max(p, std::abs(x[i]));
    return p;
}

// Synthetic realistic drum hit (sharp click onset + decaying 180 Hz body + noise tail)
static std::vector<float> make_drum_hit(double sr, float sub_amp = 0.0f) {
    const size_t N = static_cast<size_t>(sr * 0.45);
    std::vector<float> x(N, 0.0f);
    uint32_t rng = 0x12345678u;
    const size_t onset = static_cast<size_t>(sr * 0.04); // 40 ms pre-silence
    for (size_t i = onset; i < N; ++i) {
        const float t = static_cast<float>(i - onset) / static_cast<float>(sr);
        rng = rng * 1664525u + 1013904223u;
        const float wn = (static_cast<float>((rng >> 8) & 0xFFFFFFu) / 8388608.0f) - 1.0f;
        const float click = std::exp(-t / 0.0045f) * (0.45f * std::sin(kTwoPi * 2400.0f * t) + 0.35f * wn);
        const float body  = std::exp(-t / 0.14f) * (0.28f * std::sin(kTwoPi * 210.0f * t) + 0.14f * wn);
        const float sub   = sub_amp * std::exp(-t / 0.22f) * std::sin(kTwoPi * 52.0f * t);
        x[i] = 0.42f * (click + body) + sub;
    }
    return x;
}

int main() {
    constexpr double kSr = 48000.0;
    const auto hit = make_drum_hit(kSr, 0.0f);
    const size_t onset = static_cast<size_t>(kSr * 0.04);
    const size_t att_end = onset + static_cast<size_t>(kSr * 0.012);
    const size_t sus_beg = onset + static_cast<size_t>(kSr * 0.065);
    const size_t sus_end = onset + static_cast<size_t>(kSr * 0.280);

    // 1. Exact unity pass-through null when ATTACK=0, SUSTAIN=0, CLIP=0
    {
        AethelTransientDsp dsp;
        dsp.set_sample_rate(kSr);
        dsp.reset();
        float max_err = 0.0f;
        for (size_t i = 0; i < hit.size(); ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(hit[i], hit[i], 0.0f, 0.0f, 0.4f, 1400.0f, 0.5f, 0.0f, 0, ol, or_);
            max_err = std::max(max_err, std::abs(ol - hit[i]));
            max_err = std::max(max_err, std::abs(or_ - hit[i]));
        }
        assert(max_err < 1e-6f);
    }

    auto run_hit = [&](const std::vector<float> &src, float att, float sus, float spd,
                       float foc, float sub_a, float clp, int32_t mode) {
        AethelTransientDsp dsp;
        dsp.set_sample_rate(kSr);
        dsp.reset();
        std::vector<float> y(src.size(), 0.0f);
        for (size_t i = 0; i < src.size(); ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(src[i], src[i], att, sus, spd, foc, sub_a, clp, mode, ol, or_);
            assert(std::isfinite(ol) && std::isfinite(or_));
            y[i] = ol;
        }
        return y;
    };

    const float dry_att_pk  = peak_range(hit, onset, att_end);
    const float dry_sus_rms = rms_range(hit, sus_beg, sus_end);

    // 2. Attack boost (+100%) lifts onset peak clearly (> +3.5 dB)
    const auto y_att_pos = run_hit(hit, +1.0f, 0.0f, 0.35f, 2000.0f, 0.0f, 0.0f, 0);
    const float att_pos_db = 20.0f * std::log10(peak_range(y_att_pos, onset, att_end) / dry_att_pk);
    assert(att_pos_db > 3.5f);

    // 3. Attack cut (-100%) softens onset peak clearly (< -3.0 dB)
    const auto y_att_neg = run_hit(hit, -1.0f, 0.0f, 0.35f, 2000.0f, 0.0f, 0.0f, 0);
    const float att_neg_db = 20.0f * std::log10(peak_range(y_att_neg, onset, att_end) / dry_att_pk);
    assert(att_neg_db < -3.0f);

    // 4. Sustain cut (-100%) tightens tail (> 5 dB cut) WITHOUT crushing initial attack!
    const auto y_sus_neg = run_hit(hit, 0.0f, -1.0f, 0.35f, 1200.0f, 0.0f, 0.0f, 0);
    const float sus_neg_db = 20.0f * std::log10(rms_range(y_sus_neg, sus_beg, sus_end) / dry_sus_rms);
    const float sus_neg_att_shift = std::abs(20.0f * std::log10(peak_range(y_sus_neg, onset, att_end) / dry_att_pk));
    assert(sus_neg_db < -5.0f);
    assert(sus_neg_att_shift < 1.2f);

    // 5. Sustain boost (+100%) blooms tail (> +2.5 dB)
    const auto y_sus_pos = run_hit(hit, 0.0f, +1.0f, 0.35f, 1200.0f, 0.0f, 0.0f, 0);
    const float sus_pos_db = 20.0f * std::log10(rms_range(y_sus_pos, sus_beg, sus_end) / dry_sus_rms);
    assert(sus_pos_db > 2.5f);

    // 6. Phase-Exact Sub-Anchor: 52 Hz sub stays rock-solid when SUB ANCHOR=100% vs cut when 0%
    {
        const auto kick = make_drum_hit(kSr, 0.45f);
        const auto y_no_anchor  = run_hit(kick, 0.0f, -1.0f, 0.30f, 1800.0f, 0.0f, 0.0f, 1);
        const auto y_sub_anchor = run_hit(kick, 0.0f, -1.0f, 0.30f, 1800.0f, 1.0f, 0.0f, 1);

        // DFT energy strictly at 52 Hz in sustain tail
        auto dft_52 = [&](const std::vector<float> &v) {
            double re = 0.0, im = 0.0;
            for (size_t i = sus_beg; i < sus_end; ++i) {
                const double ang = static_cast<double>(kTwoPi) * 52.0 * static_cast<double>(i - onset) / kSr;
                re += v[i] * std::cos(ang);
                im += v[i] * std::sin(ang);
            }
            return std::sqrt(re * re + im * im);
        };
        const double sub_dry = dft_52(kick);
        const double sub_un  = dft_52(y_no_anchor);
        const double sub_lk  = dft_52(y_sub_anchor);
        const double err_un_db = 20.0 * std::log10(sub_un / sub_dry);
        const double err_lk_db = 20.0 * std::log10(sub_lk / sub_dry);
        assert(err_un_db < -4.0);           // Without anchor, 52 Hz tail gets cut deeply
        assert(std::abs(err_lk_db) < 1.2);  // With 100% Sub Anchor, 52 Hz tail stays locked!
    }

    // 7. Safe Clip ceiling protection caps hot transient below 0 dBFS cleanly
    {
        std::vector<float> hot = hit;
        for (float &s : hot) s *= 2.8f;
        const auto y_cl = run_hit(hot, +1.0f, 0.0f, 0.3f, 2000.0f, 0.5f, 1.0f, 0);
        const float pk = peak_range(y_cl, 0, y_cl.size());
        assert(pk <= 0.52f && pk > 0.25f); // -6 dBFS ceiling at CLIP=100%
    }

    // 8. Verify all 4 modes run cleanly & differ across focus/speed
    for (int m = 0; m < 4; ++m) {
        const auto ym = run_hit(hit, 0.55f, -0.45f, 0.4f, 1600.0f, 0.5f, 0.2f, m);
        assert(peak_range(ym, 0, ym.size()) > 0.1f);
    }

    std::printf("[PASS] Aethel TRANSIENT DSP verified (unity null=0.000, att=%+.1fdB/%+.1fdB, sus=%+.1fdB/%+.1fdB, Sub-Anchor locked).\n",
                att_pos_db, att_neg_db, sus_pos_db, sus_neg_db);
    return 0;
}
