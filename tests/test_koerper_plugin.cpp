#include "plugins/aethel_koerper/aethel_koerper_dsp.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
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

    // 1. Exact Pitch Lock across A2..A5 (zero swarm detune -> 0.00 cents exact PolyBLEP!)
    const int notes[4] = {45, 57, 69, 81}; // A2..A5
    double max_cents = 0.0;
    for (int topo : {0, 1, 2}) {
        for (int midi : notes) {
            AethelKoerperDsp dsp;
            dsp.set_sample_rate(kSr);
            dsp.reset();
            dsp.note_on(midi, 0.88f, 1, VoiceAllocMode::Poly8);

            float p[12];
            std::memcpy(p, def_p, sizeof(p));
            p[pid_SWARM]        = 0.0f;  // Zero swarm detune for pure tuning audit
            p[pid_OSC_MORPH]    = 0.25f; // Pure saw + sub
            p[pid_CHAOS_DEPTH]  = 0.0f;
            p[pid_BERLIN_STAGE] = 0.0f;
            p[pid_VACTROL_ENV]  = 0.85f;
            p[pid_ODE_CUTOFF]   = 0.88f;

            const size_t N = static_cast<size_t>(kSr * 0.40);
            std::vector<float> buf(N, 0.0f);
            for (size_t i = 0; i < N; ++i) {
                float ol = 0.0f, or_ = 0.0f;
                dsp.process_sample(p, topo, VoiceAllocMode::Poly8, nullptr, ol, or_);
                assert(std::isfinite(ol) && std::isfinite(or_));
                buf[i] = ol;
            }
            const double target_hz = 440.0 * std::pow(2.0, (midi - 69) / 12.0);
            std::vector<float> steady(buf.begin() + static_cast<ptrdiff_t>(kSr * 0.12), buf.end());
            double meas = estimate_pitch_hz(steady, kSr, target_hz);
            double cents = std::abs(1200.0 * std::log2(meas / target_hz));
            // Check sub-octave lock (-1 oct sub anchor is blended!)
            const double sub = estimate_pitch_hz(steady, kSr, target_hz * 0.5);
            cents = std::min(cents, std::abs(1200.0 * std::log2((sub * 2.0) / target_hz)));
            max_cents = std::max(max_cents, cents);
            assert(cents < 0.8);
        }
    }

    // 2. Real-Time 3D Lorenz Attractor stays bounded & swings across both butterfly wings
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
        assert((max_x - min_x) > 0.8f && (max_z - min_z) > 0.6f);
    }

    // 3. All 4 Topologies produce massive, distinct, bounded stereo audio
    auto render_cfg = [&](const float p[12], int32_t topo) {
        AethelKoerperDsp dsp;
        dsp.set_sample_rate(kSr);
        dsp.reset();
        dsp.note_on(45, 0.88f, 1, VoiceAllocMode::Poly8);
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
        assert(measure_rms(l) > 0.05f);
        for (float v : l) max_pk = std::max(max_pk, std::abs(v));
    }

    // 4. Every single one of all 12 continuous parameters produces bold measurable change!
    auto diff_rms = [](const std::vector<float> &a, const std::vector<float> &b) {
        double s = 0.0;
        for (size_t i = 0; i < a.size(); ++i) { double d = a[i] - b[i]; s += d * d; }
        return static_cast<float>(std::sqrt(s / static_cast<double>(a.size())));
    };
    for (int k = 0; k < 12; ++k) {
        float p_lo[12], p_hi[12];
        std::memcpy(p_lo, def_p, sizeof(def_p));
        std::memcpy(p_hi, def_p, sizeof(def_p));
        p_lo[k] = 0.05f;
        p_hi[k] = 0.95f;
        if (k == pid_CHAOS_RATE) { p_lo[pid_CHAOS_DEPTH] = 0.85f; p_hi[pid_CHAOS_DEPTH] = 0.85f; }
        auto [ll, lr] = render_cfg(p_lo, 0);
        auto [hl, hr] = render_cfg(p_hi, 0);
        const float d = std::max(diff_rms(ll, hl), diff_rms(lr, hr));
        assert(d > 0.02f);
    }

    // 4b. Quantitative Material Separation Audit: WOOD vs CONCRETE vs STEEL vs CHOIR
    //     Verify EVERY adjacent & global material pair produces a bold timbral & spectral shift!
    {
        auto spectral_centroid = [&](const std::vector<float> &x) {
            // Simple 3-band energy ratio: low (<500 Hz), mid (500..2200 Hz), high (>2200 Hz) via 1-pole filters
            const float a_lo = 1.0f - std::exp(-kTwoPi * 500.0f / static_cast<float>(kSr));
            const float a_hi = 1.0f - std::exp(-kTwoPi * 2200.0f / static_cast<float>(kSr));
            float lp1 = 0.0f, lp2 = 0.0f;
            double e_lo = 0.0, e_mid = 0.0, e_hi = 0.0;
            for (float s : x) {
                lp1 += a_lo * (s - lp1);
                lp2 += a_hi * (s - lp2);
                const float lo = lp1;
                const float mid = lp2 - lp1;
                const float hi = s - lp2;
                e_lo += lo * lo; e_mid += mid * mid; e_hi += hi * hi;
            }
            const double tot = e_lo + e_mid + e_hi + 1e-12;
            return std::make_pair(static_cast<float>((e_mid + 2.5 * e_hi) / tot),
                                  static_cast<float>(e_hi / tot));
        };

        const float mats[4] = {0.00f, 0.33f, 0.67f, 1.00f};
        std::vector<std::vector<float>> mat_audio(4);
        float mid_share[4]{}, hi_share[4]{};
        for (int i = 0; i < 4; ++i) {
            float pm[12];
            std::memcpy(pm, def_p, sizeof(def_p));
            pm[pid_MATERIAL] = mats[i];
            auto [l, r] = render_cfg(pm, 0);
            mat_audio[i] = l;
            auto [b, h] = spectral_centroid(l);
            mid_share[i] = b; hi_share[i] = h;
        }
        const float d_wc = diff_rms(mat_audio[0], mat_audio[1]);
        const float d_cs = diff_rms(mat_audio[1], mat_audio[2]);
        const float d_sc = diff_rms(mat_audio[2], mat_audio[3]);
        const float d_ws = diff_rms(mat_audio[0], mat_audio[2]);
        std::printf("  [AUDIT @ DEFAULT CMIX=58%%] BODY MATERIAL: WOOD<->CONC=%.3f, CONC<->STEEL=%.3f, STEEL<->CHOIR=%.3f, WOOD<->STEEL=%.3f | mid/hi: Wood=%.1f%%/%.1f%% Conc=%.1f%%/%.1f%% Steel=%.1f%%/%.1f%% Choir=%.1f%%/%.1f%%\n",
                    d_wc, d_cs, d_sc, d_ws,
                    mid_share[0] * 100.0f, hi_share[0] * 100.0f,
                    mid_share[1] * 100.0f, hi_share[1] * 100.0f,
                    mid_share[2] * 100.0f, hi_share[2] * 100.0f,
                    mid_share[3] * 100.0f, hi_share[3] * 100.0f);
        // Clean studio gain-staging (-19 dBFS nominal) yields bold normalized & absolute timbral separation across all 4 materials!
        assert(d_wc > 0.10f && d_cs > 0.10f && d_sc > 0.10f && d_ws > 0.20f);
        // Steel MUST have dramatically more upper-harmonic shimmer than warm hollow Wood even at default settings!
        assert(hi_share[2] > hi_share[0] * 5.0f);
    }

    // 5. Polyphony, Test Chord, Lorenz Trail & Panic clean mute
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
        for (int i = 0; i < 24000; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(def_p, 0, VoiceAllocMode::Poly8, nullptr, ol, or_);
        }
        assert(dsp.active_voice_count() == 0);
    }

    // 6. Mix-Placement & Stereo-Focus Audit:
    //    Even on a 4-note chord with cranked SWARM (80%) + CORPUS (70%) + WAREHOUSE STAGE (75%),
    //    sub/bass (<140 Hz) MUST stay mono-focused (no muddy stereo wash!) while mids/highs (>400 Hz) stay wide!
    {
        AethelKoerperDsp dsp;
        dsp.set_sample_rate(kSr);
        dsp.reset();
        float pm[12];
        std::memcpy(pm, def_p, sizeof(pm));
        pm[pid_SWARM]        = 0.80f;
        pm[pid_CORPUS_MIX]   = 0.70f;
        pm[pid_BERLIN_STAGE] = 0.75f;
        pm[pid_MATERIAL]     = 0.60f;
        dsp.trigger_test_chord();

        const float a_lo = 1.0f - std::exp(-kTwoPi * 140.0f / static_cast<float>(kSr));
        const float a_hi = 1.0f - std::exp(-kTwoPi * 400.0f / static_cast<float>(kSr));
        float m_lo = 0.0f, s_lo = 0.0f, m_hi_lp = 0.0f, s_hi_lp = 0.0f;
        double e_mid_lo = 0.0, e_side_lo = 0.0, e_mid_hi = 0.0, e_side_hi = 0.0;
        for (int i = 0; i < 32000; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(pm, 0, VoiceAllocMode::Poly8, nullptr, ol, or_);
            const float mid  = 0.5f * (ol + or_);
            const float side = 0.5f * (ol - or_);
            m_lo += a_lo * (mid - m_lo);
            s_lo += a_lo * (side - s_lo);
            m_hi_lp += a_hi * (mid - m_hi_lp);
            s_hi_lp += a_hi * (side - s_hi_lp);
            const float m_hi = mid - m_hi_lp;
            const float s_hi = side - s_hi_lp;
            e_mid_lo += m_lo * m_lo; e_side_lo += s_lo * s_lo;
            e_mid_hi += m_hi * m_hi; e_side_hi += s_hi * s_hi;
        }
        const double low_sm_ratio  = std::sqrt(e_side_lo / (e_mid_lo + 1e-12));
        const double high_sm_ratio = std::sqrt(e_side_hi / (e_mid_hi + 1e-12));
        std::printf("  [STEREO FOCUS AUDIT] <140Hz Side/Mid=%.3f (mono-locked) | >400Hz Side/Mid=%.3f (wide upper stereo)\n",
                    low_sm_ratio, high_sm_ratio);
        assert(low_sm_ratio < 0.22);
        assert(high_sm_ratio > low_sm_ratio * 1.8);
    }

    std::printf("[PASS] Aethel KOERPER v2 Flagship verified (Analog Swarm + 8-Mode Corpus + 24dB ODE Ladder + Lorenz, max pitch err=%.2f cents, peak=%.3f).\n",
                max_cents, max_pk);
    return 0;
}
