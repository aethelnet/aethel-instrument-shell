# Aethel Instrument Shell

Anti-skeuomorphic C++20 DSP plugin framework & catalog by **Aethel Audio (Berlin)**.

Every plugin built on `Aethel Instrument Shell` (`plugins/aethel_cad_ui/`) automatically ships with:
- **Cross-Platform Formats:** `AUv2 (.component)` (macOS Universal), `VST3`, `CLAP`, and native `LV2` — zero external GUI dependencies (~135 KB binaries).
- **Laboratory CAD Interface:** Zero-OpenGL software RGBA renderer (X11 / Win32 / Cocoa), condensed DIN 1451 vector typography, calibrated scientific analyzers, 2D XY direct-manipulation reticle, and crisp `100% / 125% / 150%` native vector zoom.
- **Shared Pro Utility Shell (`aethel_dsp_shell.hpp`):**
  - `CH:ST / CH:MID / CH:SID` matrix routing
  - `HQ:1X / HQ:2X` zero-block-latency polyphase allpass IIR oversampling (>60 dB stopband)
  - `DELTA` isolated `Wet - Dry` monitoring
  - Click-free 5 ms `BYPASS` crossfade
  - Factory Presets `< >`, `A / B / A>B` compare, and 32-step `UNDO / REDO`

## Catalog
- **`P01` · Aethel Liquid ODE** — Continuous-Time Tustin ODE Multimode Filter & Buchla 292 CdS Vactrol Low-Pass Gate (`plugins/aethel_liquid_ode/`)
- **`P02` · Aethel RESONANZ** — 4-Tap Modal Comb Resonator, 4-Voice Polyphonic MIDI Chords & Reverse Sub-Octave Grain Cloud (`plugins/aethel_resonanz/`)
- **`P03` · Aethel ZERFALL** — Berlin Degradation Console: Cassette Tape, SP-1200 12-Bit DAC, Buchla Wavefolder & ZDF Output Filter (`plugins/aethel_zerfall/`)

## Building & Releasing
```bash
# Run DSP verification suite
g++ -O2 -std=c++20 -Iinclude -I. tests/test_dsp_shell.cpp -o test_dsp_shell && ./test_dsp_shell
g++ -O2 -std=c++20 -Iinclude -I. tests/test_liquid_ode_plugin.cpp -o test_liquid_ode_plugin && ./test_liquid_ode_plugin
g++ -O2 -std=c++20 -Iinclude -I. tests/test_resonanz_plugin.cpp -o test_resonanz_plugin && ./test_resonanz_plugin
g++ -O2 -std=c++20 -Iinclude -I. tests/test_zerfall_plugin.cpp -o test_zerfall_plugin && ./test_zerfall_plugin

# Trigger automated Linux + Windows + macOS Universal (AUv2/VST3/CLAP/LV2) GitHub Release
git tag plugin-v1.0.0 && git push origin plugin-v1.0.0
```
