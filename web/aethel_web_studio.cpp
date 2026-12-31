// ============================================================================
// Aethel Audio (Berlin) — All-10-Plugins Real-Time C++20 WebAssembly Studio
// Compiles our exact native DAW DSP headers (S01..S03 + P01..P07) directly to
// WebAssembly with ZERO heap allocations in the audio render loop.
// ============================================================================

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define AETHEL_EXPORT extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define AETHEL_EXPORT extern "C"
#endif

#include "plugins/aethel_koerper/aethel_koerper_dsp.hpp"
#include "plugins/aethel_glassfm/aethel_glassfm_dsp.hpp"
#include "plugins/aethel_karplus/aethel_karplus_dsp.hpp"
#include "plugins/aethel_prep/aethel_prep_dsp.hpp"
#include "plugins/aethel_transient/aethel_transient_dsp.hpp"
#include "plugins/aethel_ode_comp/aethel_ode_comp_dsp.hpp"
#include "plugins/aethel_zerfall/aethel_zerfall_dsp.hpp"
#include "plugins/aethel_resonanz/aethel_resonanz_dsp.hpp"
#include "plugins/aethel_liquid_ode/aethel_liquid_ode_dsp.hpp"
#include "plugins/aethel_meter/aethel_meter_dsp.hpp"
#include "plugins/aethel_formel/aethel_formel_dsp.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace {

static constexpr int kMaxBlock = 512;
static constexpr float kTwoPi = 6.28318530717958647692f;

// ============================================================================
// Built-In 128 BPM Berlin Club Drum + Sub Groove Generator
// Designed so P05 PREP, P07 TRANSIENT, P06 ODE COMP, P03 ZERFALL, P02 RESONANZ
// and P01 Liquid ODE can be auditioned on punchy real-world drums + 50 Hz sub!
// ============================================================================
class BerlinDrumLoop {
public:
    void reset(double sr) noexcept {
        m_sr = sr > 1000.0 ? sr : 48000.0;
        m_step = 0;
        m_step_smp = 0;
        m_kick_env = m_kick_phi = m_kick_pitch_env = 0.0f;
        m_snare_env = m_snare_phi = m_hat_env = 0.0f;
        m_sub_env = m_sub_phi = 0.0f;
        m_sub_hz = 73.42f;
        m_sub_lp = m_hat_hp = 0.0f;
        m_rng = 0x13579BDFu;
    }

    inline void process_sample(float &out_l, float &out_r) noexcept {
        const double sr = m_sr;
        const int sp16 = static_cast<int>(sr * 60.0 / (128.0 * 4.0)); // 16th note @ 128 BPM
        if (m_step_smp <= 0) {
            const int s = m_step & 15;
            // 4-on-the-floor kick + Berlin ghost kick on step 14
            if ((s & 3) == 0 || s == 14) {
                m_kick_env = (s == 14) ? 0.65f : 1.0f;
                m_kick_pitch_env = 1.0f;
                m_kick_phi = 0.0f;
            }
            // Snare / warehouse clap on 4 and 12
            if (s == 4 || s == 12) {
                m_snare_env = 0.92f;
                m_snare_phi = 0.0f;
            }
            // Driving 16th hi-hats with open-hat accent on offbeats
            if ((s & 1) == 0 || s == 7 || s == 15) {
                m_hat_env = ((s & 3) == 2) ? 0.85f : 0.36f;
                m_hat_open = ((s & 3) == 2);
            }
            // Rolling Berlin dark sub-bass pattern (D1=36.7Hz, F1=43.65Hz, C1=32.7Hz, A1=55Hz)
            static constexpr float kBassHz[16] = {
                0.0f, 73.42f, 73.42f, 0.0f,
                0.0f, 73.42f, 87.31f, 73.42f,
                0.0f, 65.41f, 65.41f, 0.0f,
                0.0f, 55.00f, 65.41f, 73.42f
            };
            if (kBassHz[s] > 1.0f) {
                m_sub_hz = kBassHz[s];
                m_sub_env = 0.90f;
            }
            m_step = (m_step + 1) & 15;
            m_step_smp = sp16;
        }
        --m_step_smp;

        // Xorshift32 noise
        uint32_t rx = m_rng;
        rx ^= rx << 13; rx ^= rx >> 17; rx ^= rx << 5;
        m_rng = rx;
        const float wn = (static_cast<float>(rx & 0xFFFFu) * (1.0f / 32768.0f)) - 1.0f;

        const float fsr = static_cast<float>(sr);
        // Kick (punchy 909 pitch sweep 175 Hz -> 47 Hz)
        m_kick_pitch_env *= std::exp(-1.0f / (0.018f * fsr));
        m_kick_env       *= std::exp(-1.0f / (0.165f * fsr));
        const float k_hz = 47.0f + 135.0f * m_kick_pitch_env * m_kick_pitch_env;
        m_kick_phi += k_hz / fsr;
        if (m_kick_phi >= 1.0f) m_kick_phi -= 1.0f;
        const float k_click = wn * m_kick_pitch_env * m_kick_pitch_env * 0.25f;
        const float kick = std::tanh((std::sin(kTwoPi * m_kick_phi) + k_click) * 1.45f) * m_kick_env * 0.68f;

        // Snare / Clap (resonant 235 Hz woody mud body + bright 3.8 kHz crisp snap for PREP/TRANSIENT/ODE COMP!)
        m_snare_env *= std::exp(-1.0f / (0.105f * fsr));
        m_snare_phi += 235.0f / fsr;
        if (m_snare_phi >= 1.0f) m_snare_phi -= 1.0f;
        const float snare_body = std::sin(kTwoPi * m_snare_phi) * m_snare_env * 0.34f;
        const float snare_n    = wn * m_snare_env * 0.44f;

        // Hi-hat + 4 kHz ride sizzle (gives P05 PREP Harsh Repair & P07 Sidechain Focus real treble meat!)
        m_hat_env *= std::exp(-1.0f / ((m_hat_open ? 0.095f : 0.028f) * fsr));
        const float c_hh = 1.0f - std::exp(-kTwoPi * 3600.0f / fsr);
        m_hat_hp += c_hh * (wn - m_hat_hp);
        const float hat = (wn - m_hat_hp) * m_hat_env * 0.42f;

        // Rolling warm saw+sub bass (gives mud/sub/harmonic meat for PREP & ODE COMP!)
        m_sub_env *= std::exp(-1.0f / (0.140f * fsr));
        m_sub_phi += m_sub_hz / fsr;
        if (m_sub_phi >= 1.0f) m_sub_phi -= 1.0f;
        const float raw_b = (2.0f * m_sub_phi - 1.0f) * 0.55f + std::sin(kTwoPi * m_sub_phi) * 0.65f;
        const float c_blp = 1.0f - std::exp(-kTwoPi * (220.0f + 780.0f * m_sub_env) / fsr);
        m_sub_lp += c_blp * (raw_b - m_sub_lp);
        const float bass = m_sub_lp * m_sub_env * 0.42f;

        out_l = kick + bass + snare_body + snare_n * 0.92f + hat * 0.80f;
        out_r = kick + bass + snare_body + snare_n * 1.08f + hat * 1.15f;
    }

private:
    double m_sr{48000.0};
    int m_step{0}, m_step_smp{0};
    float m_kick_env{0.0f}, m_kick_phi{0.0f}, m_kick_pitch_env{0.0f};
    float m_snare_env{0.0f}, m_snare_phi{0.0f}, m_hat_env{0.0f};
    bool  m_hat_open{false};
    float m_sub_env{0.0f}, m_sub_phi{0.0f}, m_sub_hz{73.42f}, m_sub_lp{0.0f}, m_hat_hp{0.0f};
    uint32_t m_rng{0x13579BDFu};
};

// ============================================================================
// Master WebAssembly Studio Container (Static BSS — Zero Runtime Heap Allocs!)
// ============================================================================
struct AethelWebStudio {
    double sr{48000.0};
    float out_l[kMaxBlock]{};
    float out_r[kMaxBlock]{};

    int source_id{4};   // 0=KÖRPER, 1=GLASS FM, 2=KARPLUS, 3=BERLIN DRUMS, 4=X01 FORMEL
    int fx_id{0};       // 0=OFF, 1=PREP, 2=TRANSIENT, 3=ODE COMP, 4=ZERFALL, 5=RESONANZ, 6=LIQUID ODE, 7=X01 FORMEL FX
    bool fx_bypass{false};
    bool auto_seq{true};
    double beat_acc{0.0};

    // Built-in musical Berlin D-minor auto-sequencer for synths
    int seq_step{0};
    int seq_smp_rem{0};
    int seq_gate_rem{0};
    int seq_cur_key{-1};

    // Source engines (4 real C++20 synths + Berlin drum loop)
    aethel_koerper::AethelKoerperDsp koerper;
    aethel_koerper::KoerperTelemetry koerper_tel;
    aethel_glassfm::AethelGlassFmDsp glassfm;
    aethel_karplus::AethelKarplusDsp karplus;
    aethel_formel::AethelFormelDsp   formel_synth{false};
    aethel_formel::CompiledFormula   formel_synth_cf{};
    uint32_t                         formel_synth_gen{1};
    BerlinDrumLoop drums;

    // Insert FX engines (7 real C++20 FX plugins)
    aethel_prep::AethelPrepDsp          prep;
    aethel_transient::AethelTransientDsp transient;
    aethel_ode_comp::AethelOdeCompDsp   ode_comp;
    aethel_zerfall::AethelZerfallDsp    zerfall;
    aethel_resonanz::AethelResonanzDsp  resonanz;
    aethel_plugin::AethelLiquidOdeDsp   liquid_ode;
    aethel_formel::AethelFormelDsp      formel_fx{true};
    aethel_formel::CompiledFormula      formel_fx_cf{};
    uint32_t                            formel_fx_gen{1};

    // Master Meter (12th plugin — always active on master bus!)
    aethel_meter::AethelMeterDsp        meter;

    // Per-engine parameter banks initialized from each plugin's own kParamRanges
    float p_koerper[13]{};
    float p_glassfm[7]{};
    float p_karplus[7]{};
    float p_formel_synth[10]{};
    float p_prep[7]{};
    float p_transient[7]{};
    float p_ode_comp[7]{};
    float p_zerfall[7]{};
    float p_resonanz[7]{};
    float p_liquid_ode[7]{};
    float p_formel_fx[10]{};

    float last_gr_db{0.0f};
    float last_lorenz_x{0.0f};
    float last_lorenz_z{0.0f};

    void init_defaults() noexcept {
        for (int i = 0; i < 13; ++i) p_koerper[i]    = static_cast<float>(aethel_koerper::kParamRanges[i].def_v);
        for (int i = 0; i < 7;  ++i) p_glassfm[i]    = static_cast<float>(aethel_glassfm::kParamRanges[i].def_v);
        for (int i = 0; i < 7;  ++i) p_karplus[i]    = static_cast<float>(aethel_karplus::kParamRanges[i].def_v);
        for (int i = 0; i < 7;  ++i) p_prep[i]       = static_cast<float>(aethel_prep::kParamRanges[i].def_v);
        for (int i = 0; i < 7;  ++i) p_transient[i]  = static_cast<float>(aethel_transient::kParamRanges[i].def_v);
        for (int i = 0; i < 7;  ++i) p_ode_comp[i]   = static_cast<float>(aethel_ode_comp::kParamRanges[i].def_v);
        for (int i = 0; i < 7;  ++i) p_zerfall[i]    = static_cast<float>(aethel_zerfall::kParamRanges[i].def_v);
        for (int i = 0; i < 7;  ++i) p_resonanz[i]   = static_cast<float>(aethel_resonanz::kParamRanges[i].def_v);
        for (int i = 0; i < 7;  ++i) p_liquid_ode[i] = static_cast<float>(aethel_plugin::kParamRanges[i].def_v);
        for (int i = 0; i < 10; ++i) p_formel_synth[i] = static_cast<float>(aethel_formel::kSynthParamRanges[i].def_v);
        for (int i = 0; i < 10; ++i) p_formel_fx[i]    = static_cast<float>(aethel_formel::kFxParamRanges[i].def_v);
        p_formel_synth[9] = 1.0f; // 2X POLY + ADAA default for smooth browser CPU headroom (switchable to 4X/8X!)
        p_formel_fx[9]    = 1.0f;
        // Balanced KÖRPER default so BOTH Body Material AND 24dB ODE Drive/Resonance roar immediately!
        p_koerper[aethel_koerper::pid_CORPUS_MIX] = 0.60f;
        p_koerper[aethel_koerper::pid_MATERIAL]   = 0.42f;
        p_ode_comp[0] = -24.0f; // Threshold -24 dB for immediate audible & visible GR + Cross-Head Flux!
    }

    void apply_compiled_formel(bool is_fx, const aethel_formel::CompiledFormula &cf,
                               float aux1 = -999.0f, float aux2 = -999.0f, float out_db = -999.0f) noexcept {
        if (!cf.valid) return;
        float *bank = is_fx ? p_formel_fx : p_formel_synth;
        for (int k = 0; k < 6; ++k) {
            bank[k] = cf.vars[k].active ? static_cast<float>(cf.vars[k].unmap(cf.vars[k].def_v)) : 0.5f;
        }
        if (aux1 > -900.0f) bank[6] = aux1;
        if (aux2 > -900.0f) bank[7] = aux2;
        if (out_db > -900.0f) bank[8] = out_db;
        if (is_fx) {
            formel_fx_cf = cf;
            formel_fx.sync_program(++formel_fx_gen, cf.num_delay_slots);
        } else {
            formel_synth_cf = cf;
            formel_synth.sync_program(++formel_synth_gen, cf.num_delay_slots);
        }
    }

    void init(double sample_rate) noexcept {
        sr = (sample_rate > 1000.0 && std::isfinite(sample_rate)) ? sample_rate : 48000.0;
        init_defaults();
        koerper.set_sample_rate(sr);      koerper.reset();
        glassfm.set_sample_rate(sr);      glassfm.reset();
        karplus.set_sample_rate(sr);      karplus.reset();
        formel_synth.set_sample_rate(sr); formel_synth.reset();
        drums.reset(sr);
        prep.set_sample_rate(sr);         prep.reset();
        transient.set_sample_rate(sr);    transient.reset();
        ode_comp.set_sample_rate(sr);     ode_comp.reset();
        zerfall.set_sample_rate(sr);      zerfall.reset();
        resonanz.set_sample_rate(sr);     resonanz.reset();
        liquid_ode.set_sample_rate(sr);   liquid_ode.reset();
        formel_fx.set_sample_rate(sr);    formel_fx.reset();
        meter.set_sample_rate(sr);        meter.reset();
        {
            auto sf = aethel_formel::build_factory_formulas(false);
            if (!sf.empty()) {
                auto cf = aethel_formel::FormulaCompiler::compile(sf[0].formula);
                apply_compiled_formel(false, cf, sf[0].aux1, sf[0].aux2, sf[0].out_db);
            }
            auto ff = aethel_formel::build_factory_formulas(true);
            if (!ff.empty()) {
                auto cf = aethel_formel::FormulaCompiler::compile(ff[0].formula);
                apply_compiled_formel(true, cf, ff[0].aux1, ff[0].aux2, ff[0].out_db);
            }
        }
        seq_step = 0;
        seq_smp_rem = 0;
        seq_gate_rem = 0;
        seq_cur_key = -1;
        beat_acc = 0.0;
        last_gr_db = 0.0f;
    }

    void all_notes_off() noexcept {
        koerper.all_notes_off();
        glassfm.all_notes_off();
        karplus.all_notes_off();
        formel_synth.all_notes_off();
        seq_cur_key = -1;
        seq_gate_rem = 0;
    }

    void note_on(int key, float vel) noexcept {
        const int k = std::clamp(key, 24, 108);
        const float v = std::clamp(vel, 0.1f, 1.0f);
        if (source_id == 0) {
            koerper.note_on(k, v, -1, aethel_koerper::VoiceAllocMode::Poly8);
        } else if (source_id == 1) {
            glassfm.note_on(k, v, -1, aethel_glassfm::VoiceAllocMode::Poly8);
        } else if (source_id == 2) {
            karplus.note_on(k, v, -1, p_karplus[0], p_karplus[2], p_karplus[5],
                            static_cast<int32_t>(std::lround(p_karplus[6])),
                            aethel_karplus::VoiceAllocMode::Poly8);
        } else if (source_id == 4) {
            formel_synth.note_on(k, v, -1, aethel_formel::VoiceAllocMode::Poly8);
        }
    }

    void note_off(int key) noexcept {
        const int k = std::clamp(key, 24, 108);
        if (source_id == 0) koerper.note_off(k, -1);
        else if (source_id == 1) glassfm.note_off(k, -1);
        else if (source_id == 2) karplus.note_off(k, -1);
        else if (source_id == 4) formel_synth.note_off(k, -1);
    }

    void trigger_chord() noexcept {
        if (source_id == 0) koerper.trigger_test_chord();
        else if (source_id == 1) glassfm.trigger_test_chord();
        else if (source_id == 2) {
            static constexpr int kCh[4] = {50, 57, 62, 65}; // D3, A3, D4, F4
            for (int i = 0; i < 4; ++i) note_on(kCh[i], 0.85f - 0.04f * i);
        } else if (source_id == 4) {
            formel_synth.trigger_test_chord(aethel_formel::VoiceAllocMode::Poly8);
        }
    }

    inline void step_auto_seq() noexcept {
        if (!auto_seq || source_id == 3) return;
        if (seq_gate_rem > 0 && --seq_gate_rem == 0 && seq_cur_key >= 0) {
            note_off(seq_cur_key);
            seq_cur_key = -1;
        }
        if (seq_smp_rem <= 0) {
            // Hypnotic Berlin D-minor melodic/bass pattern (118 BPM 8th-notes)
            static constexpr int kPat[16] = {
                38, 50, 53, 45,  38, 57, 55, 53,
                36, 48, 52, 55,  33, 45, 52, 53
            };
            static constexpr float kVel[16] = {
                0.95f, 0.72f, 0.82f, 0.65f,  0.92f, 0.85f, 0.74f, 0.70f,
                0.90f, 0.70f, 0.80f, 0.76f,  0.92f, 0.68f, 0.78f, 0.84f
            };
            const int s = seq_step & 15;
            if (seq_cur_key >= 0) note_off(seq_cur_key);
            const int oct_shift = (source_id == 0 || source_id == 4) ? 0 : 12; // KÖRPER & FORMEL sit deep Berlin D2-A3!
            seq_cur_key = kPat[s] + oct_shift;
            note_on(seq_cur_key, kVel[s]);
            const int step_len = static_cast<int>(sr * 60.0 / (118.0 * 2.0)); // 8th note @ 118 BPM
            seq_smp_rem  = step_len;
            seq_gate_rem = static_cast<int>(step_len * 0.72f);
            seq_step = (seq_step + 1) & 15;
        }
        --seq_smp_rem;
    }

    void process(int frames) noexcept {
        const int n = std::clamp(frames, 0, kMaxBlock);
        const double bpm = (source_id == 3) ? 128.0 : 118.0;
        formel_synth.set_transport(bpm, beat_acc, true);
        formel_fx.set_transport(bpm, beat_acc, true);
        beat_acc += (static_cast<double>(n) / sr) * (bpm / 60.0);
        float gr_acc = 0.0f;
        for (int i = 0; i < n; ++i) {
            step_auto_seq();

            // 1. Source Generation (calibrated to consistent studio headroom before Insert FX!)
            float sl = 0.0f, sr_ = 0.0f;
            if (source_id == 0) {
                koerper.process_sample(p_koerper,
                    static_cast<int32_t>(std::lround(p_koerper[12])),
                    aethel_koerper::VoiceAllocMode::Poly8, &koerper_tel, sl, sr_);
                sl *= 0.95f; sr_ *= 0.95f;
            } else if (source_id == 1) {
                glassfm.process_sample(p_glassfm[0], p_glassfm[1], p_glassfm[2],
                    p_glassfm[3], p_glassfm[4], p_glassfm[5],
                    static_cast<int32_t>(std::lround(p_glassfm[6])),
                    aethel_glassfm::VoiceAllocMode::Poly8, sl, sr_);
                sl *= 0.58f; sr_ *= 0.58f;
            } else if (source_id == 2) {
                karplus.process_sample(p_karplus[0], p_karplus[1], p_karplus[2],
                    p_karplus[3], p_karplus[4], p_karplus[5],
                    static_cast<int32_t>(std::lround(p_karplus[6])),
                    aethel_karplus::VoiceAllocMode::Poly8, sl, sr_);
                sl *= 1.15f; sr_ *= 1.15f;
            } else if (source_id == 4) {
                float fgr = 0.0f;
                const int osm = std::clamp(static_cast<int>(std::lround(p_formel_synth[9])), 0, 3);
                formel_synth.process_synth_sample(formel_synth_cf, p_formel_synth,
                    p_formel_synth[6], p_formel_synth[7], p_formel_synth[8], osm, sl, sr_, fgr);
                gr_acc = std::max(gr_acc, fgr);
            } else {
                drums.process_sample(sl, sr_);
                sl *= 0.62f; sr_ *= 0.62f;
            }

            // 2. Insert FX Chain (7 Real C++20 FX Plugins!)
            float fl = sl, fr = sr_;
            if (!fx_bypass && fx_id > 0) {
                if (fx_id == 1) {
                    prep.process_sample(sl, sr_,
                        p_prep[0], p_prep[1], p_prep[2], p_prep[3], p_prep[4], p_prep[5],
                        static_cast<int32_t>(std::lround(p_prep[6])), fl, fr);
                    gr_acc = std::max(gr_acc, prep.last_ode_gr_db());
                } else if (fx_id == 2) {
                    transient.process_sample(sl, sr_,
                        p_transient[0], p_transient[1], p_transient[2], p_transient[3], p_transient[4], p_transient[5],
                        static_cast<int32_t>(std::lround(p_transient[6])), fl, fr);
                } else if (fx_id == 3) {
                    ode_comp.process_sample(sl, sr_,
                        p_ode_comp[0], p_ode_comp[1], p_ode_comp[2], p_ode_comp[3], p_ode_comp[4], p_ode_comp[5],
                        static_cast<int32_t>(std::lround(p_ode_comp[6])), fl, fr);
                    gr_acc = std::max(gr_acc, ode_comp.total_gr_db());
                } else if (fx_id == 4) {
                    zerfall.process_sample(sl, sr_,
                        p_zerfall[0], p_zerfall[1], p_zerfall[2], p_zerfall[3], p_zerfall[4], p_zerfall[5],
                        static_cast<int32_t>(std::lround(p_zerfall[6])), fl, fr);
                } else if (fx_id == 5) {
                    resonanz.process_sample(sl, sr_,
                        p_resonanz[0], p_resonanz[1], p_resonanz[2], p_resonanz[3], p_resonanz[4], p_resonanz[5],
                        static_cast<int32_t>(std::lround(p_resonanz[6])), fl, fr);
                } else if (fx_id == 6) {
                    const float trim_lin = std::pow(10.0f, p_liquid_ode[6] / 20.0f);
                    liquid_ode.process_sample(sl, sr_,
                        p_liquid_ode[0], p_liquid_ode[1],
                        static_cast<int32_t>(std::lround(p_liquid_ode[2])),
                        p_liquid_ode[3], p_liquid_ode[4], p_liquid_ode[5], trim_lin, fl, fr);
                } else if (fx_id == 7) {
                    float fgr = 0.0f;
                    const int osm = std::clamp(static_cast<int>(std::lround(p_formel_fx[9])), 0, 3);
                    formel_fx.process_fx_sample(formel_fx_cf, sl, sr_, p_formel_fx,
                        p_formel_fx[6], p_formel_fx[7], p_formel_fx[8], osm, fl, fr, fgr);
                    gr_acc = std::max(gr_acc, fgr);
                }
            }

            // 3. Master P04 Aethel METER (Calibrated BS.1770-4 LUFS + 4x True Peak!)
            // Clean -12 to -14 LUFS browser headroom + smooth C1 soft ceiling (zero hard-clipping / zero OS limiter slam)
            auto soft_ceil = [](float x) noexcept -> float {
                if (!std::isfinite(x)) return 0.0f;
                const float ax = std::fabs(x);
                if (ax <= 0.82f) return x;
                const float s = (x >= 0.0f) ? 1.0f : -1.0f;
                return s * (0.82f + 0.10f * std::tanh((ax - 0.82f) / 0.10f));
            };
            float ml = soft_ceil(fl * 0.88f);
            float mr = soft_ceil(fr * 0.88f);
            meter.process_sample(ml, mr, 0.0f, 0.0f, ml, mr);

            out_l[i] = ml;
            out_r[i] = mr;
        }
        last_gr_db = gr_acc;
        koerper.publish_telemetry(koerper_tel, 0.0f, 0.0f);
        last_lorenz_x = koerper_tel.chaos_x_live.load(std::memory_order_relaxed);
        last_lorenz_z = koerper_tel.chaos_z_live.load(std::memory_order_relaxed);
    }
};

alignas(16) static AethelWebStudio g_studio;
static constexpr int kStrBufCap = 131072;
static char g_str_in[kStrBufCap]{};
static char g_str_out[kStrBufCap]{};

static std::string json_escape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char ch : s) {
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch >= 0x20) out.push_back(static_cast<char>(ch));
                break;
        }
    }
    return out;
}

static void write_formel_json(bool ok, bool imported, const std::string &fmt,
                              const std::string &title, const std::string &summary,
                              const std::string &formula, const std::string &err,
                              const aethel_formel::CompiledFormula &cf,
                              const float *bank) {
    std::string j = "{";
    j += "\"ok\":";       j += (ok ? "true" : "false");
    j += ",\"imported\":"; j += (imported ? "true" : "false");
    j += ",\"format\":\""; j += json_escape(fmt); j += "\"";
    j += ",\"title\":\"";  j += json_escape(title); j += "\"";
    j += ",\"summary\":\""; j += json_escape(summary); j += "\"";
    j += ",\"formula\":\""; j += json_escape(formula); j += "\"";
    j += ",\"error\":\"";  j += json_escape(err); j += "\"";
    j += ",\"aux1\":";     j += std::to_string(bank[6]);
    j += ",\"aux2\":";     j += std::to_string(bank[7]);
    j += ",\"out_db\":";   j += std::to_string(bank[8]);
    j += ",\"os\":";       j += std::to_string(static_cast<int>(std::lround(bank[9])));
    j += ",\"vars\":[";
    bool first = true;
    for (int k = 0; k < 6; ++k) {
        if (!cf.vars[k].active) continue;
        if (!first) j += ",";
        first = false;
        char buf[256]{};
        std::snprintf(buf, sizeof(buf),
            "{\"i\":%d,\"name\":\"%s\",\"min\":%.6g,\"max\":%.6g,\"def\":%.6g,\"norm\":%.6g,\"log\":%s}",
            k, json_escape(cf.vars[k].name).c_str(),
            cf.vars[k].min_v, cf.vars[k].max_v, cf.vars[k].def_v,
            static_cast<double>(bank[k]),
            cf.vars[k].is_log ? "true" : "false");
        j += buf;
    }
    j += "]}";
    const size_t n = std::min(j.size(), static_cast<size_t>(kStrBufCap - 1));
    std::memcpy(g_str_out, j.data(), n);
    g_str_out[n] = '\0';
}

} // namespace

// ============================================================================
// Exported C ABI for Web Audio AudioWorklet & Fallback ScriptProcessor
// ============================================================================

AETHEL_EXPORT void studio_init(double sr) { g_studio.init(sr); }
AETHEL_EXPORT float *studio_get_left_buf() { return g_studio.out_l; }
AETHEL_EXPORT float *studio_get_right_buf() { return g_studio.out_r; }
AETHEL_EXPORT char *studio_get_str_in_buf() { return g_str_in; }
AETHEL_EXPORT int   studio_get_str_in_cap() { return kStrBufCap - 1; }
AETHEL_EXPORT const char *studio_get_str_out_buf() { return g_str_out; }

AETHEL_EXPORT int studio_formel_compile(int is_fx_i, int len) {
    const bool is_fx = (is_fx_i != 0);
    const int clen = std::clamp(len, 0, kStrBufCap - 1);
    std::string raw(g_str_in, static_cast<size_t>(clen));
    bool imported = false;
    std::string fmt = "FORMEL";
    std::string title = is_fx ? "CUSTOM FX" : "CUSTOM SYNTH";
    std::string summary = "COMPILED LOCK-FREE";
    std::string code = raw;

    const auto imp = aethel_formel::AethelPatchImporter::detect_and_transpile(raw, is_fx);
    if (imp.format != aethel_formel::PatchFormat::NativeFormel) {
        imported = true;
        fmt = imp.format_label;
        title = imp.title;
        summary = imp.summary;
        if (!imp.ok) {
            const float *bank = is_fx ? g_studio.p_formel_fx : g_studio.p_formel_synth;
            write_formel_json(false, true, fmt, title, imp.error_msg, code, imp.error_msg,
                              is_fx ? g_studio.formel_fx_cf : g_studio.formel_synth_cf, bank);
            return 0;
        }
        code = imp.formel_code;
    }

    auto cf = aethel_formel::FormulaCompiler::compile(code);
    if (!cf.valid) {
        const float *bank = is_fx ? g_studio.p_formel_fx : g_studio.p_formel_synth;
        write_formel_json(false, imported, fmt, title, cf.error_msg, code, cf.error_msg,
                          is_fx ? g_studio.formel_fx_cf : g_studio.formel_synth_cf, bank);
        return 0;
    }
    g_studio.apply_compiled_formel(is_fx, cf);
    const float *bank = is_fx ? g_studio.p_formel_fx : g_studio.p_formel_synth;
    write_formel_json(true, imported, fmt, title, summary, code, "", cf, bank);
    return 1;
}

AETHEL_EXPORT int studio_formel_list_factory(int is_fx_i) {
    const bool is_fx = (is_fx_i != 0);
    auto list = aethel_formel::build_factory_formulas(is_fx);
    std::string j = "[";
    for (size_t i = 0; i < list.size(); ++i) {
        if (i > 0) j += ",";
        const auto &e = list[i];
        std::string cat = "00 CORE", title = e.name;
        const size_t sl = e.name.find(" / ");
        if (sl != std::string::npos) {
            cat = e.name.substr(0, sl);
            title = e.name.substr(sl + 3);
        }
        j += "{\"i\":"; j += std::to_string(i);
        j += ",\"cat\":\""; j += json_escape(cat); j += "\"";
        j += ",\"name\":\""; j += json_escape(title); j += "\"";
        j += ",\"full\":\""; j += json_escape(e.name); j += "\"";
        j += ",\"notes\":\""; j += json_escape(e.notes); j += "\"}";
    }
    j += "]";
    const size_t n = std::min(j.size(), static_cast<size_t>(kStrBufCap - 1));
    std::memcpy(g_str_out, j.data(), n);
    g_str_out[n] = '\0';
    return static_cast<int>(list.size());
}

AETHEL_EXPORT int studio_formel_load_factory(int is_fx_i, int idx) {
    const bool is_fx = (is_fx_i != 0);
    auto list = aethel_formel::build_factory_formulas(is_fx);
    if (list.empty()) return 0;
    const size_t i = static_cast<size_t>(std::clamp(idx, 0, static_cast<int>(list.size()) - 1));
    const auto &e = list[i];
    auto cf = aethel_formel::FormulaCompiler::compile(e.formula);
    if (!cf.valid) return 0;
    g_studio.apply_compiled_formel(is_fx, cf, e.aux1, e.aux2, e.out_db);
    const float *bank = is_fx ? g_studio.p_formel_fx : g_studio.p_formel_synth;
    write_formel_json(true, false, "FACTORY", e.name, e.notes, e.formula, "", cf, bank);
    return 1;
}

AETHEL_EXPORT void studio_set_source(int src_id) {
    const int s = std::clamp(src_id, 0, 4);
    if (s != g_studio.source_id) {
        g_studio.all_notes_off();
        g_studio.source_id = s;
        g_studio.seq_smp_rem = 0;
    }
}

AETHEL_EXPORT void studio_set_fx(int fx_id) {
    const int f = std::clamp(fx_id, 0, 7);
    if (f != g_studio.fx_id) {
        g_studio.fx_id = f;
        g_studio.prep.reset();
        g_studio.transient.reset();
        g_studio.ode_comp.reset();
        g_studio.zerfall.reset();
        g_studio.resonanz.reset();
        g_studio.liquid_ode.reset();
        g_studio.formel_fx.reset();
    }
}

AETHEL_EXPORT void studio_set_fx_bypass(int byp) { g_studio.fx_bypass = (byp != 0); }

AETHEL_EXPORT void studio_set_auto_seq(int on) {
    const bool en = (on != 0);
    if (!en && g_studio.auto_seq && g_studio.seq_cur_key >= 0) {
        g_studio.note_off(g_studio.seq_cur_key);
        g_studio.seq_cur_key = -1;
    }
    g_studio.auto_seq = en;
    if (en) g_studio.seq_smp_rem = 0;
}

AETHEL_EXPORT void studio_set_src_param(int idx, float val) {
    if (!std::isfinite(val)) return;
    if (g_studio.source_id == 0 && idx >= 0 && idx < 13) g_studio.p_koerper[idx] = val;
    else if (g_studio.source_id == 1 && idx >= 0 && idx < 7) g_studio.p_glassfm[idx] = val;
    else if (g_studio.source_id == 2 && idx >= 0 && idx < 7) g_studio.p_karplus[idx] = val;
    else if (g_studio.source_id == 4 && idx >= 0 && idx < 10) g_studio.p_formel_synth[idx] = val;
}

AETHEL_EXPORT void studio_set_fx_param(int idx, float val) {
    if (!std::isfinite(val) || idx < 0 || idx >= 10) return;
    if (g_studio.fx_id == 7) { g_studio.p_formel_fx[idx] = val; return; }
    if (idx >= 7) return;
    switch (g_studio.fx_id) {
        case 1: g_studio.p_prep[idx]       = val; break;
        case 2: g_studio.p_transient[idx]  = val; break;
        case 3: g_studio.p_ode_comp[idx]   = val; break;
        case 4: g_studio.p_zerfall[idx]    = val; break;
        case 5: g_studio.p_resonanz[idx]   = val; break;
        case 6: g_studio.p_liquid_ode[idx] = val; break;
        default: break;
    }
}

AETHEL_EXPORT void studio_note_on(int key, float vel) { g_studio.note_on(key, vel); }
AETHEL_EXPORT void studio_note_off(int key) { g_studio.note_off(key); }
AETHEL_EXPORT void studio_trigger_chord() { g_studio.trigger_chord(); }
AETHEL_EXPORT void studio_panic() { g_studio.all_notes_off(); }
AETHEL_EXPORT void studio_process(int frames) { g_studio.process(frames); }

AETHEL_EXPORT float studio_get_lufs()         { return g_studio.meter.short_term_lufs(); }
AETHEL_EXPORT float studio_get_true_peak_db() { return g_studio.meter.max_true_peak_db(); }
AETHEL_EXPORT float studio_get_gr_db()        { return g_studio.last_gr_db; }
AETHEL_EXPORT float studio_get_lorenz_x()     { return g_studio.last_lorenz_x; }
AETHEL_EXPORT float studio_get_lorenz_z()     { return g_studio.last_lorenz_z; }
AETHEL_EXPORT void  studio_reset_meter()      { g_studio.meter.reset_integrated_and_peaks(); }
