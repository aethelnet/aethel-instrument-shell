# Aethel Instrument Shell

**Anti-skeuomorphic C++20 DSP plugin framework & precision audio catalog by [Aethel Audio (Berlin)](https://aethelnet.gumroad.com/).**

![Aethel ZERFALL — Dark Lab & Braun Atelier Light 2x HiDPI CAD UI](docs/assets/aethel_zerfall_dark_vs_light_v11.png)

> **Unix Philosophy for Audio DSP:**
> Free, zero-DRM atomic precision instruments that do *one* thing unfairly well — coupled into coherent flagship consoles where internal physical interaction unlocks what separate inserts cannot.

## Storefront & Downloads (Zero DRM · Zero iLok · macOS AU/VST3/CLAP · Windows · Linux)

| Catalog | Instrument | Type | Links |
| :--- | :--- | :--- | :--- |
| **`P01` + `P02`** | **Aethel Lab Duo** (`Liquid ODE` + `RESONANZ`) | **Free (`$0+`)** | [Gumroad Free Download](https://aethelnet.gumroad.com/l/aethel-lab-duo) · [GitHub Releases](https://github.com/aethelnet/aethel-instrument-shell/releases) · [36s Demo](https://youtu.be/JTcKRNnZ8_0) · [Feed Zine](https://feed.aethelburg.network/l/f97c84019689) |
| **`P03`** | **Aethel ZERFALL** — Berlin Degradation Console | **Flagship (`19 €`)** | [Gumroad Store](https://aethelnet.gumroad.com/l/aethel-zerfall) · [42s Live CAD Demo](https://youtu.be/XfPLnbyilK0) · [Feed Zine](https://feed.aethelburg.network/l/87e197a9c633) |
| **`CAT.01`** | **BANDZERFALL** — 316-WAV Berlin Tape & DSP Library | **Sample Pack (`$15+`)** | [Gumroad](https://aethelnet.gumroad.com/l/bandzerfall) · [itch.io](https://nhrlyn.itch.io/bandzerfall) · [Feed Zine](https://feed.aethelburg.network/l/673cc064c198) |
| **Bundle** | **Aethel Berlin Tape Bundle** (`ZERFALL` + `BANDZERFALL`) | **Bundle (`25 €`)** | [Gumroad Bundle](https://aethelnet.gumroad.com/l/berlin-tape-bundle) |

---

## Shared Baukasten Architecture (`plugins/aethel_cad_ui/`)

Every instrument built on `Aethel Instrument Shell` ships automatically with:
- **Cross-Platform Formats:** `AUv2 (.component)` (macOS Universal `arm64 + x86_64`), `VST3`, `CLAP`, and native `LV2` — zero external GUI frameworks, ~170 KB native CLAP binaries, 0 samples latency.
- **Fluid Responsive 2× Subpixel HiDPI CAD Interface:** Zero-OpenGL software RGBA engine (X11 / Win32 / Cocoa) with integer 2×2 SSAA, condensed DIN 1451 vector typography, zero letterbox bars at any aspect ratio (auto `2×3` / `3×2` fader breakpoint), corner drag-resize, and 1-click **Dark Lab (`DK`) ↔ Braun Atelier Light (`LT`)** theme switch.
- **Shared Pro Utility Shell (`aethel_dsp_shell.hpp` + State-v2 Persistence):**
  - `CH:ST / CH:MID / CH:SID` matrix routing
  - `HQ:1X / HQ:2X` zero-block-latency polyphase allpass IIR oversampling (>60 dB stopband)
  - `DELTA` isolated `Wet − Dry` monitoring
  - Click-free 5 ms `BYPASS` crossfade
  - Factory Presets `< >`, `A / B / A>B` compare, and 32-step `UNDO / REDO`

![Fluid Responsive CAD Layout — Tall 2x3 and Widescreen 3x2 Studio Console](docs/assets/aethel_fluid_responsive_cad.png)

## Catalog
- **`P01` · Aethel Liquid ODE** *(Free)* — Continuous-Time Tustin ODE Multimode Filter (`LP / BP / HP`) & Buchla 292 CdS Vactrol Low-Pass Gate (`plugins/aethel_liquid_ode/`)
- **`P02` · Aethel RESONANZ** *(Free)* — 4-Tap Modal Comb Resonator, 4-Voice Polyphonic MIDI Chord Lock & Reverse Sub-Octave Grain Cloud (`plugins/aethel_resonanz/`)
- **`P03` · Aethel ZERFALL** *(Flagship)* — Berlin Degradation Console: Buchla Wavefolder, SP-1200 12-Bit Fractional DAC, Dual-LFO Berlin Cassette Transport (Loudness-Neutral Saturation + Signal-Gated Oxide Hiss/Dither) & Cytomic ZDF SSM2044 Filter (`plugins/aethel_zerfall/`)
- **`P04` · Aethel METER** *(Free)* — Calibrated ITU-R BS.1770-4 LUFS (`Momentary / Short-Term / Gated Integrated`), 4× Oversampled True-Peak ISP, Live 1024-pt Tilted FFT & 45° M/S Vectorscope (`plugins/aethel_meter/`)
- **`P05` · Aethel PREP** *(Flagship)* — Surgical Track-Prep & Repair Console: Phase-Clean Sub HPF + Bass Mono-Maker, Dynamic Mud & Harshness Repair, Analog Spectral Tilt + Air, Continuous-Time ODE Leveler & C2-Smooth Safety Clipper (`plugins/aethel_prep/`)

## Building & Testing
```bash
# Run DSP & parameter-matrix verification suite
g++ -O2 -std=c++20 -Iinclude -I. tests/test_dsp_shell.cpp -o test_dsp_shell && ./test_dsp_shell
g++ -O2 -std=c++20 -Iinclude -I. tests/test_liquid_ode_plugin.cpp -o test_liquid_ode_plugin && ./test_liquid_ode_plugin
g++ -O2 -std=c++20 -Iinclude -I. tests/test_resonanz_plugin.cpp -o test_resonanz_plugin && ./test_resonanz_plugin
g++ -O2 -std=c++20 -Iinclude -I. tests/test_zerfall_plugin.cpp -o test_zerfall_plugin && ./test_zerfall_plugin

# Trigger automated Linux + Windows + macOS Universal (AUv2/VST3/CLAP/LV2) GitHub Release
git tag plugin-v1.1.0 && git push origin plugin-v1.1.0
```

Open Audio Lab: [odyssey.aethelburg.network](https://odyssey.aethelburg.network/)
