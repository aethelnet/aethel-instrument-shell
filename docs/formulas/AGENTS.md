# AGENTS.md — Authoring Formulas for X01 Aethel FORMEL

Use this guide whenever an AI agent writes, edits, or live-swaps `.aethel` DSP formulas for **`X01 Aethel FORMEL`** (Synth) or **`X01 Aethel FORMEL FX`** (Stereo Effect).

## Hard VM Constraints (Never Violate)
1. **Max 6 free parameters (sliders `P1..P6`):** Count every free variable! Reuse local variables (`a = ...;`) and keep free variables `<= 6`.
2. **Max 24 state slots** (`ph`, `adaa_*`, `ladder`, `lp`, `hp`, `bp`, `notch`, `ap`, `peak`, `shelf_lo`, `shelf_hi`, `envf`, `slew`, `crush`, `z1`, `z2`) and **max 8 delay slots** (`delay`, `comb`, `apf`).
3. **Max 512 bytecode instructions** and **max 1023 characters** per formula.
4. **No loops or user-defined functions:** Only sequential local assignments (`;`), math expressions, and short-circuit ternaries (`cond ? a : b`).
5. **Inline ranges on first occurrence ONLY:** Write `cutoff[80..12000=900]` once; afterwards reference `cutoff` bare.

## DSP Quality Rules (Sound Like Hardware, Not Toy Math)
1. **Use `ph(hz)` for ALL modulated oscillators, LFOs, detuned swarms, and pitch sweeps.** Never multiply a modulated frequency by `t` (`sin(tau * mod_freq * t)` causes phase-jump chirps!).
2. **Use `adaa_tanh`, `adaa_fold`, `adaa_clip`, `adaa_atan`** instead of raw `tanh`/`fold` whenever driving signals hard (suppresses 30–41 dB of aliasing at 4×/8× polyphase).
3. **Use `ladder(x, fc, res)`** (`res` `0..3.85`) for classic 24 dB/oct Moog/TB-303/SH-101 filter weight instead of stacking multiple SVFs.
4. **Mind FX Delay Max Time vs. Oversampling (`os=`):** FX delay pool is `65536` samples at the *oversampled* rate (`1365 ms @ 48k/1x`, `682 ms @ 48k/2x`, `341 ms @ 48k/4x`). For long dub delays / reverbs (`> 300 ms`), set `os=1` or `os=2`.
5. **Always leave clean headroom:** Target `-12` to `-6 dBFS` RMS (multiply dense multi-osc synth sums by `0.35..0.6` and set `out=-2.0` if hot). Never rely on the `-1.0 dBFS` safety rail for normal tone.
6. **True Stereo Patterns:**
   - Per-channel implicit stereo: use `ch` (`0.0` Left, `1.0` Right), e.g., `ph(freq + ch * detune)` or `ch > 0.5 ? 0.5 : 0.75`.
   - Explicit cross-channel stereo (FX): assign `out_l = ...; out_r = ...;` using `l`, `r`, `mid`, `side`.
7. **Always multiply synth outputs by `* env`** (unless the formula self-decays cleanly via `exp(-t * ...)` or Karplus `comb`) so voices release cleanly without sticking.

## Zero-Restart Live Pair-Programming Workflow (Renoise / DAW)
- When the user has `X01 Aethel FORMEL` / `FORMEL FX` open with **`LIVE`** enabled:
  - Write Synth experiments to `~/.config/aethel-audio/formulas/live_synth.aethel`
  - Write FX experiments to `~/.config/aethel-audio/formulas/live_fx.aethel`
- Always verify every new formula compiles and produces finite, audible, bounded audio before committing to `docs/formulas/0*.aethel`:
  ```bash
  cd /var/home/nhrlyn/Projects/aethel-instrument-shell
  ./build/test_formel_plugin
  ```
- Read full primitive tables in [FORMEL_DSL.md](FORMEL_DSL.md).
