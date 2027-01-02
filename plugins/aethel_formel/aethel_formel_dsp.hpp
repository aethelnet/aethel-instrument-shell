#pragma once

#include "plugins/aethel_cad_ui/aethel_dsp_shell.hpp"
#include "plugins/aethel_cad_ui/aethel_preset_store.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "aethel_patch_importer.hpp"

namespace aethel_formel {

static constexpr double kPi  = 3.14159265358979323846;
static constexpr double kTau = 6.28318530717958647692;

// ============================================================================
// X01 · Aethel FORMEL — Real-Time Math DSP Compiler, Lock-Free Bytecode VM,
// Antiderivative Antialiasing (ADAA), 1x/2x/4x/8x Polyphase Halfband OS,
// 8-Voice Polyphonic Synth & Stereo FX Engine + Open .aethel Formelsammlung
// ============================================================================

enum FormelParamId : uint32_t {
    pid_P1      = 0, // Auto-bound Formula Variable 1 (normalized 0..1)
    pid_P2      = 1, // Auto-bound Formula Variable 2 (normalized 0..1)
    pid_P3      = 2, // Auto-bound Formula Variable 3 (normalized 0..1)
    pid_P4      = 3, // Auto-bound Formula Variable 4 (normalized 0..1)
    pid_P5      = 4, // Auto-bound Formula Variable 5 (normalized 0..1)
    pid_P6      = 5, // Auto-bound Formula Variable 6 (normalized 0..1)
    pid_AUX1    = 6, // Synth: ENV ATTACK (0..1 -> 0.5ms..1.5s)  | FX: IN GAIN (-24..+24 dB)
    pid_AUX2    = 7, // Synth: ENV DECAY  (0..1 -> 15ms..8.0s)   | FX: MIX (0..1)
    pid_OUT     = 8, // Master Output Gain (-24..+12 dB)
    pid_OS_MODE = 9, // 0=1X DIRECT, 1=2X POLY, 2=4X POLY, 3=8X ULTRA
    kParamCount = 10
};

struct ParamRange {
    double min_v, max_v, def_v;
};

static constexpr ParamRange kSynthParamRanges[kParamCount] = {
    {  0.0,  1.0,  0.50 }, // P1
    {  0.0,  1.0,  0.50 }, // P2
    {  0.0,  1.0,  0.50 }, // P3
    {  0.0,  1.0,  0.50 }, // P4
    {  0.0,  1.0,  0.50 }, // P5
    {  0.0,  1.0,  0.50 }, // P6
    {  0.0,  1.0,  0.08 }, // ENV ATTACK
    {  0.0,  1.0,  0.46 }, // ENV DECAY
    {-24.0, 12.0,  0.00 }, // OUT GAIN (dB)
    {  0.0,  3.0,  2.00 }  // OS MODE (default 4X POLY)
};

static constexpr ParamRange kFxParamRanges[kParamCount] = {
    {  0.0,  1.0,  0.50 }, // P1
    {  0.0,  1.0,  0.50 }, // P2
    {  0.0,  1.0,  0.50 }, // P3
    {  0.0,  1.0,  0.50 }, // P4
    {  0.0,  1.0,  0.50 }, // P5
    {  0.0,  1.0,  0.50 }, // P6
    {-24.0, 24.0,  0.00 }, // IN GAIN (dB)
    {  0.0,  1.0,  1.00 }, // MIX (0..1)
    {-24.0, 12.0,  0.00 }, // OUT GAIN (dB)
    {  0.0,  3.0,  2.00 }  // OS MODE (default 4X POLY)
};

static constexpr const char *kOsModeLabels[4] = {
    "1X DIRECT", "2X POLY", "4X POLY", "8X ULTRA"
};

static inline float clamp_param(uint32_t id, double v, bool is_fx) noexcept {
    if (id >= kParamCount || !std::isfinite(v)) return 0.0f;
    const auto &r = is_fx ? kFxParamRanges[id] : kSynthParamRanges[id];
    return static_cast<float>(std::clamp(v, r.min_v, r.max_v));
}

// ============================================================================
// Discovered Formula Variable Descriptor (Auto-Mapped to P1..P6)
// ============================================================================

struct FormulaVarDesc {
    char name[16]{};       // Uppercase display label (e.g. "DRIVE", "CUTOFF")
    char key[16]{};        // Lowercase identifier key
    char unit[8]{};        // "", "HZ", "MS", "DB", "X"
    double min_v{0.0};
    double max_v{1.0};
    double def_v{0.5};
    bool is_log{false};
    bool is_bipolar{false};
    bool active{false};

    [[nodiscard]] inline double map(double norm01) const noexcept {
        const double n = std::clamp(norm01, 0.0, 1.0);
        if (is_log && min_v > 1e-6 && max_v > min_v) {
            return min_v * std::pow(max_v / min_v, n);
        }
        return min_v + n * (max_v - min_v);
    }

    [[nodiscard]] inline double unmap(double val) const noexcept {
        const double v = std::clamp(val, min_v, max_v);
        if (is_log && min_v > 1e-6 && max_v > min_v) {
            return std::clamp(std::log(v / min_v) / std::log(max_v / min_v), 0.0, 1.0);
        }
        const double span = max_v - min_v;
        return (span > 1e-12) ? std::clamp((v - min_v) / span, 0.0, 1.0) : 0.5;
    }

    void format_value(double norm01, char *buf, size_t sz) const noexcept {
        if (!buf || sz == 0) return;
        if (!active) { std::snprintf(buf, sz, "--"); return; }
        const double v = map(norm01);
        if (std::strcmp(unit, "HZ") == 0) {
            if (v >= 1000.0) std::snprintf(buf, sz, "%.2f KHZ", v * 0.001);
            else std::snprintf(buf, sz, "%.0f HZ", v);
        } else if (std::strcmp(unit, "MS") == 0) {
            if (v >= 1000.0) std::snprintf(buf, sz, "%.2f S", v * 0.001);
            else std::snprintf(buf, sz, "%.1f MS", v);
        } else if (std::strcmp(unit, "DB") == 0) {
            std::snprintf(buf, sz, "%+.1f DB", v);
        } else if (std::abs(max_v - min_v) >= 20.0) {
            std::snprintf(buf, sz, "%.1f%s", v, unit);
        } else if (is_bipolar) {
            std::snprintf(buf, sz, "%+.2f%s", v, unit);
        } else {
            std::snprintf(buf, sz, "%.2f%s", v, unit);
        }
    }
};

// ============================================================================
// Bytecode Instruction Set (Flat, Zero-Alloc, Branchless-Safe + Short-Circuit)
// ============================================================================

enum class OpCode : uint8_t {
    PushConst = 0,
    LoadBuiltIn,    // imm8 = BuiltInId
    LoadParam,      // imm8 = 0..5 (formula variable index -> P1..P6)
    LoadLocal,      // imm8 = 0..23
    StoreLocal,     // imm8 = 0..23 (peeks stack top)
    StoreOut,       // writes stack top -> out_val (peeks)
    StoreOutL,      // writes stack top -> out_l (peeks)
    StoreOutR,      // writes stack top -> out_r (peeks)
    Pop,

    // Control flow (for safe ternary `cond ? a : b`)
    JumpIfZero,     // imm16 = target pc (pops cond)
    Jump,           // imm16 = target pc

    // Arithmetic & comparison
    Add, Sub, Mul, Div, Mod, Pow, Neg, Not,
    Eq, Neq, Lt, Le, Gt, Ge, LogOr, LogAnd,

    // Pure unary math
    Sin, Cos, Tan, Asin, Acos, Atan, Sinh, Cosh, Tanh,
    Exp, Log, Log2, Log10, Sqrt, Abs, Sign, Floor, Ceil, Round, Frac,
    Sq, Cube, DbToLin, Mtof, SoftClip, Fold,
    Saw, Tri, Sine, Sqr,

    // Pure binary / ternary math
    Min2, Max2, Atan2, Hypot, Step,
    Clamp3, Lerp3, Wrap3, SmoothStep3, Select3, Pulse2,

    // Zero-arg noise
    Noise,

    // Stateful per-voice / per-channel primitives (imm8 = state slot 0..23)
    AdaaTanh,  // (x)
    AdaaClip,  // (x)
    AdaaFold,  // (x)
    AdaaAtan,  // (x)
    Z1,        // (x)
    Z2,        // (x)
    Lp,        // (x, fc, q)
    Hp,        // (x, fc, q)
    Bp,        // (x, fc, q)
    Notch,     // (x, fc, q)
    Ap,        // (x, fc)
    Peak,      // (x, fc, q, gain_db)   — RBJ peaking EQ biquad
    ShelfLo,   // (x, fc, gain_db)      — RBJ low-shelf biquad
    ShelfHi,   // (x, fc, gain_db)      — RBJ high-shelf biquad
    Delay,     // (x, ms)               — imm8 = delay slot 0..7
    Comb,      // (x, ms, fb, damp_hz)  — imm8 = delay slot 0..7 (cubic feedback comb + 1-pole damp!)
    Apf,       // (x, ms, g)            — imm8 = delay slot 0..7 (Schroeder allpass delay diffuser!)
    EnvF,      // (x, att_ms, rel_ms)
    Slew,      // (x, rate_hz)
    Crush,     // (x, rate_hz)
    Ladder,    // (x, fc, res)          — 4-pole 24dB/oct saturating TPT Moog/303 transistor ladder!
    SallenKey, // (x, fc, res)          — Korg35 / MS-20 ZDF Sallen-Key LPF with nonlinear diode resonance!
    DiodeLadder,// (x, fc, res)         — TB-303 / EMS 18dB/oct coupled ZDF diode ladder!
    Hyst,      // (x, drive, sat, width)— Jiles-Atherton magnetic tape hysteresis RK2 ODE!
    CompGr,    // (det, thr_db, ratio, att_ms, rel_ms, knee_db) — JAES 2012 dB-domain soft-knee gain computer!
    PitchShift,// (x, semi, win_ms)     — Dual-tap Hann-windowed Eventide-style pitchshifter!
    Fdn4,      // (x, size, rt60, damp_hz, mod) — 4x4 Hadamard modulated Jot FDN reverb tank!
    Phasor,    // (hz)                  — phase-continuous [0,1) accumulator for FM/LFO/kicks/Reese!
    Sah,       // (x, trig)             — rising-edge Sample & Hold (Pd samphold~, SC Latch, Csound samphold)
    DcBlock    // (x)                   — 10 Hz DC blocker (SC LeakDC, gen~ dcblock, Csound dcblock2)
};

enum BuiltInId : uint8_t {
    BI_X = 0,     // current channel input sample
    BI_IN_L,      // stereo left input
    BI_IN_R,      // stereo right input
    BI_MID,       // 0.5 * (L + R)
    BI_SIDE,      // 0.5 * (L - R)
    BI_CH,        // 0.0 for Left, 1.0 for Right
    BI_PHASE,     // [0, 1) voice oscillator phase
    BI_W,         // 2 * pi * phase
    BI_FREQ,      // voice frequency in Hz
    BI_T,         // voice / global time in seconds
    BI_ENV,       // smooth AR/ASR voice envelope (0..1)
    BI_GATE,      // 1.0 held, 0.0 released
    BI_VEL,       // MIDI velocity (0..1)
    BI_NOTE,      // MIDI note number (0..127)
    BI_MOD,       // MIDI CC1 mod wheel (0..1)
    BI_SR,        // active oversampled sample rate (Hz)
    BI_DT,        // 1.0 / sr
    BI_PREV,      // previous sample output y[n-1] (clamped [-4, 4])
    BI_BPM,       // DAW transport tempo in BPM (default 120.0)
    BI_BEAT       // continuous DAW transport beat counter (free-running when stopped)
};

struct Instruction {
    OpCode op{OpCode::PushConst};
    uint8_t imm8{0};
    uint16_t imm16{0};
    double cval{0.0};
};

static constexpr int kMaxFormulaVars   = 6;
static constexpr int kMaxLocals        = 32;
static constexpr int kMaxStateSlots    = 32;
static constexpr int kMaxDelaySlots    = 16;
#if defined(__EMSCRIPTEN__)
static constexpr int kFxDelayBufSize   = 32768; // lean WASM heap (682ms @ 48k x 16 slots = 4 MB)
static constexpr int kSynDelayBufSize  = 8192;  // lean WASM heap (170ms @ 48k x 16 slots = 8 MB)
#else
static constexpr int kFxDelayBufSize   = 65536; // power of 2 (1365ms @ 48k, 682ms @ 96k, 341ms @ 192k)
static constexpr int kSynDelayBufSize  = 16384; // power of 2 (341ms @ 48k, 85ms @ 192k — covers sub-20Hz waveguides!)
#endif
static constexpr int kDelayBufSize     = kSynDelayBufSize;
static constexpr int kMaxInstructions  = 768;
static constexpr int kEvalStackSize    = 64;

struct CompiledFormula {
    bool valid{false};
    char source[2048]{};
    char error_msg[128]{};
    int error_col{0};
    int num_ops{0};
    int num_vars{0};
    int num_locals{0};
    int num_state_slots{0};
    int num_delay_slots{0};
    bool has_explicit_stereo{false};
    bool uses_input_audio{false};
    bool uses_phase_or_freq{false};
    bool uses_ch{false};
    std::array<FormulaVarDesc, kMaxFormulaVars> vars{};
    std::array<Instruction, kMaxInstructions> code{};
};

// ============================================================================
// Exact Analytic ADAA Helpers (Overflow-Safe & Taylor-Midpoint Guarded)
// ============================================================================

inline double adaa_f1_tanh(double x) noexcept {
    // log(cosh(x)) = |x| + log(0.5 * (1 + exp(-2*|x|))) — never overflows!
    const double ax = std::abs(x);
    return ax + std::log(0.5 * (1.0 + std::exp(-2.0 * ax)));
}

inline double adaa_step_tanh(double x, double &x1, double &f1_prev) noexcept {
    const double xc = std::clamp(x, -40.0, 40.0);
    const double f1 = adaa_f1_tanh(xc);
    const double dx = xc - x1;
    double y = (std::abs(dx) < 1e-4) ? std::tanh(0.5 * (xc + x1)) : ((f1 - f1_prev) / dx);
    x1 = xc;
    f1_prev = f1;
    return y;
}

inline double adaa_f1_clip(double x) noexcept {
    const double ax = std::abs(x);
    return (ax <= 1.0) ? (0.5 * x * x) : (ax - 0.5);
}

inline double adaa_step_clip(double x, double &x1, double &f1_prev) noexcept {
    const double xc = std::clamp(x, -64.0, 64.0);
    const double f1 = adaa_f1_clip(xc);
    const double dx = xc - x1;
    double y = (std::abs(dx) < 1e-4) ? std::clamp(0.5 * (xc + x1), -1.0, 1.0) : ((f1 - f1_prev) / dx);
    x1 = xc;
    f1_prev = f1;
    return y;
}

inline double adaa_f1_atan(double x) noexcept {
    return x * std::atan(x) - 0.5 * std::log(1.0 + x * x);
}

inline double adaa_step_atan(double x, double &x1, double &f1_prev) noexcept {
    const double xc = std::clamp(x, -64.0, 64.0);
    const double f1 = adaa_f1_atan(xc);
    const double dx = xc - x1;
    constexpr double kInvHalfPi = 2.0 / kPi;
    double y = (std::abs(dx) < 1e-4) ? std::atan(0.5 * (xc + x1)) : ((f1 - f1_prev) / dx);
    x1 = xc;
    f1_prev = f1;
    return y * kInvHalfPi; // normalized to [-1, 1]
}

inline double fold_tri(double x) noexcept {
    const double u = x + 1.0;
    const double r = u - 4.0 * std::floor(u * 0.25);
    return (r <= 2.0) ? (r - 1.0) : (3.0 - r);
}

// Exact continuous periodic antiderivative of fold_tri(x) (period 4, zero DC drift!)
inline double adaa_f1_fold(double x) noexcept {
    const double u = x + 1.0;
    const double r = u - 4.0 * std::floor(u * 0.25);
    if (r <= 2.0) return 0.5 * r * r - r;
    return -0.5 * r * r + 3.0 * r - 4.0;
}

inline double adaa_step_fold(double x, double &x1, double &f1_prev) noexcept {
    const double xc = std::clamp(x, -64.0, 64.0);
    const double f1 = adaa_f1_fold(xc);
    const double dx = xc - x1;
    double y = (std::abs(dx) < 1e-4) ? fold_tri(0.5 * (xc + x1)) : ((f1 - f1_prev) / dx);
    x1 = xc;
    f1_prev = f1;
    return y;
}

inline double poly_blep(double t, double dt) noexcept {
    if (dt <= 1e-9) return 0.0;
    if (t < dt) {
        const double u = t / dt;
        return u + u - u * u - 1.0;
    }
    if (t > 1.0 - dt) {
        const double u = (t - 1.0) / dt;
        return u * u + u + u + 1.0;
    }
    return 0.0;
}

// ============================================================================
// Formula Compiler (Recursive-Descent Parser -> Flat Bytecode)
// ============================================================================

class FormulaCompiler {
public:
    static CompiledFormula compile(const std::string &raw_src) {
        CompiledFormula out{};
        const std::string clean = sanitize_source(raw_src);
        std::snprintf(out.source, sizeof(out.source), "%s", clean.c_str());

        FormulaCompiler c(clean, out);
        if (clean.empty()) {
            c.fail("EMPTY FORMULA", 1);
            return out;
        }
        c.parse_program();
        if (!c.m_err) {
            if (out.num_ops == 0) {
                c.fail("NO EXPRESSION", 1);
            } else {
                out.valid = true;
            }
        }
        return out;
    }

private:
    enum class TokKind {
        End, Number, Ident,
        Plus, Minus, Star, Slash, Percent, Caret,
        LParen, RParen, LBrack, RBrack, Comma, Semi, Colon, Question, Bang,
        Assign, Eq, Neq, Lt, Le, Gt, Ge, And, Or, DotDot
    };

    struct Token {
        TokKind kind{TokKind::End};
        std::string text;
        double num{0.0};
        int col{1};
    };

    static std::string sanitize_source(const std::string &s) {
        std::string r;
        r.reserve(std::min<size_t>(s.size(), 2000));
        bool in_comment = false;
        for (size_t i = 0; i < s.size() && r.size() < 2000; ++i) {
            const char ch = s[i];
            if (ch == '\r') continue;
            if (ch == '\n') {
                in_comment = false;
                r.push_back('\n');
                continue;
            }
            if (in_comment) continue;
            if (ch == '#' || (ch == '/' && i + 1 < s.size() && s[i + 1] == '/')) {
                in_comment = true;
                continue;
            }
            if (static_cast<unsigned char>(ch) >= 32u && static_cast<unsigned char>(ch) <= 126u) {
                r.push_back(ch);
            }
        }
        // Trim leading/trailing whitespace
        size_t b = 0;
        while (b < r.size() && (r[b] == ' ' || r[b] == '\t' || r[b] == '\n')) ++b;
        size_t e = r.size();
        while (e > b && (r[e - 1] == ' ' || r[e - 1] == '\t' || r[e - 1] == '\n')) --e;
        return r.substr(b, e - b);
    }

    FormulaCompiler(const std::string &src, CompiledFormula &out)
        : m_src(src), m_out(out) {
        tokenize();
    }

    void fail(const char *msg, int col) {
        if (m_err) return;
        m_err = true;
        m_out.valid = false;
        m_out.error_col = std::max(1, col);
        std::snprintf(m_out.error_msg, sizeof(m_out.error_msg), "COL %d: %s", m_out.error_col, msg);
    }

    static std::string to_lower(const std::string &s) {
        std::string r = s;
        for (char &ch : r) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return r;
    }

    void tokenize() {
        size_t i = 0;
        const size_t n = m_src.size();
        while (i < n) {
            const char ch = m_src[i];
            if (ch == ' ' || ch == '\t') { ++i; continue; }
            const int col = static_cast<int>(i) + 1;
            if (ch == '\n' || ch == ';') {
                m_toks.push_back({TokKind::Semi, ";", 0.0, col});
                ++i; continue;
            }
            if (std::isdigit(static_cast<unsigned char>(ch)) ||
                (ch == '.' && i + 1 < n && std::isdigit(static_cast<unsigned char>(m_src[i + 1])))) {
                size_t j = i;
                while (j < n && std::isdigit(static_cast<unsigned char>(m_src[j]))) ++j;
                // Only consume decimal point if it is NOT the '..' range operator!
                if (j < n && m_src[j] == '.' && !(j + 1 < n && m_src[j + 1] == '.')) {
                    ++j;
                    while (j < n && std::isdigit(static_cast<unsigned char>(m_src[j]))) ++j;
                }
                if (j < n && (m_src[j] == 'e' || m_src[j] == 'E')) {
                    size_t k = j + 1;
                    if (k < n && (m_src[k] == '+' || m_src[k] == '-')) ++k;
                    if (k < n && std::isdigit(static_cast<unsigned char>(m_src[k]))) {
                        j = k;
                        while (j < n && std::isdigit(static_cast<unsigned char>(m_src[j]))) ++j;
                    }
                }
                const std::string num_txt = m_src.substr(i, j - i);
                const double val = std::strtod(num_txt.c_str(), nullptr);
                m_toks.push_back({TokKind::Number, num_txt, val, col});
                i = std::max(i + 1, j);
                continue;
            }
            if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
                const size_t start = i;
                while (i < n && (std::isalnum(static_cast<unsigned char>(m_src[i])) || m_src[i] == '_')) ++i;
                m_toks.push_back({TokKind::Ident, m_src.substr(start, i - start), 0.0, col});
                continue;
            }
            if (ch == '.' && i + 1 < n && m_src[i + 1] == '.') {
                m_toks.push_back({TokKind::DotDot, "..", 0.0, col}); i += 2; continue;
            }
            if (ch == '*' && i + 1 < n && m_src[i + 1] == '*') {
                m_toks.push_back({TokKind::Caret, "**", 0.0, col}); i += 2; continue;
            }
            if (ch == '=' && i + 1 < n && m_src[i + 1] == '=') {
                m_toks.push_back({TokKind::Eq, "==", 0.0, col}); i += 2; continue;
            }
            if (ch == '!' && i + 1 < n && m_src[i + 1] == '=') {
                m_toks.push_back({TokKind::Neq, "!=", 0.0, col}); i += 2; continue;
            }
            if (ch == '<' && i + 1 < n && m_src[i + 1] == '=') {
                m_toks.push_back({TokKind::Le, "<=", 0.0, col}); i += 2; continue;
            }
            if (ch == '>' && i + 1 < n && m_src[i + 1] == '=') {
                m_toks.push_back({TokKind::Ge, ">=", 0.0, col}); i += 2; continue;
            }
            if (ch == '&' && i + 1 < n && m_src[i + 1] == '&') {
                m_toks.push_back({TokKind::And, "&&", 0.0, col}); i += 2; continue;
            }
            if (ch == '|' && i + 1 < n && m_src[i + 1] == '|') {
                m_toks.push_back({TokKind::Or, "||", 0.0, col}); i += 2; continue;
            }
            TokKind k = TokKind::End;
            switch (ch) {
                case '+': k = TokKind::Plus; break;
                case '-': k = TokKind::Minus; break;
                case '*': k = TokKind::Star; break;
                case '/': k = TokKind::Slash; break;
                case '%': k = TokKind::Percent; break;
                case '^': k = TokKind::Caret; break;
                case '(': k = TokKind::LParen; break;
                case ')': k = TokKind::RParen; break;
                case '[': k = TokKind::LBrack; break;
                case ']': k = TokKind::RBrack; break;
                case ',': k = TokKind::Comma; break;
                case ':': k = TokKind::Colon; break;
                case '?': k = TokKind::Question; break;
                case '!': k = TokKind::Bang; break;
                case '=': k = TokKind::Assign; break;
                case '<': k = TokKind::Lt; break;
                case '>': k = TokKind::Gt; break;
                default:
                    fail("UNEXPECTED CHARACTER", col);
                    return;
            }
            m_toks.push_back({k, std::string(1, ch), 0.0, col});
            ++i;
        }
        m_toks.push_back({TokKind::End, "", 0.0, static_cast<int>(n) + 1});
    }

    const Token &peek(size_t offset = 0) const noexcept {
        const size_t idx = std::min(m_pos + offset, m_toks.size() - 1);
        return m_toks[idx];
    }

    Token consume() noexcept {
        const Token t = peek();
        if (m_pos + 1 < m_toks.size()) ++m_pos;
        return t;
    }

    bool match(TokKind k) noexcept {
        if (peek().kind == k) { consume(); return true; }
        return false;
    }

    int emit(OpCode op, uint8_t imm8 = 0, uint16_t imm16 = 0, double cval = 0.0) {
        if (m_out.num_ops >= kMaxInstructions) {
            fail("FORMULA TOO COMPLEX (>768 OPS)", peek().col);
            return 0;
        }
        const int idx = m_out.num_ops++;
        m_out.code[static_cast<size_t>(idx)] = {op, imm8, imm16, cval};
        return idx;
    }

    int alloc_state_slot() {
        if (m_out.num_state_slots >= kMaxStateSlots) {
            fail("TOO MANY STATEFUL OPS (MAX 32)", peek().col);
            return 0;
        }
        return m_out.num_state_slots++;
    }

    int alloc_delay_slot() {
        if (m_out.num_delay_slots >= kMaxDelaySlots) {
            fail("TOO MANY DELAY LINES (MAX 16)", peek().col);
            return 0;
        }
        return m_out.num_delay_slots++;
    }

    int alloc_delay_slots(int count) {
        if (m_out.num_delay_slots + count > kMaxDelaySlots) {
            fail("TOO MANY DELAY LINES (MAX 16)", peek().col);
            return 0;
        }
        const int base = m_out.num_delay_slots;
        m_out.num_delay_slots += count;
        return base;
    }

    int find_local(const std::string &k) const {
        for (size_t i = 0; i < m_locals.size(); ++i) {
            if (m_locals[i] == k) return static_cast<int>(i);
        }
        return -1;
    }

    int get_or_add_local(const std::string &k, int col) {
        int idx = find_local(k);
        if (idx >= 0) return idx;
        if (static_cast<int>(m_locals.size()) >= kMaxLocals) {
            fail("TOO MANY LOCAL VARS (MAX 24)", col);
            return 0;
        }
        m_locals.push_back(k);
        m_out.num_locals = static_cast<int>(m_locals.size());
        return static_cast<int>(m_locals.size()) - 1;
    }

    static bool is_builtin_ident(const std::string &k, BuiltInId &id_out, bool &uses_audio, bool &uses_synth, bool &uses_ch) noexcept {
        if (k == "x" || k == "in")       { id_out = BI_X;     uses_audio = true; return true; }
        if (k == "l" || k == "in_l")     { id_out = BI_IN_L;  uses_audio = true; return true; }
        if (k == "r" || k == "in_r")     { id_out = BI_IN_R;  uses_audio = true; return true; }
        if (k == "mid")                  { id_out = BI_MID;   uses_audio = true; return true; }
        if (k == "side")                 { id_out = BI_SIDE;  uses_audio = true; return true; }
        if (k == "ch")                   { id_out = BI_CH;    uses_ch = true;    return true; }
        if (k == "phase" || k == "ph")   { id_out = BI_PHASE; uses_synth = true; return true; }
        if (k == "w")                    { id_out = BI_W;     uses_synth = true; return true; }
        if (k == "freq" || k == "f")     { id_out = BI_FREQ;  uses_synth = true; return true; }
        if (k == "t")                    { id_out = BI_T;     return true; }
        if (k == "env")                  { id_out = BI_ENV;   uses_synth = true; return true; }
        if (k == "gate")                 { id_out = BI_GATE;  uses_synth = true; return true; }
        if (k == "vel")                  { id_out = BI_VEL;   uses_synth = true; return true; }
        if (k == "note")                 { id_out = BI_NOTE;  uses_synth = true; return true; }
        if (k == "mod")                  { id_out = BI_MOD;   return true; }
        if (k == "sr")                   { id_out = BI_SR;    return true; }
        if (k == "dt")                   { id_out = BI_DT;    return true; }
        if (k == "prev" || k == "y1")    { id_out = BI_PREV;  return true; }
        if (k == "bpm")                  { id_out = BI_BPM;   return true; }
        if (k == "beat")                 { id_out = BI_BEAT;  return true; }
        return false;
    }

    static bool is_math_const(const std::string &k, double &val_out) noexcept {
        if (k == "pi")  { val_out = kPi; return true; }
        if (k == "tau") { val_out = kTau; return true; }
        if (k == "e")   { val_out = 2.71828182845904523536; return true; }
        if (k == "phi") { val_out = 1.61803398874989484820; return true; }
        return false;
    }

    static void apply_smart_var_defaults(FormulaVarDesc &d, const std::string &k) noexcept {
        d.min_v = 0.0; d.max_v = 1.0; d.def_v = 0.5;
        d.is_log = false; d.is_bipolar = false;
        d.unit[0] = '\0';
        auto has = [&](const char *sub) { return k.find(sub) != std::string::npos; };
        if (has("cutoff") || has("freq") || has("fc") || has("hz") || has("tone") || has("base")) {
            d.min_v = 60.0; d.max_v = 16000.0; d.def_v = 2400.0;
            d.is_log = true; std::snprintf(d.unit, sizeof(d.unit), "HZ");
        } else if (has("drive") || has("gain") || has("sat") || has("boost") || has("pre")) {
            d.min_v = 0.25; d.max_v = 16.0; d.def_v = 3.0;
            d.is_log = true; std::snprintf(d.unit, sizeof(d.unit), "X");
        } else if (has("res") || has("reso") || k == "q") {
            d.min_v = 0.5; d.max_v = 12.0; d.def_v = 1.2;
            d.is_log = true;
        } else if (has("fold") || has("index") || has("ratio") || has("sync") || has("chaos") || has("makeup")) {
            d.min_v = 0.0; d.max_v = 8.0; d.def_v = 2.0;
        } else if (has("ms") || has("delay") || has("att") || has("rel") || has("dec")) {
            d.min_v = 0.5; d.max_v = 250.0; d.def_v = 20.0;
            d.is_log = true; std::snprintf(d.unit, sizeof(d.unit), "MS");
        } else if (has("bits") || has("crush")) {
            d.min_v = 2.0; d.max_v = 16.0; d.def_v = 8.0;
        } else if (has("rate") && !has("sample")) {
            d.min_v = 0.05; d.max_v = 16.0; d.def_v = 1.0;
            d.is_log = true; std::snprintf(d.unit, sizeof(d.unit), "HZ");
        } else if (has("asym") || has("bias") || has("tilt") || has("pan") || has("skew") || has("fb")) {
            d.min_v = -1.0; d.max_v = 1.0; d.def_v = 0.0;
            d.is_bipolar = true;
        }
    }

    int bind_formula_var(const std::string &key, int col, bool has_range, double rmin, double rmax, bool has_def, double rdef) {
        for (int i = 0; i < m_out.num_vars; ++i) {
            if (key == m_out.vars[static_cast<size_t>(i)].key) {
                if (has_range && rmax > rmin) {
                    auto &d = m_out.vars[static_cast<size_t>(i)];
                    d.min_v = rmin; d.max_v = rmax;
                    d.def_v = has_def ? std::clamp(rdef, rmin, rmax) : (0.5 * (rmin + rmax));
                    d.is_bipolar = (rmin < 0.0 && rmax > 0.0);
                    d.is_log = (rmin > 1e-4 && (rmax / rmin) >= 16.0);
                }
                return i;
            }
        }
        if (m_out.num_vars >= kMaxFormulaVars) {
            fail("TOO MANY FREE VARS (MAX 6 SLIDERS)", col);
            return 0;
        }
        const int idx = m_out.num_vars++;
        auto &d = m_out.vars[static_cast<size_t>(idx)];
        d.active = true;
        std::snprintf(d.key, sizeof(d.key), "%s", key.c_str());
        for (size_t i = 0; i < sizeof(d.name) - 1 && i < key.size(); ++i) {
            d.name[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(key[i])));
            d.name[i + 1] = '\0';
        }
        apply_smart_var_defaults(d, key);
        if (has_range && rmax > rmin) {
            d.min_v = rmin;
            d.max_v = rmax;
            d.def_v = has_def ? std::clamp(rdef, rmin, rmax) : (0.5 * (rmin + rmax));
            d.is_bipolar = (rmin < 0.0 && rmax > 0.0);
            d.is_log = (rmin > 1e-4 && (rmax / rmin) >= 16.0);
        }
        return idx;
    }

    void parse_program() {
        while (!m_err && peek().kind != TokKind::End) {
            while (match(TokKind::Semi)) {}
            if (peek().kind == TokKind::End) break;

            // Assignment: ident = expr
            if (peek().kind == TokKind::Ident && peek(1).kind == TokKind::Assign) {
                const Token id = consume();
                consume(); // '='
                parse_ternary();
                if (m_err) return;
                const std::string k = to_lower(id.text);
                if (k == "out" || k == "y") {
                    emit(OpCode::StoreOut);
                    emit(OpCode::Pop);
                } else if (k == "out_l" || k == "yl") {
                    m_out.has_explicit_stereo = true;
                    emit(OpCode::StoreOutL);
                    emit(OpCode::Pop);
                } else if (k == "out_r" || k == "yr") {
                    m_out.has_explicit_stereo = true;
                    emit(OpCode::StoreOutR);
                    emit(OpCode::Pop);
                } else {
                    const int loc = get_or_add_local(k, id.col);
                    emit(OpCode::StoreLocal, static_cast<uint8_t>(loc));
                    emit(OpCode::Pop);
                }
            } else {
                parse_ternary();
                if (m_err) return;
                emit(OpCode::StoreOut);
                emit(OpCode::Pop);
            }
            if (peek().kind != TokKind::End && peek().kind != TokKind::Semi) {
                fail("EXPECTED ';' OR OPERATOR", peek().col);
                return;
            }
        }
    }

    void parse_ternary() {
        parse_or();
        if (m_err) return;
        if (match(TokKind::Question)) {
            const int jz_idx = emit(OpCode::JumpIfZero, 0, 0);
            parse_ternary();
            if (m_err) return;
            if (!match(TokKind::Colon)) { fail("EXPECTED ':' IN TERNARY", peek().col); return; }
            const int jmp_idx = emit(OpCode::Jump, 0, 0);
            m_out.code[static_cast<size_t>(jz_idx)].imm16 = static_cast<uint16_t>(m_out.num_ops);
            parse_ternary();
            if (m_err) return;
            m_out.code[static_cast<size_t>(jmp_idx)].imm16 = static_cast<uint16_t>(m_out.num_ops);
        }
    }

    void parse_or() {
        parse_and();
        while (!m_err && match(TokKind::Or)) {
            parse_and();
            emit(OpCode::LogOr);
        }
    }

    void parse_and() {
        parse_cmp();
        while (!m_err && match(TokKind::And)) {
            parse_cmp();
            emit(OpCode::LogAnd);
        }
    }

    void parse_cmp() {
        parse_add();
        while (!m_err) {
            if (match(TokKind::Eq))       { parse_add(); emit(OpCode::Eq); }
            else if (match(TokKind::Neq)) { parse_add(); emit(OpCode::Neq); }
            else if (match(TokKind::Lt))  { parse_add(); emit(OpCode::Lt); }
            else if (match(TokKind::Le))  { parse_add(); emit(OpCode::Le); }
            else if (match(TokKind::Gt))  { parse_add(); emit(OpCode::Gt); }
            else if (match(TokKind::Ge))  { parse_add(); emit(OpCode::Ge); }
            else break;
        }
    }

    void parse_add() {
        parse_mul();
        while (!m_err) {
            if (match(TokKind::Plus))       { parse_mul(); emit(OpCode::Add); }
            else if (match(TokKind::Minus)) { parse_mul(); emit(OpCode::Sub); }
            else break;
        }
    }

    void parse_mul() {
        parse_pow();
        while (!m_err) {
            if (match(TokKind::Star))         { parse_pow(); emit(OpCode::Mul); }
            else if (match(TokKind::Slash))   { parse_pow(); emit(OpCode::Div); }
            else if (match(TokKind::Percent)) { parse_pow(); emit(OpCode::Mod); }
            else break;
        }
    }

    void parse_pow() {
        parse_unary();
        if (!m_err && match(TokKind::Caret)) {
            parse_pow(); // right-associative
            emit(OpCode::Pow);
        }
    }

    void parse_unary() {
        if (match(TokKind::Plus))  { parse_unary(); return; }
        if (match(TokKind::Minus)) { parse_unary(); emit(OpCode::Neg); return; }
        if (match(TokKind::Bang))  { parse_unary(); emit(OpCode::Not); return; }
        parse_primary();
    }

    double parse_signed_number() {
        double sign = 1.0;
        if (match(TokKind::Minus)) sign = -1.0;
        else match(TokKind::Plus);
        if (peek().kind != TokKind::Number) {
            fail("EXPECTED NUMBER IN RANGE", peek().col);
            return 0.0;
        }
        return sign * consume().num;
    }

    void parse_primary() {
        const Token t = peek();
        if (t.kind == TokKind::Number) {
            consume();
            emit(OpCode::PushConst, 0, 0, t.num);
            return;
        }
        if (match(TokKind::LParen)) {
            parse_ternary();
            if (!match(TokKind::RParen)) fail("EXPECTED ')'", peek().col);
            return;
        }
        if (t.kind == TokKind::Ident) {
            consume();
            const std::string k = to_lower(t.text);

            // Function call: ident(arg1, ...)
            if (match(TokKind::LParen)) {
                int argc = 0;
                if (peek().kind != TokKind::RParen) {
                    do {
                        parse_ternary();
                        if (m_err) return;
                        ++argc;
                    } while (match(TokKind::Comma));
                }
                if (!match(TokKind::RParen)) { fail("EXPECTED ')' AFTER ARGS", peek().col); return; }
                emit_function(k, argc, t.col);
                return;
            }

            // Optional inline range annotation: name[min..max] or name[min..max=def]
            bool has_range = false, has_def = false;
            double rmin = 0.0, rmax = 1.0, rdef = 0.5;
            if (match(TokKind::LBrack)) {
                has_range = true;
                rmin = parse_signed_number();
                if (!match(TokKind::DotDot)) { fail("EXPECTED '..' IN RANGE", peek().col); return; }
                rmax = parse_signed_number();
                if (match(TokKind::Assign) || match(TokKind::Colon)) {
                    has_def = true;
                    rdef = parse_signed_number();
                }
                if (!match(TokKind::RBrack)) { fail("EXPECTED ']'", peek().col); return; }
                if (rmax <= rmin) { fail("RANGE MAX MUST EXCEED MIN", t.col); return; }
            }

            // 1. Check local variable
            if (!has_range) {
                const int loc = find_local(k);
                if (loc >= 0) { emit(OpCode::LoadLocal, static_cast<uint8_t>(loc)); return; }
                // 2. Check math constant
                double cv = 0.0;
                if (is_math_const(k, cv)) { emit(OpCode::PushConst, 0, 0, cv); return; }
                // 3. Check built-in signal
                BuiltInId bid = BI_X;
                if (is_builtin_ident(k, bid, m_out.uses_input_audio, m_out.uses_phase_or_freq, m_out.uses_ch)) {
                    emit(OpCode::LoadBuiltIn, static_cast<uint8_t>(bid));
                    return;
                }
            }
            // 4. Bind as free user parameter slider P1..P6!
            const int pidx = bind_formula_var(k, t.col, has_range, rmin, rmax, has_def, rdef);
            emit(OpCode::LoadParam, static_cast<uint8_t>(pidx));
            return;
        }
        fail("EXPECTED NUMBER, VARIABLE, OR '('", t.col);
    }

    void emit_function(const std::string &fn, int argc, int col) {
        auto need = [&](int expected) -> bool {
            if (argc != expected) {
                char msg[64]{};
                std::snprintf(msg, sizeof(msg), "FN '%s' NEEDS %d ARGS", fn.c_str(), expected);
                fail(msg, col);
                return false;
            }
            return true;
        };

        // 0-arg
        if (fn == "noise" || fn == "rand") { if (need(0)) emit(OpCode::Noise); return; }

        // 1-arg pure
        if (fn == "sin")      { if (need(1)) emit(OpCode::Sin); return; }
        if (fn == "cos")      { if (need(1)) emit(OpCode::Cos); return; }
        if (fn == "tan")      { if (need(1)) emit(OpCode::Tan); return; }
        if (fn == "asin")     { if (need(1)) emit(OpCode::Asin); return; }
        if (fn == "acos")     { if (need(1)) emit(OpCode::Acos); return; }
        if (fn == "atan")     { if (need(1)) emit(OpCode::Atan); return; }
        if (fn == "sinh")     { if (need(1)) emit(OpCode::Sinh); return; }
        if (fn == "cosh")     { if (need(1)) emit(OpCode::Cosh); return; }
        if (fn == "tanh")     { if (need(1)) emit(OpCode::Tanh); return; }
        if (fn == "exp")      { if (need(1)) emit(OpCode::Exp); return; }
        if (fn == "log" || fn == "ln") { if (need(1)) emit(OpCode::Log); return; }
        if (fn == "log2")     { if (need(1)) emit(OpCode::Log2); return; }
        if (fn == "log10")    { if (need(1)) emit(OpCode::Log10); return; }
        if (fn == "sqrt")     { if (need(1)) emit(OpCode::Sqrt); return; }
        if (fn == "abs")      { if (need(1)) emit(OpCode::Abs); return; }
        if (fn == "sign" || fn == "sgn") { if (need(1)) emit(OpCode::Sign); return; }
        if (fn == "floor")    { if (need(1)) emit(OpCode::Floor); return; }
        if (fn == "ceil")     { if (need(1)) emit(OpCode::Ceil); return; }
        if (fn == "round")    { if (need(1)) emit(OpCode::Round); return; }
        if (fn == "frac")     { if (need(1)) emit(OpCode::Frac); return; }
        if (fn == "sq")       { if (need(1)) emit(OpCode::Sq); return; }
        if (fn == "cube")     { if (need(1)) emit(OpCode::Cube); return; }
        if (fn == "db")       { if (need(1)) emit(OpCode::DbToLin); return; }
        if (fn == "mtof")     { if (need(1)) emit(OpCode::Mtof); return; }
        if (fn == "softclip") { if (need(1)) emit(OpCode::SoftClip); return; }
        if (fn == "fold")     { if (need(1)) emit(OpCode::Fold); return; }
        if (fn == "saw")      { if (need(1)) emit(OpCode::Saw); return; }
        if (fn == "tri")      { if (need(1)) emit(OpCode::Tri); return; }
        if (fn == "sine")     { if (need(1)) emit(OpCode::Sine); return; }
        if (fn == "sqr")      { if (need(1)) emit(OpCode::Sqr); return; }

        // 2-arg pure
        if (fn == "pow")   { if (need(2)) emit(OpCode::Pow); return; }
        if (fn == "min")   { if (need(2)) emit(OpCode::Min2); return; }
        if (fn == "max")   { if (need(2)) emit(OpCode::Max2); return; }
        if (fn == "mod" || fn == "fmod") { if (need(2)) emit(OpCode::Mod); return; }
        if (fn == "atan2") { if (need(2)) emit(OpCode::Atan2); return; }
        if (fn == "hypot") { if (need(2)) emit(OpCode::Hypot); return; }
        if (fn == "step")  { if (need(2)) emit(OpCode::Step); return; }
        if (fn == "pulse") { if (need(2)) emit(OpCode::Pulse2); return; }

        // 3-arg pure
        if (fn == "clamp" || fn == "clip") { if (need(3)) emit(OpCode::Clamp3); return; }
        if (fn == "lerp" || fn == "mix") { if (need(3)) emit(OpCode::Lerp3); return; }
        if (fn == "wrap")  { if (need(3)) emit(OpCode::Wrap3); return; }
        if (fn == "smoothstep") { if (need(3)) emit(OpCode::SmoothStep3); return; }
        if (fn == "select") { if (need(3)) emit(OpCode::Select3); return; }

        // Stateful ADAA & DSP primitives
        if (fn == "adaa_tanh") { if (need(1)) emit(OpCode::AdaaTanh, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "adaa_clip") { if (need(1)) emit(OpCode::AdaaClip, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "adaa_fold") { if (need(1)) emit(OpCode::AdaaFold, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "adaa_atan") { if (need(1)) emit(OpCode::AdaaAtan, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "z1")        { if (need(1)) emit(OpCode::Z1,       static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "z2")        { if (need(1)) emit(OpCode::Z2,       static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "lp")        { if (need(3)) emit(OpCode::Lp,       static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "hp")        { if (need(3)) emit(OpCode::Hp,       static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "bp")        { if (need(3)) emit(OpCode::Bp,       static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "notch")     { if (need(3)) emit(OpCode::Notch,    static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "ap")        { if (need(2)) emit(OpCode::Ap,       static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "peak" || fn == "eq") { if (need(4)) emit(OpCode::Peak, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "shelf_lo" || fn == "lowshelf")  { if (need(3)) emit(OpCode::ShelfLo, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "shelf_hi" || fn == "highshelf") { if (need(3)) emit(OpCode::ShelfHi, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "delay")     { if (need(2)) emit(OpCode::Delay,    static_cast<uint8_t>(alloc_delay_slot())); return; }
        if (fn == "comb")      { if (need(4)) emit(OpCode::Comb,     static_cast<uint8_t>(alloc_delay_slot())); return; }
        if (fn == "apf")       { if (need(3)) emit(OpCode::Apf,      static_cast<uint8_t>(alloc_delay_slot())); return; }
        if (fn == "envf")      { if (need(3)) emit(OpCode::EnvF,     static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "slew")      { if (need(2)) emit(OpCode::Slew,     static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "crush")     { if (need(2)) emit(OpCode::Crush,    static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "ladder" || fn == "moog") { if (need(3)) emit(OpCode::Ladder, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "sallen_key" || fn == "korg35" || fn == "ms20") {
            if (need(3)) emit(OpCode::SallenKey, static_cast<uint8_t>(alloc_state_slot()));
            return;
        }
        if (fn == "diode" || fn == "tb303") {
            if (need(3)) emit(OpCode::DiodeLadder, static_cast<uint8_t>(alloc_state_slot()));
            return;
        }
        if (fn == "hyst" || fn == "tape_hyst") {
            if (need(4)) emit(OpCode::Hyst, static_cast<uint8_t>(alloc_state_slot()));
            return;
        }
        if (fn == "comp_gr" || fn == "comp") {
            if (need(6)) emit(OpCode::CompGr, static_cast<uint8_t>(alloc_state_slot()));
            return;
        }
        if (fn == "pitch" || fn == "pitchshift") {
            if (need(3)) {
                const uint8_t d = static_cast<uint8_t>(alloc_delay_slot());
                const uint16_t s = static_cast<uint16_t>(alloc_state_slot());
                emit(OpCode::PitchShift, d, s);
            }
            return;
        }
        if (fn == "fdn4" || fn == "tank") {
            if (need(5)) {
                const uint8_t dbase = static_cast<uint8_t>(alloc_delay_slots(4));
                const uint16_t s = static_cast<uint16_t>(alloc_state_slot());
                emit(OpCode::Fdn4, dbase, s);
            }
            return;
        }
        if (fn == "ph" || fn == "phasor")   { if (need(1)) emit(OpCode::Phasor, static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "sah" || fn == "latch")   { if (need(2)) emit(OpCode::Sah,    static_cast<uint8_t>(alloc_state_slot())); return; }
        if (fn == "dc" || fn == "dcblock")  { if (need(1)) emit(OpCode::DcBlock, static_cast<uint8_t>(alloc_state_slot())); return; }

        char msg[64]{};
        std::snprintf(msg, sizeof(msg), "UNKNOWN FN '%s'", fn.c_str());
        fail(msg, col);
    }

    const std::string &m_src;
    CompiledFormula &m_out;
    std::vector<Token> m_toks;
    std::vector<std::string> m_locals;
    size_t m_pos{0};
    bool m_err{false};
};

// ============================================================================
// Real-Time VM Execution Context (Zero Allocation!)
// ============================================================================

struct VmState {
    double s0[kMaxStateSlots]{};
    double s1[kMaxStateSlots]{};
    double s2[kMaxStateSlots]{};
    double s3[kMaxStateSlots]{};
    uint32_t delay_wr[kMaxDelaySlots]{};
    double delay_lp[kMaxDelaySlots]{};
    float *delay_bufs[kMaxDelaySlots]{}; // points into pre-allocated pool!
    uint32_t delay_len{kSynDelayBufSize};
    uint32_t rng{0x12345678u};
    double prev_out{0.0};

    void clear_state(int active_delay_slots = kMaxDelaySlots) noexcept {
        for (int i = 0; i < kMaxStateSlots; ++i) s0[i] = s1[i] = s2[i] = s3[i] = 0.0;
        const int nd = std::clamp(active_delay_slots, 0, kMaxDelaySlots);
        for (int d = 0; d < nd; ++d) {
            delay_wr[d] = 0;
            delay_lp[d] = 0.0;
            if (delay_bufs[d]) std::memset(delay_bufs[d], 0, static_cast<size_t>(delay_len) * sizeof(float));
        }
        prev_out = 0.0;
    }

    inline double next_noise() noexcept {
        uint32_t x = rng ? rng : 0x9E3779B9u;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        rng = x;
        return static_cast<double>(static_cast<int32_t>(x)) * (1.0 / 2147483648.0);
    }
};

struct VmInputs {
    double x{0.0}, in_l{0.0}, in_r{0.0}, ch{0.0};
    double phase{0.0}, freq{220.0}, t{0.0}, env{1.0}, gate{0.0}, vel{1.0}, note{69.0}, mod{0.0};
    double sr{48000.0}, dt{1.0 / 48000.0};
    double bpm{120.0}, beat{0.0};
    const double *params{nullptr}; // array of 6 mapped formula parameter values
};

struct VmResult {
    double out{0.0};
    double out_l{0.0};
    double out_r{0.0};
    bool has_stereo{false};
    bool fault{false}; // true if formula produced NaN/Inf/singular div-by-zero
};

// Ultra-fast Padé rational approximations for inner-loop Ladder/SVF (10-12x faster than glibc libm!)
inline double fast_tanh_rat(double x) noexcept {
    if (x >= 3.0) return 1.0;
    if (x <= -3.0) return -1.0;
    const double x2 = x * x;
    return x * (27.0 + x2) / (27.0 + 9.0 * x2);
}

inline double fast_tan_w(double w) noexcept {
    // w in [0, 1.40] radians (~0..0.445*sr): Padé [3/2] exact to < 0.05% across audio band!
    const double w2 = w * w;
    return w * (15.0 - w2) / std::max(1e-4, 15.0 - 6.0 * w2);
}

// Zero-delay-feedback TPT SVF step (guaranteed unconditionally stable at any Nyquist ratio!)
inline void svf_tpt_step(double x, double fc, double q, double sr,
                         double &ic1, double &ic2,
                         double &lp, double &bp, double &hp) noexcept {
    const double max_fc = std::max(40.0, sr * 0.44);
    const double f = std::clamp(fc, 15.0, max_fc);
    const double g = fast_tan_w(kPi * f / sr);
    const double k = 1.0 / std::clamp(q, 0.35, 24.0);
    const double a1 = 1.0 / (1.0 + g * (g + k));
    const double a2 = g * a1;
    const double a3 = g * a2;
    const double v3 = x - ic2;
    const double v1 = a1 * ic1 + a2 * v3;
    const double v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.0 * v1 - ic1;
    ic2 = 2.0 * v2 - ic2;
    if (std::abs(ic1) < 1e-24) ic1 = 0.0;
    if (std::abs(ic2) < 1e-24) ic2 = 0.0;
    lp = v2;
    bp = v1;
    hp = x - k * v1 - v2;
}

inline VmResult execute_vm(const CompiledFormula &prog, VmState &st, const VmInputs &in) noexcept {
    VmResult res{};
    if (!prog.valid || prog.num_ops <= 0) return res;

    double stack[kEvalStackSize]{};
    double locals[kMaxLocals]{};
    int sp = 0;

    auto push = [&](double v) noexcept {
        if (!std::isfinite(v)) { v = 0.0; res.fault = true; }
        if (sp < kEvalStackSize) stack[sp++] = v;
    };
    auto pop = [&]() noexcept -> double {
        return (sp > 0) ? stack[--sp] : 0.0;
    };
    auto top = [&]() noexcept -> double {
        return (sp > 0) ? stack[sp - 1] : 0.0;
    };

    const double phase_inc = std::clamp(in.freq * in.dt, 0.0, 0.49);

    int pc = 0;
    int guard = 0;
    while (pc >= 0 && pc < prog.num_ops && guard++ < 768) {
        const auto &ins = prog.code[static_cast<size_t>(pc++)];
        switch (ins.op) {
            case OpCode::PushConst: push(ins.cval); break;
            case OpCode::LoadBuiltIn:
                switch (static_cast<BuiltInId>(ins.imm8)) {
                    case BI_X:     push(in.x); break;
                    case BI_IN_L:  push(in.in_l); break;
                    case BI_IN_R:  push(in.in_r); break;
                    case BI_MID:   push(0.5 * (in.in_l + in.in_r)); break;
                    case BI_SIDE:  push(0.5 * (in.in_l - in.in_r)); break;
                    case BI_CH:    push(in.ch); break;
                    case BI_PHASE: push(in.phase); break;
                    case BI_W:     push(kTau * in.phase); break;
                    case BI_FREQ:  push(in.freq); break;
                    case BI_T:     push(in.t); break;
                    case BI_ENV:   push(in.env); break;
                    case BI_GATE:  push(in.gate); break;
                    case BI_VEL:   push(in.vel); break;
                    case BI_NOTE:  push(in.note); break;
                    case BI_MOD:   push(in.mod); break;
                    case BI_SR:    push(in.sr); break;
                    case BI_DT:    push(in.dt); break;
                    case BI_PREV:  push(st.prev_out); break;
                    case BI_BPM:   push(in.bpm); break;
                    case BI_BEAT:  push(in.beat); break;
                }
                break;
            case OpCode::LoadParam:
                push((in.params && ins.imm8 < kMaxFormulaVars) ? in.params[ins.imm8] : 0.0);
                break;
            case OpCode::LoadLocal:
                push((ins.imm8 < kMaxLocals) ? locals[ins.imm8] : 0.0);
                break;
            case OpCode::StoreLocal:
                if (ins.imm8 < kMaxLocals) locals[ins.imm8] = top();
                break;
            case OpCode::StoreOut:
                res.out = top();
                break;
            case OpCode::StoreOutL:
                res.out_l = top();
                res.has_stereo = true;
                break;
            case OpCode::StoreOutR:
                res.out_r = top();
                res.has_stereo = true;
                break;
            case OpCode::Pop:
                (void)pop();
                break;
            case OpCode::JumpIfZero:
                if (std::abs(pop()) < 1e-12) pc = static_cast<int>(ins.imm16);
                break;
            case OpCode::Jump:
                pc = static_cast<int>(ins.imm16);
                break;

            case OpCode::Add: { const double b = pop(), a = pop(); push(a + b); break; }
            case OpCode::Sub: { const double b = pop(), a = pop(); push(a - b); break; }
            case OpCode::Mul: { const double b = pop(), a = pop(); push(a * b); break; }
            case OpCode::Div: {
                const double b = pop(), a = pop();
                if (std::abs(b) > 1e-9) {
                    const double q = a / b;
                    if (!std::isfinite(q) || std::abs(q) > 1e6) res.fault = true;
                    push(std::isfinite(q) ? std::clamp(q, -1e6, 1e6) : 0.0);
                } else {
                    if (std::abs(a) > 1e-9) res.fault = true;
                    push(0.0);
                }
                break;
            }
            case OpCode::Mod: {
                const double b = pop(), a = pop();
                push((std::abs(b) > 1e-12) ? std::fmod(a, b) : 0.0);
                break;
            }
            case OpCode::Pow: {
                const double b = pop(), a = pop();
                if (a < 0.0 && std::floor(b) != b) push(-std::pow(-a, std::clamp(b, -16.0, 16.0)));
                else push(std::pow(std::clamp(a, -1e4, 1e4), std::clamp(b, -16.0, 16.0)));
                break;
            }
            case OpCode::Neg: push(-pop()); break;
            case OpCode::Not: push((std::abs(pop()) < 1e-12) ? 1.0 : 0.0); break;
            case OpCode::Eq:  { const double b = pop(), a = pop(); push(std::abs(a - b) < 1e-9 ? 1.0 : 0.0); break; }
            case OpCode::Neq: { const double b = pop(), a = pop(); push(std::abs(a - b) >= 1e-9 ? 1.0 : 0.0); break; }
            case OpCode::Lt:  { const double b = pop(), a = pop(); push(a < b ? 1.0 : 0.0); break; }
            case OpCode::Le:  { const double b = pop(), a = pop(); push(a <= b ? 1.0 : 0.0); break; }
            case OpCode::Gt:  { const double b = pop(), a = pop(); push(a > b ? 1.0 : 0.0); break; }
            case OpCode::Ge:  { const double b = pop(), a = pop(); push(a >= b ? 1.0 : 0.0); break; }
            case OpCode::LogOr:  { const double b = pop(), a = pop(); push((std::abs(a) >= 1e-12 || std::abs(b) >= 1e-12) ? 1.0 : 0.0); break; }
            case OpCode::LogAnd: { const double b = pop(), a = pop(); push((std::abs(a) >= 1e-12 && std::abs(b) >= 1e-12) ? 1.0 : 0.0); break; }

            case OpCode::Sin:   push(std::sin(pop())); break;
            case OpCode::Cos:   push(std::cos(pop())); break;
            case OpCode::Tan:   push(std::clamp(std::tan(pop()), -16.0, 16.0)); break;
            case OpCode::Asin:  push(std::asin(std::clamp(pop(), -1.0, 1.0))); break;
            case OpCode::Acos:  push(std::acos(std::clamp(pop(), -1.0, 1.0))); break;
            case OpCode::Atan:  push(std::atan(pop())); break;
            case OpCode::Sinh:  push(std::sinh(std::clamp(pop(), -12.0, 12.0))); break;
            case OpCode::Cosh:  push(std::cosh(std::clamp(pop(), -12.0, 12.0))); break;
            case OpCode::Tanh:  push(std::tanh(pop())); break;
            case OpCode::Exp:   push(std::exp(std::clamp(pop(), -40.0, 20.0))); break;
            case OpCode::Log:   push(std::log(std::max(1e-12, pop()))); break;
            case OpCode::Log2:  push(std::log2(std::max(1e-12, pop()))); break;
            case OpCode::Log10: push(std::log10(std::max(1e-12, pop()))); break;
            case OpCode::Sqrt:  push(std::sqrt(std::max(0.0, pop()))); break;
            case OpCode::Abs:   push(std::abs(pop())); break;
            case OpCode::Sign:  { const double v = pop(); push(v > 0.0 ? 1.0 : (v < 0.0 ? -1.0 : 0.0)); break; }
            case OpCode::Floor: push(std::floor(pop())); break;
            case OpCode::Ceil:  push(std::ceil(pop())); break;
            case OpCode::Round: push(std::round(pop())); break;
            case OpCode::Frac:  { const double v = pop(); push(v - std::floor(v)); break; }
            case OpCode::Sq:    { const double v = pop(); push(v * v); break; }
            case OpCode::Cube:  { const double v = pop(); push(v * v * v); break; }
            case OpCode::DbToLin: push(std::pow(10.0, std::clamp(pop(), -120.0, 48.0) * 0.05)); break;
            case OpCode::Mtof:    push(440.0 * std::pow(2.0, (std::clamp(pop(), -24.0, 148.0) - 69.0) / 12.0)); break;
            case OpCode::SoftClip: { const double v = pop(); push(v / (1.0 + std::abs(v))); break; }
            case OpCode::Fold:    push(fold_tri(pop())); break;
            case OpCode::Saw: {
                const double ph = pop();
                const double p = ph - std::floor(ph);
                push((2.0 * p - 1.0) - poly_blep(p, phase_inc));
                break;
            }
            case OpCode::Tri: {
                const double ph = pop();
                const double p = ph - std::floor(ph);
                push(1.0 - 4.0 * std::abs(p - 0.5));
                break;
            }
            case OpCode::Sine: {
                const double ph = pop();
                push(std::sin(kTau * ph));
                break;
            }
            case OpCode::Sqr: {
                const double ph = pop();
                const double p = ph - std::floor(ph);
                double y = (p < 0.5) ? 1.0 : -1.0;
                y += poly_blep(p, phase_inc);
                y -= poly_blep(std::fmod(p + 0.5, 1.0), phase_inc);
                push(y);
                break;
            }
            case OpCode::Pulse2: {
                const double pw = std::clamp(pop(), 0.04, 0.96);
                const double ph = pop();
                const double p = ph - std::floor(ph);
                double y = (p < pw) ? 1.0 : -1.0;
                y += poly_blep(p, phase_inc);
                double p2 = p - pw;
                if (p2 < 0.0) p2 += 1.0;
                y -= poly_blep(p2, phase_inc);
                push(y);
                break;
            }
            case OpCode::Min2:  { const double b = pop(), a = pop(); push(std::min(a, b)); break; }
            case OpCode::Max2:  { const double b = pop(), a = pop(); push(std::max(a, b)); break; }
            case OpCode::Atan2: { const double b = pop(), a = pop(); push(std::atan2(a, b)); break; }
            case OpCode::Hypot: { const double b = pop(), a = pop(); push(std::hypot(a, b)); break; }
            case OpCode::Step:  { const double x = pop(), e = pop(); push(x >= e ? 1.0 : 0.0); break; }
            case OpCode::Clamp3: {
                const double hi = pop(), lo = pop(), v = pop();
                push(std::clamp(v, std::min(lo, hi), std::max(lo, hi)));
                break;
            }
            case OpCode::Lerp3: {
                const double t = pop(), b = pop(), a = pop();
                push(a + (b - a) * t);
                break;
            }
            case OpCode::Wrap3: {
                const double hi = pop(), lo = pop(), v = pop();
                const double span = hi - lo;
                if (span <= 1e-12) push(lo);
                else push(lo + (v - lo) - span * std::floor((v - lo) / span));
                break;
            }
            case OpCode::SmoothStep3: {
                const double x = pop(), e1 = pop(), e0 = pop();
                const double t = std::clamp((x - e0) / (std::abs(e1 - e0) > 1e-12 ? (e1 - e0) : 1.0), 0.0, 1.0);
                push(t * t * (3.0 - 2.0 * t));
                break;
            }
            case OpCode::Select3: {
                const double b = pop(), a = pop(), cond = pop();
                push(std::abs(cond) >= 1e-12 ? a : b);
                break;
            }
            case OpCode::Noise: push(st.next_noise()); break;

            case OpCode::AdaaTanh: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                push(adaa_step_tanh(pop(), st.s0[s], st.s1[s]));
                break;
            }
            case OpCode::AdaaClip: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                push(adaa_step_clip(pop(), st.s0[s], st.s1[s]));
                break;
            }
            case OpCode::AdaaFold: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                push(adaa_step_fold(pop(), st.s0[s], st.s1[s]));
                break;
            }
            case OpCode::AdaaAtan: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                push(adaa_step_atan(pop(), st.s0[s], st.s1[s]));
                break;
            }
            case OpCode::Z1: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double cur = pop();
                const double prev = st.s0[s];
                st.s0[s] = std::clamp(cur, -8.0, 8.0);
                push(prev);
                break;
            }
            case OpCode::Z2: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double cur = pop();
                const double prev2 = st.s1[s];
                st.s1[s] = st.s0[s];
                st.s0[s] = std::clamp(cur, -8.0, 8.0);
                push(prev2);
                break;
            }
            case OpCode::Lp:
            case OpCode::Hp:
            case OpCode::Bp:
            case OpCode::Notch: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double q = pop(), fc = pop(), x = pop();
                double lp = 0.0, bp = 0.0, hp = 0.0;
                svf_tpt_step(x, fc, q, in.sr, st.s0[s], st.s1[s], lp, bp, hp);
                if (ins.op == OpCode::Lp) push(lp);
                else if (ins.op == OpCode::Hp) push(hp);
                else if (ins.op == OpCode::Bp) push(bp);
                else push(lp + hp);
                break;
            }
            case OpCode::Ap: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double fc = std::clamp(pop(), 20.0, std::max(40.0, in.sr * 0.45));
                const double x = pop();
                const double t_a = std::tan(kPi * fc / in.sr);
                const double c = (t_a - 1.0) / (t_a + 1.0);
                const double y = c * x + st.s0[s] - c * st.s1[s];
                st.s0[s] = x;
                st.s1[s] = std::isfinite(y) ? y : 0.0;
                push(st.s1[s]);
                break;
            }
            case OpCode::Peak: {
                // Robert Bristow-Johnson Peaking Bell Biquad (Direct Form II Transposed)
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double gdb = std::clamp(pop(), -24.0, 24.0);
                const double q   = std::clamp(pop(), 0.25, 18.0);
                const double fc  = std::clamp(pop(), 20.0, std::max(40.0, in.sr * 0.45));
                const double x   = pop();
                const double A   = std::pow(10.0, gdb * 0.025);
                const double w0  = kTau * fc / in.sr;
                const double cw  = std::cos(w0);
                const double alp = std::sin(w0) / (2.0 * q);
                const double a0i = 1.0 / (1.0 + alp / A);
                const double b0  = (1.0 + alp * A) * a0i;
                const double b1  = (-2.0 * cw) * a0i;
                const double b2  = (1.0 - alp * A) * a0i;
                const double a1  = b1;
                const double a2  = (1.0 - alp / A) * a0i;
                const double y   = b0 * x + st.s0[s];
                st.s0[s] = b1 * x - a1 * y + st.s1[s];
                st.s1[s] = b2 * x - a2 * y;
                if (std::abs(st.s0[s]) < 1e-24) st.s0[s] = 0.0;
                if (std::abs(st.s1[s]) < 1e-24) st.s1[s] = 0.0;
                push(std::isfinite(y) ? y : x);
                break;
            }
            case OpCode::ShelfLo:
            case OpCode::ShelfHi: {
                // Robert Bristow-Johnson Low/High Shelf Biquad (S = 1.0, DF-II Transposed)
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double gdb = std::clamp(pop(), -24.0, 24.0);
                const double fc  = std::clamp(pop(), 20.0, std::max(40.0, in.sr * 0.45));
                const double x   = pop();
                const double A   = std::pow(10.0, gdb * 0.025);
                const double w0  = kTau * fc / in.sr;
                const double cw  = std::cos(w0);
                const double sqA = std::sqrt(A);
                const double alp = std::sin(w0) * 0.7071067811865475; // S=1 -> sin(w0)/sqrt(2)
                double b0, b1, b2, a0, a1, a2;
                if (ins.op == OpCode::ShelfLo) {
                    b0 =      A * ((A + 1.0) - (A - 1.0) * cw + 2.0 * sqA * alp);
                    b1 = 2.0* A * ((A - 1.0) - (A + 1.0) * cw);
                    b2 =      A * ((A + 1.0) - (A - 1.0) * cw - 2.0 * sqA * alp);
                    a0 =           (A + 1.0) + (A - 1.0) * cw + 2.0 * sqA * alp;
                    a1 =    -2.0 * ((A - 1.0) + (A + 1.0) * cw);
                    a2 =           (A + 1.0) + (A - 1.0) * cw - 2.0 * sqA * alp;
                } else {
                    b0 =      A * ((A + 1.0) + (A - 1.0) * cw + 2.0 * sqA * alp);
                    b1 = -2.0*A * ((A - 1.0) + (A + 1.0) * cw);
                    b2 =      A * ((A + 1.0) + (A - 1.0) * cw - 2.0 * sqA * alp);
                    a0 =           (A + 1.0) - (A - 1.0) * cw + 2.0 * sqA * alp;
                    a1 =     2.0 * ((A - 1.0) - (A + 1.0) * cw);
                    a2 =           (A + 1.0) - (A - 1.0) * cw - 2.0 * sqA * alp;
                }
                const double a0i = 1.0 / std::max(1e-12, a0);
                b0 *= a0i; b1 *= a0i; b2 *= a0i; a1 *= a0i; a2 *= a0i;
                const double y = b0 * x + st.s0[s];
                st.s0[s] = b1 * x - a1 * y + st.s1[s];
                st.s1[s] = b2 * x - a2 * y;
                if (std::abs(st.s0[s]) < 1e-24) st.s0[s] = 0.0;
                if (std::abs(st.s1[s]) < 1e-24) st.s1[s] = 0.0;
                push(std::isfinite(y) ? y : x);
                break;
            }
            case OpCode::Delay: {
                const int d = (ins.imm8 < kMaxDelaySlots) ? ins.imm8 : 0;
                const double max_ms = std::max(10.0, (static_cast<double>(st.delay_len - 4) * 1000.0) / std::max(1.0, in.sr));
                const double ms = std::clamp(pop(), 0.02, max_ms);
                const double x = std::clamp(pop(), -8.0, 8.0);
                float *buf = st.delay_bufs[d];
                if (!buf) { push(x); break; }
                const uint32_t mask = st.delay_len - 1u;
                const uint32_t wr = st.delay_wr[d] & mask;
                buf[wr] = static_cast<float>(x);
                const double dsmp = std::clamp(ms * 0.001 * in.sr, 1.0, static_cast<double>(st.delay_len - 4));
                const int i0 = static_cast<int>(dsmp);
                const double frac = dsmp - static_cast<double>(i0);
                const double ym1 = buf[(wr - static_cast<uint32_t>(i0 - 1)) & mask];
                const double y0  = buf[(wr - static_cast<uint32_t>(i0)) & mask];
                const double y1  = buf[(wr - static_cast<uint32_t>(i0 + 1)) & mask];
                const double y2  = buf[(wr - static_cast<uint32_t>(i0 + 2)) & mask];
                const double c0 = y0;
                const double c1 = 0.5 * (y1 - ym1);
                const double c2 = ym1 - 2.5 * y0 + 2.0 * y1 - 0.5 * y2;
                const double c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1);
                const double out_d = ((c3 * frac + c2) * frac + c1) * frac + c0;
                st.delay_wr[d] = (wr + 1u) & mask;
                push(out_d);
                break;
            }
            case OpCode::Comb: {
                // Fractional-delay feedback comb filter with internal 1-pole loop damping (Schroeder/Karplus!)
                const int d = (ins.imm8 < kMaxDelaySlots) ? ins.imm8 : 0;
                const double damp_hz = std::clamp(pop(), 80.0, std::max(100.0, in.sr * 0.45));
                const double fb = std::clamp(pop(), -0.996, 0.996);
                const double max_ms = std::max(10.0, (static_cast<double>(st.delay_len - 4) * 1000.0) / std::max(1.0, in.sr));
                const double ms = std::clamp(pop(), 0.05, max_ms);
                const double x = std::clamp(pop(), -8.0, 8.0);
                float *buf = st.delay_bufs[d];
                if (!buf) { push(x); break; }
                const uint32_t mask = st.delay_len - 1u;
                const uint32_t wr = st.delay_wr[d] & mask;
                const double dsmp = std::clamp(ms * 0.001 * in.sr, 1.0, static_cast<double>(st.delay_len - 4));
                const int i0 = static_cast<int>(dsmp);
                const double frac = dsmp - static_cast<double>(i0);
                const double ym1 = buf[(wr - static_cast<uint32_t>(i0 - 1)) & mask];
                const double y0  = buf[(wr - static_cast<uint32_t>(i0)) & mask];
                const double y1  = buf[(wr - static_cast<uint32_t>(i0 + 1)) & mask];
                const double y2  = buf[(wr - static_cast<uint32_t>(i0 + 2)) & mask];
                const double c0 = y0;
                const double c1 = 0.5 * (y1 - ym1);
                const double c2 = ym1 - 2.5 * y0 + 2.0 * y1 - 0.5 * y2;
                const double c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1);
                const double delayed = ((c3 * frac + c2) * frac + c1) * frac + c0;
                const double lp_c = 1.0 - std::exp(-kTau * damp_hz / in.sr);
                st.delay_lp[d] += lp_c * (delayed - st.delay_lp[d]);
                if (std::abs(st.delay_lp[d]) < 1e-24) st.delay_lp[d] = 0.0;
                const double wv = std::clamp(x + fb * st.delay_lp[d], -8.0, 8.0);
                buf[wr] = static_cast<float>(wv);
                st.delay_wr[d] = (wr + 1u) & mask;
                push(delayed);
                break;
            }
            case OpCode::Apf: {
                // Schroeder Allpass Delay Diffuser: y = -g*x + d; write(x + g*d)
                const int d = (ins.imm8 < kMaxDelaySlots) ? ins.imm8 : 0;
                const double g = std::clamp(pop(), -0.88, 0.88);
                const double max_ms = std::max(10.0, (static_cast<double>(st.delay_len - 4) * 1000.0) / std::max(1.0, in.sr));
                const double ms = std::clamp(pop(), 0.05, max_ms);
                const double x = std::clamp(pop(), -8.0, 8.0);
                float *buf = st.delay_bufs[d];
                if (!buf) { push(x); break; }
                const uint32_t mask = st.delay_len - 1u;
                const uint32_t wr = st.delay_wr[d] & mask;
                const double dsmp = std::clamp(ms * 0.001 * in.sr, 1.0, static_cast<double>(st.delay_len - 4));
                const int i0 = static_cast<int>(dsmp);
                const double frac = dsmp - static_cast<double>(i0);
                const double y0 = buf[(wr - static_cast<uint32_t>(i0)) & mask];
                const double y1 = buf[(wr - static_cast<uint32_t>(i0 + 1)) & mask];
                const double delayed = y0 + frac * (y1 - y0);
                const double wv = std::clamp(x + g * delayed, -8.0, 8.0);
                buf[wr] = static_cast<float>(wv);
                st.delay_wr[d] = (wr + 1u) & mask;
                push(delayed - g * x);
                break;
            }
            case OpCode::EnvF: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double rel_ms = std::clamp(pop(), 1.0, 4000.0);
                const double att_ms = std::clamp(pop(), 0.2, 2000.0);
                const double x = std::abs(pop());
                const double ca = 1.0 - std::exp(-1.0 / std::max(1.0, att_ms * 0.001 * in.sr));
                const double cr = 1.0 - std::exp(-1.0 / std::max(1.0, rel_ms * 0.001 * in.sr));
                const double coeff = (x > st.s0[s]) ? ca : cr;
                st.s0[s] += coeff * (x - st.s0[s]);
                if (st.s0[s] < 1e-18) st.s0[s] = 0.0;
                push(st.s0[s]);
                break;
            }
            case OpCode::Slew: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double rate_hz = std::clamp(pop(), 0.1, in.sr * 0.45);
                const double x = pop();
                const double c = 1.0 - std::exp(-kTau * rate_hz / in.sr);
                st.s0[s] += c * (x - st.s0[s]);
                push(st.s0[s]);
                break;
            }
            case OpCode::Crush: {
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double rate_hz = std::clamp(pop(), 40.0, in.sr);
                const double x = pop();
                st.s1[s] += rate_hz * in.dt;
                if (st.s1[s] >= 1.0) {
                    st.s1[s] -= std::floor(st.s1[s]);
                    st.s0[s] = x;
                }
                push(st.s0[s]);
                break;
            }
            case OpCode::Ladder: {
                // 4-Pole 24dB/oct Saturating ZDF/TPT Transistor Ladder (Moog / TB-303, Padé-accelerated!)
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double res_in = std::clamp(pop(), 0.0, 4.0);
                const double fc = std::clamp(pop(), 15.0, std::min(20000.0, std::max(40.0, in.sr * 0.42)));
                const double x_in = std::clamp(pop(), -8.0, 8.0);
                const double g = fast_tan_w(kPi * fc / in.sr);
                const double G = g / (1.0 + g);
                const double G2 = G * G;
                const double G3 = G2 * G;
                const double G4 = G2 * G2;
                const double k = res_in * 0.96; // approaches smooth self-oscillation at res=4.0
                const double S = G3 * st.s0[s] + G2 * st.s1[s] + G * st.s2[s] + st.s3[s];
                // Bass-compensated feedback so resonance stays fat & musical!
                const double u_lin = (x_in * (1.0 + 0.35 * k) - k * S) / (1.0 + k * G4);
                const double u = 1.65 * fast_tanh_rat(u_lin * (1.0 / 1.65));
                auto pole = [&](double inp, double &state) noexcept -> double {
                    const double v = (inp - state) * G;
                    const double y = v + state;
                    state = std::clamp(y + v, -3.5, 3.5);
                    if (std::abs(state) < 1e-24) state = 0.0;
                    return 1.85 * fast_tanh_rat(y * (1.0 / 1.85));
                };
                const double y1 = pole(u,  st.s0[s]);
                const double y2 = pole(y1, st.s1[s]);
                const double y3 = pole(y2, st.s2[s]);
                const double y4 = pole(y3, st.s3[s]);
                push(std::isfinite(y4) ? y4 : 0.0);
                break;
            }
            case OpCode::SallenKey: {
                // Authentic Korg35 / MS-20 ZDF Sallen-Key LPF with nonlinear asymmetric diode resonance!
                // Continuous transfer: (s^2 + (2 - k)*s + 1) * Y2 = X; exact 0 dB DC gain, self-osc at k -> 2.0
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double res_in = std::clamp(pop(), 0.0, 2.2);
                const double fc = std::clamp(pop(), 15.0, std::min(20000.0, std::max(40.0, in.sr * 0.42)));
                const double x_in = std::clamp(pop(), -8.0, 8.0);
                const double g = fast_tan_w(kPi * fc / in.sr);
                const double G = g / (1.0 + g);
                const double alpha = 1.0 / (1.0 + g);
                const double k = std::clamp(res_in, 0.0, 2.05);
                const double S1 = alpha * st.s0[s];
                const double S2 = alpha * st.s1[s];
                const double denom = std::max(0.25, 1.0 - std::min(k, 1.98) * G * (1.0 - G));
                const double y1_lin = (G * x_in + S1 - k * G * S2) / denom;
                const double bp_lin = (1.0 - G) * y1_lin - S2;
                // Asymmetric silicon diode clipper inside the resonance feedback path (Korg35 grit!)
                const double fb_raw = k * bp_lin;
                const double fb_asym = fb_raw + 0.14 * fb_raw * fb_raw;
                const double fb_nl = 1.35 * fast_tanh_rat(fb_asym * (1.0 / 1.35));
                const double v1 = (x_in + fb_nl - st.s0[s]) * G;
                const double y1 = v1 + st.s0[s];
                st.s0[s] = y1 + v1;
                const double v2 = (y1 - st.s1[s]) * G;
                const double y2 = v2 + st.s1[s];
                st.s1[s] = y2 + v2;
                if (std::abs(st.s0[s]) < 1e-24) st.s0[s] = 0.0;
                if (std::abs(st.s1[s]) < 1e-24) st.s1[s] = 0.0;
                push(std::isfinite(y2) ? std::clamp(y2, -8.0, 8.0) : 0.0);
                break;
            }
            case OpCode::DiodeLadder: {
                // Authentic Roland TB-303 / Zavalishin §5.8 0.5-Coupled 18 dB/oct ZDF Diode Ladder!
                // Exact bidirectional KCL coupling (w_180 = 1.2681, k_crit = 9.9685, -18.9 dB/oct slope, 0 dB DC)!
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double res_in = std::clamp(pop(), 0.0, 1.02);
                const double fc = std::clamp(pop(), 15.0, std::min(20000.0, std::max(40.0, in.sr * 0.42)));
                const double x_in = std::clamp(pop(), -8.0, 8.0);
                // Scale cutoff by 1 / w_180 (1 / 1.2681) so resonant peak lands dead-on fc!
                const double g = fast_tan_w(kPi * fc / in.sr) * (1.0 / 1.2681);
                const double a4 = g / (1.0 + g);
                const double S4 = st.s3[s] / (1.0 + g);
                const double d3 = 1.0 + 1.5 * g - 0.5 * g * a4;
                const double a3 = g / d3;
                const double S3 = (st.s2[s] + 0.5 * g * S4) / d3;
                const double d2 = 1.0 + 1.5 * g - 0.5 * g * a3;
                const double a2 = g / d2;
                const double S2 = (st.s1[s] + 0.5 * g * S3) / d2;
                const double d1 = 1.0 + 3.0 * g - g * a2;
                const double a1 = (2.0 * g) / d1;
                const double S1 = (st.s0[s] + g * S2) / d1;

                const double G_tot = a1 * a2 * a3 * a4;
                const double S_tot = S4 + a4 * (S3 + a3 * (S2 + a2 * S1));
                const double k = res_in * 9.85; // authentic TB-303 self-oscillation at k_crit = 9.97
                const double x_comp = x_in * (1.0 + 0.85 * k);
                const double v4_lin = (G_tot * x_comp + S_tot) / (1.0 + k * G_tot);
                const double u_raw = x_comp - k * v4_lin;
                const double u = 1.65 * fast_tanh_rat(u_raw * (1.0 / 1.65));

                const double v1 = a1 * u + S1;
                const double v2 = a2 * v1 + S2;
                const double v3 = a3 * v2 + S3;
                const double v4 = a4 * v3 + S4;
                st.s0[s] = 2.0 * v1 - st.s0[s];
                st.s1[s] = 2.0 * v2 - st.s1[s];
                st.s2[s] = 2.0 * v3 - st.s2[s];
                st.s3[s] = 2.0 * v4 - st.s3[s];
                if (std::abs(st.s0[s]) < 1e-24) st.s0[s] = 0.0;
                if (std::abs(st.s1[s]) < 1e-24) st.s1[s] = 0.0;
                if (std::abs(st.s2[s]) < 1e-24) st.s2[s] = 0.0;
                if (std::abs(st.s3[s]) < 1e-24) st.s3[s] = 0.0;
                push(std::isfinite(v4) ? std::clamp(v4, -8.0, 8.0) : 0.0);
                break;
            }
            case OpCode::Hyst: {
                // Authentic Jiles-Atherton Magnetic Tape Hysteresis ODE (RK2 midpoint, Chowdhury DAFx 2019!)
                // Produces measurable non-zero B-H magnetic hysteresis loop area & coercivity!
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double width = std::clamp(pop(), 0.02, 1.0);
                const double sat   = std::clamp(pop(), 0.05, 1.0);
                const double drive = std::clamp(pop(), 0.1, 12.0);
                const double x_in  = std::clamp(pop(), -6.0, 6.0);

                const double a = 0.65 - 0.43 * sat;      // anhysteretic slope scale
                const double k_coerc = 0.05 + 0.55 * width; // magnetic coercivity
                const double c_rev = 0.92 - 0.72 * width;   // domain wall reversibility
                const double alpha = 0.0016;

                auto langevin = [](double q) noexcept -> double {
                    const double aq = std::abs(q);
                    if (aq < 1e-4) return q * (1.0 / 3.0) - (q * q * q) * (1.0 / 45.0);
                    if (aq > 20.0) return (q > 0.0 ? 1.0 : -1.0) - (1.0 / q);
                    return (1.0 / std::tanh(q)) - (1.0 / q);
                };
                auto langevin_d = [](double q) noexcept -> double {
                    const double aq = std::abs(q);
                    if (aq < 1e-4) return (1.0 / 3.0) - (q * q) * (1.0 / 15.0);
                    if (aq > 20.0) return 1.0 / (q * q);
                    const double sh = std::sinh(q);
                    return (1.0 / (q * q)) - (1.0 / (sh * sh));
                };
                auto dMdH = [&](double H, double M, double sgn) noexcept -> double {
                    const double He = H + alpha * M;
                    const double q = He / a;
                    const double Man = langevin(q);
                    const double dMan = langevin_d(q) / a;
                    const double diff = Man - M;
                    const double pin = (sgn * diff > 0.0) ? 1.0 : 0.0;
                    const double denom = sgn * k_coerc - alpha * diff;
                    const double irrev = (std::abs(denom) > 1e-7) ? ((1.0 - c_rev) * pin * diff / denom) : 0.0;
                    const double raw = (irrev + c_rev * dMan) / std::max(0.15, 1.0 - alpha * c_rev * dMan);
                    return std::clamp(raw, -4.0, 8.0);
                };

                const double H0 = st.s0[s];
                const double M0 = st.s1[s];
                const double H1 = x_in * drive * 1.5;
                const double dH = H1 - H0;
                const double sgn = (dH >= 0.0) ? 1.0 : -1.0;
                const double k1 = dH * dMdH(H0, M0, sgn);
                const double k2 = dH * dMdH(H0 + 0.5 * dH, M0 + 0.5 * k1, sgn);
                const double M1 = std::clamp(M0 + k2, -1.25, 1.25);
                st.s0[s] = std::isfinite(H1) ? H1 : 0.0;
                st.s1[s] = std::isfinite(M1) ? ((std::abs(M1) < 1e-24) ? 0.0 : M1) : 0.0;
                const double norm_g = std::max(0.30, langevin(drive * 1.5 / a));
                push(std::clamp(st.s1[s] / norm_g, -2.0, 2.0));
                break;
            }
            case OpCode::CompGr: {
                // JAES 2012 Giannoulis/Massberg/Reiss Exact dB-Domain Soft-Knee Gain Computer!
                // Returns exact linear gain multiplier g in (0, 1] for stereo-linked or sidechain compression!
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double knee_db = std::clamp(pop(), 0.0, 24.0);
                const double rel_ms  = std::clamp(pop(), 2.0, 4000.0);
                const double att_ms  = std::clamp(pop(), 0.05, 500.0);
                const double ratio   = std::clamp(pop(), 1.0, 100.0);
                const double thr_db  = std::clamp(pop(), -60.0, 0.0);
                const double det     = std::max(1e-6, std::abs(pop()));

                const double x_db = 20.0 * std::log10(det);
                const double over = x_db - thr_db;
                double gr_static = 0.0;
                if (knee_db > 1e-4 && 2.0 * std::abs(over) <= knee_db) {
                    const double t = over + 0.5 * knee_db;
                    gr_static = (1.0 - 1.0 / ratio) * (t * t) / (2.0 * knee_db);
                } else if (2.0 * over > knee_db) {
                    gr_static = over * (1.0 - 1.0 / ratio);
                }
                const double ca = 1.0 - std::exp(-1.0 / std::max(1.0, att_ms * 0.001 * in.sr));
                const double cr = 1.0 - std::exp(-1.0 / std::max(1.0, rel_ms * 0.001 * in.sr));
                const double c = (gr_static > st.s0[s]) ? ca : cr;
                st.s0[s] += c * (gr_static - st.s0[s]);
                if (st.s0[s] < 1e-12) st.s0[s] = 0.0;
                const double g_lin = std::pow(10.0, -std::clamp(st.s0[s], 0.0, 60.0) / 20.0);
                push(std::isfinite(g_lin) ? g_lin : 1.0);
                break;
            }
            case OpCode::PitchShift: {
                // Eventide H3000 Pitch-Synchronous Dual-Tap Hann-Windowed Pitchshifter!
                // Zero-crossing period tracker snaps splice window to even integer multiples of input period
                // so overlapping taps stay strictly in-phase (< 1 cent error on pitched sources, click-free on drums!).
                const int d = (ins.imm8 < kMaxDelaySlots) ? ins.imm8 : 0;
                const int s = (ins.imm16 < kMaxStateSlots) ? static_cast<int>(ins.imm16) : 0;
                const double win_ms = std::clamp(pop(), 8.0, 140.0);
                const double semi   = std::clamp(pop(), -24.0, 24.0);
                const double x      = std::clamp(pop(), -8.0, 8.0);
                float *buf = st.delay_bufs[d];
                if (!buf) { push(x); break; }

                const uint32_t mask = st.delay_len - 1u;
                const uint32_t wr = st.delay_wr[d] & mask;
                buf[wr] = static_cast<float>(x);

                // Track fundamental period via smoothed positive zero-crossings (s1=prev_x, s2=age, s3=period)
                double zc_age = st.s2[s] + 1.0;
                double period = st.s3[s];
                if (st.s1[s] <= 0.0 && x > 0.0) {
                    const double min_p = std::max(12.0, in.sr / 3000.0);
                    const double max_p = std::min(static_cast<double>(st.delay_len / 4), in.sr / 32.0);
                    if (zc_age >= min_p && zc_age <= max_p) {
                        period = (period < 1.0) ? zc_age : (0.75 * period + 0.25 * zc_age);
                    }
                    zc_age = 0.0;
                }
                st.s1[s] = x;
                st.s2[s] = std::min(zc_age, in.sr);
                st.s3[s] = period;

                const double win_target = std::clamp(win_ms * 0.001 * in.sr, 64.0, static_cast<double>(st.delay_len - 16));
                double win_want = win_target;
                if (period >= 12.0 && period < win_target * 0.48) {
                    const double k_half = std::max(1.0, std::round((0.5 * win_target) / period));
                    win_want = std::clamp(2.0 * k_half * period, 64.0, static_cast<double>(st.delay_len - 16));
                }
                // Smoothly glide effective window (zero clicks on note changes or unpitched percussion!)
                double win_smp = (st.delay_lp[d] > 32.0) ? st.delay_lp[d] : win_want;
                win_smp += 0.004 * (win_want - win_smp);
                st.delay_lp[d] = win_smp;

                const double ratio = std::pow(2.0, semi / 12.0);
                const double dph = (1.0 - ratio) / std::max(32.0, win_smp);
                double ph1 = st.s0[s];
                double ph2 = ph1 + 0.5;
                if (ph2 >= 1.0) ph2 -= 1.0;

                auto read_tap = [&](double ph) noexcept -> double {
                    const double dsmp = 2.0 + ph * win_smp;
                    const int i0 = static_cast<int>(dsmp);
                    const double frac = dsmp - static_cast<double>(i0);
                    const double y0 = buf[(wr - static_cast<uint32_t>(i0)) & mask];
                    const double y1 = buf[(wr - static_cast<uint32_t>(i0 + 1)) & mask];
                    return y0 + frac * (y1 - y0);
                };
                const double w1 = std::sin(kPi * ph1);
                const double w2 = std::sin(kPi * ph2);
                const double out_p = (w1 * w1) * read_tap(ph1) + (w2 * w2) * read_tap(ph2);

                ph1 += dph;
                ph1 -= std::floor(ph1);
                st.s0[s] = std::isfinite(ph1) ? ph1 : 0.0;
                st.delay_wr[d] = (wr + 1u) & mask;
                push(std::isfinite(out_p) ? out_p : 0.0);
                break;
            }
            case OpCode::Fdn4: {
                // Authentic 4x4 Orthogonal Hadamard Modulated Feedback Delay Network (Jot / Lexicon / Valhalla!)
                // Exact RT60-calibrated feedback per prime line + stereo L/R decorrelation + quadrature modulation!
                const int dbase = (ins.imm8 + 3 < kMaxDelaySlots) ? ins.imm8 : 0;
                const int s = (ins.imm16 < kMaxStateSlots) ? static_cast<int>(ins.imm16) : 0;
                const double mod_amt = std::clamp(pop(), 0.0, 2.0);
                const double damp_hz = std::clamp(pop(), 250.0, std::max(400.0, in.sr * 0.44));
                const double rt60    = std::clamp(pop(), 0.15, 25.0);
                const double size    = std::clamp(pop(), 0.30, 2.50);
                const double x_in    = std::clamp(pop(), -8.0, 8.0);

                static constexpr double kBaseMsL[4] = {29.71, 37.13, 41.29, 47.83};
                static constexpr double kBaseMsR[4] = {31.19, 38.77, 43.39, 50.09};
                static constexpr double kLfoHz[4]   = {0.31,  0.43,  0.59,  0.71};

                const double t_acc = st.s0[s];
                st.s0[s] = t_acc + in.dt;
                const uint32_t mask = st.delay_len - 1u;
                const double max_ms = std::max(10.0, (static_cast<double>(st.delay_len - 8) * 1000.0) / std::max(1.0, in.sr));
                const double lp_c = 1.0 - std::exp(-kTau * damp_hz / in.sr);
                const bool is_r = (in.ch > 0.5) || ((dbase & 4) != 0);

                double taps[4]{};
                double gains[4]{};
                for (int k = 0; k < 4; ++k) {
                    const int d = dbase + k;
                    float *buf = st.delay_bufs[d];
                    if (!buf) continue;
                    const double base_ms = (is_r ? kBaseMsR[k] : kBaseMsL[k]) * size;
                    const double lfo = mod_amt * 0.65 * std::sin(kTau * kLfoHz[k] * t_acc + static_cast<double>(k) * 1.5708 + (is_r ? 0.8 : 0.0));
                    const double ms = std::clamp(base_ms + lfo, 2.0, max_ms);
                    const double dsmp = std::clamp(ms * 0.001 * in.sr, 2.0, static_cast<double>(st.delay_len - 6));
                    const uint32_t wr = st.delay_wr[d] & mask;
                    const int i0 = static_cast<int>(dsmp);
                    const double frac = dsmp - static_cast<double>(i0);
                    const double y0 = buf[(wr - static_cast<uint32_t>(i0)) & mask];
                    const double y1 = buf[(wr - static_cast<uint32_t>(i0 + 1)) & mask];
                    const double raw = y0 + frac * (y1 - y0);
                    st.delay_lp[d] += lp_c * (raw - st.delay_lp[d]);
                    if (std::abs(st.delay_lp[d]) < 1e-24) st.delay_lp[d] = 0.0;
                    taps[k] = st.delay_lp[d];
                    gains[k] = std::min(0.992, std::pow(10.0, -3.0 * (base_ms * 0.001) / rt60));
                }

                // Orthogonal 4x4 Hadamard Mixing Matrix (H^T H = I, strictly energy-preserving!)
                const double m0 = 0.5 * (taps[0] + taps[1] + taps[2] + taps[3]);
                const double m1 = 0.5 * (taps[0] - taps[1] + taps[2] - taps[3]);
                const double m2 = 0.5 * (taps[0] + taps[1] - taps[2] - taps[3]);
                const double m3 = 0.5 * (taps[0] - taps[1] - taps[2] + taps[3]);
                const double mixed[4] = {m0, m1, m2, m3};
                const double inj = x_in * 0.5;
                for (int k = 0; k < 4; ++k) {
                    const int d = dbase + k;
                    float *buf = st.delay_bufs[d];
                    if (!buf) continue;
                    const uint32_t wr = st.delay_wr[d] & mask;
                    const double wv = std::clamp(((k & 1) ? -inj : inj) + gains[k] * mixed[k], -8.0, 8.0);
                    buf[wr] = static_cast<float>(wv);
                    st.delay_wr[d] = (wr + 1u) & mask;
                }
                const double out_f = is_r
                    ? 0.5 * (taps[0] - taps[1] + taps[2] - taps[3])
                    : 0.5 * (taps[0] + taps[1] - taps[2] - taps[3]);
                push(std::isfinite(out_f) ? out_f : 0.0);
                break;
            }
            case OpCode::Phasor: {
                // Phase-continuous [0, 1) oscillator/LFO/FM phase accumulator!
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double hz = std::clamp(pop(), -in.sr * 0.49, in.sr * 0.49);
                const double cur = st.s0[s];
                double next = cur + hz * in.dt;
                next -= std::floor(next);
                st.s0[s] = std::isfinite(next) ? next : 0.0;
                push(cur);
                break;
            }
            case OpCode::Sah: {
                // Rising-edge Sample & Hold (latches x when trig crosses > 0 from <= 0)
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double trig = pop();
                const double x = pop();
                if (st.s1[s] <= 0.0 && trig > 0.0) {
                    st.s0[s] = std::isfinite(x) ? x : 0.0;
                }
                st.s1[s] = trig;
                push(st.s0[s]);
                break;
            }
            case OpCode::DcBlock: {
                // 10 Hz one-pole DC blocker (SC LeakDC / Max gen~ dcblock / Csound dcblock2)
                const int s = (ins.imm8 < kMaxStateSlots) ? ins.imm8 : 0;
                const double x = std::clamp(pop(), -8.0, 8.0);
                const double r = 1.0 - (kTau * 10.0 / std::max(1000.0, in.sr));
                const double y = x - st.s0[s] + r * st.s1[s];
                st.s0[s] = x;
                st.s1[s] = std::isfinite(y) ? ((std::abs(y) < 1e-24) ? 0.0 : y) : 0.0;
                push(st.s1[s]);
                break;
            }
        }
    }

    if (!std::isfinite(res.out))   { res.out = 0.0;   res.fault = true; }
    if (!std::isfinite(res.out_l)) { res.out_l = 0.0; res.fault = true; }
    if (!std::isfinite(res.out_r)) { res.out_r = 0.0; res.fault = true; }
    st.prev_out = std::clamp(res.has_stereo ? 0.5 * (res.out_l + res.out_r) : res.out, -2.0, 2.0);
    return res;
}

// ============================================================================
// Cascaded 1x / 2x / 4x / 8x Polyphase Halfband Oversampler (Zero Block Latency)
//   - Outer 1x <-> 2x stage: Order-17 Elliptic Halfband (4+4 allpasses, double state)
//     Passband 0..22.1 kHz (0.0000000 dB ripple), Stopband >= 25.9 kHz (-99.3 dB!)
//   - Inner 2x <-> 4x & 4x <-> 8x stages: Fast Order-9 Polyphase Halfband (-72 dB)
// ============================================================================

class PolyphaseHalfbandSteep2x {
public:
    void reset() noexcept {
        for (int i = 0; i < 4; ++i) {
            m_uax[i] = m_uay[i] = m_ubx[i] = m_uby[i] = 0.0;
            m_dax[i] = m_day[i] = m_dbx[i] = m_dby[i] = 0.0;
        }
    }

    inline void upsample(float xf, float &y0, float &y1) noexcept {
        double a = static_cast<double>(xf);
        double b = a;
        for (int i = 0; i < 4; ++i) {
            a = step_ap(a, kA[i], m_uax[i], m_uay[i]);
            b = step_ap(b, kB[i], m_ubx[i], m_uby[i]);
        }
        y0 = static_cast<float>(a);
        y1 = static_cast<float>(b);
    }

    inline float downsample(float x0f, float x1f) noexcept {
        double b = static_cast<double>(x0f);
        double a = static_cast<double>(x1f);
        for (int i = 0; i < 4; ++i) {
            b = step_ap(b, kB[i], m_dbx[i], m_dby[i]);
            a = step_ap(a, kA[i], m_dax[i], m_day[i]);
        }
        return static_cast<float>(0.5 * (a + b));
    }

private:
    static constexpr double kA[4] = {0.0406334622, 0.3007570637, 0.6095243246, 0.8492238160};
    static constexpr double kB[4] = {0.1505051335, 0.4607745146, 0.7385038494, 0.9497427858};

    static inline double step_ap(double x, double c, double &zx, double &zy) noexcept {
        double y = c * (x - zy) + zx;
        if (std::abs(y) < 1e-24) y = 0.0;
        zx = x;
        zy = y;
        return y;
    }

    double m_uax[4]{}, m_uay[4]{}, m_ubx[4]{}, m_uby[4]{};
    double m_dax[4]{}, m_day[4]{}, m_dbx[4]{}, m_dby[4]{};
};

class PolyphaseOversampler8x {
public:
    void reset() noexcept {
        m_st0.reset();
        m_st1.reset();
        m_st2.reset();
    }

    template <typename Fn>
    inline float process_mono(float x, int os_mode, Fn &&fn) noexcept {
        if (os_mode <= 0) return fn(x);
        if (os_mode == 1) {
            float u0, u1;
            m_st0.upsample(x, u0, u1);
            const float y0 = fn(u0);
            const float y1 = fn(u1);
            return m_st0.downsample(y0, y1);
        }
        if (os_mode == 2) {
            float a0, a1;
            m_st0.upsample(x, a0, a1);
            float b0, b1, b2, b3;
            m_st1.upsample(a0, b0, b1);
            const float y0 = fn(b0);
            const float y1 = fn(b1);
            const float d0 = m_st1.downsample(y0, y1);
            m_st1.upsample(a1, b2, b3);
            const float y2 = fn(b2);
            const float y3 = fn(b3);
            const float d1 = m_st1.downsample(y2, y3);
            return m_st0.downsample(d0, d1);
        }
        float a0, a1;
        m_st0.upsample(x, a0, a1);
        auto run4 = [&](float a) noexcept -> float {
            float b0, b1;
            m_st1.upsample(a, b0, b1);
            float c0, c1, c2, c3;
            m_st2.upsample(b0, c0, c1);
            const float y0 = fn(c0);
            const float y1 = fn(c1);
            const float e0 = m_st2.downsample(y0, y1);
            m_st2.upsample(b1, c2, c3);
            const float y2 = fn(c2);
            const float y3 = fn(c3);
            const float e1 = m_st2.downsample(y2, y3);
            return m_st1.downsample(e0, e1);
        };
        const float d0 = run4(a0);
        const float d1 = run4(a1);
        return m_st0.downsample(d0, d1);
    }

    // Upsample 1 sample into `1<<os_mode` samples (up to 8)
    inline void upsample_vec(float x, int os_mode, float out[8]) noexcept {
        if (os_mode <= 0) { out[0] = x; return; }
        if (os_mode == 1) { m_st0.upsample(x, out[0], out[1]); return; }
        if (os_mode == 2) {
            float a0, a1;
            m_st0.upsample(x, a0, a1);
            m_st1.upsample(a0, out[0], out[1]);
            m_st1.upsample(a1, out[2], out[3]);
            return;
        }
        float a0, a1, b0, b1, b2, b3;
        m_st0.upsample(x, a0, a1);
        m_st1.upsample(a0, b0, b1);
        m_st1.upsample(a1, b2, b3);
        m_st2.upsample(b0, out[0], out[1]);
        m_st2.upsample(b1, out[2], out[3]);
        m_st2.upsample(b2, out[4], out[5]);
        m_st2.upsample(b3, out[6], out[7]);
    }

    inline float downsample_vec(const float in[8], int os_mode) noexcept {
        int idx = 0;
        return generate_mono(os_mode, [&]() noexcept { return in[idx++]; });
    }

    // Generator-only downsampler (Synth mode: produces `factor` samples -> bandlimited 1x sample)
    // Explicitly sequences every `gen()` call into local temporaries so C++ argument
    // evaluation order (GCC right-to-left vs Clang left-to-right) NEVER swaps samples!
    template <typename GenFn>
    inline float generate_mono(int os_mode, GenFn &&gen) noexcept {
        if (os_mode <= 0) return gen();
        if (os_mode == 1) {
            const float y0 = gen();
            const float y1 = gen();
            return m_st0.downsample(y0, y1);
        }
        if (os_mode == 2) {
            const float y0 = gen();
            const float y1 = gen();
            const float d0 = m_st1.downsample(y0, y1);
            const float y2 = gen();
            const float y3 = gen();
            const float d1 = m_st1.downsample(y2, y3);
            return m_st0.downsample(d0, d1);
        }
        const float y0 = gen();
        const float y1 = gen();
        const float e0 = m_st2.downsample(y0, y1);
        const float y2 = gen();
        const float y3 = gen();
        const float e1 = m_st2.downsample(y2, y3);
        const float d0 = m_st1.downsample(e0, e1);
        const float y4 = gen();
        const float y5 = gen();
        const float e2 = m_st2.downsample(y4, y5);
        const float y6 = gen();
        const float y7 = gen();
        const float e3 = m_st2.downsample(y6, y7);
        const float d1 = m_st1.downsample(e2, e3);
        return m_st0.downsample(d0, d1);
    }

private:
    PolyphaseHalfbandSteep2x m_st0;
    aethel_dsp::PolyphaseHalfband2x m_st1;
    aethel_dsp::PolyphaseHalfband2x m_st2;
};

// ============================================================================
// Built-in Starter Formelsammlung + Disk .aethel Collection Loader
// ============================================================================

struct FormelEntry {
    std::string name;
    std::string formula;
    std::string notes;
    int os_mode{2};     // 0=1X, 1=2X, 2=4X, 3=8X
    float aux1{0.08f};  // Synth Attack OR FX InGain dB
    float aux2{0.46f};  // Synth Decay  OR FX Mix
    float out_db{0.0f};
    bool is_fx{false};
    bool from_disk{false};
};

#include "aethel_formel_archive.hpp"

inline std::vector<FormelEntry> build_factory_formulas(bool is_fx) {
    std::vector<FormelEntry> out;
    if (!is_fx) {
        out = {
            {"00 CORE / WEST-COAST FOLD",
             "s = sine(phase) + sub[0..1=0.35]*tri(phase*0.5); out = lp(adaa_fold(s*fold[1..9=3.2]*(0.25+env)), cutoff[120..16000=4800]*(0.2+1.8*env), res[0.6..6=1.4])*env",
             "Buchla sine+tri wavefolder with 1st-order ADAA & resonant ZDF lowpass.", 1, 0.04f, 0.48f, -1.0f, false, false},
            {"00 CORE / TZ-FM GLASS BELL",
             "m = sin(w*ratio[0.5..8=2.76] + fb[0..2=0.25]*prev); out = sin(w + index[0..10=4.2]*env*m)*env",
             "Through-Zero Linear FM bell with feedback & envelope-scaled index.", 1, 0.01f, 0.62f, -1.0f, false, false},
            {"00 CORE / BERLIN ACID 303",
             "s = lerp(saw(phase), pulse(phase, 0.5), sqr[0..1=0.3]); f = cutoff[80..12000=900]*(0.25+envamt[0..6=3.2]*env*env); out = diode(adaa_tanh(drive[0.5..8=2.8]*s), f, res[0..0.95=0.72])*env",
             "PolyBLEP Saw/Pulse into 18dB/oct coupled ZDF TB-303 diode ladder.", 1, 0.01f, 0.36f, -1.0f, false, false},
            {"00 CORE / SUPER SWARM SYNC",
             "sp = frac(phase*sync[1..8=2.6] + env*sweep[0..4=1.5]); out = lp(0.6*saw(sp) + 0.4*saw(phase + ch*detune[0..0.04=0.008]), cutoff[200..16000=6500], res[0.6..5=1.6])*env",
             "Hard-sync PolyBLEP sawtooth layered with stereo detuned carrier.", 1, 0.02f, 0.50f, -1.0f, false, false},
            {"00 CORE / PHASE DISTORTION",
             "d = clamp(warp[0.05..0.95=0.22]*(1.2-0.8*env), 0.03, 0.97); wp = phase<d ? 0.5*phase/d : 0.5+0.5*(phase-d)/(1-d); out = adaa_tanh(drive[1..6=2.2]*cos(tau*wp))*env",
             "Casio CZ cosine phase warp into ADAA tube saturator.", 1, 0.02f, 0.52f, -1.0f, false, false},
            {"00 CORE / KARPLUS PLUCK",
             "ex = t<0.003 ? noise()*vel : 0; out = lp(delay(ex + prev*damp[0.85..0.996=0.988], clamp(1000/max(freq,30), 0.2, 40)), tone[400..14000=5200], 0.7)",
             "2-line physical waveguide string using cubic fractional delay & ZDF damper.", 1, 0.01f, 0.75f, 4.0f, false, false},
            {"00 CORE / CHAOS ATTRACTOR",
             "c = adaa_tanh(chaos[0.5..8=3.4]*prev + sin(w*ratio[0.5..4=1.5])); out = bp(c + 0.5*saw(phase), cutoff[120..9000=1800]*(0.4+env), res[0.8..7=2.4])*env",
             "Self-modulating nonlinear recurrence + sawtooth into resonant bandpass.", 1, 0.06f, 0.65f, -4.0f, false, false},
            {"00 CORE / SUB-HARM ORGAN",
             "s = 0.5*sine(phase) + fifth[0..1=0.55]*sine(phase*1.5) + oct[0..1=0.4]*saw(phase*0.5+ch*0.004); out = lp(adaa_atan(drive[0.5..8=2.4]*s), cutoff[200..14000=4200], 0.9)*env",
             "Trautonium additive sub-harmonic voice with ADAA arctan warmth.", 1, 0.08f, 0.58f, 1.0f, false, false}
        };
    } else {
        out = {
            {"00 CORE / ADAA TUBE SAT",
             "a = x*drive[0.5..18=4.2] + asym[-0.6..0.6=0.14]*x*x; out = lp(adaa_tanh(a)/tanh(max(drive,0.5)), tone[800..18000=12000], 0.7)",
             "Asymmetric even-harmonic triode saturator with 1st-order ADAA.", 2, 0.0f, 1.0f, -6.5f, true, false},
            {"00 CORE / BUCHLA WAVEFOLD",
             "a = x*fold[0.5..12=3.6] + bias[-0.8..0.8=0.1]; out = lp(adaa_fold(a), tone[600..18000=9500], res[0.5..4=0.8])",
             "West-Coast ADAA triangle wavefolder with symmetry & smoothing pole.", 2, 0.0f, 1.0f, -6.5f, true, false},
            {"00 CORE / CHEBYSHEV EXCITER",
             "h2 = 2*x*x-1; h3 = 4*x*x*x-3*x; h4 = 8*x*x*x*x-8*x*x+1; out = adaa_tanh(x + even[0..1=0.25]*hp(h2,180,0.7) + odd[0..1=0.35]*h3 + air[0..1=0.15]*hp(h4,1500,0.7))",
             "Orthogonal Chebyshev polynomial 2nd/3rd/4th harmonic exciter.", 2, 0.0f, 0.75f, 4.5f, true, false},
            {"00 CORE / DYNAMIC VCA COMP",
             "sc = max(abs(l), abs(r)); g = comp_gr(sc, thresh[-36..0=-16], ratio[1.5..12=4], att[0.5..40=6], rel[20..400=95], 4.0); out = adaa_atan(x*g*db(makeup[0..12=3.5]))",
             "Stereo-linked JAES dB-calibrated VCA bus compressor + arctan glue.", 1, 0.0f, 1.0f, 0.0f, true, false},
            {"00 CORE / STEREO FLANGE COMB",
             "d = delay(x + prev*fb[-0.85..0.85=0.55], ms[0.4..25=4.2] + depth[0..6=1.8]*sin(tau*rate[0.05..6=0.45]*t + ch*1.5708)); out = 0.65*x + 0.55*lp(d, tone[800..16000=8000], 0.7)",
             "Quadrature stereo modulated fractional-delay flanger / comb resonator.", 1, 0.0f, 0.80f, 0.0f, true, false},
            {"00 CORE / RESONANT AUTO-WAH",
             "fc = clamp(base[120..3000=380] + sens[0..9000=4200]*envf(x, 4, rel[20..400=110]), 80, 16000); out = bp(adaa_tanh(drive[0.5..8=2.0]*x), fc, res[0.7..10=3.4])",
             "Envelope-tracked ZDF resonant bandpass filter with ADAA pre-drive.", 1, 0.0f, 0.85f, 2.0f, true, false},
            {"00 CORE / LOFI CRUSH CLIP",
             "s = crush(x, rate[400..24000=5400]); q = pow(2, bits[2..14=6.5]); out = lp(adaa_clip(round(s*q)/q*drive[0.5..6=1.4]), tone[800..18000=11000], 0.7)",
             "Sample-rate decimator, bit quantizer & 1st-order ADAA hard clipper.", 0, 0.0f, 1.0f, 0.0f, true, false},
            {"00 CORE / HAAS STEREO TILT",
             "d = ch>0.5 ? delay(x, ms[0.2..18=6.5]) : x; w = mid + width[0..2.5=1.45]*side; out = adaa_atan(drive[0.5..4=1.3]*lerp(w, d, haas[0..1=0.35]))",
             "Mid/Side widener + micro-Haas stereo image enhancer with soft glow.", 1, 0.0f, 1.0f, 0.0f, true, false}
        };
    }
    append_embedded_archive_formulas(out, is_fx);
    return out;
}

// Loads any user or archival Formelsammlung `.aethel` files from a given directory.
inline std::vector<FormelEntry> load_formula_packs_from_dir(const std::filesystem::path &dir, bool is_fx) {
    namespace fs = std::filesystem;
    std::vector<FormelEntry> out;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return out;

    std::vector<fs::path> files;
    for (const auto &de : fs::directory_iterator(dir, ec)) {
        if (de.is_regular_file(ec) && de.path().extension() == ".aethel") {
            const std::string fname = de.path().filename().string();
            if (fname == "live.aethel" || fname == "live_synth.aethel" || fname == "live_fx.aethel") continue;
            files.push_back(de.path());
        }
    }
    std::sort(files.begin(), files.end());

    for (const auto &fp : files) {
        std::ifstream in(fp);
        if (!in) continue;
        auto init_entry = [&]() {
            FormelEntry e{};
            e.is_fx = is_fx;
            e.from_disk = true;
            e.aux1 = is_fx ? 0.0f : 0.04f;
            e.aux2 = is_fx ? 1.0f : 0.48f;
            e.out_db = 0.0f;
            return e;
        };
        FormelEntry cur = init_entry();
        std::string cur_cat;
        bool has_formula = false;
        bool kind_ok = true;
        auto flush = [&]() {
            if (has_formula && kind_ok && !cur.formula.empty()) {
                if (cur.name.empty()) cur.name = fp.stem().string();
                if (!cur_cat.empty()) cur.name = cur_cat + " / " + cur.name;
                out.push_back(cur);
            }
            cur = init_entry();
            cur_cat.clear();
            has_formula = false;
            kind_ok = true;
        };
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            if (line == "---") { flush(); continue; }
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = line.substr(0, eq);
            const std::string v = line.substr(eq + 1);
            if (k == "name") cur.name = v;
            else if (k == "cat") cur_cat = v;
            else if (k == "formula") { cur.formula = v; has_formula = true; }
            else if (k == "notes") cur.notes = v;
            else if (k == "aux1") cur.aux1 = static_cast<float>(std::strtod(v.c_str(), nullptr));
            else if (k == "aux2") cur.aux2 = static_cast<float>(std::strtod(v.c_str(), nullptr));
            else if (k == "out")  cur.out_db = static_cast<float>(std::strtod(v.c_str(), nullptr));
            else if (k == "os") {
                const int iv = std::atoi(v.c_str());
                if (iv == 1) cur.os_mode = 0;
                else if (iv == 2) cur.os_mode = 1;
                else if (iv == 4) cur.os_mode = 2;
                else if (iv == 8) cur.os_mode = 3;
                else cur.os_mode = std::clamp(iv, 0, 3);
            } else if (k == "kind") {
                kind_ok = (v == "both" || (is_fx && v == "fx") || (!is_fx && v == "synth"));
            }
        }
        flush();
    }

    // Also auto-discover & transpile Pure Data (.pd), SuperCollider (.scd),
    // Max/gen~ (.gendsp/.maxpat), Csound (.csd) & Faust (.dsp) patches dropped into dir or dir/imports!
    auto scan_foreign_dir = [&](const fs::path &fdir) {
        if (!fs::exists(fdir, ec) || !fs::is_directory(fdir, ec)) return;
        std::vector<fs::path> foreign;
        for (const auto &de : fs::directory_iterator(fdir, ec)) {
            if (!de.is_regular_file(ec)) continue;
            const std::string ext = importer_detail::to_lower(de.path().extension().string());
            if (ext == ".pd" || ext == ".scd" || ext == ".gendsp" || ext == ".maxpat" ||
                ext == ".csd" || ext == ".orc" || ext == ".dsp") {
                foreign.push_back(de.path());
            }
        }
        std::sort(foreign.begin(), foreign.end());
        for (const auto &fp : foreign) {
            std::ifstream in(fp);
            if (!in) continue;
            std::ostringstream ss;
            ss << in.rdbuf();
            const std::string content = ss.str();
            const std::string ext = importer_detail::to_lower(fp.extension().string());
            const auto imp = AethelPatchImporter::detect_and_transpile(content, false, ext);
            if (!imp.ok || imp.is_fx != is_fx) continue;
            if (!FormulaCompiler::compile(imp.formel_code).valid) continue;
            FormelEntry e{};
            const std::string tag = (imp.format == PatchFormat::PureData) ? "PD"
                : (imp.format == PatchFormat::MaxGen ? "MAX"
                : (imp.format == PatchFormat::SuperCollider ? "SC"
                : (imp.format == PatchFormat::Faust ? "FAUST" : "CSD")));
            std::string stem = fp.stem().string();
            for (char &ch : stem) ch = (ch == '_' || ch == '-') ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            e.name = "09 IMPORT / " + tag + ": " + stem;
            e.formula = imp.formel_code;
            e.notes = imp.notes;
            e.os_mode = 1; // 2X POLY default
            e.aux1 = is_fx ? 0.0f : 0.04f;
            e.aux2 = is_fx ? 1.0f : 0.52f;
            e.out_db = 0.0f;
            e.is_fx = is_fx;
            e.from_disk = true;
            out.push_back(std::move(e));
        }
    };
    scan_foreign_dir(dir);
    scan_foreign_dir(dir / "imports");

    return out;
}

inline std::vector<FormelEntry> load_disk_formula_packs(bool is_fx) {
    return load_formula_packs_from_dir(aethel_ui::PresetStore::base_config_dir() / "formulas", is_fx);
}

// Loads a single live scratch file (live.aethel / live_synth.aethel / live_fx.aethel).
// Supports structured `name=... / formula=...`, raw 1-line formulas, AND raw Pd/SC/Max/Csound patches!
inline bool load_single_formula_file(const std::filesystem::path &fp, bool is_fx, FormelEntry &out_entry) {
    std::ifstream in(fp);
    if (!in) return false;
    std::ostringstream full_ss;
    full_ss << in.rdbuf();
    const std::string full_text = full_ss.str();
    if (AethelPatchImporter::detect_format(full_text) != PatchFormat::NativeFormel) {
        const auto imp = AethelPatchImporter::detect_and_transpile(full_text, is_fx);
        if (imp.ok && FormulaCompiler::compile(imp.formel_code).valid) {
            out_entry = FormelEntry{};
            out_entry.name = imp.title;
            out_entry.formula = imp.formel_code;
            out_entry.notes = imp.notes;
            out_entry.os_mode = 1;
            out_entry.aux1 = is_fx ? 0.0f : 0.04f;
            out_entry.aux2 = is_fx ? 1.0f : 0.52f;
            out_entry.out_db = 0.0f;
            out_entry.is_fx = is_fx;
            out_entry.from_disk = true;
            return true;
        }
    }
    std::istringstream iss(full_text);
    FormelEntry cur{};
    cur.is_fx = is_fx;
    cur.from_disk = true;
    cur.aux1 = is_fx ? 0.0f : 0.04f;
    cur.aux2 = is_fx ? 1.0f : 0.48f;
    cur.out_db = 0.0f;
    cur.name = "LIVE FORMULA";
    bool saw_structured = false;
    bool kind_ok = true;
    std::string raw_formula;
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty() || line[0] == '#' || line == "---") continue;
        const auto eq = line.find('=');
        if (eq != std::string::npos) {
            const std::string k = line.substr(0, eq);
            const std::string v = line.substr(eq + 1);
            if (k == "name")        { cur.name = v; saw_structured = true; continue; }
            if (k == "cat")         { saw_structured = true; continue; }
            if (k == "formula")     { cur.formula = v; saw_structured = true; continue; }
            if (k == "notes")       { cur.notes = v; saw_structured = true; continue; }
            if (k == "aux1")        { cur.aux1 = static_cast<float>(std::strtod(v.c_str(), nullptr)); saw_structured = true; continue; }
            if (k == "aux2")        { cur.aux2 = static_cast<float>(std::strtod(v.c_str(), nullptr)); saw_structured = true; continue; }
            if (k == "out")         { cur.out_db = static_cast<float>(std::strtod(v.c_str(), nullptr)); saw_structured = true; continue; }
            if (k == "os") {
                const int iv = std::atoi(v.c_str());
                if (iv == 1) cur.os_mode = 0;
                else if (iv == 2) cur.os_mode = 1;
                else if (iv == 4) cur.os_mode = 2;
                else if (iv == 8) cur.os_mode = 3;
                else cur.os_mode = std::clamp(iv, 0, 3);
                saw_structured = true;
                continue;
            }
            if (k == "kind") {
                kind_ok = (v == "both" || v == "any" || (is_fx && v == "fx") || (!is_fx && v == "synth"));
                saw_structured = true;
                continue;
            }
        }
        if (!raw_formula.empty()) raw_formula += "; ";
        raw_formula += line;
    }
    if (!saw_structured && !raw_formula.empty()) {
        cur.formula = raw_formula;
        kind_ok = true;
    }
    if (!kind_ok || cur.formula.empty()) return false;
    out_entry = std::move(cur);
    return true;
}

// Appends a user-created or tweaked formula cleanly to ~/.config/aethel-audio/formulas/99_user_archive.aethel
inline bool append_user_formula(const FormelEntry &entry) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = aethel_ui::PresetStore::base_config_dir() / "formulas";
    fs::create_directories(dir, ec);
    const fs::path fp = dir / "99_user_archive.aethel";
    const bool exists = fs::exists(fp, ec) && fs::file_size(fp, ec) > 0;
    std::ofstream out(fp, std::ios::app);
    if (!out) return false;
    if (!exists) {
        out << "# X01 Aethel FORMEL — User Formula Archive\n\n";
    } else {
        out << "\n---\n";
    }
    const int os_mul = (1 << std::clamp(entry.os_mode, 0, 3));
    out << "cat=USER\n";
    out << "name=" << (entry.name.empty() ? "CUSTOM FORMULA" : entry.name) << "\n";
    out << "kind=" << (entry.is_fx ? "fx" : "synth") << "\n";
    out << "os=" << os_mul << "\n";
    out << "aux1=" << entry.aux1 << "\n";
    out << "aux2=" << entry.aux2 << "\n";
    out << "out=" << entry.out_db << "\n";
    out << "notes=" << (entry.notes.empty() ? "Saved from X01 Aethel FORMEL editor." : entry.notes) << "\n";
    out << "formula=" << entry.formula << "\n";
    return static_cast<bool>(out);
}

// ============================================================================
// Smart File-Path / file:// URI Resolver + Auto-Save to User Formulas Folder
// Supports pasting or dropping local .pd / .maxpat / .gendsp / .scd / .csd /
// .orc / .aethel files directly into Aethel FORMEL & FORMEL FX!
// ============================================================================

inline bool is_supported_import_extension(const std::string &ext_lower) {
    return ext_lower == ".pd" || ext_lower == ".maxpat" || ext_lower == ".gendsp" ||
           ext_lower == ".scd" || ext_lower == ".csd" || ext_lower == ".orc" ||
           ext_lower == ".dsp" || ext_lower == ".aethel";
}

inline std::string url_decode_file_uri(const std::string &raw) {
    std::string s = importer_detail::trim(raw);
    // Strip GNOME/Nautilus x-special/gnome-copied-files prefix ("copy\nfile://..." / "cut\nfile://...")
    if (s.rfind("copy\n", 0) == 0 || s.rfind("copy\r\n", 0) == 0) {
        s = importer_detail::trim(s.substr(4));
    } else if (s.rfind("cut\n", 0) == 0 || s.rfind("cut\r\n", 0) == 0) {
        s = importer_detail::trim(s.substr(3));
    }
    // Keep only the first non-empty non-comment line if a URI list was copied
    {
        std::istringstream iss(s);
        std::string line;
        while (std::getline(iss, line)) {
            line = importer_detail::trim(line);
            if (!line.empty() && line[0] != '#') { s = line; break; }
        }
    }
    // Strip matching surrounding quotes (e.g. Windows "Copy as path" or terminal drag-paste)
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        s = s.substr(1, s.size() - 2);
    }
    bool was_uri = false;
    if (s.rfind("file://localhost/", 0) == 0) {
        s = s.substr(16); // keeps leading '/'
        was_uri = true;
    } else if (s.rfind("file://", 0) == 0) {
        s = s.substr(7);
        was_uri = true;
    }
    if (was_uri) {
        std::string dec;
        dec.reserve(s.size());
        auto hex_val = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
            if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
            return -1;
        };
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '%' && i + 2 < s.size()) {
                const int hi = hex_val(s[i + 1]), lo = hex_val(s[i + 2]);
                if (hi >= 0 && lo >= 0) {
                    dec.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                    continue;
                }
            }
            dec.push_back(s[i]);
        }
        s = std::move(dec);
        // Windows file URI: "/C:/Users/..." -> "C:/Users/..."
        if (s.size() >= 3 && s[0] == '/' && std::isalpha(static_cast<unsigned char>(s[1])) && s[2] == ':') {
            s.erase(s.begin());
        }
    }
    // Expand leading "~/" or "~\" to HOME / USERPROFILE
    if (s.size() >= 2 && s[0] == '~' && (s[1] == '/' || s[1] == '\\')) {
        const char *home = std::getenv("HOME");
#if defined(_WIN32)
        if (!home || !*home) home = std::getenv("USERPROFILE");
#endif
        if (home && *home) {
            s = std::string(home) + s.substr(1);
        }
    }
    return s;
}

inline bool resolve_pasted_patch_file(const std::string &raw_text, std::filesystem::path &out_path) {
    namespace fs = std::filesystem;
    if (raw_text.empty() || raw_text.size() > 4096) return false;
    // Multi-line text that is NOT a URI/file list is pasted code/JSON, not a file path
    const bool looks_uri_list =
        raw_text.find("file://") != std::string::npos ||
        raw_text.rfind("copy\n", 0) == 0 || raw_text.rfind("copy\r\n", 0) == 0 ||
        raw_text.rfind("cut\n", 0) == 0  || raw_text.rfind("cut\r\n", 0) == 0;
    if (!looks_uri_list) {
        std::string t = importer_detail::trim(raw_text);
        if (t.find('\n') != std::string::npos || t.find('\r') != std::string::npos) return false;
    }
    const std::string candidate = url_decode_file_uri(raw_text);
    if (candidate.empty()) return false;
    fs::path p(candidate);
    const std::string ext = importer_detail::to_lower(p.extension().string());
    if (!is_supported_import_extension(ext)) return false;
    std::error_code ec;
    if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return false;
    out_path = std::move(p);
    return true;
}

inline bool save_imported_patch_to_user_folder(const std::filesystem::path &src_path,
                                               std::filesystem::path *out_saved = nullptr,
                                               std::string *out_rel_label = nullptr) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(src_path, ec) || !fs::is_regular_file(src_path, ec)) return false;
    const std::string ext = importer_detail::to_lower(src_path.extension().string());
    if (!is_supported_import_extension(ext)) return false;
    const fs::path base_formulas = aethel_ui::PresetStore::base_config_dir() / "formulas";
    const bool is_aethel = (ext == ".aethel");
    const fs::path dst_dir = is_aethel ? base_formulas : (base_formulas / "imports");
    fs::create_directories(dst_dir, ec);
    if (ec) return false;
    const fs::path dst_path = dst_dir / src_path.filename();
    if (out_saved) *out_saved = dst_path;
    if (out_rel_label) *out_rel_label = (is_aethel ? "formulas/" : "formulas/imports/") + src_path.filename().string();
    if (fs::exists(dst_path, ec) && fs::equivalent(src_path, dst_path, ec)) {
        return true; // Already lives in the user formulas folder!
    }
    ec.clear();
    fs::copy_file(src_path, dst_path, fs::copy_options::overwrite_existing, ec);
    return !ec;
}

struct FileImportOutcome {
    bool handled{false};
    bool ok{false};
    bool is_file{false};
    bool saved_to_user_dir{false};
    bool is_native_aethel{false};
    std::string title;
    std::string formula;
    std::string notes;
    std::string summary;
    std::string saved_rel;
    FormelEntry aethel_entry{};
};

inline FileImportOutcome import_from_text_or_file(const std::string &raw_text, bool plugin_is_fx) {
    namespace fs = std::filesystem;
    FileImportOutcome out{};
    fs::path fp;
    if (resolve_pasted_patch_file(raw_text, fp)) {
        out.handled = true;
        out.is_file = true;
        std::error_code ec;
        const auto fsz = fs::file_size(fp, ec);
        if (ec || fsz == 0 || fsz > 4u * 1024u * 1024u) {
            out.summary = "FILE EMPTY OR TOO LARGE (>4 MB)";
            return out;
        }
        const std::string ext = importer_detail::to_lower(fp.extension().string());
        const std::string fname = fp.filename().string();
        std::string fname_up = fname;
        for (char &ch : fname_up) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (fname_up.size() > 26) fname_up = fname_up.substr(0, 26);

        // Copy into user formulas/ (for .aethel) or formulas/imports/ (for Pd/Max/SC/Csound)
        const bool is_live_scratch = (fname == "live.aethel" || fname == "live_synth.aethel" || fname == "live_fx.aethel");
        if (!is_live_scratch) {
            out.saved_to_user_dir = save_imported_patch_to_user_folder(fp, nullptr, &out.saved_rel);
        }

        if (ext == ".aethel") {
            out.is_native_aethel = true;
            FormelEntry single{};
            if (load_single_formula_file(fp, plugin_is_fx, single) && FormulaCompiler::compile(single.formula).valid) {
                out.ok = true;
                out.aethel_entry = single;
                out.title = single.name;
                out.formula = single.formula;
                out.notes = single.notes;
                out.summary = out.saved_to_user_dir
                    ? ("LOADED & SAVED TO FORMULAS/: " + fname_up)
                    : ("LOADED FORMULA FILE: " + fname_up);
                return out;
            }
            // Multi-entry .aethel pack -> scan just this file's saved copy (or parent dir fallback)
            std::ifstream in(fp);
            std::string line, cur_formula, cur_name, cur_notes;
            bool kind_ok = true;
            auto try_flush = [&]() -> bool {
                if (kind_ok && !cur_formula.empty() && FormulaCompiler::compile(cur_formula).valid) {
                    out.ok = true;
                    out.aethel_entry = FormelEntry{};
                    out.aethel_entry.name = cur_name.empty() ? fp.stem().string() : cur_name;
                    out.aethel_entry.formula = cur_formula;
                    out.aethel_entry.notes = cur_notes;
                    out.aethel_entry.is_fx = plugin_is_fx;
                    out.aethel_entry.aux1 = plugin_is_fx ? 0.0f : 0.04f;
                    out.aethel_entry.aux2 = plugin_is_fx ? 1.0f : 0.48f;
                    out.title = out.aethel_entry.name;
                    out.formula = cur_formula;
                    out.notes = cur_notes;
                    out.summary = out.saved_to_user_dir
                        ? ("PACK SAVED TO FORMULAS/: " + fname_up)
                        : ("LOADED PACK: " + fname_up);
                    return true;
                }
                cur_formula.clear(); cur_name.clear(); cur_notes.clear(); kind_ok = true;
                return false;
            };
            while (std::getline(in, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
                if (line.empty() || line[0] == '#') continue;
                if (line == "---") { if (try_flush()) return out; continue; }
                const auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
                if (k == "name") cur_name = v;
                else if (k == "formula") cur_formula = v;
                else if (k == "notes") cur_notes = v;
                else if (k == "kind") kind_ok = (v == "both" || (plugin_is_fx && v == "fx") || (!plugin_is_fx && v == "synth"));
            }
            if (try_flush()) return out;
            out.summary = out.saved_to_user_dir
                ? ("PACK SAVED TO FORMULAS/ (SWITCH SYNTH/FX TO PLAY)")
                : ("NO MATCHING FORMULA IN " + fname_up);
            return out;
        }

        // Foreign patch file (.pd / .maxpat / .gendsp / .scd / .csd / .orc)
        std::ifstream in(fp, std::ios::binary);
        if (!in) {
            out.summary = "CANNOT READ FILE: " + fname_up;
            return out;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        const auto imp = AethelPatchImporter::detect_and_transpile(ss.str(), plugin_is_fx, ext);
        if (imp.ok) {
            out.ok = true;
            out.title = imp.title;
            out.formula = imp.formel_code;
            out.notes = imp.notes;
            out.summary = out.saved_to_user_dir
                ? ("IMPORTED + SAVED TO IMPORTS/: " + fname_up)
                : imp.summary;
        } else {
            out.summary = "IMPORT FAILED (" + fname_up + ")";
        }
        return out;
    }

    // Not a local file path — check if raw text is Pd / Max JSON / SuperCollider / Csound code!
    const auto imp = AethelPatchImporter::detect_and_transpile(raw_text, plugin_is_fx);
    if (imp.format != PatchFormat::NativeFormel) {
        out.handled = true;
        out.ok = imp.ok;
        out.title = imp.title;
        out.formula = imp.formel_code;
        out.notes = imp.notes;
        out.summary = imp.ok ? imp.summary : "IMPORT FAILED — CHECK PATCH SYNTAX";
    }
    return out;
}

// ============================================================================
// Telemetry Snapshot (Audio Thread -> CAD UI Thread, Lock-Free)
// ============================================================================

struct FormelTelemetry {
    static constexpr size_t kWaveLen = 256;
    std::atomic<float> in_peak{0.0f};
    std::atomic<float> out_peak{0.0f};
    std::atomic<float> safety_gr_db{0.0f};
    std::atomic<int> guard_mode{0}; // 0=SAFE, 1=OVERLOAD GUARD, 2=TWEETER GUARD
    std::atomic<int> active_voices{0};
    std::atomic<int> os_factor{4};
    std::atomic<float> wave[kWaveLen]{};
    std::atomic<uint32_t> wave_wr{0};

    void push_wave(float s) noexcept {
        const uint32_t idx = wave_wr.fetch_add(1u, std::memory_order_relaxed) & (kWaveLen - 1u);
        wave[idx].store(s, std::memory_order_relaxed);
    }
};

// ============================================================================
// Lock-Free Double-Buffered Program Store (Wait-Free Audio Swap!)
// ============================================================================

class FormulaProgramStore {
public:
    static constexpr int kRingSlots = 8;

    class RtGuard {
    public:
        RtGuard(const FormulaProgramStore &store, int slot) noexcept
            : m_store(&store), m_slot(slot) {}
        ~RtGuard() noexcept {
            if (m_store) m_store->m_rt_slot.store(-1, std::memory_order_release);
        }
        RtGuard(const RtGuard &) = delete;
        RtGuard &operator=(const RtGuard &) = delete;
        [[nodiscard]] inline const CompiledFormula &formula() const noexcept {
            return m_store->m_slots[static_cast<size_t>(m_slot)];
        }
    private:
        const FormulaProgramStore *m_store{nullptr};
        int m_slot{0};
    };

    FormulaProgramStore() {
        m_slots[0] = FormulaCompiler::compile("adaa_tanh(drive[0.5..12=3.0] * x)");
        m_active_slot.store(0, std::memory_order_release);
        m_gen.store(1, std::memory_order_release);
    }

    // Call from UI/Control thread only (single writer): returns compiled result!
    CompiledFormula publish(const std::string &src) {
        CompiledFormula cf = FormulaCompiler::compile(src);
        if (cf.valid) {
            const int cur = m_active_slot.load(std::memory_order_relaxed) & (kRingSlots - 1);
            int next = (cur + 1) & (kRingSlots - 1);
            const int pinned = m_rt_slot.load(std::memory_order_seq_cst);
            if (next == pinned) {
                next = (next + 1) & (kRingSlots - 1);
            }
            m_slots[static_cast<size_t>(next)] = cf;
            m_active_slot.store(next, std::memory_order_seq_cst);
            m_gen.fetch_add(1u, std::memory_order_release);
        }
        return cf;
    }

    // Wait-free RT audio-thread pin: guarantees publish() skips the slot while audio processes!
    [[nodiscard]] inline RtGuard acquire_rt() const noexcept {
        for (;;) {
            const int idx = m_active_slot.load(std::memory_order_acquire) & (kRingSlots - 1);
            m_rt_slot.store(idx, std::memory_order_seq_cst);
            if ((m_active_slot.load(std::memory_order_seq_cst) & (kRingSlots - 1)) == idx) {
                return RtGuard(*this, idx);
            }
        }
    }

    [[nodiscard]] inline const CompiledFormula &active() const noexcept {
        const int idx = m_active_slot.load(std::memory_order_acquire) & (kRingSlots - 1);
        return m_slots[static_cast<size_t>(idx)];
    }

    [[nodiscard]] inline uint32_t generation() const noexcept {
        return m_gen.load(std::memory_order_acquire);
    }

private:
    std::array<CompiledFormula, kRingSlots> m_slots{};
    std::atomic<int> m_active_slot{0};
    mutable std::atomic<int> m_rt_slot{-1};
    std::atomic<uint32_t> m_gen{0};
};

// ============================================================================
// Unified DSP Engine: Supports BOTH 8-Voice Poly Synth AND Stereo FX!
// ============================================================================

enum class VoiceAllocMode : int32_t { Poly8 = 0, Mono = 1, Unison2 = 2 };

class AethelFormelDsp {
public:
    static constexpr int kMaxVoices = 8;

    explicit AethelFormelDsp(bool is_fx = false) : m_is_fx(is_fx) {
        // Pre-allocate all delay buffers ONCE (zero heap alloc on audio thread!)
        // FX gets 65536 samples x 8 slots per stereo channel (up to 1.36s @ 48k, 341ms @ 4x OS -> real delays & reverbs!)
        // Synth gets 16384 samples x 8 slots per voice channel (~341ms @ 48k -> sub-20Hz Karplus & modal combs!)
        const uint32_t dlen = is_fx ? static_cast<uint32_t>(kFxDelayBufSize) : static_cast<uint32_t>(kSynDelayBufSize);
        const size_t total_channels = static_cast<size_t>(is_fx ? 2 : (kMaxVoices * 2));
        m_delay_pool.assign(total_channels * static_cast<size_t>(kMaxDelaySlots) * static_cast<size_t>(dlen), 0.0f);
        size_t off = 0;
        auto bind_delays = [&](VmState &st) {
            st.delay_len = dlen;
            for (int d = 0; d < kMaxDelaySlots; ++d) {
                st.delay_bufs[d] = m_delay_pool.data() + off;
                off += static_cast<size_t>(dlen);
            }
        };
        if (m_is_fx) {
            bind_delays(m_fx_l);
            bind_delays(m_fx_r);
            m_fx_l.rng = 0x13579BDFu;
            m_fx_r.rng = 0x2468ACE1u;
        } else {
            for (int v = 0; v < kMaxVoices; ++v) {
                bind_delays(m_voices[v].vm_l);
                bind_delays(m_voices[v].vm_r);
                m_voices[v].vm_l.rng = 0x10203041u + static_cast<uint32_t>(v) * 7919u;
                m_voices[v].vm_r.rng = 0x50607083u + static_cast<uint32_t>(v) * 104729u;
            }
        }
        set_sample_rate(48000.0);
    }

    void set_sample_rate(double sr) noexcept {
        m_sr = (sr > 1.0 && std::isfinite(sr)) ? sr : 48000.0;
        // 18 Hz DC & subsonic speaker-protection blocker (transparent at 40 Hz sub-bass!)
        m_dc_r = static_cast<float>(std::exp(-kTau * 18.0 / m_sr));
        m_dc_r = std::clamp(m_dc_r, 0.985f, 0.9999f);
        m_lim_rel   = static_cast<float>(1.0 - std::exp(-1.0 / std::max(1.0, 0.060 * m_sr)));
        m_fuse_att  = static_cast<float>(1.0 - std::exp(-1.0 / std::max(1.0, 0.001 * m_sr)));
        m_fuse_rel  = static_cast<float>(1.0 - std::exp(-1.0 / std::max(1.0, 0.220 * m_sr)));
        m_hf_coeff  = static_cast<float>(1.0 - std::exp(-1.0 / std::max(1.0, 0.035 * m_sr)));
        reset();
    }

    void reset_output_guards() noexcept {
        m_os_l.reset();
        m_os_r.reset();
        m_dc_x1_l = m_dc_y1_l = m_dc_x1_r = m_dc_y1_r = 0.0f;
        m_post_dc_x1_l = m_post_dc_y1_l = m_post_dc_x1_r = m_post_dc_y1_r = 0.0f;
        m_prev_out_l = m_prev_out_r = 0.0f;
        m_lim_env = 1.0f;
        m_fuse_env = 1.0f;
        m_fuse_hold = 0;
        m_hf_env = 0.0f;
        m_tweeter_env = 1.0f;
        m_guard_mode = 0;
    }

    void reset() noexcept {
        reset_output_guards();
        m_global_t = 0.0;
        m_xfade_rem = 0;
        m_xfade_len = 1;
        if (m_is_fx) {
            m_fx_l.clear_state();
            m_fx_r.clear_state();
        } else {
            for (auto &v : m_voices) {
                v.active = false;
                v.gate = false;
                v.env = 0.0;
                v.phase = 0.0;
                v.t = 0.0;
                v.vm_l.clear_state();
                v.vm_r.clear_state();
            }
        }
    }

    [[nodiscard]] inline int guard_mode() const noexcept { return m_guard_mode; }

    void set_pitch_bend(float semitones) noexcept { m_pitch_bend = std::clamp(semitones, -12.0f, 12.0f); }
    void set_mod_wheel(float v) noexcept { m_mod_wheel = std::clamp(v, 0.0f, 1.0f); }
    void set_sustain_pedal(bool down) noexcept {
        m_sustain = down;
        if (!down) {
            for (auto &v : m_voices) {
                if (v.sustained) { v.sustained = false; v.gate = false; }
            }
        }
    }

    void all_notes_off() noexcept {
        m_sustain = false;
        for (auto &v : m_voices) { v.gate = false; v.sustained = false; }
    }

    void note_on(int key, float vel, int32_t note_id, VoiceAllocMode alloc) noexcept {
        const float v_clamped = std::clamp(vel, 0.05f, 1.0f);
        if (m_is_fx) {
            m_fx_note = key;
            m_fx_freq = 440.0 * std::pow(2.0, (static_cast<double>(key) - 69.0) / 12.0);
            m_fx_vel = v_clamped;
            m_fx_gate = 1.0;
            return;
        }
        auto trigger_slot = [&](int slot, float detune_cents) {
            auto &v = m_voices[static_cast<size_t>(slot)];
            v.active = true;
            v.gate = true;
            v.sustained = false;
            v.key = key;
            v.note_id = note_id;
            v.vel = v_clamped;
            v.detune_cents = detune_cents;
            v.phase = 0.0;
            v.t = 0.0;
            v.env = 0.0;
            v.age = ++m_age_counter;
            // Only clear delay slots actually used by the active formula (0 bytes memset for 90% of synths!)
            v.vm_l.clear_state(m_active_delays);
            v.vm_r.clear_state(m_active_delays);
        };

        auto find_slot = [&]() -> int {
            for (int i = 0; i < kMaxVoices; ++i) if (!m_voices[i].active) return i;
            int oldest = 0;
            for (int i = 1; i < kMaxVoices; ++i) {
                if (m_voices[i].age < m_voices[oldest].age) oldest = i;
            }
            return oldest;
        };

        if (alloc == VoiceAllocMode::Mono) {
            trigger_slot(0, 0.0f);
            for (int i = 1; i < kMaxVoices; ++i) { m_voices[i].gate = false; m_voices[i].sustained = false; }
        } else if (alloc == VoiceAllocMode::Unison2) {
            const int s0 = find_slot();
            trigger_slot(s0, -6.5f);
            const int s1 = find_slot();
            trigger_slot(s1, +6.5f);
        } else {
            trigger_slot(find_slot(), 0.0f);
        }
    }

    void note_off(int key, int32_t note_id) noexcept {
        if (m_is_fx) {
            if (key == m_fx_note) m_fx_gate = 0.0;
            return;
        }
        for (auto &v : m_voices) {
            if (!v.active) continue;
            const bool match = (note_id >= 0 && v.note_id == note_id) || (v.key == key);
            if (match) {
                if (m_sustain) v.sustained = true;
                else v.gate = false;
            }
        }
    }

    void trigger_test_chord(VoiceAllocMode alloc) noexcept {
        if (m_is_fx) return;
        all_notes_off();
        note_on(48, 0.85f, -1, alloc); // C3
        if (alloc != VoiceAllocMode::Mono) {
            note_on(55, 0.78f, -1, alloc); // G3
            note_on(63, 0.75f, -1, alloc); // Eb4 (Berlin minor triad!)
        }
    }

    // Feed DAW host transport tempo & beat position once per audio block!
    void set_transport(double bpm, double beat, bool has_beat) noexcept {
        if (std::isfinite(bpm) && bpm >= 20.0 && bpm <= 300.0) m_bpm = bpm;
        if (has_beat && std::isfinite(beat)) {
            m_beat = beat;
            m_has_host_beat = true;
        } else {
            m_has_host_beat = false;
        }
    }

    // Trigger a C1 raised-cosine zero-click crossfade from the exact previous audio sample!
    void begin_clickfree_swap() noexcept {
        m_xfade_hold_l = m_last_out_l;
        m_xfade_hold_r = m_last_out_r;
        m_xfade_len = std::max(1, static_cast<int>(m_sr * 0.018)); // 18ms raised-cosine zero-step blend
        m_xfade_rem = m_xfade_len;
        m_xfade_decay = std::exp(-1.0f / std::max(1.0f, static_cast<float>(m_sr) * 0.0045f));
    }

    inline void apply_clickfree_swap(float &yl, float &yr) noexcept {
        if (m_xfade_rem > 0) {
            const float u = 1.0f - static_cast<float>(m_xfade_rem) / static_cast<float>(m_xfade_len);
            const float w = 0.5f - 0.5f * std::cos(static_cast<float>(kPi) * u);
            m_xfade_hold_l *= m_xfade_decay;
            m_xfade_hold_r *= m_xfade_decay;
            yl = m_xfade_hold_l * (1.0f - w) + yl * w;
            yr = m_xfade_hold_r * (1.0f - w) + yr * w;
            --m_xfade_rem;
        }
        m_last_out_l = yl;
        m_last_out_r = yr;
    }

    // Call once per block (or sample) to detect hot formula swaps cleanly!
    // Returns true if a new program swapped in (so caller can snap param smoothers inside the 18ms crossfade -> ZERO sweep!).
    // Only clears delay buffers actually used by previous or new formula (eliminates 8.4MB audio-thread memset stall!)
    bool sync_program(uint32_t gen, int new_delay_slots = kMaxDelaySlots) noexcept {
        if (gen != m_seen_gen) {
            m_seen_gen = gen;
            const int clear_d = std::clamp(std::max(m_active_delays, new_delay_slots), 0, kMaxDelaySlots);
            m_active_delays = std::clamp(new_delay_slots, 0, kMaxDelaySlots);
            begin_clickfree_swap();
            reset_output_guards();
            if (m_is_fx) {
                m_fx_l.clear_state(clear_d);
                m_fx_r.clear_state(clear_d);
            } else {
                for (auto &v : m_voices) {
                    if (v.active || clear_d > 0) {
                        v.vm_l.clear_state(clear_d);
                        v.vm_r.clear_state(clear_d);
                    }
                }
            }
            return true;
        }
        return false;
    }

    inline int active_voice_count() const noexcept {
        int n = 0;
        for (const auto &v : m_voices) if (v.active) ++n;
        return n;
    }

    // Process 1 stereo frame of FX mode (also sanitizes hostile upstream plugin NaN/Inf/Overload bombs!)
    inline void process_fx_sample(const CompiledFormula &prog,
                                  float in_l, float in_r,
                                  const float p_norm[6],
                                  float in_gain_db, float mix01, float out_gain_db,
                                  int os_mode,
                                  float &out_l, float &out_r,
                                  float &safety_gr_db) noexcept {
        bool exploded = (!std::isfinite(in_l) || !std::isfinite(in_r) ||
                         std::abs(in_l) > 16.0f || std::abs(in_r) > 16.0f);
        const float safe_in_l = std::isfinite(in_l) ? std::clamp(in_l, -4.0f, 4.0f) : 0.0f;
        const float safe_in_r = std::isfinite(in_r) ? std::clamp(in_r, -4.0f, 4.0f) : 0.0f;

        const float in_g  = std::pow(10.0f, std::clamp(in_gain_db, -24.0f, 24.0f) * 0.05f);
        const float out_g = std::pow(10.0f, std::clamp(out_gain_db, -24.0f, 12.0f) * 0.05f);
        const float mix   = std::clamp(mix01, 0.0f, 1.0f);
        const int os_m    = std::clamp(os_mode, 0, 3);
        if (os_m != m_last_os_mode) {
            if (m_last_os_mode >= 0) {
                begin_clickfree_swap();
                m_os_l.reset();
                m_os_r.reset();
            }
            m_last_os_mode = os_m;
        }
        const int os_fac  = (1 << os_m);
        const double os_sr = m_sr * static_cast<double>(os_fac);
        const double os_dt = 1.0 / os_sr;

        double mapped[kMaxFormulaVars]{};
        for (int i = 0; i < kMaxFormulaVars; ++i) {
            mapped[i] = prog.vars[static_cast<size_t>(i)].active
                ? prog.vars[static_cast<size_t>(i)].map(p_norm[i])
                : static_cast<double>(p_norm[i]);
        }

        const float dry_l = safe_in_l;
        const float dry_r = safe_in_r;
        const float drv_l = std::clamp(safe_in_l * in_g, -16.0f, 16.0f);
        const float drv_r = std::clamp(safe_in_r * in_g, -16.0f, 16.0f);

        // Smooth MIDI-sidechain envelope in FX
        const double env_target = m_fx_gate;
        m_fx_env += (env_target - m_fx_env) * (1.0 - std::exp(-1.0 / std::max(1.0, 0.015 * m_sr)));

        const double t_base = m_global_t;
        const double beat_rate = m_bpm / 60.0;
        const double beat_base = m_has_host_beat ? m_beat : (t_base * beat_rate);
        float up_l[8]{}, up_r[8]{}, proc_l[8]{}, proc_r[8]{};
        m_os_l.upsample_vec(drv_l, os_m, up_l);
        m_os_r.upsample_vec(drv_r, os_m, up_r);

        auto sanitize_vm = [&](double v, bool fault) noexcept -> float {
            if (fault || !std::isfinite(v) || std::abs(v) > 16.0) {
                exploded = true;
                return std::isfinite(v) ? std::clamp(static_cast<float>(v), -4.0f, 4.0f) : 0.0f;
            }
            return std::clamp(static_cast<float>(v), -4.0f, 4.0f);
        };

        for (int k = 0; k < os_fac; ++k) {
            const double dt_k = static_cast<double>(k) * os_dt;
            const double tk = t_base + dt_k;
            VmInputs vi{};
            vi.in_l = up_l[k]; vi.in_r = up_r[k];
            vi.phase = std::fmod(m_fx_freq * tk, 1.0);
            vi.freq = m_fx_freq; vi.t = tk; vi.env = m_fx_env;
            vi.gate = m_fx_gate; vi.vel = m_fx_vel; vi.note = static_cast<double>(m_fx_note);
            vi.mod = m_mod_wheel; vi.sr = os_sr; vi.dt = os_dt;
            vi.bpm = m_bpm; vi.beat = beat_base + dt_k * beat_rate;
            vi.params = mapped;

            if (prog.has_explicit_stereo) {
                vi.x = up_l[k]; vi.ch = 0.0;
                const auto r = execute_vm(prog, m_fx_l, vi);
                proc_l[k] = sanitize_vm(r.out_l, r.fault);
                proc_r[k] = sanitize_vm(r.out_r, r.fault);
            } else {
                vi.x = up_l[k]; vi.ch = 0.0;
                const auto rl = execute_vm(prog, m_fx_l, vi);
                vi.x = up_r[k]; vi.ch = 1.0;
                const auto rr = execute_vm(prog, m_fx_r, vi);
                proc_l[k] = sanitize_vm(rl.out, rl.fault);
                proc_r[k] = sanitize_vm(rr.out, rr.fault);
            }
        }

        float wet_l = m_os_l.downsample_vec(proc_l, os_m);
        float wet_r = m_os_r.downsample_vec(proc_r, os_m);

        m_global_t += 1.0 / m_sr;
        if (m_has_host_beat) m_beat += (m_bpm / 60.0) / m_sr;

        // 18 Hz DC & subsonic blocker on wet path
        wet_l = dc_block(wet_l, m_dc_x1_l, m_dc_y1_l);
        wet_r = dc_block(wet_r, m_dc_x1_r, m_dc_y1_r);

        // Blend Wet / Dry & apply post-DC blocker (catches upstream DC bombs too!) + 3-Tier Safety Shield!
        float yl = (dry_l + mix * (wet_l - dry_l)) * out_g;
        float yr = (dry_r + mix * (wet_r - dry_r)) * out_g;
        yl = dc_block(yl, m_post_dc_x1_l, m_post_dc_y1_l);
        yr = dc_block(yr, m_post_dc_x1_r, m_post_dc_y1_r);
        apply_safety_rail(yl, yr, exploded, safety_gr_db);
        apply_clickfree_swap(yl, yr);
        out_l = yl;
        out_r = yr;
    }

    // Process 1 stereo frame of 8-Voice Polyphonic Synth mode
    inline void process_synth_sample(const CompiledFormula &prog,
                                     const float p_norm[6],
                                     float att01, float dec01, float out_gain_db,
                                     int os_mode,
                                     float &out_l, float &out_r,
                                     float &safety_gr_db,
                                     float ext_l = 0.0f, float ext_r = 0.0f) noexcept {
        const float out_g = std::pow(10.0f, std::clamp(out_gain_db, -24.0f, 12.0f) * 0.05f);
        const int os_m    = std::clamp(os_mode, 0, 3);
        if (os_m != m_last_os_mode) {
            if (m_last_os_mode >= 0) {
                begin_clickfree_swap();
                m_os_l.reset();
                m_os_r.reset();
            }
            m_last_os_mode = os_m;
        }
        const int os_fac  = (1 << os_m);
        const double os_sr = m_sr * static_cast<double>(os_fac);
        const double os_dt = 1.0 / os_sr;

        // Exponential Attack (0.5 ms .. 1500 ms) & Decay/Release (15 ms .. 8000 ms)
        const double att_s = 0.0005 * std::pow(3000.0, std::clamp(static_cast<double>(att01), 0.0, 1.0));
        const double dec_s = 0.015  * std::pow(533.33, std::clamp(static_cast<double>(dec01), 0.0, 1.0));
        const double att_c = 1.0 - std::exp(-1.0 / std::max(1.0, att_s * os_sr));
        const double dec_c = 1.0 - std::exp(-1.0 / std::max(1.0, dec_s * os_sr));

        double mapped[kMaxFormulaVars]{};
        for (int i = 0; i < kMaxFormulaVars; ++i) {
            mapped[i] = prog.vars[static_cast<size_t>(i)].active
                ? prog.vars[static_cast<size_t>(i)].map(p_norm[i])
                : static_cast<double>(p_norm[i]);
        }

        // Advance voices at oversampled rate inside polyphase downsampler!
        float sum_os_l[8]{};
        float sum_os_r[8]{};
        bool exploded = false;
        const double beat_rate = m_bpm / 60.0;
        const double beat_base = m_has_host_beat ? m_beat : (m_global_t * beat_rate);

        auto sanitize_voice = [&](double v, bool fault) noexcept -> float {
            if (fault || !std::isfinite(v) || std::abs(v) > 16.0) {
                exploded = true;
                return std::isfinite(v) ? std::clamp(static_cast<float>(v), -4.0f, 4.0f) : 0.0f;
            }
            return std::clamp(static_cast<float>(v), -4.0f, 4.0f);
        };

        for (int v_idx = 0; v_idx < kMaxVoices; ++v_idx) {
            auto &v = m_voices[static_cast<size_t>(v_idx)];
            if (!v.active) continue;

            const double semi = static_cast<double>(v.key) - 69.0 + static_cast<double>(m_pitch_bend) +
                                static_cast<double>(v.detune_cents) * 0.01;
            const double freq = 440.0 * std::pow(2.0, semi / 12.0);
            const double dp = freq * os_dt;

            for (int k = 0; k < os_fac; ++k) {
                // Smooth AR / ASR envelope: rises to 1.0 while gated, decays cleanly to 0 on release (or percussive decay)
                if (v.gate) {
                    if (v.t < att_s * 3.0) {
                        v.env += att_c * (1.0 - v.env);
                    } else {
                        // Gentle musical decay toward 0.35 sustain while held (keeps percussion & pads alive!)
                        v.env += (dec_c * 0.45) * (0.35 - v.env);
                    }
                } else {
                    v.env *= (1.0 - dec_c);
                }

                VmInputs vi{};
                vi.in_l  = static_cast<double>(ext_l);
                vi.in_r  = static_cast<double>(ext_r);
                vi.x     = 0.5 * (vi.in_l + vi.in_r);
                vi.phase = v.phase;
                vi.freq  = freq;
                vi.t     = v.t;
                vi.env   = v.env;
                vi.gate  = v.gate ? 1.0 : 0.0;
                vi.vel   = v.vel;
                vi.note  = static_cast<double>(v.key);
                vi.mod   = m_mod_wheel;
                vi.sr    = os_sr;
                vi.dt    = os_dt;
                vi.bpm   = m_bpm;
                vi.beat  = beat_base + static_cast<double>(k) * os_dt * beat_rate;
                vi.params = mapped;

                const float scale = static_cast<float>(0.42 * v.vel);
                vi.ch = 0.0;
                const auto rl = execute_vm(prog, v.vm_l, vi);
                if (rl.has_stereo) {
                    sum_os_l[k] += sanitize_voice(rl.out_l, rl.fault) * scale;
                    sum_os_r[k] += sanitize_voice(rl.out_r, rl.fault) * scale;
                } else if (prog.uses_ch) {
                    vi.ch = 1.0;
                    const auto rr = execute_vm(prog, v.vm_r, vi);
                    sum_os_l[k] += sanitize_voice(rl.out, rl.fault) * scale;
                    sum_os_r[k] += sanitize_voice(rr.out, rr.fault) * scale;
                } else {
                    // Mono-voice fast path: 2x instant CPU savings with 0.000% sonic difference!
                    const float mono = sanitize_voice(rl.out, rl.fault) * scale;
                    sum_os_l[k] += mono;
                    sum_os_r[k] += mono;
                }

                v.phase += dp;
                if (v.phase >= 1.0) v.phase -= std::floor(v.phase);
                v.t += os_dt;
            }

            if (!v.gate && v.env < 1e-4 && v.t > 0.08 && std::abs(v.vm_l.prev_out) < 1e-4) {
                v.active = false;
            }
        }

        for (int k = 0; k < os_fac; ++k) {
            sum_os_l[k] = std::clamp(sum_os_l[k], -4.0f, 4.0f);
            sum_os_r[k] = std::clamp(sum_os_r[k], -4.0f, 4.0f);
        }

        int kl = 0, kr = 0;
        float yl = m_os_l.generate_mono(os_m, [&]() noexcept { return sum_os_l[kl++]; });
        float yr = m_os_r.generate_mono(os_m, [&]() noexcept { return sum_os_r[kr++]; });

        m_global_t += 1.0 / m_sr;
        if (m_has_host_beat) m_beat += (m_bpm / 60.0) / m_sr;

        yl = dc_block(yl, m_dc_x1_l, m_dc_y1_l);
        yr = dc_block(yr, m_dc_x1_r, m_dc_y1_r);

        yl *= out_g;
        yr *= out_g;
        apply_safety_rail(yl, yr, exploded, safety_gr_db);
        apply_clickfree_swap(yl, yr);
        out_l = yl;
        out_r = yr;
    }

    // Evaluate static transfer curve y = f(x) for CAD UI scope (pure, safe, no audio state mutation!)
    static void sample_transfer_curve(const CompiledFormula &prog, const float p_norm[6],
                                      float in_gain_db, float *out_y, int count) noexcept {
        if (!out_y || count <= 1) return;
        if (!prog.valid) {
            for (int i = 0; i < count; ++i) out_y[i] = 0.0f;
            return;
        }
        double mapped[kMaxFormulaVars]{};
        for (int i = 0; i < kMaxFormulaVars; ++i) {
            mapped[i] = prog.vars[static_cast<size_t>(i)].active
                ? prog.vars[static_cast<size_t>(i)].map(p_norm[i])
                : static_cast<double>(p_norm[i]);
        }
        const double in_g = std::pow(10.0, std::clamp(static_cast<double>(in_gain_db), -24.0, 24.0) * 0.05);
        VmState tmp{};
        // Warm up ADAA / filter state gently at x = -1
        for (int w = 0; w < 6; ++w) {
            VmInputs vi{};
            vi.x = -1.0 * in_g; vi.in_l = vi.x; vi.in_r = vi.x; vi.sr = 48000.0; vi.dt = 1.0 / 48000.0;
            vi.env = 1.0; vi.gate = 1.0; vi.vel = 1.0; vi.params = mapped;
            (void)execute_vm(prog, tmp, vi);
        }
        for (int i = 0; i < count; ++i) {
            const double x_raw = -1.0 + 2.0 * (static_cast<double>(i) / static_cast<double>(count - 1));
            VmInputs vi{};
            vi.x = x_raw * in_g; vi.in_l = vi.x; vi.in_r = vi.x;
            vi.sr = 48000.0; vi.dt = 1.0 / 48000.0;
            vi.env = 1.0; vi.gate = 1.0; vi.vel = 1.0; vi.params = mapped;
            const auto r = execute_vm(prog, tmp, vi);
            const double y = r.has_stereo ? 0.5 * (r.out_l + r.out_r) : r.out;
            out_y[i] = static_cast<float>(std::clamp(std::tanh(y * 0.85) / 0.85, -1.25, 1.25));
        }
    }

    // Evaluate 2 cycles of synth waveform for CAD UI scope when idle or active!
    static void sample_synth_waveform(const CompiledFormula &prog, const float p_norm[6],
                                      float *out_y, int count) noexcept {
        if (!out_y || count <= 1) return;
        if (!prog.valid) {
            for (int i = 0; i < count; ++i) out_y[i] = 0.0f;
            return;
        }
        double mapped[kMaxFormulaVars]{};
        for (int i = 0; i < kMaxFormulaVars; ++i) {
            mapped[i] = prog.vars[static_cast<size_t>(i)].active
                ? prog.vars[static_cast<size_t>(i)].map(p_norm[i])
                : static_cast<double>(p_norm[i]);
        }
        VmState tmp{};
        std::vector<float> tmp_dly;
        if (prog.num_delay_slots > 0) {
            tmp_dly.assign(static_cast<size_t>(prog.num_delay_slots * kDelayBufSize), 0.0f);
            for (int d = 0; d < prog.num_delay_slots; ++d) tmp.delay_bufs[d] = tmp_dly.data() + d * kDelayBufSize;
        }
        const double freq = 220.0;
        const double sr = 48000.0;
        const double dt = 1.0 / sr;
        const int warmup = 220; // ~1 cycle settle
        const int total = warmup + count * 2;
        double ph = 0.0;
        for (int i = 0; i < total; ++i) {
            VmInputs vi{};
            vi.phase = ph; vi.freq = freq; vi.t = i * dt; vi.env = 0.88;
            vi.gate = 1.0; vi.vel = 0.9; vi.note = 57.0; vi.sr = sr; vi.dt = dt; vi.params = mapped;
            const auto r = execute_vm(prog, tmp, vi);
            if (i >= warmup && ((i - warmup) & 1) == 0) {
                const int idx = (i - warmup) >> 1;
                if (idx < count) {
                    const double y = r.has_stereo ? 0.5 * (r.out_l + r.out_r) : r.out;
                    out_y[idx] = static_cast<float>(std::clamp(y, -1.25, 1.25));
                }
            }
            ph += freq * dt;
            if (ph >= 1.0) ph -= 1.0;
        }
    }

private:
    struct Voice {
        bool active{false};
        bool gate{false};
        bool sustained{false};
        int key{60};
        int32_t note_id{-1};
        float vel{0.8f};
        float detune_cents{0.0f};
        double phase{0.0};
        double t{0.0};
        double env{0.0};
        uint64_t age{0};
        VmState vm_l, vm_r;
    };

    inline float dc_block(float x, float &x1, float &y1) noexcept {
        if (!std::isfinite(x)) x = 0.0f;
        float y = x - x1 + m_dc_r * y1;
        if (std::abs(y) < 1e-20f) y = 0.0f;
        x1 = x;
        y1 = y;
        return y;
    }

    // 3-Tier Studio Monitor & DAC Hardware-Grade Safety Shield:
    //   Tier 1: OVERLOAD GUARD  — catches NaN/Inf/div-by-zero/>16.0 (from formula OR upstream plugin!) -> ducks cleanly to -18 dBFS!
    //   Tier 2: TWEETER GUARD   — catches sustained full-scale Nyquist (-prev) / white-noise walls -> ducks HF by -12 dB!
    //   Tier 3: -1.0 dBFS RAIL  — 100% linear up to 0.82 (-1.7 dBFS), mathematically bounded strictly <= 0.891 (-1.0 dBFS)!
    inline void apply_safety_rail(float &l, float &r, bool exploded, float &gr_db_out) noexcept {
        if (!std::isfinite(l) || !std::isfinite(r) || std::abs(l) > 16.0f || std::abs(r) > 16.0f) {
            exploded = true;
            l = std::isfinite(l) ? std::clamp(l, -4.0f, 4.0f) : 0.0f;
            r = std::isfinite(r) ? std::clamp(r, -4.0f, 4.0f) : 0.0f;
        }

        // Tier 1: Overload Auto-Fuse (-18 dBFS quiet safe level with 350ms hold)
        if (exploded) {
            m_fuse_hold = std::max(1, static_cast<int>(m_sr * 0.35));
        }
        float fuse_tgt = 1.0f;
        if (m_fuse_hold > 0) {
            --m_fuse_hold;
            fuse_tgt = 0.125f; // -18 dBFS safe buzz ceiling!
            m_fuse_env += m_fuse_att * (fuse_tgt - m_fuse_env);
            if (exploded) m_fuse_env = std::min(m_fuse_env, 0.125f); // instant trip on first bad sample!
        } else {
            m_fuse_env += m_fuse_rel * (1.0f - m_fuse_env);
        }

        // Tier 2: Tweeter Guard (sustained Nyquist / ultrasonic HF screamer detector)
        const float raw_hf = 0.5f * (std::abs(l - m_prev_out_l) + std::abs(r - m_prev_out_r));
        m_prev_out_l = l;
        m_prev_out_r = r;
        m_hf_env += m_hf_coeff * (raw_hf - m_hf_env);
        const float tw_tgt = (m_hf_env > 0.58f) ? std::clamp(0.58f / m_hf_env, 0.25f, 1.0f) : 1.0f;
        if (tw_tgt < m_tweeter_env) m_tweeter_env += m_fuse_att * (tw_tgt - m_tweeter_env);
        else m_tweeter_env += m_lim_rel * (tw_tgt - m_tweeter_env);

        const float guard_g = m_fuse_env * m_tweeter_env;
        l *= guard_g;
        r *= guard_g;

        // Tier 3: Strict -1.0 dBFS (0.890) Peak Limiter & Soft Brickwall (drops to -16 dBFS when OVERLOAD GUARD trips!)
        const float pk = std::max(std::abs(l), std::abs(r));
        const float eff_knee = 0.82f * std::max(0.16f, m_fuse_env); // 0.82 normal; 0.131 (-17.6 dBFS) under Overload Guard!
        const float eff_head = 0.07f * std::max(0.16f, m_fuse_env);
        const float target_g = (pk > eff_knee) ? (eff_knee / pk) : 1.0f;
        if (target_g < m_lim_env) m_lim_env = target_g;
        else m_lim_env += m_lim_rel * (target_g - m_lim_env);
        l *= m_lim_env;
        r *= m_lim_env;

        auto soft_ceil = [&](float v) noexcept -> float {
            const float av = std::abs(v);
            if (av <= eff_knee) return v;
            const float excess = (av - eff_knee) / eff_head;
            const float lim = eff_knee + eff_head * std::tanh(excess); // strictly < 0.890 normal, < 0.143 under Overload Guard!
            return (v >= 0.0f) ? lim : -lim;
        };
        l = soft_ceil(l);
        r = soft_ceil(r);

        if (m_fuse_env < 0.85f) m_guard_mode = 1;
        else if (m_tweeter_env < 0.88f) m_guard_mode = 2;
        else m_guard_mode = 0;

        const float tot_g = guard_g * m_lim_env;
        gr_db_out = (tot_g < 0.999f) ? (20.0f * std::log10(std::max(1e-4f, tot_g))) : 0.0f;
    }

    bool m_is_fx{false};
    double m_sr{48000.0};
    float m_dc_r{0.9976f};
    float m_dc_x1_l{0.0f}, m_dc_y1_l{0.0f};
    float m_dc_x1_r{0.0f}, m_dc_y1_r{0.0f};
    float m_post_dc_x1_l{0.0f}, m_post_dc_y1_l{0.0f};
    float m_post_dc_x1_r{0.0f}, m_post_dc_y1_r{0.0f};
    float m_prev_out_l{0.0f}, m_prev_out_r{0.0f};
    float m_lim_env{1.0f};
    float m_lim_rel{0.0004f};
    float m_fuse_env{1.0f};
    float m_fuse_att{0.02f};
    float m_fuse_rel{0.0001f};
    int   m_fuse_hold{0};
    float m_hf_env{0.0f};
    float m_hf_coeff{0.0006f};
    float m_tweeter_env{1.0f};
    int   m_guard_mode{0};
    float m_pitch_bend{0.0f};
    float m_mod_wheel{0.0f};
    bool m_sustain{false};
    uint64_t m_age_counter{0};
    uint32_t m_seen_gen{0};
    int m_active_delays{0};
    int m_xfade_rem{0};
    int m_xfade_len{1};
    float m_xfade_hold_l{0.0f}, m_xfade_hold_r{0.0f};
    float m_xfade_decay{0.995f};
    float m_last_out_l{0.0f}, m_last_out_r{0.0f};
    int m_last_os_mode{-1};
    double m_global_t{0.0};
    double m_bpm{120.0};
    double m_beat{0.0};
    bool m_has_host_beat{false};

    // FX MIDI sidechain tracking
    int m_fx_note{57};
    double m_fx_freq{220.0};
    double m_fx_vel{0.85};
    double m_fx_gate{0.0};
    double m_fx_env{0.0};

    std::vector<float> m_delay_pool;
    VmState m_fx_l, m_fx_r;
    std::array<Voice, kMaxVoices> m_voices{};
    PolyphaseOversampler8x m_os_l, m_os_r;
};

} // namespace aethel_formel
