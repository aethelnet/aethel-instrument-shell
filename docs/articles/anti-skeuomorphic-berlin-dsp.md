# Anti-Skeuomorphic Berlin DSP: Building 10 Zero-DRM C++20 Audio Plugins in ~250 KB Without JUCE, OpenGL, or WebView

*Engineering field notes by Aethel Audio (Berlin) · **Play all 10 real C++20 plugins live in your browser (116 KB WASM):** [audio.aethelburg.network](https://audio.aethelburg.network) · Interactive Feed edition: [feed.aethelburg.network/l/ffa9d40ea3f4](https://feed.aethelburg.network/l/ffa9d40ea3f4)*

![Aethel Audio Complete Studio Bundle v1.3](https://audio.aethelburg.network/covers/aethel_complete_bundle_cover_v13.png)

---

## 1. Interface Critique: Why Do 2026 Audio Plugins Still Pretend to Be 1970s Wood?

Open a DAW in 2026 and half the plugins on screen still ship 3D-rendered brushed aluminum, faux-walnut cheeks, and fake Phillips screws — often packed inside a 180 MB WebView/Electron wrapper or an OpenGL context that crashes under Linux Wayland or drops frames during playback.

We wanted the exact opposite: **laboratory precision instruments** inspired by Dieter Rams' Braun Atelier industrial design and Rohde & Schwarz test equipment.

So we built **`aethel_cad_ui`** — a single-header CPU software RGBA vector renderer in pure C++20 talking directly to native OS windows (`X11`, `Win32`, `Cocoa`), with:
- Integer **2×2 supersampled anti-aliasing (SSAA)** on every curve, spectrum trace, and vectorscope
- Condensed **DIN 1451** geometric stroke typography (including full German umlaut glyphs for `KÖRPER`)
- **Zero OpenGL, zero WebView, zero external GUI frameworks**
- Native CLAP binaries around **235–275 KB**
- Fluid corner drag-resizing (auto-reflowing `2×3` / `3×2` and `3×4` studio console layouts)
- 1-click **Dark Lab (`DK`) ↔ Braun Atelier Light (`LT`)** switch, local disk user presets, `A/B` compare, and 32-step `UNDO/REDO`.

---

## 2. One C++20 DSP Core → AUv2, VST3, CLAP & Native LV2 Across 3 Operating Systems

Every plugin in our 10-instrument catalog lives as a header-only C++20 DSP core + thin CLAP entry, wrapped cleanly via `free-audio/clap-wrapper` into **VST3** and **macOS Universal AUv2 (`arm64 + x86_64`)**, plus a native **LV2** entry with Atom MIDI support for Linux hosts (Ardour, Carla, Renoise, Zynthian).

Before GitHub Actions packages a single release ZIP, all three OS runners execute **12 deterministic C++20 DSP verification suites** auditing:
- Exact phase & lookahead alignment
- Tuning error across octaves (cents)
- ITU-R BS.1770-4 LUFS & 4× polyphase True Peak ISP calibration
- Silence-gating & zero DC leakage
- Full parameter-matrix sweeps (`min → max` on every control across every mode).

---

## 3. Four Hard Real-World DSP Bugs We Fixed From First Principles

### A. Why Naive Subtractive Crossovers Leak Sub-Bass (`P07 TRANSIENT` & `P06 ODE COMP`)
A classic shortcut for a "Sub-Anchor" split is `HP = x - LP2(x)`. Near crossover frequency `fc`, a 2-pole Butterworth lowpass has a `-70°` phase shift, so `x - LP2(x)` cancels poorly and leaks ~52 Hz club sub energy straight into the transient shaper!
Replacing it with a **24 dB/oct Linkwitz-Riley (LR4)** crossover locks `LP4` and `HP4` to **`0°` inter-band phase** with `< 0.08 dB` flat magnitude sum and `> 23 dB` sub isolation.

### B. Lookahead Phase Alignment for Surgical `DELTA (Wet − Dry)` (`P06 ODE COMP`)
Our shared utility shell includes `CH:ST / MID / SID` matrix routing and `DELTA` monitoring. When a multiband mastering compressor adds a 32-sample lookahead window, naive `Wet − Dry` monitoring produces severe comb filtering instead of true compression delta. Delay-compensating the dry reference buffer by the exact 32-sample lookahead yields **`-169 dB` M/S round-trip accuracy** and **`-180 dB` unity DELTA nulling**.

### C. Locking a Physical Waveguide Synth to `0.00 Cents` (`S01 KARPLUS`)
Karplus-Strong waveguides notoriously play flat in upper octaves because both the fractional-delay Thiran allpass and the 1-pole loop lowpass filter introduce frequency-dependent phase delay inside the feedback loop. Measuring the exact phase delay of both filters analytically per MIDI note and subtracting it from the delay length locks tuning to **`0.00 cents` across `A2–A5`**.

### D. Fixing `-6 dB/oct` Sawtooth Roll-Off & `1/Q` Impulse Collapse in Modal Synthesis (`S03 KÖRPER`)
![S03 Aethel KÖRPER](https://audio.aethelburg.network/covers/aethel_koerper_cover_v13.png)

In our flagship Berlin hybrid synth **`S03 · Aethel KÖRPER`**, a 5-oscillator PolyBLEP analog swarm drives an **8-mode physical corpus resonator** morphing across **Wood Chest → Concrete Bunker → Tensioned Steel Plate → Dark Cathedral Choir**, paired with a per-voice **4-pole 24 dB/oct saturating Liquid-ODE transistor ladder**, a **Buchla 292 CdS Vactrol** optical envelope, and a live **RK2 3D Lorenz Strange Attractor**.

Our first modal bank sounded way too subtle when sweeping `BODY MATERIAL`. First-principles acoustics exposed three exact causes:
1. A periodic sawtooth's harmonics fall off at **`-6 dB/oct` (`1/n`)** and contain almost zero energy at inharmonic ratios (`2.14×, 5.18×, 10.85×`).
2. A short mallet burst entering a narrow `Q=30` bandpass loses `sqrt(BW / (sr/2))` — nearly **`-28 dB`**!
3. Placing the 24 dB/oct lowpass ladder *after* the modal bank lopped off Steel overtones and Choir formants (`2.4–3.6 kHz`).

The fix: run the **4-pole Liquid-ODE ladder** on the analog swarm first, feed the **parallel 8-mode physical corpus** through a **`+6 dB/oct` bridge/lip differentiator** (`x[n] - 0.94·x[n-1]`, flattening the sawtooth into a 0 dB impulse train!) plus **impulse-compensated material-colored strikers** and **Chladni stiff-plate dispersion** (`1.0×..19.8×` with inverted Q-damping so high steel modes ring longest). Measured spectral separation across all 4 materials jumped by **3×–15×** while preserving **`0.29 cents`** pitch lock and full club sub weight.

---

## 4. Unix-Philosophy Pricing: 7 Generous Free Utilities + 3 Paid Berlin Flagships

Producers shouldn't have to pay rent or install iLok bloatware just to check BS.1770-4 LUFS, clean up muddy stems, tighten drum tails without wrecking sub-bass, or play a Through-Zero FM or Karplus-Strong synth.

So **7 of our 10 plugins are 100% free with zero DRM and zero login required**:
- **Direct Free Downloads (GitHub Releases):** [plugin-v1.3.1](https://github.com/aethelnet/aethel-instrument-shell/releases/tag/plugin-v1.3.1)
- **Gumroad (`$0+` PWYW):** [Aethel Lab Free Suite v1.3](https://aethelnet.gumroad.com/l/aethel-lab-duo)

And the lab is funded by **3 larger Berlin flagships**:
- **`S03 · Aethel KÖRPER` (`39 €`):** [aethelnet.gumroad.com/l/aethel-koerper](https://aethelnet.gumroad.com/l/aethel-koerper)
- **`P06 · Aethel ODE COMP` (`24 €`):** [aethelnet.gumroad.com/l/aethel-ode-comp](https://aethelnet.gumroad.com/l/aethel-ode-comp)
- **`P03 · Aethel ZERFALL` (`19 €`):** [aethelnet.gumroad.com/l/aethel-zerfall](https://aethelnet.gumroad.com/l/aethel-zerfall)
- **`Aethel Complete Studio Bundle` (`49 €` → `34,30 €` w/ `STUDIO30`):** All 10 Plugins + `BANDZERFALL` (316 WAV/DS/SFZ) → [aethelnet.gumroad.com/l/aethel-complete-studio?code=STUDIO30](https://aethelnet.gumroad.com/l/aethel-complete-studio?code=STUDIO30)

---

### Official Berlin Dev NFO (Zero DRM / Looking for a Crack?)

> Looking for a cracked **Aethel KÖRPER**, **ODE COMP**, or **ZERFALL**? Save yourself the trojan from shady warez mirrors:
> 1. **7 of our 10 plugins are already 100% free** with zero DRM, zero iLok, and zero email gates right on GitHub Releases.
> 2. If you're broke right now and want the 3 paid Berlin flagships too, grab **30% off** the Complete Studio Bundle with official dev code **`STUDIO30`** (`34,30 €` for all 10 plugins + 316-WAV pack).
> 3. Still broke? Make a track with the Free Suite, send it to us, and we'll happily hook you up with an NFR.
