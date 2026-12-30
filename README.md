# Aethel FORMEL & Aethel Instrument Shell (v1.3.4)

**Real-time mathematical DSP synth & FX (`X01 · Aethel FORMEL`), 4-format DSP patch importer, and 12-plugin Berlin C++20 audio suite by [Aethel Audio](https://audio.aethelburg.network/).**

![X01 Aethel FORMEL — Modular Signal-Flow Rack with 3-State Spatial Parallel Routing](docs/screenshots/aethel_formel_flow_v3.png)

> **Download Free (`plugin-v1.3.4`, Zero DRM, Zero Login):**
> [Aethel FORMEL & Free Suite (`VST3 / CLAP / LV2`)](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) · [60s Showcase Video](https://youtu.be/BTtBfFY83G8) · [Web Hub & Browser Sandboxes](https://audio.aethelburg.network/) · [FORMEL Release Sheet](https://feed.aethelburg.network/l/122c54cd6427)

---

## #1 · X01 Aethel FORMEL & Aethel FORMEL FX (100% Free)

Write a DSP equation, swap stages visually, or paste an existing **Pure Data**, **Max/MSP (`gen~`)**, **SuperCollider**, or **Csound** patch and immediately play it inside your DAW with calibrated dials, 2× SSAA visual metering, and hardware-safe ADAA + polyphase oversampling.

- **Two Plugins Included:** `Aethel FORMEL` (8-voice polyphonic synth) & `Aethel FORMEL FX` (stereo audio effect with DAW tempo/beat sync).
- **Modular `FLOW` Rack:** Automatically parses multi-stage equations into a clean signal-flow diagram (`IN → OSC → FLT → NL → DLY → BUS`).
  - **3-State Spatial Routing (`<` / `>`):** Move any processing stage left or right — first click splits serial `A → B` into **true parallel `A ∥ B`** (`SUM`), second click slides past to `B → A`.
  - **Unified Contextual `[SWAP]` & `[+ ADD]`:** Swap any oscillator, filter, waveshaper, or delay in place or splice stages directly from the built-in formula library while keeping dials mapped.
  - **Per-Stage `[BYP]` & `[RM]`:** Instant bypass A/B and clean stage removal without touching code.
- **4-Format DSP Patch Importer (`[PASTE]` / `Ctrl+V` / Drag & Drop):** Paste raw `.pd`, `.maxpat`/`.gendsp` (or Max `Ctrl+C` clipboard JSON up to 512 KB), `.scd`, or `.csd`/`.orc` code, OR simply copy a patch file in Explorer/Finder/Files (`Ctrl+C` / `Cmd+C`) and click `[PASTE]`, paste a file path / `file://` URI, or drag-and-drop the file onto the plugin window. FORMEL transpiles it into playable `FLOW` stages & dials **and automatically saves a copy into your user `formulas/imports/` folder** so it stays in the preset dropdown. *(Complex custom externals, message-rate sequencers, or arbitrary host GUIs are simplified or skipped.)*
- **Anti-Aliasing & Safety:** First-order ADAA (`adaa_tanh`, `adaa_clip`, `adaa_fold`), 1×/2×/4×/8× polyphase halfband oversampling, DC blocking, NaN/Inf guard, and lock-free bytecode swapping on the audio thread.
- **Open Formelsammlung (106+ Formulas Bundled):** Every `Aethel FORMEL` ZIP includes 9 open `.aethel` packs, 6 sample Pd/Max/SC/Csound patches, the full language reference ([FORMEL_DSL.md](docs/formulas/FORMEL_DSL.md)), and an LLM prompt spec ([AGENTS.md](docs/formulas/AGENTS.md)).

### Installing the Bundled `Formelsammlung/` Packs
Copy the `Formelsammlung/` folder from the ZIP into your OS formulas directory and click `[SCAN]` inside the plugin:
- **Windows:** `%APPDATA%\AethelAudio\formulas\`
- **macOS:** `~/Library/Application Support/AethelAudio/formulas/`
- **Linux:** `~/.config/aethel-audio/formulas/`

---

## Complete 12-Plugin Catalog (`AUv2 / VST3 / CLAP / LV2`)

### 9 Free Plugins (`Aethel Lab Free Suite v1.3.4` — Zero DRM · Zero Login)

| Catalog | Plugin | Function | Links |
| :--- | :--- | :--- | :--- |
| **`X01`** | **Aethel FORMEL** *(Free!)* | 8-voice polyphonic real-time math DSP synth, modular `FLOW` rack with spatial parallel routing, 4-format patch importer (Pd / Max `gen~` / SC / Csound), ADAA & 8× oversampling | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) · [54s Demo](https://youtu.be/Ut_byCpF5t8) · [DSL Docs](docs/formulas/FORMEL_DSL.md) |
| **`X01-FX`** | **Aethel FORMEL FX** *(Free!)* | Stereo real-time math DSP audio effect with identical `FLOW` rack, stage splicer, 4-format importer, BPM/beat sync, ADAA & 8× oversampling | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) · [51s Demo](https://youtu.be/7dtqrJelPDg) · [Formulas](docs/formulas/) |
| **`P05`** | **Aethel PREP** | 0-latency 6-stage surgical track-prep & mix repair console (Sub HPF + Side Bass Mono-Maker, Dynamic Mud & Harshness, Tilt/Air, ODE Leveler, C² Safe Clip) | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) · [Gumroad `$0+`](https://aethelnet.gumroad.com/l/aethel-prep) · [20s Demo](https://youtu.be/KixLQSKrtsI) |
| **`P07`** | **Aethel TRANSIENT** | 0-latency dual-slope transient shaper with 24 dB/oct LR4 phase-coherent Sub-Anchor | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) · [20s Demo](https://youtu.be/1PqTb9wbN-k) |
| **`S02`** | **Aethel GLASS FM** | 8-voice Through-Zero Linear FM & Phase-Distortion synth (`< 0.7 cents` pitch lock) + harmonic ratio detents & wavefolder | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) · [20s Demo](https://youtu.be/NP7UjQuqwBw) |
| **`S01`** | **Aethel KARPLUS** | 8-voice physical-modeling waveguide string synth (`Plucked`, `Mallet`, `Metallic`, `Helmholtz Bowed`) | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) · [20s Demo](https://youtu.be/EPjb5j5Tk8U) |
| **`P04`** | **Aethel METER** | Calibrated ITU-R BS.1770-4 gated LUFS, 4× polyphase True Peak ISP, tilted 1024-pt FFT, 45° M/S Vectorscope & 1-click Mono Check | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) |
| **`P01`** | **Aethel Liquid ODE** | Continuous-time Tustin ODE multimode filter & Buchla 292 CdS Vactrol Low-Pass Gate | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) · [Demo](https://youtu.be/JTcKRNnZ8_0) |
| **`P02`** | **Aethel RESONANZ** | 4-tap modal comb resonator, 4-voice poly MIDI chord lock & reverse grain cloud | [GitHub Release](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4) |

- **Download All 9 Free Plugins in One ZIP (Zero Login):** [GitHub Release `plugin-v1.3.4`](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.4)

---

### 3 Paid Berlin Instruments & Complete Studio Bundle (Zero DRM · Zero Subscriptions)

| Catalog | Instrument | Price | Links |
| :--- | :--- | :--- | :--- |
| **`S03`** | **Aethel KÖRPER** — 8-Voice Berlin Hybrid Synth (5-Osc PolyBLEP Analog Swarm & Hard-Sync → Parallel 8-Mode Physical Corpus `Wood/Concrete/Steel/Dark Choir`, Per-Voice 24 dB/oct Saturating Liquid-ODE Ladder, Buchla 292 Vactrol Env & Live 3D Lorenz Stage) | **`39 €`** | [Gumroad Store](https://aethelnet.gumroad.com/l/aethel-koerper) · [20s Demo](https://youtu.be/wLFvow1mhJM) |
| **`P06`** | **Aethel ODE COMP** — 4-Band Multihead-ODE Mastering Compressor (LR4 & Subtractive Zero-Smear Crossovers, Feedforward Cross-Head Flux, 32-smp Aligned M/S `-169 dB` & Delta `-180 dB`) | **`24 €`** | [Gumroad Store](https://aethelnet.gumroad.com/l/aethel-ode-comp) · [20s Demo](https://youtu.be/fBFLCvEfRw4) |
| **`P03`** | **Aethel ZERFALL** — Berlin Degradation Console (Buchla Wavefolder, SP-1200 12-Bit Fractional DAC, Dual-LFO Cassette Tape & Cytomic ZDF SSM2044 Filter, silence-gated) | **`19 €`** | [Gumroad Store](https://aethelnet.gumroad.com/l/aethel-zerfall) · [42s Demo](https://youtu.be/XfPLnbyilK0) |
| **`CAT.01`** | **BANDZERFALL** — 316-WAV Berlin Tape, Resonator & Spatial Instrument Library (DecentSampler + SFZ v2) | **`$15+`** | [Gumroad](https://aethelnet.gumroad.com/l/bandzerfall) · [itch.io](https://nhrlyn.itch.io/bandzerfall) |
| **ALL 12** | **Aethel Complete Studio Bundle** — All 3 Paid Instruments (`KÖRPER`, `ODE COMP`, `ZERFALL`) + `BANDZERFALL` + All 9 Free Plugins | **`49 €`** | [Gumroad Bundle (`34,30 €` w/ `STUDIO30`)](https://aethelnet.gumroad.com/l/aethel-complete-studio?code=STUDIO30) |

---

## Shared CAD Baukasten v3 Architecture (`plugins/aethel_cad_ui/`)

Every plugin built on `Aethel Instrument Shell` shares the same lightweight C++20 core:
- **Zero-OpenGL 2× Subpixel HiDPI CAD Interface:** Pure CPU software RGBA renderer (X11 / Win32 offscreen DIBSection / Cocoa) with integer 2×2 SSAA, condensed DIN 1451 vector typography (incl. `Ä Ö Ü`), compact native binaries, corner drag-resize, and 1-click **Dark Lab (`DK`) ↔ Braun Atelier Light (`LT`)** switch.
- **Shared Pro Utility Shell (`aethel_dsp_shell.hpp`):**
  - `CH:ST / CH:MID / CH:SID` matrix routing (`-169 dB` exact round-trip even with 32-sample lookahead)
  - `HQ:1X / HQ:2X` zero-block-latency polyphase allpass IIR oversampling (`> 60 dB` stopband)
  - `DELTA` isolated `Wet − Dry` auditioning (`-180 dB` null)
  - Click-free 5 ms `BYPASS`, Factory Presets + Local Disk User Presets, `A / B / A>B` compare, and 32-step `UNDO / REDO`.
- **Engineering Notes:** [Anti-Skeuomorphic Berlin DSP](docs/articles/anti-skeuomorphic-berlin-dsp.md) · [Interactive Feed Edition](https://feed.aethelburg.network/l/ffa9d40ea3f4)

---

## Official Berlin Dev NFO (Zero DRM / Looking for a Crack?)

> Looking for a cracked **Aethel KÖRPER**, **ODE COMP**, or **ZERFALL**? Save yourself the malware from shady warez mirrors:
> 1. **9 of our 12 plugins (including Aethel FORMEL & FORMEL FX) are already 100% free** with zero DRM, zero iLok, and zero email gates right above.
> 2. If money is tight right now and you want the 3 paid instruments too, use official dev code **`STUDIO30`** for **30% off** the Complete Studio Bundle (`34,30 €` for everything + `BANDZERFALL`).
> 3. Still broke? Make a track using the Free Suite, send it over, and we'll happily send you an NFR.

---

## Building & Running All 13 C++20 DSP Verification Suites

```bash
# Run all 13 deterministic DSP & parameter-matrix tests
for t in tests/test_*.cpp; do
  g++ -O2 -std=c++20 -Iinclude -I. -Iplugins "$t" -o /tmp/aethel_test && /tmp/aethel_test
done

# Build all 12 plugins (CLAP + VST3 + LV2; plus AUv2 on macOS)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

Web Hub & Browser Sandboxes: [audio.aethelburg.network](https://audio.aethelburg.network/) · Open Audio Lab: [odyssey.aethelburg.network](https://odyssey.aethelburg.network/) · Suite Release Notes: [feed.aethelburg.network/l/ec0252618ced](https://feed.aethelburg.network/l/ec0252618ced)
