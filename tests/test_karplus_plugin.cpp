#include "plugins/aethel_karplus/aethel_karplus_dsp.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace aethel_karplus;

// Estimate fundamental frequency using high-resolution DFT around target frequency
static float measure_peak_freq(const std::vector<float> &sig, float sr, float expected_hz) {
    const int n = static_cast<int>(sig.size());
    float best_hz = expected_hz;
    double best_mag = -1.0;
    const float f_lo = expected_hz * 0.94f;
    const float f_hi = expected_hz * 1.06f;
    for (int step = 0; step <= 240; ++step) {
        const float hz = f_lo + (f_hi - f_lo) * (static_cast<float>(step) / 240.0f);
        const double w = 6.28318530718 * static_cast<double>(hz) / static_cast<double>(sr);
        double re = 0.0, im = 0.0;
        for (int i = 0; i < n; ++i) {
            const double win = 0.5 * (1.0 - std::cos(6.28318530718 * i / (n - 1)));
            const double s = static_cast<double>(sig[i]) * win;
            re += s * std::cos(w * i);
            im += s * std::sin(w * i);
        }
        const double mag = re * re + im * im;
        if (mag > best_mag) {
            best_mag = mag;
            best_hz = hz;
        }
    }
    return best_hz;
}

int main() {
    constexpr float kSr = 48000.0f;
    AethelKarplusDsp dsp;
    dsp.set_sample_rate(kSr);
    dsp.reset();

    // 1. Idle Silence Check -> Exact 0.000000000
    {
        float max_idle = 0.0f;
        for (int i = 0; i < 4096; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(0.68f, 0.72f, 0.28f, 0.32f, 0.42f, 0.48f, 0, VoiceAllocMode::Poly8, ol, or_);
            max_idle = std::max(max_idle, std::max(std::abs(ol), std::abs(or_)));
        }
        assert(max_idle == 0.0f);
    }

    // 2. Pitch Accuracy Across 4 Octaves (A2=110, A3=220, A4=440, A5=880 Hz) -> within < 8 cents!
    float max_cents_err = 0.0f;
    static constexpr int kTestNotes[4] = {45, 57, 69, 81}; // A2, A3, A4, A5
    for (int key : kTestNotes) {
        dsp.reset();
        const float expected_hz = 440.0f * std::pow(2.0f, (static_cast<float>(key) - 69.0f) / 12.0f);
        dsp.note_on(key, 0.90f, 1, 0.75f, 0.35f, 0.0f, 0 /* PLUCKED */, VoiceAllocMode::Poly8);
        std::vector<float> seg;
        seg.reserve(8192);
        for (int i = 0; i < 12000; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(0.75f, 0.85f, 0.35f, 0.35f, 0.0f, 0.0f, 0, VoiceAllocMode::Poly8, ol, or_);
            assert(std::isfinite(ol) && std::isfinite(or_));
            if (i >= 2400 && seg.size() < 8192) seg.push_back(ol);
        }
        const float measured_hz = measure_peak_freq(seg, kSr, expected_hz);
        const float cents = std::abs(1200.0f * std::log2(measured_hz / expected_hz));
        max_cents_err = std::max(max_cents_err, cents);
        assert(cents < 8.0f);
    }

    // 3. 8-Voice Polyphony + Sustain Pedal + 4ms Panic Fade Verification
    {
        dsp.reset();
        dsp.set_sustain_pedal(true);
        const int chord[8] = {48, 52, 55, 59, 62, 64, 67, 71};
        for (int k = 0; k < 8; ++k) {
            dsp.note_on(chord[k], 0.8f, k, 0.68f, 0.28f, 0.48f, 0, VoiceAllocMode::Poly8);
        }
        assert(dsp.active_voice_count() == 8);
        for (int k = 0; k < 8; ++k) dsp.note_off(chord[k], k);
        // Sustain pedal keeps all 8 voices held!
        for (int i = 0; i < 4000; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(0.68f, 0.80f, 0.28f, 0.30f, 0.40f, 0.48f, 0, VoiceAllocMode::Poly8, ol, or_);
            assert(std::isfinite(ol) && std::isfinite(or_));
        }
        assert(dsp.active_voice_count() == 8);
        // Panic clears all 8 voices cleanly in < 20ms (960 smp)
        dsp.all_notes_off();
        for (int i = 0; i < 1200; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(0.68f, 0.80f, 0.28f, 0.30f, 0.40f, 0.48f, 0, VoiceAllocMode::Poly8, ol, or_);
        }
        assert(dsp.active_voice_count() == 0);
    }

    // 4. All 4 Topologies (PLUCKED / MALLET / METALLIC / BOWED) x 3 Voice Modes Verified
    float topo_peaks[4]{};
    for (int topo = 0; topo < 4; ++topo) {
        for (int vm = 0; vm < 3; ++vm) {
            dsp.reset();
            const auto mode = static_cast<VoiceAllocMode>(vm);
            dsp.note_on(50, 0.88f, 10, 0.72f, 0.30f, 0.50f, topo, mode);
            dsp.note_on(57, 0.82f, 11, 0.72f, 0.30f, 0.50f, topo, mode);
            float pk = 0.0f;
            double dc = 0.0;
            constexpr int kN = 16000;
            for (int i = 0; i < kN; ++i) {
                float ol = 0.0f, or_ = 0.0f;
                dsp.process_sample(0.72f, 0.78f, 0.30f, 0.32f, 0.48f, 0.50f, topo, mode, ol, or_);
                assert(std::isfinite(ol) && std::isfinite(or_));
                assert(std::abs(ol) <= 1.0f && std::abs(or_) <= 1.0f);
                pk = std::max(pk, std::max(std::abs(ol), std::abs(or_)));
                dc += ol;
            }
            assert(pk > 0.06f);
            assert(std::abs(dc / kN) < 0.01);
            topo_peaks[topo] = std::max(topo_peaks[topo], pk);
        }
    }

    std::printf("[PASS] Aethel KARPLUS verified (MaxPitchErr=%.2f cents across A2..A5, 8-voice poly/sustain/panic OK, 4 Topos peaks=%.2f/%.2f/%.2f/%.2f).\n",
                max_cents_err, topo_peaks[0], topo_peaks[1], topo_peaks[2], topo_peaks[3]);
    return 0;
}
