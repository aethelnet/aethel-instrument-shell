#include <cassert>
#include <cmath>
#include <cstdio>
#include "plugins/aethel_resonanz/aethel_resonanz_dsp.hpp"

using namespace aethel_resonanz;

static float measure_delta(int voicing,
                           float p1, float r1, float d1, float s1, float dr1, float m1,
                           float p2, float r2, float d2, float s2, float dr2, float m2) {
    AethelResonanzDsp a, b;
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
        d_sq += (al - bl) * (al - bl);
        r_sq += al * al + 1e-12;
    }
    return static_cast<float>(std::sqrt(d_sq / r_sq));
}

int main() {
    // 1. All 6 continuous params affect output in all 4 voicings
    for (int v = 0; v < 4; ++v) {
        const float d_pit = measure_delta(v, 0.1f, 0.7f, 0.4f, 0.4f, 0.3f, 0.8f, 0.9f, 0.7f, 0.4f, 0.4f, 0.3f, 0.8f);
        const float d_res = measure_delta(v, 0.4f, 0.1f, 0.4f, 0.4f, 0.3f, 0.8f, 0.4f, 0.95f, 0.4f, 0.4f, 0.3f, 0.8f);
        const float d_dmp = measure_delta(v, 0.4f, 0.7f, 0.05f, 0.4f, 0.3f, 0.8f, 0.4f, 0.7f, 0.95f, 0.4f, 0.3f, 0.8f);
        const float d_smr = measure_delta(v, 0.4f, 0.7f, 0.4f, 0.0f, 0.3f, 0.8f, 0.4f, 0.7f, 0.4f, 1.0f, 0.3f, 0.8f);
        const float d_drv = measure_delta(v, 0.4f, 0.7f, 0.4f, 0.4f, 0.0f, 0.8f, 0.4f, 0.7f, 0.4f, 0.4f, 1.0f, 0.8f);
        const float d_mix = measure_delta(v, 0.4f, 0.7f, 0.4f, 0.4f, 0.3f, 0.0f, 0.4f, 0.7f, 0.4f, 0.4f, 0.3f, 1.0f);
        assert(d_pit > 0.2f && d_res > 0.2f && d_dmp > 0.15f && d_smr > 0.2f && d_drv > 0.1f && d_mix > 0.3f);
    }

    // 2. Smart 4-Voice Polyphonic MIDI Chord Latch Verification
    {
        MidiChordTracker mt;
        // Single note -> NOT poly chord, updates F0
        assert(mt.note_on(48) == true);  // C3
        assert(!mt.poly_chord_active);
        // Add 3 more held notes -> C minor 9th [C3, Eb3, G3, D4]
        mt.note_on(51);
        mt.note_on(55);
        mt.note_on(62);
        assert(mt.poly_chord_active && mt.chord_len == 4);
        // Release all keys -> chord LATCHES cleanly!
        mt.note_off(48); mt.note_off(51); mt.note_off(55); mt.note_off(62);
        assert(mt.held_count == 0 && mt.poly_chord_active && mt.chord_len == 4);

        float fl[4]{}, fr[4]{};
        mt.compute_modal_freqs(0.38f, 0, fl, fr);
        assert(std::abs(fl[0] - midi_to_hz(48)) < 0.1f);
        assert(std::abs(fl[1] - midi_to_hz(51)) < 0.1f);
        assert(std::abs(fl[2] - midi_to_hz(55)) < 0.1f);
        assert(std::abs(fl[3] - midi_to_hz(62)) < 0.1f);

        // Next single note resets poly chord cleanly back to Voicing mode
        assert(mt.note_on(52) == true);
        assert(!mt.poly_chord_active && mt.chord_len == 1);
    }

    // 3. Stability stress test at 100% resonance + 100% smear + 100% drive
    AethelResonanzDsp stress;
    stress.set_sample_rate(48000.0);
    float peak = 0.0f;
    for (int i = 0; i < 48000 * 3; ++i) {
        float x = 0.9f * std::sin(i * 0.03f);
        float ol = 0, or_ = 0;
        stress.process_sample(x, x, 0.5f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 3, ol, or_);
        assert(std::isfinite(ol) && std::isfinite(or_));
        peak = std::max(peak, std::max(std::abs(ol), std::abs(or_)));
    }
    assert(peak < 2.5f);

    std::printf("[PASS] Aethel RESONANZ DSP, 4 voicings x 7 params & 4-voice poly MIDI chord latch verified (peak=%.3f).\n", peak);
    return 0;
}
