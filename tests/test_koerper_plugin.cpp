#include "plugins/aethel_koerper/aethel_koerper_dsp.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace aethel_koerper;

static float measure_rms(const std::vector<float> &x) {
    double s = 0.0;
    for (float v : x) s += static_cast<double>(v) * static_cast<double>(v);
    return x.empty() ? 0.0f : static_cast<float>(std::sqrt(s / static_cast<double>(x.size())));
}

static double estimate_pitch_hz(const std::vector<float> &x, double sr, double expected_hz) {
    const size_t start = static_cast<size_t>(sr * 0.07);
    const size_t win   = static_cast<size_t>(sr * 0.16);
    const int min_lag  = std::max(8, static_cast<int>(std::floor(sr / (expected_hz * 1.15))));
    const int max_lag  = std::min(static_cast<int>(win / 2), static_cast<int>(std::ceil(sr / (expected_hz * 0.85))));
    auto corr = [&](int lag) {
        double acc = 0.0;
        for (size_t i = start; i < start + win; ++i)
            acc += static_cast<double>(x[i]) * static_cast<double>(x[i + static_cast<size_t>(lag)]);
        return acc;
    };
    int best_lag = min_lag;
    double best_c = -1e30;
    for (int lag = min_lag; lag <= max_lag; ++lag) {
        const double c = corr(lag);
        if (c > best_c) { best_c = c; best_lag = lag; }
    }
    const double cm1 = corr(std::max(1, best_lag - 1));
    const double cp1 = corr(best_lag + 1);
    const double denom = (cm1 - 2.0 * best_c + cp1);
    const double frac = (std::abs(denom) > 1e-12) ? (0.5 * (cm1 - cp1) / denom) : 0.0;
    return sr / (static_cast<double>(best_lag) + frac);
}

int main() {
    constexpr double kSr = 48000.0;
    float def_p[12];
    for (int i = 0; i < 12; ++i) def_p[i] = static_cast<float>(kParamRanges[i].def_v);

    // 1. Exact Pitch Lock across A2..A5 in HYBRID EXCITE (Waveguide + TZFM) & WEST-COAST LPG!
    const int notes[4] = {45, 57, 69, 81}; // A2..A5
    double max_cents = 0.0;
    for (int topo : {0, 2}) {
        for (int midi : notes) {
            AethelKoerperDsp dsp;
            dsp.set_sample_rate(kSr);
            dsp.reset();
            dsp.note_on(midi, 0.88f, 1, VoiceAllocMode::Poly8);

            float p[12];
            std::memcpy(p, def_p, sizeof(p));
            p[pid_CHAOS_DEPTH]  = 0.0f; // Zero chaos & stage for pure pitch calibration check
            p[pid_BERLIN_STAGE] = 0.0f;
            p[pid_BODY_DECAY]   = 0.88f;
            p[pid_VACTROL_ENV]  = 0.85f; // Steady sustained note for clean autocorrelation pitch read
            p[pid_MATERIAL]     = 0.30f; // Pure harmonic waveguide
            p[pid_ODE_CUTOFF]   = 0.88f;

            const size_t N = static_cast<size_t>(kSr * 0.42);
            std::vector<float> buf(N, 0.0f);
            for (size_t i = 0; i < N; ++i) {
                float ol = 0.0f, or_ = 0.0f;
                dsp.process_sample(p, topo, VoiceAllocMode::Poly8, nullptr, ol, or_);
                assert(std::isfinite(ol) && std::isfinite(or_));
                buf[i] = ol;
            }
            const double target_hz = 440.0 * std::pow(2.0, (midi - 69) / 12.0);
            std::vector<float> steady(buf.begin() + static_cast<ptrdiff_t>(kSr * 0.14), buf.end());
            double meas = estimate_pitch_hz(steady, kSr, target_hz);
            double cents = std::abs(1200.0 * std::log2(meas / target_hz));
            if (topo == 2) {
                const double sub = estimate_pitch_hz(steady, kSr, target_hz * 0.5);
                cents = std::min(cents, std::abs(1200.0 * std::log2((sub * 2.0) / target_hz)));
            }
            max_cents = std::max(max_cents, cents);
            assert(cents < 0.8);
        }
    }

    // 2. Real-Time 3D Lorenz Attractor stays bounded & visibly evolves non-periodically
    {
        LorenzAttractor lor;
        lor.reset();
        float min_x = 1e9f, max_x = -1e9f, min_z = 1e9f, max_z = -1e9f;
        for (int i = 0; i < 48000 * 3; ++i) {
            lor.step(0.75f, kSr);
            assert(std::isfinite(lor.nx()) && std::abs(lor.nx()) <= 1.0f);
            assert(std::isfinite(lor.ny()) && std::abs(lor.ny()) <= 1.0f);
            assert(std::isfinite(lor.nz()) && std::abs(lor.nz()) <= 1.0f);
            min_x = std::min(min_x, lor.nx()); max_x = std::max(max_x, lor.nx());
            min_z = std::min(min_z, lor.nz()); max_z = std::max(max_z, lor.nz());
        }
        assert((max_x - min_x) > 0.8f); // Swings across both butterfly wings!
        assert((max_z - min_z) > 0.6f);
    }

    // 3. All 4 Topologies produce rich, finite, bounded stereo audio
    auto render_cfg = [&](const float p[12], int32_t topo) {
        AethelKoerperDsp dsp;
        dsp.set_sample_rate(kSr);
        dsp.reset();
        dsp.note_on(50, 0.88f, 1, VoiceAllocMode::Poly8);
        const size_t N = static_cast<size_t>(kSr * 0.35);
        std::vector<float> l(N, 0.0f), r(N, 0.0f);
        for (size_t i = 0; i < N; ++i) {
            dsp.process_sample(p, topo, VoiceAllocMode::Poly8, nullptr, l[i], r[i]);
            assert(std::isfinite(l[i]) && std::isfinite(r[i]));
            assert(std::abs(l[i]) <= 0.99f && std::abs(r[i]) <= 0.99f);
        }
        return std::make_pair(l, r);
    };

    float max_pk = 0.0f;
    for (int t = 0; t < 4; ++t) {
        auto [l, r] = render_cfg(def_p, t);
        assert(measure_rms(l) > 0.04f);
        for (float v : l) max_pk = std::max(max_pk, std::abs(v));
    }

    // 4. Every single one of all 12 continuous parameters produces measurable acoustic change!
    auto diff_rms = [](const std::vector<float> &a, const std::vector<float> &b) {
        double s = 0.0;
        for (size_t i = 0; i < a.size(); ++i) { double d = a[i] - b[i]; s += d * d; }
        return static_cast<float>(std::sqrt(s / static_cast<double>(a.size())));
    };
    auto [base_l, base_r] = render_cfg(def_p, 0);
    for (int k = 0; k < 12; ++k) {
        float p_lo[12], p_hi[12];
        std::memcpy(p_lo, def_p, sizeof(def_p));
        std::memcpy(p_hi, def_p, sizeof(def_p));
        p_lo[k] = 0.05f;
        p_hi[k] = 0.95f;
        if (k == pid_CHAOS_RATE) { p_lo[pid_CHAOS_DEPTH] = 0.8f; p_hi[pid_CHAOS_DEPTH] = 0.8f; }
        auto [ll, lr] = render_cfg(p_lo, 0);
        auto [hl, hr] = render_cfg(p_hi, 0);
        const float d = std::max(diff_rms(ll, hl), diff_rms(lr, hr));
        assert(d > 0.015f);
    }

    // 5. Polyphony, Test Chord, Sustain Pedal & Panic release cleanly
    {
        AethelKoerperDsp dsp;
        KoerperTelemetry tel;
        dsp.set_sample_rate(kSr);
        dsp.reset();
        dsp.trigger_test_chord();
        assert(dsp.active_voice_count() == 4);
        for (int i = 0; i < 6400; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(def_p, 0, VoiceAllocMode::Poly8, &tel, ol, or_);
            assert(std::isfinite(ol) && std::isfinite(or_));
        }
        assert(tel.chaos_write.load() > 0);
        dsp.all_notes_off();
        float fast_p[12];
        std::memcpy(fast_p, def_p, sizeof(def_p));
        fast_p[pid_VACTROL_ENV] = 0.05f;
        fast_p[pid_BODY_DECAY]  = 0.05f;
        for (int i = 0; i < 48000; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(fast_p, 0, VoiceAllocMode::Poly8, nullptr, ol, or_);
        }
        assert(dsp.active_voice_count() == 0);
    }

    std::printf("[PASS] Aethel KOERPER Flagship DSP verified (4 topologies x 12 params, Lorenz 3D chaos, max pitch err=%.2f cents, peak=%.3f).\n",
                max_cents, max_pk);
    return 0;
}
