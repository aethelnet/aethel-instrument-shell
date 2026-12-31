# X01 · Aethel FORMEL — Mathematical DSP Language Reference (v2.0)

`X01 Aethel FORMEL` (8-Voice Poly Synth) and `X01 Aethel FORMEL FX` (Stereo Processor) compile plain mathematical equations into a zero-allocation, lock-free real-time bytecode VM running at **1× / 2× / 4× / 8× polyphase oversampling** with **1st-order ADAA**, **115 embedded canonical textbook formulas**, and a **6-layer studio monitor safety shield**.

---

## 1. Grammar & Auto-Mapped Sliders

- **Statements:** Separate local assignments with `;`. The final expression or assignment to `out` (or explicit stereo `out_l` & `out_r`) defines the output.
- **Auto-Sliders (max 6 free variables -> P1..P6):** Any identifier that is not a local variable, constant, or built-in signal automatically becomes a calibrated DAW parameter slider!
- **Inline Range & Default Syntax:**
  ```text
  name[min..max]          // default = midpoint
  name[min..max=default]  // explicit default
  ```
  - Ranges with `min > 0` and `max / min >= 16` automatically scale **logarithmically** (e.g., `cutoff[60..16000=1200]`).
  - Ranges with `min < 0 < max` automatically display as **bipolar** (e.g., `tilt[-1..1=0]`).
  - Subsequent uses of the same variable omit the range: `s = saw(phase)*drive[1..8=3]; out = adaa_tanh(s)/tanh(drive)`.
- **Operators & Short-Circuit Ternary:** `+  -  *  /  %  ^  !  ==  !=  <  <=  >  >=  &&  ||  cond ? a : b`.
- **Constants:** `pi`, `tau` (`2*pi`), `e`, `phi` (`1.6180339...`).

---

## 2. Built-In Signals

| Signal | Alias | Meaning |
| :--- | :--- | :--- |
| `x` | `in` | Current channel input sample (FX) |
| `l`, `r` | `in_l`, `in_r` | Stereo Left & Right inputs (FX) |
| `mid`, `side` | — | `0.5*(l+r)` and `0.5*(l-r)` (FX) |
| `ch` | — | `0.0` on Left channel, `1.0` on Right channel |
| `phase` | `ph` (no parens) | Voice oscillator phase `[0, 1)` (Synth) |
| `w` | — | `2*pi*phase` in radians (Synth) |
| `freq` | `f` | Current voice pitch in Hz (incl. pitch bend & detune) |
| `t` | — | Voice age (Synth) or running time (FX) in seconds |
| `env` | — | Built-in smooth AR/ASR voice envelope `[0, 1]` |
| `gate` | — | `1.0` while note held, `0.0` when released |
| `vel` | — | MIDI note velocity `[0, 1]` |
| `note` | — | MIDI note number `0..127` |
| `mod` | — | MIDI CC1 Mod Wheel `[0, 1]` |
| `bpm` | — | Host DAW transport tempo (`20..300`, default `120`) |
| `beat` | — | Continuous host transport beat position (free-running when stopped) |
| `sr`, `dt` | — | Active oversampled sample rate (Hz) & `1/sr` |
| `prev` | `y1` | Previous sample output `y[n-1]` (safely clamped `[-2, 2]`) |

---

## 3. Pure Math & Oscillators

- **Trig / Hyperbolic / Exp:** `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `sinh`, `cosh`, `tanh`, `exp`, `log` (`ln`), `log2`, `log10`, `sqrt`, `abs`, `sign` (`sgn`), `floor`, `ceil`, `round`, `frac`, `sq`, `cube`
- **Audio Helpers:** `db(x)` (dB to linear), `mtof(midi)` (MIDI note to Hz), `softclip(x)`, `fold(x)`, `min(a,b)`, `max(a,b)`, `pow(a,b)`, `mod(a,b)`, `atan2(y,x)`, `hypot(a,b)`, `step(edge,x)`, `clamp(x,lo,hi)`, `lerp(a,b,t)` (`mix`), `wrap(x,lo,hi)`, `smoothstep(e0,e1,x)`, `select(cond,a,b)`
- **Band-Limited Oscillators (PolyBLEP):** `saw(ph)`, `sqr(ph)`, `pulse(ph, pw)`, `tri(ph)`, `sine(ph)`, `noise()` (`rand()`)

---

## 4. Stateful DSP Primitives (32 State Slots + 16 Delay Slots)

| Function | Slots | Description |
| :--- | :---: | :--- |
| `ph(hz)` / `phasor(hz)` | 1 state | **Phase-continuous `[0,1)` accumulator** — use for modulated FM, LFO rate sweeps, detuned Reese swarms, 808 pitch drops! |
| `adaa_tanh(x)` | 1 state | 1st-order Anti-Derivative Anti-Aliased `tanh` tube/tape saturator (`+34.7 dB` aliasing reduction @ 8×) |
| `adaa_fold(x)` | 1 state | 1st-order ADAA West-Coast triangle wavefolder (`+49.1 dB` aliasing reduction @ 8×) |
| `adaa_clip(x)` | 1 state | 1st-order ADAA hard clipper |
| `adaa_atan(x)` | 1 state | 1st-order ADAA warm arctan saturator |
| `ladder(x, fc, res)` / `moog(...)` | 1 state | **Moog 4-pole 24 dB/oct saturating TPT transistor ladder** with bass-compensated resonance (`res` `0..4.0`) |
| `diode(x, fc, res)` / `tb303(...)` | 1 state | **Roland TB-303 18 dB/oct 0.5-coupled ZDF diode ladder** (Zavalishin §5.8 exact KCL coupling, `res` `0..0.98`) |
| `sallen_key(x, fc, res)` / `korg35(...)` / `ms20(...)` | 1 state | **Korg35 / MS-20 12 dB/oct ZDF Sallen-Key LPF** with asymmetric silicon diode clipping in resonance path (`res` `0..2.0`) |
| `hyst(x, drive, sat, width)` / `tape_hyst(...)` | 1 state | **Chowdhury DAFx 2019 Jiles-Atherton magnetic tape hysteresis RK2 ODE** (real B-H coercivity & saturation) |
| `comp_gr(x, thresh_db, ratio, atk_ms, rel_ms, knee_db)` / `comp(...)` | 1 state | **JAES 2012 (Giannoulis/Massberg/Reiss) dB-domain soft-knee gain computer** with zero-drift stereo-linking (`0.0000 dB` L/R shift) |
| `pitch(x, semis, win_ms)` / `pitchshift(...)` | 1 state + 1 delay | **Eventide H3000-style pitch-synchronous dual-window Hann pitchshifter** (`semis` `-24..+24`, zero-crossing period lock) |
| `fdn4(x, rt60, damp_hz, mod, diff)` / `tank(...)` | 2 states + 5 delays | **4×4 orthogonal Hadamard modulated Jot FDN reverb tank** with calibrated RT60 decay & true L/R stereo tail decorrelation |
| `lp(x, fc, q)` / `hp` / `bp` / `notch` | 1 state | Unconditionally stable ZDF/TPT State-Variable Filter |
| `ap(x, fc)` | 1 state | 1st-order phase-shifting allpass (phasers / dispersion) |
| `peak(x, fc, q, gain_db)` / `eq(...)` | 1 state | RBJ Peaking Bell EQ biquad (`-24..+24 dB`) |
| `shelf_lo(x, fc, gain_db)` | 1 state | RBJ Low-Shelf EQ biquad (`S = 1.0`) |
| `shelf_hi(x, fc, gain_db)` | 1 state | RBJ High-Shelf EQ biquad (`S = 1.0`) |
| `delay(x, ms)` | 1 delay | Fractional cubic-interpolated delay (FX: up to 1365 ms @ 48k/1x; Synth: up to 341 ms) |
| `comb(x, ms, fb, damp_hz)` | 1 delay | Feedback comb filter with internal 1-pole loop damping (Karplus, dub delays, Schroeder reverb) |
| `apf(x, ms, g)` | 1 delay | Schroeder allpass delay diffuser (`g` `-0.88..+0.88`) |
| `envf(x, att_ms, rel_ms)` | 1 state | Smooth peak/envelope follower (compressors, auto-wah, gates) |
| `slew(x, rate_hz)` | 1 state | 1-pole smoothing / slew limiter (tape stop, portamento) |
| `crush(x, rate_hz)` | 1 state | Sample-and-hold sample-rate decimator |
| `z1(x)` / `z2(x)` | 1 state | 1-sample / 2-sample unit delay |

---

## 5. `.aethel` Archive Format & Zero-Restart Live Pair-Programming

- **Library Directory:** `~/.config/aethel-audio/formulas/` (Linux), `~/Library/Application Support/AethelAudio/formulas/` (macOS), `%APPDATA%\AethelAudio\formulas\` (Windows).
- **Multi-Entry Pack Format:** Separate entries with `---`:
  ```ini
  cat=08 CLUB
  name=BERLIN DUB TECHNO CHORD
  kind=synth        # synth | fx | both
  os=2              # 1 | 2 | 4 | 8
  aux1=0.01         # Synth: Attack [0..1]  | FX: In Drive [-24..+24 dB]
  aux2=0.44         # Synth: Decay  [0..1]  | FX: Wet Mix  [0..1]
  out=-2.0          # Master Output Trim [-24..+12 dB]
  notes=1993 Basic Channel // Minor-7th stab + BPM dub echo
  formula=...
  ```
- **Zero-Restart Live Watch (`LIVE` button):** While the plugin window is open with `LIVE` active, editing `live_synth.aethel`, `live_fx.aethel`, or `live.aethel` hot-swaps the DSP bytecode, editor text, and DAW slider names in ~220 ms with a click-free 12 ms fade-in.
- **1-Click `SAVE`:** Appends the active formula to `99_user_archive.aethel` and refreshes the preset menu immediately.

---

## 6. Studio Monitor & Upstream Safety Shield

Every instance of `X01 Aethel FORMEL` and `FORMEL FX` enforces a 6-layer hardware-grade protection chain (also sanitizing rogue upstream plugins when `FORMEL FX` sits on a track or master bus):
1. **Input & VM Output Sanitizer:** Clamps before IIR oversamplers (`±4.0`) and flags `NaN`/`Inf`/div-by-zero/`>16.0` faults.
2. **Overload Auto-Fuse (`OVERLOAD GUARD`):** Instantly caps any explosive formula or upstream bomb to **`<= -16 dBFS`** (`0.143` max peak, 350 ms hold) instead of blasting speakers.
3. **Tweeter Guard (`TWEETER GUARD`):** Detects sustained full-scale Nyquist (`-prev`) or ultrasonic white-noise walls and smoothly ducks HF by `-12 dB` (0 % effect on normal audio).
4. **18 Hz DC & Subsonic Blocker:** Kills constant DC (`out = 100`) and 1–5 Hz woofer-pushing subsonics while staying transparent at 40 Hz sub-bass.
5. **Strict `-1.0 dBFS` Peak Brickwall:** 100 % linear below `-1.7 dBFS` (`0.82`), mathematically bounded strictly `< -1.0 dBFS` (`0.890`) — zero DAC clipping.
6. **Self-Healing Formula Swap:** Switching formulas resets all oversampler IIRs, DC blockers, and guards with a smooth 12 ms fade-in.
