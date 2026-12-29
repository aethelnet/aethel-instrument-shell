#include "plugins/aethel_meter/aethel_meter_dsp.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>

using namespace aethel_meter;

int main() {
    // 1. ITU-R BS.1770-4 Calibration Check at BOTH 48 kHz AND 44.1 kHz:
    //    Stereo 1 kHz sine at amplitude 1.0 -> per-channel RMS^2 = 0.5, L+R sum = 1.0 ->
    //    K-weighting at 1 kHz is ~+0.00 dB (actually +0.69 dB shelf slope -> BS.1770 reference for 997Hz 0dBFS stereo = -0.691 + ~0.69 = ~-0.0 dB? Wait: let's verify exact BS.1770 table!)
    //    Per ITU-R BS.1770-4 Annex 1: 997 Hz stereo sine with peak amplitude 1.0 (0 dBFS) reads -0.691 + 10*log10(0.5 + 0.5) + K_gain(997Hz).
    //    At 997 Hz, Stage 1 shelf (+4 dB @ 1682 Hz) has +0.69 dB gain -> 2*0.5 * 10^(0.69/10) -> ~0.00 LUFS!
    //    And at -20 dBFS amplitude (0.1), stereo 997 Hz reads ~-20.0 LUFS!
    for (double sr : {48000.0, 44100.0}) {
        AethelMeterDsp dsp;
        dsp.set_sample_rate(sr);
        dsp.reset();
        const int n = static_cast<int>(sr * 4.0);
        for (int i = 0; i < n; ++i) {
            const float x = 0.1f * std::sin(6.28318530718f * 997.0f * static_cast<float>(i) / static_cast<float>(sr));
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(x, x, 0.0f, 0.0f, ol, or_);
            // Bit-exact pass-through at trim=0, mono=0
            assert(ol == x && or_ == x);
        }
        const float int_lufs = dsp.integrated_lufs();
        const float sh_lufs  = dsp.short_term_lufs();
        std::printf("  [SR %.0f] 997Hz -20dBFS stereo: INT=%.2f LUFS, SHORT=%.2f LUFS, MAXTP=%.2f dBTP\n",
                    sr, int_lufs, sh_lufs, dsp.max_true_peak_db());
        // BS.1770-4: 997Hz stereo sine at -20 dBFS peak (= -23.01 dBFS RMS per ch, sum = -20.0 dB + K_997(+0.69) - 0.691 = -20.00 LUFS!)
        assert(std::abs(int_lufs - (-20.0f)) < 0.35f);
        assert(std::abs(sh_lufs  - (-20.0f)) < 0.35f);
        assert(std::abs(dsp.max_true_peak_db() - (-20.0f)) < 0.25f);
    }

    // 2. 4x True-Peak Inter-Sample Overshoot Detection Test:
    //    fs/4 sine sampled at 45 deg phases: [+0.7071, +0.7071, -0.7071, -0.7071] ->
    //    Sample Peak = -3.01 dBFS, True Peak MUST be ~0.00 dBTP (+3 dB above sample peak!)
    {
        AethelMeterDsp dsp;
        dsp.set_sample_rate(48000.0);
        dsp.reset();
        const float s45 = 0.70710678f;
        const float pat[4] = {s45, s45, -s45, -s45};
        for (int i = 0; i < 4096; ++i) {
            float ol = 0.0f, or_ = 0.0f;
            dsp.process_sample(pat[i & 3], pat[i & 3], 0.0f, 0.0f, ol, or_);
        }
        const float tp = dsp.max_true_peak_db();
        std::printf("  [4x TP] fs/4 45-deg sample peak=-3.01 dBFS -> True Peak=%.2f dBTP\n", tp);
        assert(tp > -0.35f && tp < +0.35f); // Detects exact +3.01 dB inter-sample peak!
    }

    // 3. Verify Mono Check folds L/R to exact Mid when mono=1.0
    {
        AethelMeterDsp dsp;
        dsp.set_sample_rate(48000.0);
        float ol = 0.0f, or_ = 0.0f;
        dsp.process_sample(0.8f, -0.2f, 0.0f, 1.0f, ol, or_);
        assert(std::abs(ol - 0.3f) < 1e-6f && std::abs(or_ - 0.3f) < 1e-6f);
    }

    std::printf("[PASS] Aethel METER DSP (BS.1770-4 LUFS @ 44.1/48kHz, 4x True Peak ISP, bit-exact pass-through) verified.\n");
    return 0;
}
