# X01 Aethel FORMEL v2.0 — Verified DSP Laboratory Metrology Report

All measurements executed deterministically against the live compiled C++20 VM (`aethel_formel_dsp.hpp`) at **48,000 Hz / 128-sample blocks**.

## 1. ZDF / TPT Analog Filter Topologies

| Topology | Primitive | Passband (80-100 Hz) | Measured Slope | Resonant Peak @ 1 kHz |
| :--- | :--- | :---: | :---: | :---: |
| Moog 4-Pole Transistor Ladder | `ladder(x, fc, res)` | `-0.79 dB` | **`-24.2 dB/oct`** | Self-osc @ res=4.0 |
| Korg35 MS-20 Sallen-Key (Diode FB) | `sallen_key(x, fc, res)` | `-0.52 dB` | **`-12.0 dB/oct`** | `+12.6 dB` |
| Roland TB-303 Coupled Diode Ladder | `diode(x, fc, res)` | `-1.21 dB` | **`-18.9 dB/oct`** | `+8.7 dB` |

## 2. Jiles-Atherton Magnetic Tape Hysteresis & Polyphase ADAA

| Benchmark | Static / 1x Naive | FORMEL v2.0 Measured | Proof |
| :--- | :---: | :---: | :--- |
| B-H Hysteresis Loop Area (`100 Hz`) | `0.0000` (`tanh`) | **`0.4297`** (`hyst`) | Real RK2 Jiles-Atherton coercivity |
| Wavefolder `fold(6x)` Aliasing | `-9.9 dBc` | **`-59.1 dBc`** (`8x ADAA`) | **+49.1 dB** suppression |
| Tube `tanh(10x)` Aliasing | `-24.1 dBc` | **`-58.8 dBc`** (`8x ADAA`) | **+34.7 dB** suppression |

## 3. JAES 2012 dB-Calibrated Dynamics & Stereo Link

| Input Level (dBFS) | Expected Output (4:1 @ -18) | Measured Output | Error |
| :---: | :---: | :---: | :---: |
| `-24.0 dBFS` | `-24.00 dBFS` | **`-24.01 dBFS`** | `0.009 dB` |
| `-18.0 dBFS` | `-18.00 dBFS` | **`-18.01 dBFS`** | `0.009 dB` |
| `-12.0 dBFS` | `-16.50 dBFS` | **`-16.51 dBFS`** | `0.009 dB` |
| `-6.0 dBFS` | `-15.00 dBFS` | **`-15.01 dBFS`** | `0.009 dB` |
| `0.0 dBFS` | `-13.50 dBFS` | **`-13.51 dBFS`** | `0.010 dB` |

**Stereo-Link Image Drift (-6 dBFS L / -24 dBFS R):** `0.0000 dB` (zero stereo image shift).

## 4. Orthogonal Hadamard FDN Reverb & Dual-Window Pitchshifter

| Benchmark | Target | Measured | Verdict |
| :--- | :---: | :---: | :--- |
| 4x4 Hadamard FDN Schroeder `RT60` | `2.50 s` | **`2.30 s`** | Calibrated decay |
| 4x4 Hadamard FDN L/R Correlation `|r|` | `< 0.20` | **`0.0019`** | True stereo decorrelation |
| Hann Pitchshifter `+12 ST` (`440 Hz`) | `880.00 Hz` | **`880.05 Hz`** | `+0.10 cents` |
| Hann Pitchshifter `+7 ST` (`440 Hz`) | `659.26 Hz` | **`659.13 Hz`** | `-0.32 cents` |

## 5. Full Embedded Archive Audit (115 Canonical Formulas)

- **Total Embedded Formulas:** `115` (0 compile errors, 0 NaN/Inf, 100% audible & safety-rail bounded)
- **Median CPU (128-sample block @ 48 kHz):** `46.4 us` (`1.74%` of 1 core)
- **95th Percentile CPU:** `120.2 us` (`4.51%` of 1 core)
- **Heaviest Formula:** `05 DYN / STUDER A800 TAPE HYST` (`149.6 us` / `5.61%`)

<details>
<summary>Full Per-Formula Benchmark Table (115 entries)</summary>

| Formula | Type | OS | Ops | CPU (us/128) | Peak |
| :--- | :---: | :---: | :---: | :---: | :---: |
| 00 CORE / WEST-COAST FOLD | SYN | 2x | 32 | `27.3 us` | `0.458` |
| 00 CORE / TZ-FM GLASS BELL | SYN | 2x | 22 | `24.9 us` | `0.375` |
| 00 CORE / BERLIN ACID 303 | SYN | 2x | 31 | `31.6 us` | `0.260` |
| 00 CORE / SUPER SWARM SYNC | SYN | 2x | 30 | `33.8 us` | `0.453` |
| 00 CORE / PHASE DISTORTION | SYN | 2x | 46 | `30.3 us` | `0.336` |
| 00 CORE / KARPLUS PLUCK | SYN | 2x | 30 | `20.8 us` | `0.255` |
| 00 CORE / CHAOS ATTRACTOR | SYN | 2x | 28 | `30.5 us` | `0.820` |
| 00 CORE / SUB-HARM ORGAN | SYN | 2x | 35 | `52.2 us` | `0.280` |
| 01 SUB / MINIMOOG 3-OSC LADDER | SYN | 2x | 50 | `40.5 us` | `0.207` |
| 01 SUB / TB-303 ACID SQUELCH | SYN | 2x | 34 | `33.4 us` | `0.215` |
| 01 SUB / JUNO-106 PWM CHORUS | SYN | 2x | 72 | `68.5 us` | `0.422` |
| 01 SUB / JP-8000 SUPERSAW 7 | SYN | 2x | 99 | `84.9 us` | `0.413` |
| 01 SUB / OBERHEIM SEM BRASS | SYN | 2x | 56 | `56.0 us` | `0.427` |
| 01 SUB / PROPHET-5 HARD SYNC | SYN | 2x | 41 | `46.4 us` | `0.414` |
| 01 SUB / SH-101 SUB BASS | SYN | 2x | 51 | `33.7 us` | `0.415` |
| 01 SUB / MS-20 SCREAM SALLEN | SYN | 2x | 42 | `32.5 us` | `0.578` |
| 01 SUB / ARP ODYSSEY RING LEAD | SYN | 2x | 41 | `28.6 us` | `0.422` |
| 01 SUB / HAMMOND B3 DRAWBAR | SYN | 2x | 71 | `86.4 us` | `0.421` |
| 01 SUB / SOLINA STRING MACHINE | SYN | 2x | 81 | `79.2 us` | `0.422` |
| 01 SUB / TRAUTONIUM SUBHARM | SYN | 2x | 38 | `30.1 us` | `0.425` |
| 02 FM / DX7 ELECTRIC PIANO | SYN | 2x | 51 | `36.9 us` | `0.411` |
| 02 FM / DX7 LATELY SOLID BASS | SYN | 2x | 51 | `40.1 us` | `0.421` |
| 02 FM / TZFM GLASS BELL | SYN | 2x | 37 | `62.6 us` | `0.412` |
| 02 FM / BUCHLA 259 COMPLEX | SYN | 2x | 44 | `34.4 us` | `0.429` |
| 02 FM / BUCHLA 292 VACTROL PING | SYN | 2x | 54 | `37.9 us` | `0.421` |
| 02 FM / SERGE WAVE MULTIPLIER | SYN | 2x | 37 | `34.5 us` | `0.418` |
| 02 FM / CASIO CZ-101 SAW PD | SYN | 2x | 46 | `29.9 us` | `0.418` |
| 02 FM / CASIO CZ RESONANT PD | SYN | 2x | 35 | `29.9 us` | `0.423` |
| 02 FM / FORMANT VOWEL CHOIR | SYN | 2x | 68 | `56.2 us` | `0.425` |
| 02 FM / RISSET INFINITE BELL | SYN | 2x | 108 | `109.1 us` | `0.427` |
| 02 FM / METALLIC GONG FM | SYN | 2x | 40 | `63.7 us` | `0.414` |
| 02 FM / CHORD STAB DUB MINOR | SYN | 2x | 50 | `47.9 us` | `0.413` |
| 03 PHYS / KARPLUS ACOUSTIC PLUCK | SYN | 2x | 33 | `21.8 us` | `0.358` |
| 03 PHYS / METALLIC STRING PLATE | SYN | 2x | 39 | `21.4 us` | `0.342` |
| 03 PHYS / BOWED HELMHOLTZ CELLO | SYN | 2x | 39 | `29.4 us` | `0.315` |
| 03 PHYS / MODAL CONCRETE BAR | SYN | 2x | 59 | `33.2 us` | `0.398` |
| 03 PHYS / TR-808 SUB KICK | SYN | 2x | 56 | `33.7 us` | `0.419` |
| 03 PHYS / TR-909 PUNCH KICK | SYN | 2x | 59 | `36.4 us` | `0.422` |
| 03 PHYS / TR-808 SNARE DRUM | SYN | 2x | 58 | `37.3 us` | `0.525` |
| 03 PHYS / TR-909 METALLIC HAT | SYN | 2x | 69 | `46.6 us` | `0.431` |
| 03 PHYS / SYNTH HAND CLAP 808 | SYN | 2x | 67 | `38.8 us` | `0.399` |
| 03 PHYS / FM TECHNO TOM CONGA | SYN | 2x | 49 | `36.9 us` | `0.427` |
| 03 PHYS / CHAOS RECURRENCE DRONE | SYN | 2x | 32 | `47.9 us` | `0.725` |
| 03 PHYS / KARPLUS CHORD HARP | SYN | 2x | 55 | `28.5 us` | `0.392` |
| 08 CLUB / RHODES MK1 TINE EP | SYN | 2x | 69 | `77.1 us` | `0.426` |
| 08 CLUB / WURLITZER 200A REED | SYN | 2x | 76 | `48.3 us` | `0.398` |
| 08 CLUB / CLAVINET D6 FUNK PLUCK | SYN | 2x | 51 | `31.8 us` | `0.424` |
| 08 CLUB / NEUROFUNK REESE BASS | SYN | 2x | 77 | `96.2 us` | `0.417` |
| 08 CLUB / UK GARAGE / DONK FM BASS | SYN | 2x | 41 | `35.4 us` | `0.428` |
| 08 CLUB / BERLIN DUB TECHNO CHORD | SYN | 2x | 82 | `87.2 us` | `0.444` |
| 08 CLUB / SHIMMER PAD OCTAVE CLOUD | SYN | 2x | 68 | `64.9 us` | `0.331` |
| 08 CLUB / 303 SUB-OCTAVE ACID LEAD | SYN | 2x | 42 | `39.9 us` | `0.414` |
| 08 CLUB / CHIPTUNE NES PULSE + ARP | SYN | 2x | 51 | `29.7 us` | `0.432` |
| 08 CLUB / PPG WAVE MORPH TABLE | SYN | 2x | 108 | `62.2 us` | `0.417` |
| 08 CLUB / THEREMIN EXPRESSIVE SINE | SYN | 2x | 56 | `36.6 us` | `0.431` |
| 08 CLUB / TANPURA JUST DRONE | SYN | 2x | 88 | `87.5 us` | `0.407` |
| 00 CORE / ADAA TUBE SAT | FX | 4x | 23 | `75.8 us` | `0.820` |
| 00 CORE / BUCHLA WAVEFOLD | FX | 4x | 14 | `49.0 us` | `0.820` |
| 00 CORE / CHEBYSHEV EXCITER | FX | 4x | 63 | `121.5 us` | `0.465` |
| 00 CORE / DYNAMIC VCA COMP | FX | 2x | 25 | `55.9 us` | `0.458` |
| 00 CORE / STEREO FLANGE COMB | FX | 2x | 34 | `44.6 us` | `0.820` |
| 00 CORE / RESONANT AUTO-WAH | FX | 2x | 22 | `40.3 us` | `0.820` |
| 00 CORE / LOFI CRUSH CLIP | FX | 1x | 24 | `23.3 us` | `0.820` |
| 00 CORE / HAAS STEREO TILT | FX | 2x | 27 | `36.9 us` | `0.466` |
| 04 EQ / PULTEC EQP-1A TRICK | FX | 2x | 32 | `64.8 us` | `0.352` |
| 04 EQ / NEVE 1073 CONSOLE EQ | FX | 4x | 36 | `136.5 us` | `0.820` |
| 04 EQ / BAXANDALL MASTER TILT | FX | 2x | 21 | `43.5 us` | `0.701` |
| 04 EQ / DJ 3-BAND ISOLATOR | FX | 2x | 39 | `50.5 us` | `0.591` |
| 04 EQ / MOOG 24DB LADDER FX | FX | 4x | 12 | `87.0 us` | `0.523` |
| 04 EQ / MS-20 KORG35 SALLEN-KEY | FX | 4x | 14 | `61.5 us` | `0.820` |
| 04 EQ / TB-303 18DB DIODE LADDER | FX | 4x | 12 | `74.3 us` | `0.752` |
| 04 EQ / TALKING VOWEL FORMANT | FX | 2x | 51 | `54.7 us` | `0.820` |
| 04 EQ / SUB-BASS MONO ANCHOR | FX | 1x | 52 | `17.8 us` | `0.672` |
| 04 EQ / TELEPHONE MEGAPHONE | FX | 4x | 18 | `61.5 us` | `0.820` |
| 04 EQ / DYNAMIC DE-ESSER | FX | 2x | 31 | `38.2 us` | `0.640` |
| 04 EQ / MUD REPAIR CLEANUP | FX | 2x | 40 | `51.6 us` | `0.644` |
| 04 EQ / MID-SIDE AIR SCULPTOR | FX | 2x | 28 | `29.4 us` | `0.721` |
| 05 DYN / 1176 FET PEAK LIMITER | FX | 4x | 25 | `97.6 us` | `0.598` |
| 05 DYN / LA-2A OPTICAL LEVELER | FX | 2x | 40 | `70.4 us` | `0.535` |
| 05 DYN / SSL G-BUS GLUE COMP | FX | 2x | 31 | `68.2 us` | `0.481` |
| 05 DYN / TRANSIENT SHAPER DUAL | FX | 2x | 50 | `54.7 us` | `0.820` |
| 05 DYN / STUDIO NOISE GATE | FX | 1x | 25 | `21.1 us` | `0.671` |
| 05 DYN / MASTERING ADAA CLIPPER | FX | 8x | 26 | `120.2 us` | `0.820` |
| 05 DYN / STUDER A800 TAPE HYST | FX | 4x | 21 | `149.6 us` | `0.820` |
| 05 DYN / CLASS-A TRIODE TUBE | FX | 4x | 29 | `83.6 us` | `0.820` |
| 05 DYN / PROCO RAT SLEW FUZZ | FX | 4x | 20 | `59.6 us` | `0.820` |
| 05 DYN / OCTAVE-UP RECTIFIER FUZZ | FX | 4x | 28 | `83.0 us` | `0.820` |
| 05 DYN / SP-1200 12-BIT CRUNCH | FX | 1x | 27 | `27.9 us` | `0.494` |
| 05 DYN / CHEBYSHEV HARMONIC EXCITER | FX | 4x | 66 | `125.8 us` | `0.471` |
| 06 SPACE / RE-201 SPACE ECHO DUB | FX | 1x | 51 | `33.4 us` | `0.338` |
| 06 SPACE / DUB PING-PONG STEREO | FX | 1x | 43 | `18.3 us` | `0.338` |
| 06 SPACE / SLAPBACK TAPE ECHO | FX | 1x | 33 | `25.9 us` | `0.596` |
| 06 SPACE / LEXICON HADAMARD FDN HALL | FX | 1x | 31 | `44.7 us` | `0.350` |
| 06 SPACE / EMT-140 DATTORRO PLATE | FX | 1x | 28 | `49.5 us` | `0.526` |
| 06 SPACE / EVENTIDE H3000 MICRO-PITCH | FX | 1x | 34 | `24.8 us` | `0.487` |
| 06 SPACE / SHIMMER FDN CATHEDRAL | FX | 1x | 33 | `48.7 us` | `0.367` |
| 06 SPACE / CONCRETE BUNKER ROOM | FX | 1x | 71 | `41.2 us` | `0.535` |
| 06 SPACE / DIMENSION-D BBD CHORUS | FX | 1x | 56 | `30.8 us` | `0.503` |
| 06 SPACE / PHASE-90 6-STAGE PHASER | FX | 2x | 59 | `75.9 us` | `0.529` |
| 06 SPACE / THROUGH-ZERO FLANGER | FX | 2x | 36 | `42.9 us` | `0.326` |
| 06 SPACE / UNI-VIBE OPTICAL PHASER | FX | 2x | 62 | `77.8 us` | `0.521` |
| 06 SPACE / STEREO TREMOLO AUTOPAN | FX | 1x | 36 | `23.5 us` | `0.661` |
| 06 SPACE / RING MOD + FREEZE COMB | FX | 2x | 37 | `44.6 us` | `0.820` |
| 07 SPATIAL / HAAS MICRO-STEREO WIDENER | FX | 2x | 39 | `48.9 us` | `0.686` |
| 07 SPATIAL / MID-SIDE STEREO IMAGER | FX | 2x | 39 | `30.3 us` | `0.677` |
| 07 SPATIAL / BINAURAL ORBIT PANNER | FX | 2x | 89 | `40.9 us` | `0.672` |
| 07 SPATIAL / BPM SIDECHAIN PUMP DUCKER | FX | 2x | 43 | `51.6 us` | `0.197` |
| 07 SPATIAL / BPM DOTTED-8TH DUB DELAY | FX | 2x | 63 | `46.6 us` | `0.606` |
| 07 SPATIAL / BARBERPOLE SHEPARD PHASER | FX | 2x | 101 | `101.3 us` | `0.555` |
| 07 SPATIAL / CASSETTE WOW FLUTTER HISS | FX | 2x | 82 | `91.3 us` | `0.820` |
| 07 SPATIAL / VINYL WARMTH + DUST CRACKLE | FX | 2x | 58 | `63.6 us` | `0.569` |
| 07 SPATIAL / MU-TRON III AUTO-WAH | FX | 2x | 40 | `70.5 us` | `0.789` |
| 07 SPATIAL / 3-BAND OTT PUNCH COMP | FX | 2x | 105 | `112.9 us` | `0.636` |
| 07 SPATIAL / MASTERING BRICKWALL + AIR | FX | 4x | 45 | `136.4 us` | `0.820` |
| 07 SPATIAL / TAPE STOP / GLITCH STUTTER | FX | 2x | 59 | `52.5 us` | `0.674` |

</details>
