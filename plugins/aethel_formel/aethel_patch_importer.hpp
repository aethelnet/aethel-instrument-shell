#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace aethel_formel {

// ============================================================================
// Aethel Universal DSP Patch Importer & Canonical Graph IR
//
// Zero-dependency deterministic C++20 transpiler that ingests:
//   1. Pure Data (.pd)        — #N canvas / #X obj / #X connect graph
//   2. Max/MSP & gen~ (.gendsp / .maxpat) — JSON boxes + patchline graph
//   3. SuperCollider (.scd)   — SynthDef / UGen graphs & method chains
//   4. Csound (.csd / .orc)   — <CsInstruments> / instr ... endin orchestra
//
// Lowers ALL 4 formats into ONE Canonical DSP Graph IR, distilling up to 6
// expressive macro dials with musical ranges, then emits BOTH:
//   - Valid, hardware-safe Aethel FORMEL SSA code (renders directly inside
//     CAD Baukasten v3 Modular Signal-Flow Rack + Braun Precision Dials!)
//   - Outside-In Aethel MATRIX JSON patch (stages converging into center bus
//     with universal audio-rate cross-modulation!)
// ============================================================================

enum class PatchFormat : uint8_t {
    NativeFormel  = 0,
    PureData      = 1,
    MaxGen        = 2,
    SuperCollider = 3,
    Csound        = 4
};

struct IrMacroParam {
    std::string name;
    double lo{0.0};
    double hi{1.0};
    double def_v{0.5};
    bool has_explicit_range{false};
};

struct IrStage {
    std::string id;          // Clean SSA identifier (e.g. "osc", "flt", "sat", "dly", "out")
    std::string role;        // "input" | "source" | "mod" | "filter" | "shaper" | "time" | "bus"
    std::string expr;        // Lowered Aethel FORMEL RHS expression
    std::vector<std::string> deps;
    std::vector<std::string> params;
    bool feedback{false};
};

struct PatchImportResult {
    bool ok{false};
    PatchFormat format{PatchFormat::NativeFormel};
    std::string format_label;
    std::string title;
    std::string formel_code;
    std::string matrix_json;
    std::string notes;
    std::string summary;
    std::string error_msg;
    bool is_fx{false};
    int raw_box_count{0};
    int stage_count{0};
    int param_count{0};
};

namespace importer_detail {

inline std::string trim(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

inline std::string to_lower(const std::string &s) {
    std::string o = s;
    for (char &ch : o) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return o;
}

inline std::string to_upper(const std::string &s) {
    std::string o = s;
    for (char &ch : o) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return o;
}

inline std::string sanitize_ident(const std::string &raw, const char *fallback = "p") {
    std::string o;
    for (char ch : raw) {
        if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_') {
            o.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
        }
    }
    if (o.empty() || std::isdigit(static_cast<unsigned char>(o[0]))) o = std::string(fallback) + o;
    // Avoid colliding with FORMEL reserved built-ins or keywords
    static const std::set<std::string> kReserved = {
        "x", "l", "r", "mid", "side", "ch", "phase", "w", "freq", "t", "env", "gate", "vel",
        "note", "prev", "sr", "pi", "tau", "bpm", "beat", "out", "out_l", "out_r",
        "sin", "cos", "tan", "tanh", "exp", "log", "sqrt", "abs", "min", "max", "mod",
        "saw", "tri", "sine", "sqr", "pulse", "noise", "rand", "lp", "hp", "bp", "notch",
        "ap", "peak", "eq", "delay", "comb", "apf", "ladder", "moog", "ph", "phasor",
        "sah", "latch", "dc", "slew", "crush", "envf", "fold", "clip", "clamp", "mix", "lerp"
    };
    if (kReserved.count(o)) o += "_p";
    if (o.size() > 14) o.resize(14);
    return o;
}

inline bool is_number_str(const std::string &s, double *out_v = nullptr) {
    const std::string t = trim(s);
    if (t.empty()) return false;
    char *end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end && *end == '\0' && std::isfinite(v)) {
        if (out_v) *out_v = v;
        return true;
    }
    return false;
}

inline std::string fmt_num(double v) {
    if (!std::isfinite(v)) return "0";
    if (std::abs(v - std::round(v)) < 1e-4 && std::abs(v) < 1e6) {
        char buf[32]{};
        std::snprintf(buf, sizeof(buf), "%.0f", std::round(v));
        return buf;
    }
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%.3g", v);
    return buf;
}

// Infer musically calibrated dial range from parameter name + optional default value
inline IrMacroParam infer_param_range(const std::string &raw_name, double hint_def = NAN,
                                      double explicit_lo = NAN, double explicit_hi = NAN) {
    IrMacroParam p{};
    p.name = sanitize_ident(raw_name, "p");
    const std::string l = to_lower(raw_name);
    auto has = [&](const char *sub) { return l.find(sub) != std::string::npos; };

    if (std::isfinite(explicit_lo) && std::isfinite(explicit_hi) && explicit_hi > explicit_lo) {
        p.lo = explicit_lo;
        p.hi = explicit_hi;
        p.def_v = std::isfinite(hint_def) ? std::clamp(hint_def, p.lo, p.hi) : 0.5 * (p.lo + p.hi);
        p.has_explicit_range = true;
        return p;
    }

    if (has("cut") || l == "fc" || l == "cf" || has("filt") || has("damp") || has("tone") || has("lpf") || has("hpf")) {
        p.lo = 80.0; p.hi = 11000.0; p.def_v = 1800.0;
    } else if (has("rq")) {
        p.lo = 0.08; p.hi = 1.0; p.def_v = 0.35;
    } else if (has("res") || l == "q" || has("reso")) {
        p.lo = 0.2; p.hi = 3.6; p.def_v = 1.2;
    } else if (has("drive") || has("dist") || has("sat") || has("fold") || has("over")) {
        p.lo = 0.5; p.hi = 8.0; p.def_v = 2.4;
    } else if (has("fb") || has("feed") || has("reg")) {
        p.lo = 0.05; p.hi = 0.92; p.def_v = 0.55;
    } else if (has("del") || has("ms") || has("time")) {
        p.lo = 1.0; p.hi = 320.0; p.def_v = 45.0;
    } else if (has("rate") || has("lfo") || has("speed") || has("modf") || has("vib")) {
        p.lo = 0.1; p.hi = 18.0; p.def_v = 2.5;
    } else if (has("ratio") || has("harm") || has("mult")) {
        p.lo = 0.25; p.hi = 8.0; p.def_v = 2.0;
    } else if (has("index") || has("fm") || has("mod") || has("depth") || has("amt")) {
        p.lo = 0.0; p.hi = 10.0; p.def_v = 2.5;
    } else if (has("detune") || has("spread") || has("drift")) {
        p.lo = 0.0; p.hi = 12.0; p.def_v = 2.2;
    } else if (has("pw") || has("width") || has("duty")) {
        p.lo = 0.08; p.hi = 0.92; p.def_v = 0.35;
    } else if (has("mix") || has("wet") || has("dry") || has("blend") || has("lvl") || has("gain") || has("amp")) {
        p.lo = 0.0; p.hi = 1.0; p.def_v = 0.6;
    } else {
        p.lo = 0.0; p.hi = 1.0; p.def_v = 0.5;
    }

    if (std::isfinite(hint_def)) {
        if (hint_def < p.lo) p.lo = (hint_def >= 0.0) ? 0.0 : hint_def * 1.5;
        if (hint_def > p.hi) p.hi = hint_def * 2.0;
        p.def_v = std::clamp(hint_def, p.lo, p.hi);
    }
    return p;
}

// Inline macro range helper: tracks which params were already annotated so each
// variable gets `name[lo..hi=def]` once, capped strictly to <= 6 free sliders!
struct ParamRegistry {
    std::vector<IrMacroParam> params;
    std::set<std::string> emitted;

    void register_only(const std::string &raw_name, double hint_def = NAN,
                       double lo = NAN, double hi = NAN) {
        const std::string clean = sanitize_ident(raw_name, "p");
        for (const auto &p : params) if (p.name == clean) return;
        if (params.size() >= 6) return;
        params.push_back(infer_param_range(raw_name, hint_def, lo, hi));
    }

    std::string bind(const std::string &raw_name, double hint_def = NAN,
                     double lo = NAN, double hi = NAN) {
        const std::string clean = sanitize_ident(raw_name, "p");
        for (const auto &p : params) {
            if (p.name == clean) return format_ref(p);
        }
        if (params.size() >= 6) {
            // Cap cleanly to 6 sliders: fold excess minor parameters to their default constant!
            const IrMacroParam tmp = infer_param_range(raw_name, hint_def, lo, hi);
            return fmt_num(tmp.def_v);
        }
        params.push_back(infer_param_range(raw_name, hint_def, lo, hi));
        return format_ref(params.back());
    }

    std::string format_ref(const IrMacroParam &p) {
        if (emitted.count(p.name)) return p.name;
        emitted.insert(p.name);
        return p.name + "[" + fmt_num(p.lo) + ".." + fmt_num(p.hi) + "=" + fmt_num(p.def_v) + "]";
    }
};

inline std::vector<std::string> split_args_balanced(const std::string &s, char sep = ',') {
    std::vector<std::string> out;
    std::string cur;
    int paren = 0, brack = 0, brace = 0;
    bool in_str = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char ch = s[i];
        if (ch == '"' && (i == 0 || s[i - 1] != '\\')) in_str = !in_str;
        if (!in_str) {
            if (ch == '(') ++paren;
            else if (ch == ')') paren = std::max(0, paren - 1);
            else if (ch == '[') ++brack;
            else if (ch == ']') brack = std::max(0, brack - 1);
            else if (ch == '{') ++brace;
            else if (ch == '}') brace = std::max(0, brace - 1);
        }
        if (!in_str && paren == 0 && brack == 0 && brace == 0 && ch == sep) {
            out.push_back(trim(cur));
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    if (!trim(cur).empty()) out.push_back(trim(cur));
    return out;
}

inline std::string json_escape(const std::string &s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (char ch : s) {
        if (ch == '"') o += "\\\"";
        else if (ch == '\\') o += "\\\\";
        else if (ch == '\n') o += "\\n";
        else if (ch == '\r' || ch == '\t') o += ' ';
        else o.push_back(ch);
    }
    return o;
}

inline std::string infer_stage_role(const std::string &expr, bool is_bus) {
    if (is_bus) return "bus";
    const std::string r = to_lower(expr);
    auto has = [&](const char *sub) { return r.find(sub) != std::string::npos; };
    if (has("ladder(") || has("lp(") || has("hp(") || has("bp(") || has("notch(") || has("peak(")) return "filter";
    if (has("comb(") || has("delay(") || has("apf(")) return "time";
    if (has("adaa_") || has("tanh(") || has("fold(") || has("clip(") || has("crush(") || has("slew(")) return "shaper";
    if (has("saw(") || has("pulse(") || has("tri(") || has("sin(") || has("noise")) return "source";
    return "mod";
}

// Populate stage dependency edges by token-scanning each stage's expr against earlier stages
inline void compute_stage_deps(std::vector<IrStage> &stages) {
    std::set<std::string> known;
    for (auto &st : stages) {
        st.deps.clear();
        size_t i = 0;
        while (i < st.expr.size()) {
            if (std::isalpha(static_cast<unsigned char>(st.expr[i])) || st.expr[i] == '_') {
                size_t j = i + 1;
                while (j < st.expr.size() && (std::isalnum(static_cast<unsigned char>(st.expr[j])) || st.expr[j] == '_')) ++j;
                const std::string tok = st.expr.substr(i, j - i);
                if (known.count(tok) && tok != st.id &&
                    std::find(st.deps.begin(), st.deps.end(), tok) == st.deps.end()) {
                    st.deps.push_back(tok);
                }
                i = j;
            } else {
                ++i;
            }
        }
        known.insert(st.id);
    }
}

// Emit clean Outside-In Aethel MATRIX JSON patch from lowered IR stages!
inline std::string build_matrix_json(const std::string &title, const std::string &source_fmt,
                                     bool is_fx, std::vector<IrStage> stages,
                                     const std::vector<IrMacroParam> &params) {
    compute_stage_deps(stages);
    std::ostringstream os;
    os << "{\n";
    os << "  \"schema\": \"aethel-matrix/v2-outside-in\",\n";
    os << "  \"name\": \"" << json_escape(title) << "\",\n";
    os << "  \"imported_from\": \"" << json_escape(source_fmt) << "\",\n";
    os << "  \"mode\": \"" << (is_fx ? "fx" : "synth") << "\",\n";
    os << "  \"routing_model\": \"outside-in-universal-modulation\",\n";
    os << "  \"macros\": [\n";
    for (size_t i = 0; i < params.size(); ++i) {
        const auto &p = params[i];
        os << "    {\"slot\": \"P" << (i + 1) << "\", \"id\": \"" << json_escape(p.name)
           << "\", \"min\": " << fmt_num(p.lo) << ", \"max\": " << fmt_num(p.hi)
           << ", \"default\": " << fmt_num(p.def_v) << "}" << ((i + 1 < params.size()) ? "," : "") << "\n";
    }
    os << "  ],\n";
    os << "  \"cards\": [\n";
    for (size_t i = 0; i < stages.size(); ++i) {
        const auto &st = stages[i];
        os << "    {\"id\": \"" << json_escape(st.id) << "\", \"role\": \"" << st.role
           << "\", \"ring\": " << (stages.size() - 1 - i)
           << ", \"expr\": \"" << json_escape(st.expr) << "\", \"feedback\": " << (st.feedback ? "true" : "false")
           << ", \"inputs\": [";
        for (size_t k = 0; k < st.deps.size(); ++k) {
            os << "\"" << json_escape(st.deps[k]) << "\"" << ((k + 1 < st.deps.size()) ? ", " : "");
        }
        os << "]}" << ((i + 1 < stages.size()) ? "," : "") << "\n";
    }
    os << "  ]\n";
    os << "}\n";
    return os.str();
}

// ============================================================================
// Shared Graph-Based Frontend Backend (Used by BOTH Pure Data & Max/gen~!)
// ============================================================================
struct GraphBox {
    int id{0};
    std::string raw_id;
    std::string op;                 // lowercased opcode e.g. "osc~", "lop~", "cycle", "param", "floatatom"
    std::vector<std::string> args;  // box creation arguments
    std::map<int, int> inlet_src;   // inlet_idx -> upstream GraphBox index
    std::map<int, int> inlet_out;   // inlet_idx -> upstream outlet index (for multi-tap gen~ subpatchers!)
    bool is_control{false};
};

struct GraphLowerer {
    std::vector<GraphBox> boxes;
    ParamRegistry reg;
    std::map<int, std::string> memo_var;
    std::map<int, std::string> memo_inline;
    std::set<int> visiting;
    std::vector<IrStage> stages;
    std::map<std::string, int> send_map;     // s~ / throw~ / delwrite~ name -> box idx
    std::map<std::string, int> delwrite_map; // delwrite~ name -> box idx
    bool detected_fx{false};
    bool has_env_or_amp{false};
    int var_counter{0};

    std::string next_var(const char *pfx) {
        return std::string(pfx) + std::to_string(++var_counter);
    }

    // Resolve an inlet: either upstream box expression, or fallback literal arg, or default string
    std::string resolve_in(int box_idx, int inlet, const std::string &fallback_lit) {
        const auto &b = boxes[static_cast<size_t>(box_idx)];
        auto it = b.inlet_src.find(inlet);
        if (it != b.inlet_src.end()) {
            const int src = it->second;
            if (visiting.count(src)) {
                return "prev"; // Cycle / feedback loop broken cleanly via 1-sample feedback!
            }
            std::string val = eval_box(src);
            // Multi-outlet decorrelation (e.g. Jon Dattorro Reverb tank taps out 1..4 subtracted/summed!)
            auto oit = b.inlet_out.find(inlet);
            if (oit != b.inlet_out.end() && oit->second > 0 && boxes[static_cast<size_t>(src)].op == "gen") {
                static constexpr float kTapMs[4] = {0.0f, 17.3f, 31.7f, 43.1f};
                const float ms = kTapMs[oit->second & 3];
                val = "delay(" + val + ", " + fmt_num(ms) + ")";
            }
            return val;
        }
        return fallback_lit;
    }

    // Lazy fallback inlet resolver: ONLY binds a default macro param if inlet is truly unwired!
    std::string resolve_in_or_param(int box_idx, int inlet, size_t arg_idx,
                                    const char *param_name, double def_v) {
        const auto &b = boxes[static_cast<size_t>(box_idx)];
        if (b.inlet_src.count(inlet)) return resolve_in(box_idx, inlet, "0");
        if (arg_idx < b.args.size() && !b.args[arg_idx].empty()) return b.args[arg_idx];
        return reg.bind(param_name, def_v);
    }

    std::string arg_or(const GraphBox &b, size_t idx, const std::string &def_val) const {
        if (idx < b.args.size() && !b.args[idx].empty()) return b.args[idx];
        return def_val;
    }

    std::string emit_stage(const std::string &var_name, const std::string &expr, bool fb = false) {
        IrStage st{};
        st.id = var_name;
        st.expr = expr;
        st.role = infer_stage_role(expr, false);
        st.feedback = fb;
        stages.push_back(std::move(st));
        return var_name;
    }

    std::string eval_box(int idx) {
        if (idx < 0 || static_cast<size_t>(idx) >= boxes.size()) return "0";
        if (memo_var.count(idx)) return memo_var[idx];
        if (memo_inline.count(idx)) return memo_inline[idx];
        if (visiting.count(idx)) return "prev";
        visiting.insert(idx);

        const GraphBox &b = boxes[static_cast<size_t>(idx)];
        const std::string op = b.op;
        std::string res = "0";
        bool materialize = false;
        const char *stage_pfx = "s";
        bool is_fb = false;

        // --- Inputs & Sources ---
        if (op == "adc~" || op == "in" || op == "in~" || op == "ezadc~") {
            detected_fx = true;
            res = "x";
        } else if (op == "notein" || op == "midiin") {
            res = "note";
        } else if (op == "mtof" || op == "mtof~") {
            std::string a = resolve_in(idx, 0, "note");
            res = (a == "note") ? "freq" : ("mtof(" + a + ")");
        } else if (op == "param" || op == "floatatom" || op == "hsl" || op == "vsl" ||
                   op == "nbx" || op == "dial" || op == "slider" || op == "flonum" || op == "number" ||
                   op == "live.dial" || op == "live.slider" || op == "live.numbox" ||
                   op == "r" || op == "receive") {
            std::string pname = !b.args.empty() ? b.args[0] : ("ctrl" + std::to_string(idx + 1));
            double lo = NAN, hi = NAN, def_v = NAN;
            // Parse gen~ `param cutoff 1200 @min 80 @max 10000`
            for (size_t k = 1; k < b.args.size(); ++k) {
                const std::string ak = to_lower(b.args[k]);
                if (ak == "@min" && k + 1 < b.args.size()) is_number_str(b.args[++k], &lo);
                else if (ak == "@max" && k + 1 < b.args.size()) is_number_str(b.args[++k], &hi);
                else if (ak == "@default" && k + 1 < b.args.size()) is_number_str(b.args[++k], &def_v);
                else if (k == 1 && is_number_str(b.args[k], &def_v)) {}
            }
            if (is_number_str(pname, &def_v)) {
                pname = "p" + std::to_string(reg.params.size() + 1);
            }
            const std::string pl = to_lower(pname);
            if (pl == "freq" || pl == "pitch" || pl == "hz" || pl == "carrier") res = "freq";
            else if (pl == "gate" || pl == "trig") res = "gate";
            else res = reg.bind(pname, def_v, lo, hi);
        } else if (op == "msg" || op == "sig~" || op == "const") {
            double v = 0.0;
            if (!b.args.empty() && is_number_str(b.args[0], &v)) res = fmt_num(v);
            else res = "1";
        } else if (op == "r~" || op == "receive~" || op == "catch~") {
            std::string bus = arg_or(b, 0, "");
            if (bus.rfind("$0-", 0) == 0) bus = bus.substr(3);
            if (send_map.count(bus)) res = eval_box(send_map[bus]);
            else res = "prev";
        } else if (op == "osc~" || op == "cycle" || op == "cycle~") {
            const std::string f = resolve_in(idx, 0, arg_or(b, 0, "freq"));
            res = "sin(tau*ph(" + f + "))";
            materialize = true; stage_pfx = "osc";
        } else if (op == "phasor~" || op == "phasor") {
            const std::string f = resolve_in(idx, 0, arg_or(b, 0, "freq"));
            res = "ph(" + f + ")";
        } else if (op == "saw~" || op == "saw") {
            const std::string f = resolve_in(idx, 0, arg_or(b, 0, "freq"));
            res = "saw(ph(" + f + "))";
            materialize = true; stage_pfx = "osc";
        } else if (op == "rect~" || op == "pulse~" || op == "pulse") {
            const std::string f = resolve_in(idx, 0, arg_or(b, 0, "freq"));
            const std::string pw = resolve_in(idx, 1, arg_or(b, 1, "0.5"));
            res = "pulse(ph(" + f + "), " + pw + ")";
            materialize = true; stage_pfx = "osc";
        } else if (op == "tri~" || op == "tri") {
            const std::string f = resolve_in(idx, 0, arg_or(b, 0, "freq"));
            res = "tri(ph(" + f + "))";
            materialize = true; stage_pfx = "osc";
        } else if (op == "noise~" || op == "noise") {
            res = "noise()";
            materialize = true; stage_pfx = "n";
        } else if (op == "line~" || op == "vline~" || op == "adsr~") {
            has_env_or_amp = true;
            res = "env";
        }
        // --- Math & Mixing ---
        else if (is_number_str(op)) {
            double v = 0.0;
            is_number_str(op, &v);
            res = fmt_num(v);
        } else if (op == "+~" || op == "+") {
            res = "(" + resolve_in(idx, 0, "0") + " + " + resolve_in(idx, 1, arg_or(b, 0, "0")) + ")";
        } else if (op == "-~" || op == "-") {
            res = "(" + resolve_in(idx, 0, "0") + " - " + resolve_in(idx, 1, arg_or(b, 0, "0")) + ")";
        } else if (op == "*~" || op == "*") {
            const std::string a = resolve_in(idx, 0, "0");
            const std::string c = resolve_in(idx, 1, arg_or(b, 0, "1"));
            res = "(" + a + " * " + c + ")";
        } else if (op == "/~" || op == "/") {
            res = "(" + resolve_in(idx, 0, "0") + " / max(0.001, abs(" + resolve_in(idx, 1, arg_or(b, 0, "1")) + ")))";
        } else if (op == "mix" || op == "lerp") {
            res = "mix(" + resolve_in(idx, 0, "0") + ", " + resolve_in(idx, 1, "0") + ", " + resolve_in(idx, 2, arg_or(b, 0, "0.5")) + ")";
        } else if (op == "sin" || op == "cos" || op == "abs" || op == "sqrt" || op == "exp" || op == "floor") {
            res = op + "(" + resolve_in(idx, 0, "0") + ")";
            if (op == "exp" || op == "cos") { materialize = true; stage_pfx = (op == "exp") ? "shp" : "osc"; }
        } else if (op == "cos~") {
            res = "cos(tau * (" + resolve_in(idx, 0, "ph(freq)") + "))";
            materialize = true; stage_pfx = "osc";
        } else if (op == "wrap~" || op == "fract") {
            const std::string v = resolve_in(idx, 0, "0");
            res = "((" + v + ") - floor(" + v + "))";
        } else if (op == "int") {
            res = "floor(" + resolve_in(idx, 0, "0") + ")";
        } else if (op == "max" || op == "min") {
            res = op + "(" + resolve_in(idx, 0, "0") + ", " + resolve_in(idx, 1, arg_or(b, 0, "0")) + ")";
        } else if (op == "oopsy.cv2hz") {
            // Eurorack 1V/oct CV -> Hz: anchor first oscillator pitch directly to MIDI `freq` for instant DAW playability!
            const std::string cv = resolve_in(idx, 0, "0");
            if (cv.find("cv") != std::string::npos || cv.find("pitch") != std::string::npos || cv == "0") {
                res = "freq";
            } else {
                res = "(freq * pow(2, clamp(" + cv + ", -2, 4)))";
            }
        } else if (op == "oopsy.ctrl.smooth3" || op == "mstosamps" || op == "sampstoms" || op == "pack" || op == "t" || op == "trigger") {
            res = resolve_in(idx, 0, arg_or(b, 0, "0"));
        } else if (op == "gen") {
            // Inline Max `gen @title ...` subpatcher abstraction -> musical Aethel primitive!
            std::string all_args;
            for (const auto &a : b.args) all_args += " " + to_lower(a);
            const std::string xin = resolve_in(idx, 0, "x");
            if (all_args.find("allpass") != std::string::npos || all_args.find("diffus") != std::string::npos) {
                res = "apf(apf(" + xin + ", 13.7, 0.65), 23.1, 0.62)";
                materialize = true; stage_pfx = "diff"; is_fb = true;
            } else if (all_args.find("tank") != std::string::npos || all_args.find("reverb") != std::string::npos) {
                const std::string dec = resolve_in_or_param(idx, 1, 99, "decay", 0.72);
                const std::string dmp = resolve_in_or_param(idx, 2, 99, "damping", 0.45);
                res = "comb(apf(" + xin + ", 29.3, 0.62), 53.7, clamp(" + dec + ", 0.1, 0.92), 1200 + (1 - clamp(" + dmp + ", 0, 0.95))*7000)";
                materialize = true; stage_pfx = "tank"; is_fb = true;
            } else {
                res = xin;
            }
        }
        // --- Filters ---
        else if (op == "lop~" || op == "onepole" || op == "lores~") {
            const std::string x_in = resolve_in(idx, 0, "0");
            const std::string fc = resolve_in_or_param(idx, 1, 0, "cutoff", 1200.0);
            const std::string q  = (op == "lores~") ? resolve_in(idx, 2, arg_or(b, 1, "1.2")) : "0.707";
            res = "lp(" + x_in + ", " + fc + ", " + q + ")";
            materialize = true; stage_pfx = "flt";
        } else if (op == "hip~") {
            const std::string x_in = resolve_in(idx, 0, "0");
            const std::string fc = resolve_in(idx, 1, arg_or(b, 0, "120"));
            res = "hp(" + x_in + ", " + fc + ", 0.707)";
            materialize = true; stage_pfx = "flt";
        } else if (op == "bp~" || op == "vcf~" || op == "reson~" || op == "svf~") {
            const std::string x_in = resolve_in(idx, 0, "0");
            const std::string fc = resolve_in_or_param(idx, 1, 0, "cutoff", 1400.0);
            const std::string q  = resolve_in_or_param(idx, 2, 1, "res", 2.0);
            res = (op == "svf~") ? ("lp(" + x_in + ", " + fc + ", " + q + ")")
                                 : ("bp(" + x_in + ", " + fc + ", " + q + ")");
            materialize = true; stage_pfx = "flt";
        } else if (op == "moog~" || op == "bob~" || op == "ladder~" || op == "ladder") {
            const std::string x_in = resolve_in(idx, 0, "0");
            const std::string fc = resolve_in_or_param(idx, 1, 0, "cutoff", 1200.0);
            const std::string r  = resolve_in_or_param(idx, 2, 1, "res", 1.5);
            res = "ladder(" + x_in + ", " + fc + ", " + r + ")";
            materialize = true; stage_pfx = "flt";
        }
        // --- Nonlinear / Shapers / Mod ---
        else if (op == "tanh~" || op == "tanh" || op == "atan") {
            res = "adaa_tanh(" + resolve_in(idx, 0, "0") + ")";
            materialize = true; stage_pfx = "sat";
        } else if (op == "fold~" || op == "fold") {
            res = "adaa_fold(" + resolve_in(idx, 0, "0") + ")";
            materialize = true; stage_pfx = "fld";
        } else if (op == "clip~" || op == "clip" || op == "clamp") {
            const std::string x_in = resolve_in(idx, 0, "0");
            const std::string lo = resolve_in(idx, 1, arg_or(b, 0, "-1"));
            const std::string hi = resolve_in(idx, 2, arg_or(b, 1, "1"));
            res = "clip(" + x_in + ", " + lo + ", " + hi + ")";
            materialize = true; stage_pfx = "clp";
        } else if (op == "samphold~" || op == "sah" || op == "latch") {
            res = "sah(" + resolve_in(idx, 0, "noise()") + ", " + resolve_in(idx, 1, "sin(tau*ph(6))") + ")";
            materialize = true; stage_pfx = "sh";
        } else if (op == "dcblock" || op == "dcblock~") {
            res = "dc(" + resolve_in(idx, 0, "0") + ")";
        } else if (op == "env~") {
            res = "envf(" + resolve_in(idx, 0, "0") + ", 5, 60)";
        } else if (op == "slide" || op == "slop~") {
            res = "slew(" + resolve_in(idx, 0, "0") + ", " + resolve_in(idx, 1, "18") + ")";
        } else if (op == "history") {
            const std::string hin = resolve_in(idx, 0, "");
            res = hin.empty() ? "(z1(prev) * 0.25)" : ("z1(" + hin + ")");
            is_fb = true;
        }
        // --- Delays / Feedback ---
        else if (op == "delread~" || op == "delread4~" || op == "vd~") {
            std::string dname = arg_or(b, 0, "");
            if (dname.rfind("$0-", 0) == 0) dname = dname.substr(3);
            const std::string ms = resolve_in_or_param(idx, 0, 1, "delay_ms", 65.0);
            std::string src_sig = "prev";
            if (delwrite_map.count(dname)) {
                const int dw = delwrite_map[dname];
                if (!visiting.count(dw)) src_sig = resolve_in(dw, 0, "0");
            }
            if (src_sig.find("prev") != std::string::npos) {
                res = "comb(" + src_sig + ", " + ms + ", " + reg.bind("fb", 0.55) + ", 4500)";
                is_fb = true;
            } else {
                res = "delay(" + src_sig + ", " + ms + ")";
            }
            materialize = true; stage_pfx = "dly";
        } else if (op == "delay" || op == "delay~" || op == "tapout~") {
            const std::string x_in = resolve_in(idx, 0, "0");
            std::string ms = resolve_in_or_param(idx, 1, 99, "delay_ms", 45.0);
            if (ms.find("samplerate") != std::string::npos) ms = reg.bind("delay_ms", 45.0);
            res = "delay(" + x_in + ", clamp(" + ms + ", 1, 320))";
            materialize = true; stage_pfx = "dly";
        } else if (op == "allpass" || op == "allpass~") {
            const std::string x_in = resolve_in(idx, 0, "0");
            const std::string ms = resolve_in(idx, 1, arg_or(b, 0, "24"));
            const std::string g  = resolve_in(idx, 2, arg_or(b, 1, "0.6"));
            res = "apf(" + x_in + ", " + ms + ", " + g + ")";
            materialize = true; stage_pfx = "apf";
            is_fb = true;
        } else if (op == "delwrite~" || op == "s~" || op == "send~" || op == "throw~" || op == "tapin~") {
            res = resolve_in(idx, 0, "0");
        } else if (op == "dac~" || op == "ezdac~" || op == "out" || op == "out~" || op == "output~") {
            const std::string l_in = resolve_in(idx, 0, "0");
            const std::string r_in = resolve_in(idx, 1, "");
            if (!r_in.empty() && r_in != l_in) {
                res = "select(ch, " + l_in + ", " + r_in + ")";
            } else {
                res = l_in;
            }
        } else if ((op == "expr~" || op == "expr") && !b.args.empty()) {
            // Translate Pd `$v1..$v4` and Max gen~ `in1..in4` -> upstream inlets
            std::string ex;
            for (size_t k = 0; k < b.args.size(); ++k) {
                if (k > 0) ex += " ";
                ex += b.args[k];
            }
            for (int v = 1; v <= 4; ++v) {
                for (const std::string &tok : {std::string("$v") + std::to_string(v), std::string("in") + std::to_string(v)}) {
                    size_t p = 0;
                    while ((p = ex.find(tok, p)) != std::string::npos) {
                        const bool left_ok = (p == 0 || (!std::isalnum(static_cast<unsigned char>(ex[p - 1])) && ex[p - 1] != '_'));
                        const size_t after = p + tok.size();
                        const bool right_ok = (after >= ex.size() || (!std::isalnum(static_cast<unsigned char>(ex[after])) && ex[after] != '_'));
                        if (left_ok && right_ok) {
                            const std::string rep = "(" + resolve_in(idx, v - 1, "0") + ")";
                            ex.replace(p, tok.size(), rep);
                            p += rep.size();
                        } else {
                            p = after;
                        }
                    }
                }
            }
            res = ex;
            materialize = true; stage_pfx = "ex";
        } else {
            // Graceful passthrough for unrecognized utility/UI boxes
            if (b.inlet_src.count(0)) res = resolve_in(idx, 0, "0");
            else res = "0";
        }

        visiting.erase(idx);
        if (materialize) {
            const std::string vname = next_var(stage_pfx);
            emit_stage(vname, res, is_fb);
            memo_var[idx] = vname;
            return vname;
        }
        memo_inline[idx] = res;
        return res;
    }

    PatchImportResult finalize(PatchFormat fmt, const char *fmt_label, const std::string &title, bool hint_fx) {
        PatchImportResult out{};
        out.format = fmt;
        out.format_label = fmt_label;
        out.title = title.empty() ? (std::string(fmt_label) + " PATCH") : title;
        out.raw_box_count = static_cast<int>(boxes.size());

        // Pre-index named wireless buses & delay lines (strip Pd `$0-` locality prefixes cleanly!)
        auto clean_bus = [](std::string nm) {
            if (nm.rfind("$0-", 0) == 0) nm = nm.substr(3);
            return nm;
        };
        for (size_t i = 0; i < boxes.size(); ++i) {
            const auto &b = boxes[i];
            if ((b.op == "s~" || b.op == "send~" || b.op == "throw~" || b.op == "s" || b.op == "send") && !b.args.empty()) {
                send_map[clean_bus(b.args[0])] = static_cast<int>(i);
            }
            if (b.op == "delwrite~" && !b.args.empty()) {
                delwrite_map[clean_bus(b.args[0])] = static_cast<int>(i);
            }
        }

        // Find output sink boxes (dac~ / output~ / out / ezdac~)
        std::vector<int> sinks;
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].op == "dac~" || boxes[i].op == "ezdac~" || boxes[i].op == "out" ||
                boxes[i].op == "out~" || boxes[i].op == "output~") {
                sinks.push_back(static_cast<int>(i));
            }
        }
        if (sinks.empty() && !boxes.empty()) {
            sinks.push_back(static_cast<int>(boxes.size() - 1));
        }
        if (sinks.empty()) {
            out.error_msg = "NO DSP BOXES FOUND";
            return out;
        }

        std::string final_expr;
        if (sinks.size() == 1) {
            final_expr = eval_box(sinks[0]);
        } else {
            // Multiple out boxes (e.g. gen~ `out 1` + `out 2`) -> stereo select(ch, L, R)!
            const std::string l = eval_box(sinks[0]);
            const std::string r = eval_box(sinks[1]);
            final_expr = (l == r) ? l : ("select(ch, " + l + ", " + r + ")");
        }

        out.is_fx = detected_fx || hint_fx;
        // Always gate Synth output by `* env` unless the final output expression already multiplies `env`
        // (prevents continuous Pd/Max tutorial patches like `E08.phase.mod.pd` from droning endlessly!).
        if (!out.is_fx && final_expr.find("env") == std::string::npos) {
            final_expr = "(" + final_expr + ") * env";
        }

        IrStage bus{};
        bus.id = "out";
        bus.role = "bus";
        bus.expr = final_expr;
        stages.push_back(bus);

        std::ostringstream code;
        for (size_t i = 0; i < stages.size(); ++i) {
            if (i > 0) code << "; ";
            code << stages[i].id << " = " << stages[i].expr;
        }

        out.ok = true;
        out.formel_code = code.str();
        out.stage_count = static_cast<int>(stages.size());
        out.param_count = static_cast<int>(reg.params.size());
        out.matrix_json = build_matrix_json(out.title, fmt_label, out.is_fx, stages, reg.params);
        out.notes = std::string("Imported from ") + fmt_label + " (" + std::to_string(out.raw_box_count) +
                    " boxes -> " + std::to_string(out.stage_count) + " structured stages)";
        char sum[128]{};
        std::snprintf(sum, sizeof(sum), "IMPORTED %s (%d BOXES -> %d STAGES, %d DIALS)",
                      fmt_label, out.raw_box_count, out.stage_count, out.param_count);
        out.summary = sum;
        return out;
    }
};

// ============================================================================
// Frontend 1: Pure Data (.pd) Parser
// ============================================================================
inline PatchImportResult import_pure_data(const std::string &src, bool hint_fx) {
    GraphLowerer gl;
    std::string title = "PD PATCH";

    // Reassemble multi-line Pd statements ending in `;`
    std::vector<std::string> records;
    std::string cur;
    std::istringstream iss(src);
    std::string line;
    while (std::getline(iss, line)) {
        const std::string tl = trim(line);
        if (tl.empty()) continue;
        if (!cur.empty()) cur += ' ';
        cur += tl;
        if (!cur.empty() && cur.back() == ';') {
            cur.pop_back();
            records.push_back(trim(cur));
            cur.clear();
        }
    }
    if (!trim(cur).empty()) records.push_back(trim(cur));

    auto split_ws = [](const std::string &s) {
        std::vector<std::string> toks;
        std::istringstream ss(s);
        std::string t;
        while (ss >> t) {
            // Unescape Pd backslash tokens like `\,` or `\$1`
            std::string clean;
            for (size_t i = 0; i < t.size(); ++i) {
                if (t[i] == '\\' && i + 1 < t.size()) clean.push_back(t[++i]);
                else clean.push_back(t[i]);
            }
            toks.push_back(clean);
        }
        return toks;
    };

    // Track Pure Data canvas nesting! Each nested `#N canvas ...` starts a subpatch whose
    // objects do NOT increment root-canvas box indices until `#X restore` returns to root!
    int canvas_depth = -1;
    for (const auto &rec : records) {
        auto toks = split_ws(rec);
        if (toks.size() < 2) continue;
        if (toks[0] == "#N" && toks[1] == "canvas") {
            ++canvas_depth;
            if (canvas_depth == 0 && toks.size() >= 7 && !is_number_str(toks[6])) {
                title = to_upper(toks[6]);
            }
            continue;
        }
        if (toks[0] != "#X") continue;
        const std::string kind = toks[1];

        if (kind == "restore") {
            canvas_depth = std::max(0, canvas_depth - 1);
            if (canvas_depth == 0) {
                // In Pd, `#X restore x y name` occupies 1 box slot on the parent canvas!
                GraphBox b{};
                b.id = static_cast<int>(gl.boxes.size());
                b.op = (toks.size() >= 5) ? to_lower(toks[4]) : "subpatch";
                gl.boxes.push_back(std::move(b));
            }
            continue;
        }
        if (canvas_depth > 0) continue; // Ignore internal subpatch graphs so root indices stay 100% exact!

        if (kind == "obj" && toks.size() >= 5) {
            GraphBox b{};
            b.id = static_cast<int>(gl.boxes.size());
            b.op = to_lower(toks[4]);
            for (size_t k = 5; k < toks.size(); ++k) b.args.push_back(toks[k]);
            // Special Pd GUI sliders: `#X obj x y hsl w h lo hi ...` -> extract label/range!
            if ((b.op == "hsl" || b.op == "vsl" || b.op == "nbx") && b.args.size() >= 4) {
                std::string lbl = (b.args.size() > 9 && b.args[9] != "empty") ? b.args[9] : ("ctrl" + std::to_string(b.id + 1));
                std::string lo_s = b.args[2];
                std::string hi_s = b.args[3];
                b.args = {lbl, "@min", lo_s, "@max", hi_s};
            }
            gl.boxes.push_back(std::move(b));
        } else if (kind == "floatatom" || kind == "symbolatom" || kind == "msg" || kind == "text") {
            GraphBox b{};
            b.id = static_cast<int>(gl.boxes.size());
            b.op = kind;
            if (kind == "floatatom") {
                // #X floatatom x y width lo hi pos label rcv snd
                std::string lbl;
                if (toks.size() > 8 && toks[8] != "-") lbl = toks[8];
                else if (toks.size() > 9 && toks[9] != "-") lbl = toks[9];
                else lbl = "ctrl" + std::to_string(b.id + 1);
                // Strip Pd `$0-` locality prefix cleanly
                if (lbl.rfind("$0-", 0) == 0) lbl = lbl.substr(3);
                b.args.push_back(lbl);
                if (toks.size() > 6) {
                    double lo = 0, hi = 0;
                    if (is_number_str(toks[5], &lo) && is_number_str(toks[6], &hi) && hi > lo) {
                        b.args.push_back("@min"); b.args.push_back(toks[5]);
                        b.args.push_back("@max"); b.args.push_back(toks[6]);
                    }
                }
            } else if (kind == "msg" && toks.size() >= 5) {
                b.args.push_back(toks[4]);
            }
            gl.boxes.push_back(std::move(b));
        } else if (kind == "connect" && toks.size() >= 6) {
            const int src_id  = std::atoi(toks[2].c_str());
            const int dst_id  = std::atoi(toks[4].c_str());
            const int in_port = std::atoi(toks[5].c_str());
            if (src_id >= 0 && dst_id >= 0 &&
                static_cast<size_t>(src_id) < gl.boxes.size() &&
                static_cast<size_t>(dst_id) < gl.boxes.size()) {
                gl.boxes[static_cast<size_t>(dst_id)].inlet_src[in_port] = src_id;
            }
        }
    }

    return gl.finalize(PatchFormat::PureData, "PURE DATA", title, hint_fx);
}

// ============================================================================
// Frontend 2: Max/MSP & gen~ (.gendsp / .maxpat) Zero-Dependency JSON Parser
//   Automatically unwraps embedded `"text": "gen~"` subpatchers inside full
//   `.maxpat` files AND scopes boxes/lines strictly to the selected patcher!
// ============================================================================
inline PatchImportResult import_max_gen(const std::string &src, bool hint_fx) {
    GraphLowerer gl;
    std::map<std::string, int> id_map;

    auto extract_balanced = [](const std::string &s, size_t open_pos, char open_ch, char close_ch) -> std::string {
        if (open_pos >= s.size() || s[open_pos] != open_ch) return {};
        int depth = 0;
        bool in_str = false;
        for (size_t i = open_pos; i < s.size(); ++i) {
            if (s[i] == '"' && (i == 0 || s[i - 1] != '\\')) in_str = !in_str;
            if (!in_str) {
                if (s[i] == open_ch) ++depth;
                else if (s[i] == close_ch && --depth == 0) return s.substr(open_pos, i - open_pos + 1);
            }
        }
        return {};
    };

    auto find_key_str_shallow = [&](const std::string &blk, const std::string &key) -> std::string {
        const std::string pat = "\"" + key + "\"";
        int depth = 0;
        bool in_str = false;
        for (size_t i = 0; i < blk.size(); ++i) {
            const char ch = blk[i];
            if (ch == '"' && (i == 0 || blk[i - 1] != '\\')) {
                if (!in_str && depth == 1 && blk.compare(i, pat.size(), pat) == 0) {
                    size_t p = blk.find(':', i + pat.size());
                    if (p == std::string::npos) return {};
                    ++p;
                    while (p < blk.size() && std::isspace(static_cast<unsigned char>(blk[p]))) ++p;
                    if (p < blk.size() && blk[p] == '"') {
                        std::string out;
                        ++p;
                        while (p < blk.size()) {
                            char c2 = blk[p++];
                            if (c2 == '\\' && p < blk.size()) out.push_back(blk[p++]);
                            else if (c2 == '"') break;
                            else out.push_back(c2);
                        }
                        return out;
                    }
                    return {};
                }
                in_str = !in_str;
                continue;
            }
            if (!in_str) {
                if (ch == '{' || ch == '[') ++depth;
                else if (ch == '}' || ch == ']') --depth;
            }
        }
        return {};
    };

    auto find_key_block_shallow = [&](const std::string &blk, const std::string &key, char open_ch, char close_ch) -> std::string {
        const std::string pat = "\"" + key + "\"";
        int depth = 0;
        bool in_str = false;
        for (size_t i = 0; i < blk.size(); ++i) {
            const char ch = blk[i];
            if (ch == '"' && (i == 0 || blk[i - 1] != '\\')) {
                if (!in_str && depth == 1 && blk.compare(i, pat.size(), pat) == 0) {
                    size_t p = blk.find(':', i + pat.size());
                    if (p == std::string::npos) return {};
                    ++p;
                    while (p < blk.size() && std::isspace(static_cast<unsigned char>(blk[p]))) ++p;
                    if (p < blk.size() && blk[p] == open_ch) return extract_balanced(blk, p, open_ch, close_ch);
                    return {};
                }
                in_str = !in_str;
                continue;
            }
            if (!in_str) {
                if (ch == '{' || ch == '[') ++depth;
                else if (ch == '}' || ch == ']') --depth;
            }
        }
        return {};
    };

    size_t root_ob = src.find('{');
    std::string root_obj = (root_ob != std::string::npos) ? extract_balanced(src, root_ob, '{', '}') : src;
    std::string active_patcher = find_key_block_shallow(root_obj, "patcher", '{', '}');
    if (active_patcher.empty()) active_patcher = root_obj;

    std::string title = "MAX GEN~ PATCH";
    auto split_json_array = [&](const std::string &arr) -> std::vector<std::string> {
        std::vector<std::string> items;
        if (arr.size() < 2 || arr.front() != '[') return items;
        size_t i = 1;
        while (i + 1 < arr.size()) {
            while (i + 1 < arr.size() && (std::isspace(static_cast<unsigned char>(arr[i])) || arr[i] == ',')) ++i;
            if (i + 1 >= arr.size() || arr[i] == ']') break;
            if (arr[i] == '{') {
                std::string obj = extract_balanced(arr, i, '{', '}');
                if (obj.empty()) break;
                items.push_back(obj);
                i += obj.size();
            } else {
                ++i;
            }
        }
        return items;
    };

    // If outer .maxpat wraps a `gen~` object containing its own `"patcher"`, step straight into that `gen~` DSP graph!
    {
        const std::string outer_boxes_arr = find_key_block_shallow(active_patcher, "boxes", '[', ']');
        for (const auto &entry : split_json_array(outer_boxes_arr)) {
            const std::string box_obj = find_key_block_shallow(entry, "box", '{', '}');
            if (box_obj.empty()) continue;
            const std::string raw_txt = find_key_str_shallow(box_obj, "text");
            const std::string txt = to_lower(raw_txt);
            const std::string mcls = to_lower(find_key_str_shallow(box_obj, "maxclass"));
            if (mcls == "comment" && title == "MAX GEN~ PATCH" && raw_txt.size() >= 3 && raw_txt.size() <= 28) {
                title = to_upper(raw_txt);
            }
            if (txt == "gen~" || txt.rfind("gen~ ", 0) == 0) {
                const std::string sub = find_key_block_shallow(box_obj, "patcher", '{', '}');
                if (!sub.empty()) {
                    active_patcher = sub;
                    break;
                }
            }
        }
    }

    // Parse ONLY top-level boxes & patchlines of `active_patcher` (zero ID collisions with subpatchers!)
    const std::string boxes_arr = find_key_block_shallow(active_patcher, "boxes", '[', ']');
    for (const auto &entry : split_json_array(boxes_arr)) {
        const std::string blk = find_key_block_shallow(entry, "box", '{', '}');
        if (blk.empty()) continue;
        const std::string bid  = find_key_str_shallow(blk, "id");
        const std::string mcls = to_lower(find_key_str_shallow(blk, "maxclass"));
        const std::string txt  = find_key_str_shallow(blk, "text");
        if (bid.empty() || mcls == "comment") continue;

        GraphBox b{};
        b.id = static_cast<int>(gl.boxes.size());
        b.raw_id = bid;
        if (!txt.empty()) {
            std::istringstream ss(txt);
            std::string tok;
            if (ss >> tok) b.op = to_lower(tok);
            while (ss >> tok) b.args.push_back(tok);
        } else {
            b.op = mcls;
            if (mcls == "flonum" || mcls == "number" || mcls == "dial" || mcls == "slider" ||
                mcls == "live.dial" || mcls == "live.slider" || mcls == "live.numbox") {
                const std::string nm = find_key_str_shallow(blk, "varname");
                if (!nm.empty()) b.args.push_back(nm);
            }
        }
        id_map[bid] = b.id;
        gl.boxes.push_back(std::move(b));
    }

    const std::string lines_arr = find_key_block_shallow(active_patcher, "lines", '[', ']');
    for (const auto &entry : split_json_array(lines_arr)) {
        const std::string blk = find_key_block_shallow(entry, "patchline", '{', '}');
        if (blk.empty()) continue;

        auto parse_endpoint = [&](const char *key, std::string &out_id, int &out_port) -> bool {
            const std::string arr = find_key_block_shallow(blk, key, '[', ']');
            if (arr.size() < 2) return false;
            auto parts = split_args_balanced(arr.substr(1, arr.size() - 2), ',');
            if (parts.size() < 2) return false;
            std::string s = trim(parts[0]);
            if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
            out_id = s;
            out_port = std::atoi(parts[1].c_str());
            return true;
        };

        std::string sid, did;
        int sport = 0, dport = 0;
        if (parse_endpoint("source", sid, sport) && parse_endpoint("destination", did, dport)) {
            if (id_map.count(sid) && id_map.count(did)) {
                auto &dst = gl.boxes[static_cast<size_t>(id_map[did])];
                dst.inlet_src[dport] = id_map[sid];
                dst.inlet_out[dport] = sport;
            }
        }
    }

    return gl.finalize(PatchFormat::MaxGen, "MAX/GEN~", title, hint_fx);
}

// ============================================================================
// Frontend 3: SuperCollider (.scd) SynthDef & UGen-Chain Transpiler
// ============================================================================
inline PatchImportResult import_supercollider(const std::string &src, bool hint_fx) {
    PatchImportResult out{};
    out.format = PatchFormat::SuperCollider;
    out.format_label = "SUPERCOLLIDER";
    out.title = "SC SYNTHDEF";

    // Strip // and /* */ comments cleanly
    std::string clean;
    clean.reserve(src.size());
    for (size_t i = 0; i < src.size(); ++i) {
        if (i + 1 < src.size() && src[i] == '/' && src[i + 1] == '/') {
            while (i < src.size() && src[i] != '\n') ++i;
            clean.push_back('\n');
        } else if (i + 1 < src.size() && src[i] == '/' && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) ++i;
            ++i;
        } else {
            clean.push_back(src[i]);
        }
    }

    // Extract SynthDef name if present: SynthDef(\mySynth, { ... }) or SynthDef("mySynth", { ... })
    {
        size_t sd = clean.find("SynthDef");
        if (sd != std::string::npos) {
            size_t lp = clean.find('(', sd);
            size_t cm = clean.find(',', lp);
            if (lp != std::string::npos && cm != std::string::npos && cm > lp) {
                std::string nm = trim(clean.substr(lp + 1, cm - lp - 1));
                if (!nm.empty() && (nm[0] == '\\' || nm[0] == '"' || nm[0] == '\'')) nm = nm.substr(1);
                if (!nm.empty() && (nm.back() == '"' || nm.back() == '\'')) nm.pop_back();
                if (!nm.empty()) out.title = to_upper(nm);
            }
        }
    }

    // Extract function body inside SynthDef's `{ ... }` (skips outer `s.waitForBoot({ ... })` wrappers!)
    std::string body = clean;
    size_t search_from = 0;
    {
        size_t sd = clean.find("SynthDef");
        if (sd != std::string::npos) search_from = sd;
    }
    size_t lb = clean.find('{', search_from);
    if (lb == std::string::npos) lb = clean.find('{');
    if (lb != std::string::npos) {
        int depth = 0;
        size_t rb = clean.size();
        for (size_t i = lb; i < clean.size(); ++i) {
            if (clean[i] == '{') ++depth;
            else if (clean[i] == '}' && --depth == 0) { rb = i; break; }
        }
        body = clean.substr(lb + 1, rb - lb - 1);
    }

    ParamRegistry reg;
    std::map<std::string, std::string> arg_map; // SC arg -> FORMEL expression/param
    bool detected_fx = false;

    auto register_sc_arg = [&](const std::string &decl) {
        size_t eq = decl.find('=');
        std::string nm = trim(eq == std::string::npos ? decl : decl.substr(0, eq));
        double def_v = NAN;
        if (eq != std::string::npos) is_number_str(decl.substr(eq + 1), &def_v);
        const std::string nl = to_lower(nm);
        if (nm.empty() || nl == "out" || nl == "bus" || nl == "doneaction" || nl == "pan" ||
            nl == "att" || nl == "dec" || nl == "sus" || nl == "rel" || nl == "curve" || nl == "crv") {
            if (std::isfinite(def_v)) arg_map[nm] = fmt_num(def_v);
            return;
        }
        if (nl == "freq" || nl == "hz" || nl == "pitch") { arg_map[nm] = "freq"; return; }
        if (nl == "gate" || nl == "trig" || nl == "t_trig") { arg_map[nm] = "gate"; return; }
        if (nl == "amp" || nl == "vel" || nl == "velocity") { arg_map[nm] = "vel"; return; }
        if (nl == "in" || nl == "inbus") { detected_fx = true; arg_map[nm] = "x"; return; }
        // Register in macro param list (actual `[lo..hi=def]` emitted cleanly on first use!)
        reg.register_only(nm, def_v);
        arg_map[nm] = sanitize_ident(nm, "p");
    };

    // Parse `|freq=220, cutoff=1200, res=0.4|` header
    body = trim(body);
    if (!body.empty() && body[0] == '|') {
        size_t end_bar = body.find('|', 1);
        if (end_bar != std::string::npos) {
            for (const auto &a : split_args_balanced(body.substr(1, end_bar - 1), ',')) register_sc_arg(a);
            body = trim(body.substr(end_bar + 1));
        }
    }

    // Rewrite SuperCollider UGen calls & postfix methods recursively into FORMEL
    auto rewrite_expr = [&](auto &self, std::string ex) -> std::string {
        ex = trim(ex);
        if (ex.empty()) return "0";

        // 0a. Collapse `Env.adsr(...).kr(...)` / `Env.perc(...).ar(...)` / `Env(...).kr(...)` directly to `env`!
        for (int iter = 0; iter < 12; ++iter) {
            size_t ep = ex.find("Env");
            if (ep == std::string::npos) break;
            const bool left_ok = (ep == 0 || (!std::isalnum(static_cast<unsigned char>(ex[ep - 1])) && ex[ep - 1] != '_'));
            if (!left_ok || (ep + 3 < ex.size() && std::isalnum(static_cast<unsigned char>(ex[ep + 3])))) break;
            size_t p = ep + 3;
            while (p < ex.size() && (std::isalnum(static_cast<unsigned char>(ex[p])) || ex[p] == '.' || ex[p] == '_')) ++p;
            if (p < ex.size() && ex[p] == '(') {
                int d = 0;
                for (; p < ex.size(); ++p) {
                    if (ex[p] == '(') ++d;
                    else if (ex[p] == ')' && --d == 0) { ++p; break; }
                }
                if (p + 3 <= ex.size() && ex[p] == '.' &&
                    (ex.compare(p + 1, 2, "kr") == 0 || ex.compare(p + 1, 2, "ar") == 0)) {
                    p += 3;
                    while (p < ex.size() && std::isspace(static_cast<unsigned char>(ex[p]))) ++p;
                    if (p < ex.size() && ex[p] == '(') {
                        int d2 = 0;
                        for (; p < ex.size(); ++p) {
                            if (ex[p] == '(') ++d2;
                            else if (ex[p] == ')' && --d2 == 0) { ++p; break; }
                        }
                    }
                }
                ex.replace(ep, p - ep, "env");
            } else {
                break;
            }
        }

        // 0b. Collapse SC `Mix(...)` / `Mix.fill(N, { ... })` and `Rand(a,b)` / `rrand(a,b)` cleanly
        for (int iter = 0; iter < 12; ++iter) {
            size_t mp = ex.find("Mix.fill(");
            if (mp == std::string::npos) break;
            int d = 0;
            size_t end_p = mp + 8;
            for (size_t j = mp + 8; j < ex.size(); ++j) {
                if (ex[j] == '(') ++d;
                else if (ex[j] == ')' && --d == 0) { end_p = j + 1; break; }
            }
            const std::string inner = ex.substr(mp + 9, end_p - (mp + 10));
            size_t lb2 = inner.find('{');
            size_t rb2 = inner.rfind('}');
            std::string rep = "0";
            if (lb2 != std::string::npos && rb2 != std::string::npos && rb2 > lb2) {
                auto sub_stmts = split_args_balanced(inner.substr(lb2 + 1, rb2 - lb2 - 1), ';');
                if (!sub_stmts.empty()) rep = self(self, sub_stmts.back());
            }
            ex.replace(mp, end_p - mp, rep);
        }
        for (const char *rf : {"Mix(", "Rand(", "rrand(", "IRand("}) {
            const std::string pat(rf);
            size_t p = 0;
            while ((p = ex.find(pat, p)) != std::string::npos) {
                int d = 0;
                size_t end_p = p + pat.size() - 1;
                for (size_t j = p + pat.size() - 1; j < ex.size(); ++j) {
                    if (ex[j] == '(') ++d;
                    else if (ex[j] == ')' && --d == 0) { end_p = j + 1; break; }
                }
                const std::string inner = ex.substr(p + pat.size(), end_p - (p + pat.size() + 1));
                auto a = split_args_balanced(inner, ',');
                std::string rep = "0";
                if (pat == "Mix(") {
                    rep = a.empty() ? "0" : self(self, a[0]);
                } else {
                    double v0 = 0.0, v1 = 1.0;
                    if (a.size() >= 2 && is_number_str(a[0], &v0) && is_number_str(a[1], &v1)) rep = fmt_num(0.5 * (v0 + v1));
                    else rep = a.empty() ? "0.5" : a[0];
                }
                ex.replace(p, end_p - p, rep);
                p += rep.size();
            }
        }

        // 0c. Collapse inline SC multichannel array literals `[1.0, 1.001, 2.0]` inside expressions -> first element
        for (int iter = 0; iter < 16; ++iter) {
            size_t lb2 = ex.find('[');
            if (lb2 == std::string::npos) break;
            size_t rb2 = ex.find(']', lb2);
            if (rb2 == std::string::npos) break;
            const std::string inside = ex.substr(lb2 + 1, rb2 - lb2 - 1);
            if (inside.find("..") != std::string::npos) break;
            if (lb2 > 0 && (std::isalnum(static_cast<unsigned char>(ex[lb2 - 1])) || ex[lb2 - 1] == '_')) {
                ex.erase(lb2, rb2 - lb2 + 1);
                continue;
            }
            auto elems = split_args_balanced(inside, ',');
            std::string rep = elems.empty() ? "0" : trim(elems[0]);
            if (elems.size() == 2 && trim(elems[0]) != trim(elems[1]) && inside.find("ph(") != std::string::npos) {
                rep = "select(ch, " + trim(elems[0]) + ", " + trim(elems[1]) + ")";
            }
            ex.replace(lb2, rb2 - lb2 + 1, rep);
        }

        // 1. Rewrite SC UGen.ar(...) / UGen.kr(...) calls (innermost-first safe loop!)
        for (int iter = 0; iter < 48; ++iter) {
            size_t dot = std::string::npos;
            size_t rate_len = 0;
            for (size_t i = 1; i + 3 < ex.size(); ++i) {
                if (ex[i] == '.' && (ex.compare(i + 1, 2, "ar") == 0 || ex.compare(i + 1, 2, "kr") == 0)) {
                    const size_t after = i + 3;
                    if (after >= ex.size() || !std::isalnum(static_cast<unsigned char>(ex[after]))) {
                        dot = i; rate_len = 3; break;
                    }
                }
            }
            if (dot == std::string::npos) break;

            // Walk backward to get UGen class name
            size_t ustart = dot;
            while (ustart > 0 && (std::isalnum(static_cast<unsigned char>(ex[ustart - 1])) || ex[ustart - 1] == '_')) --ustart;
            const std::string ugen = ex.substr(ustart, dot - ustart);
            size_t pos = dot + rate_len;
            while (pos < ex.size() && std::isspace(static_cast<unsigned char>(ex[pos]))) ++pos;

            std::vector<std::string> args;
            size_t call_end = pos;
            if (pos < ex.size() && ex[pos] == '(') {
                int depth = 0;
                size_t j = pos;
                for (; j < ex.size(); ++j) {
                    if (ex[j] == '(') ++depth;
                    else if (ex[j] == ')' && --depth == 0) { call_end = j + 1; break; }
                }
                const std::string inner = ex.substr(pos + 1, (call_end > pos + 1 ? call_end - pos - 2 : 0));
                args = split_args_balanced(inner, ',');
                for (auto &a : args) {
                    // Strip SC keyword prefix e.g. `freq: 440` -> `440`
                    size_t col = a.find(':');
                    if (col != std::string::npos && a.find('?') == std::string::npos) {
                        const std::string lhs = trim(a.substr(0, col));
                        bool all_id = !lhs.empty();
                        for (char c : lhs) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') all_id = false;
                        if (all_id) a = trim(a.substr(col + 1));
                    }
                    a = self(self, a);
                }
            }

            auto arg = [&](size_t idx, const char *def_v) -> std::string {
                return (idx < args.size() && !args[idx].empty()) ? args[idx] : std::string(def_v);
            };

            std::string rep;
            const std::string ul = to_lower(ugen);
            if (ul == "sinosc" || ul == "sinoscfb" || ul == "fskinosc" || ul == "osc") {
                rep = "sin(tau*ph(" + arg(0, "freq") + "))";
            } else if (ul == "saw" || ul == "lfsaw") {
                rep = "saw(ph(" + arg(0, "freq") + "))";
            } else if (ul == "pulse" || ul == "lfpulse") {
                const std::string pw = (ul == "lfpulse") ? arg(2, "0.5") : arg(1, "0.5");
                rep = "pulse(ph(" + arg(0, "freq") + "), " + pw + ")";
            } else if (ul == "lftri" || ul == "varsaw") {
                rep = "tri(ph(" + arg(0, "freq") + "))";
            } else if (ul == "lag" || ul == "lag2" || ul == "varlag") {
                rep = arg(0, "freq");
            } else if (ul == "whitenoise" || ul == "brownnoise") {
                rep = "noise()";
            } else if (ul == "pinknoise") {
                rep = "lp(noise(), 1400, 0.7)";
            } else if (ul == "soundin" || ul == "in") {
                detected_fx = true;
                rep = "x";
            } else if (ul == "rlpf") {
                rep = "lp(" + arg(0, "0") + ", " + arg(1, "1200") + ", 1/max(0.08, " + arg(2, "0.5") + "))";
            } else if (ul == "rhpf") {
                rep = "hp(" + arg(0, "0") + ", " + arg(1, "400") + ", 1/max(0.08, " + arg(2, "0.5") + "))";
            } else if (ul == "lpf" || ul == "onepole") {
                rep = "lp(" + arg(0, "0") + ", " + arg(1, "1200") + ", 0.707)";
            } else if (ul == "hpf") {
                rep = "hp(" + arg(0, "0") + ", " + arg(1, "120") + ", 0.707)";
            } else if (ul == "bpf" || ul == "resonz") {
                rep = "bp(" + arg(0, "0") + ", " + arg(1, "1200") + ", 1/max(0.08, " + arg(2, "0.35") + "))";
            } else if (ul == "brf") {
                rep = "notch(" + arg(0, "0") + ", " + arg(1, "1200") + ", 1/max(0.08, " + arg(2, "0.4") + "))";
            } else if (ul == "moogff" || ul == "moogladder") {
                rep = "ladder(" + arg(0, "0") + ", " + arg(1, "1200") + ", " + arg(2, "1.6") + ")";
            } else if (ul == "combl" || ul == "combc" || ul == "combn") {
                rep = "comb(" + arg(0, "0") + ", (" + arg(2, "0.04") + ")*1000, 0.65, 4500)";
            } else if (ul == "allpassl" || ul == "allpassc" || ul == "allpassn") {
                rep = "apf(" + arg(0, "0") + ", (" + arg(2, "0.025") + ")*1000, 0.6)";
            } else if (ul == "delayl" || ul == "delayc" || ul == "delayn") {
                rep = "delay(" + arg(0, "0") + ", (" + arg(2, "0.04") + ")*1000)";
            } else if (ul == "leakdc") {
                rep = "dc(" + arg(0, "0") + ")";
            } else if (ul == "latch") {
                rep = "sah(" + arg(0, "noise()") + ", " + arg(1, "sin(tau*ph(6))") + ")";
            } else if (ul == "amplitude") {
                rep = "envf(" + arg(0, "0") + ", 5, 60)";
            } else if (ul == "envgen" || ul == "line" || ul == "xline") {
                rep = "env";
            } else if (ul == "pan2" || ul == "splay" || ul == "balance2") {
                rep = arg(0, "0");
            } else if (ul == "out") {
                rep = arg(1, arg(0, "0").c_str());
            } else if (ul == "limiter") {
                rep = "adaa_tanh(" + arg(0, "0") + ")";
            } else {
                rep = args.empty() ? "0" : arg(0, "0");
            }
            ex.replace(ustart, call_end - ustart, rep);
        }

        // 2. Rewrite SC postfix methods: .tanh, .softclip, .distort, .fold2, .clip2, .midicps, .midiratio, .dbamp, .sum, .range, .lag
        for (int iter = 0; iter < 32; ++iter) {
            size_t dot = std::string::npos;
            std::string meth;
            static const char *kMeths[] = {
                "exprange", "midiratio", "softclip", "distort", "midicps", "squared",
                "range", "fold2", "clip2", "dbamp", "cubed", "tanh", "abs", "lag", "dup", "pow", "sum", "neg"
            };
            for (const char *m : kMeths) {
                const std::string pat = std::string(".") + m;
                size_t p = ex.find(pat);
                if (p != std::string::npos) {
                    const size_t after = p + pat.size();
                    if (after >= ex.size() || !std::isalnum(static_cast<unsigned char>(ex[after]))) {
                        if (dot == std::string::npos || p < dot) { dot = p; meth = m; }
                    }
                }
            }
            if (dot == std::string::npos) break;

            // Find receiver expression directly before `.method`
            size_t rstart = dot;
            if (rstart > 0 && ex[rstart - 1] == ')') {
                int d = 0;
                while (rstart > 0) {
                    --rstart;
                    if (ex[rstart] == ')') ++d;
                    else if (ex[rstart] == '(' && --d == 0) break;
                }
                while (rstart > 0 && (std::isalnum(static_cast<unsigned char>(ex[rstart - 1])) || ex[rstart - 1] == '_')) --rstart;
            } else {
                while (rstart > 0 && (std::isalnum(static_cast<unsigned char>(ex[rstart - 1])) || ex[rstart - 1] == '_')) --rstart;
            }
            const std::string recv = ex.substr(rstart, dot - rstart);
            size_t pos = dot + 1 + meth.size();
            size_t mend = pos;
            std::vector<std::string> margs;
            if (pos < ex.size() && ex[pos] == '(') {
                int d = 0;
                for (size_t j = pos; j < ex.size(); ++j) {
                    if (ex[j] == '(') ++d;
                    else if (ex[j] == ')' && --d == 0) { mend = j + 1; break; }
                }
                margs = split_args_balanced(ex.substr(pos + 1, mend - pos - 2), ',');
            }

            std::string rep = recv;
            if (meth == "tanh" || meth == "distort") rep = "adaa_tanh(" + recv + ")";
            else if (meth == "softclip") rep = "softclip(" + recv + ")";
            else if (meth == "abs") rep = "abs(" + recv + ")";
            else if (meth == "midicps") rep = "mtof(" + recv + ")";
            else if (meth == "fold2") rep = "adaa_fold(" + recv + ")";
            else if (meth == "clip2") {
                const std::string a = margs.empty() ? "1" : margs[0];
                rep = "clip(" + recv + ", -(" + a + "), " + a + ")";
            } else if (meth == "range" || meth == "exprange") {
                const std::string lo = margs.size() > 0 ? margs[0] : "0";
                const std::string hi = margs.size() > 1 ? margs[1] : "1";
                rep = "(" + lo + " + (" + hi + " - " + lo + ")*(0.5 + 0.5*(" + recv + ")))";
            } else if (meth == "lag") {
                rep = "slew(" + recv + ", 18)";
            } else if (meth == "pow") {
                const std::string e = margs.empty() ? "2" : margs[0];
                rep = "pow(" + recv + ", " + e + ")";
            } else if (meth == "midiratio") {
                rep = "pow(2, (" + recv + ")/12)";
            } else if (meth == "dbamp") {
                rep = "pow(10, (" + recv + ")/20)";
            } else if (meth == "squared") {
                rep = "((" + recv + ")*(" + recv + "))";
            } else if (meth == "cubed") {
                rep = "((" + recv + ")*(" + recv + ")*(" + recv + "))";
            } else if (meth == "neg") {
                rep = "(-(" + recv + "))";
            } else if (meth == "dup" || meth == "sum") {
                rep = recv;
            }
            ex.replace(rstart, mend - rstart, rep);
        }

        // Remove SC array literal wrappers `[a, b]` -> `select(ch, a, b)`
        if (ex.size() >= 2 && ex.front() == '[' && ex.back() == ']') {
            auto elems = split_args_balanced(ex.substr(1, ex.size() - 2), ',');
            if (elems.size() >= 2) ex = "select(ch, " + elems[0] + ", " + elems[1] + ")";
            else if (elems.size() == 1) ex = elems[0];
        }

        return ex;
    };

    // Split SC body on `;`
    auto raw_stmts = split_args_balanced(body, ';');
    std::vector<IrStage> stages;
    int raw_count = 0;

    // Replace registered arg identifiers with inline `[lo..hi=def]` on first occurrence
    auto annotate_params = [&](const std::string &expr) -> std::string {
        std::string res;
        size_t i = 0;
        while (i < expr.size()) {
            if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
                size_t j = i + 1;
                while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
                const std::string tok = expr.substr(i, j - i);
                // Don't rewrite function call names (followed by `(`)
                size_t k = j;
                while (k < expr.size() && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
                const bool is_fn = (k < expr.size() && expr[k] == '(');
                if (!is_fn && arg_map.count(tok)) {
                    const std::string &mapped = arg_map[tok];
                    if (mapped == "freq" || mapped == "gate" || mapped == "vel" || mapped == "x") {
                        res += mapped;
                    } else {
                        // Look up in reg.params to emit `[lo..hi=def]` on first occurrence
                        std::string out_tok = mapped;
                        for (const auto &p : reg.params) {
                            if (p.name == mapped) { out_tok = reg.format_ref(p); break; }
                        }
                        res += out_tok;
                    }
                } else {
                    res += tok;
                }
                i = j;
            } else {
                res.push_back(expr[i++]);
            }
        }
        return res;
    };

    std::map<std::string, std::string> local_rename;
    auto rename_locals = [&](const std::string &expr) -> std::string {
        if (local_rename.empty()) return expr;
        std::string res;
        size_t i = 0;
        while (i < expr.size()) {
            if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
                size_t j = i + 1;
                while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
                const std::string tok = expr.substr(i, j - i);
                size_t k = j;
                while (k < expr.size() && std::isspace(static_cast<unsigned char>(expr[k]))) ++k;
                const bool is_fn = (k < expr.size() && expr[k] == '(');
                if (!is_fn && local_rename.count(tok)) res += local_rename[tok];
                else res += tok;
                i = j;
            } else {
                res.push_back(expr[i++]);
            }
        }
        return res;
    };

    for (auto st : raw_stmts) {
        st = trim(st);
        if (st.empty()) continue;
        ++raw_count;
        if (st.rfind("arg", 0) == 0 && st.size() > 3 && std::isspace(static_cast<unsigned char>(st[3]))) {
            for (const auto &a : split_args_balanced(st.substr(3), ',')) register_sc_arg(a);
            continue;
        }
        if (st.rfind("var", 0) == 0 && st.size() > 3 && std::isspace(static_cast<unsigned char>(st[3]))) {
            st = trim(st.substr(3));
            if (st.find('=') == std::string::npos) continue; // Pure `var sig, flt;` declaration
        }

        size_t eq = st.find('=');
        const bool is_assign = (eq != std::string::npos &&
                                (eq == 0 || (st[eq - 1] != '!' && st[eq - 1] != '<' && st[eq - 1] != '>')) &&
                                (eq + 1 >= st.size() || st[eq + 1] != '='));
        if (is_assign) {
            const std::string raw_lhs = trim(st.substr(0, eq));
            const std::string rhs = rename_locals(annotate_params(rewrite_expr(rewrite_expr, trim(st.substr(eq + 1)))));
            // Skip pure Env.adsr(...) or trivial `env = env` or `freq = freq` no-op assignments
            if (rhs.find("Env.") != std::string::npos) continue;
            if (to_lower(raw_lhs) == "env" && rhs == "env") continue;
            if (to_lower(raw_lhs) == "freq" && rhs == "freq") continue;
            const std::string lhs = sanitize_ident(raw_lhs, "s");
            if (lhs != raw_lhs) local_rename[raw_lhs] = lhs;
            IrStage stage{};
            stage.id = lhs;
            stage.expr = rhs;
            stage.role = infer_stage_role(rhs, false);
            stages.push_back(std::move(stage));
        } else {
            const std::string rhs = rename_locals(annotate_params(rewrite_expr(rewrite_expr, st)));
            if (!rhs.empty() && rhs != "0") {
                IrStage bus{};
                bus.id = "out";
                bus.expr = rhs;
                bus.role = "bus";
                stages.push_back(std::move(bus));
            }
        }
    }

    if (stages.empty()) {
        out.error_msg = "NO SUPERCOLLIDER UGENS FOUND";
        return out;
    }

    out.is_fx = detected_fx || hint_fx;
    if (stages.back().id != "out") {
        IrStage bus{};
        bus.id = "out";
        bus.role = "bus";
        bus.expr = out.is_fx ? stages.back().id : (stages.back().id + " * env");
        stages.push_back(std::move(bus));
    } else if (!out.is_fx && stages.back().expr.find("env") == std::string::npos) {
        stages.back().expr = "(" + stages.back().expr + ") * env";
    }

    std::ostringstream code;
    for (size_t i = 0; i < stages.size(); ++i) {
        if (i > 0) code << "; ";
        code << stages[i].id << " = " << stages[i].expr;
    }

    out.ok = true;
    out.formel_code = code.str();
    out.raw_box_count = std::max(raw_count, static_cast<int>(stages.size()));
    out.stage_count = static_cast<int>(stages.size());
    out.param_count = static_cast<int>(reg.params.size());
    out.matrix_json = build_matrix_json(out.title, "SUPERCOLLIDER", out.is_fx, stages, reg.params);
    out.notes = "Imported from SuperCollider SynthDef (" + out.title + ")";
    char sum[128]{};
    std::snprintf(sum, sizeof(sum), "IMPORTED SUPERCOLLIDER (%d STAGES, %d DIALS)",
                  out.stage_count, out.param_count);
    out.summary = sum;
    return out;
}

// ============================================================================
// Frontend 4: Csound (.csd / .orc) Orchestra Parser
// ============================================================================
inline PatchImportResult import_csound(const std::string &src, bool hint_fx) {
    PatchImportResult out{};
    out.format = PatchFormat::Csound;
    out.format_label = "CSOUND";
    out.title = "CSOUND INSTR";

    ParamRegistry reg;
    std::vector<IrStage> stages;
    std::map<std::string, std::string> k_alias; // Inline k-rate / i-rate aliases cleanly!
    bool detected_fx = false;
    bool inside_instr = (src.find("instr ") == std::string::npos);
    int raw_lines = 0;

    auto resolve_cs_sym = [&](const std::string &sym) -> std::string {
        const std::string s = trim(sym);
        if (k_alias.count(s)) return k_alias[s];
        const std::string sl = to_lower(s);
        if (sl == "p4" || sl == "icps" || sl == "kcps" || sl == "ifreq" || sl == "kfreq") return "freq";
        if (sl == "p5" || sl == "iamp" || sl == "kamp") return "vel";
        if (sl.size() == 2 && sl[0] == 'p' && sl[1] >= '6' && sl[1] <= '9') {
            return reg.bind("p" + sl.substr(1));
        }
        return s;
    };
    auto subst_cs_expr = [&](const std::string &expr) -> std::string {
        std::string res;
        size_t i = 0;
        while (i < expr.size()) {
            if (std::isalpha(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
                size_t j = i + 1;
                while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
                const std::string tok = expr.substr(i, j - i);
                res += resolve_cs_sym(tok);
                i = j;
            } else {
                res.push_back(expr[i++]);
            }
        }
        return res;
    };

    std::istringstream iss(src);
    std::string line;
    while (std::getline(iss, line)) {
        // Strip `;` Csound comments
        size_t semi = line.find(';');
        if (semi != std::string::npos) line = line.substr(0, semi);
        line = trim(line);
        if (line.empty()) continue;

        const std::string low = to_lower(line);
        if (low.rfind("instr ", 0) == 0) {
            inside_instr = true;
            out.title = "INSTR " + to_upper(trim(line.substr(6)));
            continue;
        }
        if (low == "endin" || low.rfind("</csinstruments>", 0) == 0) {
            if (!stages.empty()) break;
            inside_instr = false;
            continue;
        }
        if (!inside_instr) continue;
        if (low.rfind("sr", 0) == 0 || low.rfind("ksmps", 0) == 0 ||
            low.rfind("nchnls", 0) == 0 || low.rfind("0dbfs", 0) == 0) continue;

        ++raw_lines;

        auto map_cs_arg = [&](std::string a) -> std::string { return resolve_cs_sym(a); };

        // Handle `outs aL, aR` or `out aSig`
        if (low.rfind("outs ", 0) == 0 || low.rfind("out ", 0) == 0) {
            const size_t sp = line.find(' ');
            auto args = split_args_balanced(line.substr(sp + 1), ',');
            IrStage bus{};
            bus.id = "out";
            bus.role = "bus";
            if (args.size() >= 2 && trim(args[0]) != trim(args[1])) {
                bus.expr = "select(ch, " + sanitize_ident(args[0], "s") + ", " + sanitize_ident(args[1], "s") + ")";
            } else if (!args.empty()) {
                const std::string a0 = sanitize_ident(args[0], "s");
                if (!stages.empty() && stages.back().id == a0) {
                    stages.back().id = "out";
                    stages.back().role = "bus";
                    continue;
                }
                bus.expr = a0;
            } else {
                bus.expr = "0";
            }
            stages.push_back(std::move(bus));
            continue;
        }

        // Tokenize `lhs opcode arg1, arg2, ...` OR modern Csound 6/7 functional `lhs = opcode(arg1, arg2)`
        std::istringstream ls(line);
        std::string tok0, tok1;
        if (!(ls >> tok0 >> tok1)) continue;
        std::string rest;
        std::getline(ls, rest);
        rest = trim(rest);

        const std::string lhs = sanitize_ident(tok0, "s");
        std::string op = to_lower(tok1);

        // Unwrap modern Csound 6/7 functional call `aFlt = moogladder(aSig, kCut, kRes)` into classic opcode form!
        if (op == "=") {
            const size_t lp = rest.find('(');
            if (lp != std::string::npos && rest.back() == ')') {
                const std::string fn_cand = to_lower(trim(rest.substr(0, lp)));
                bool is_ident = !fn_cand.empty();
                for (char c : fn_cand) if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') is_ident = false;
                static const std::set<std::string> kCsFuncOps = {
                    "cpsmidi", "cpspch", "cpsoct", "ampmidi", "chnget", "madsr", "adsr", "linen", "expon", "line", "expseg",
                    "inch", "in", "ins", "oscil", "oscili", "poscil", "poscil3", "vco2", "noise", "rand", "pinkish", "phasor",
                    "moogladder", "moogvcf", "moogvcf2", "butterlp", "tone", "tonex", "lowpass2", "butterhp", "atone",
                    "butterbp", "reson", "resonx", "comb", "vcomb", "alpass", "delay", "vdelay", "vdelay3",
                    "distort1", "tanh", "fold", "clip", "limit", "dcblock", "dcblock2", "samphold", "port", "portk"
                };
                if (is_ident && kCsFuncOps.count(fn_cand)) {
                    op = fn_cand;
                    rest = trim(rest.substr(lp + 1, rest.size() - lp - 2));
                }
            }
        }

        if (op == "=" || op == "init") {
            double v = 0.0;
            if (is_number_str(rest, &v) && (tok0[0] == 'k' || tok0[0] == 'i')) {
                const std::string pname = tok0.size() > 1 ? tok0.substr(1) : tok0;
                k_alias[tok0] = reg.bind(pname, v);
            } else {
                const std::string sub = subst_cs_expr(rest);
                stages.push_back({lhs, infer_stage_role(sub, false), sub, {}, {}, false});
            }
            continue;
        }

        auto args = split_args_balanced(rest, ',');
        auto arg = [&](size_t idx, const char *def_v) -> std::string {
            return (idx < args.size() && !args[idx].empty()) ? map_cs_arg(args[idx]) : std::string(def_v);
        };

        std::string rhs;
        bool fb = false;
        if (op == "cpsmidi" || op == "cpspch" || op == "cpsoct") {
            k_alias[tok0] = "freq";
            continue;
        } else if (op == "ampmidi") {
            k_alias[tok0] = "vel";
            continue;
        } else if (op == "chnget") {
            std::string nm = rest;
            if (nm.size() >= 2 && nm.front() == '"' && nm.back() == '"') nm = nm.substr(1, nm.size() - 2);
            k_alias[tok0] = reg.bind(nm);
            continue;
        } else if (op == "madsr" || op == "adsr" || op == "linen" || op == "expon" || op == "line" || op == "expseg") {
            k_alias[tok0] = "env";
            continue;
        } else if (op == "inch" || op == "in" || op == "ins") {
            detected_fx = true;
            rhs = "x";
        } else if (op == "oscil" || op == "oscili" || op == "poscil" || op == "poscil3") {
            rhs = "(" + arg(0, "0.6") + ") * sin(tau*ph(" + arg(1, "freq") + "))";
        } else if (op == "vco2") {
            const std::string mode = arg(2, "0");
            if (mode == "2" || mode == "10") rhs = "(" + arg(0, "0.6") + ") * pulse(ph(" + arg(1, "freq") + "), 0.5)";
            else if (mode == "12") rhs = "(" + arg(0, "0.6") + ") * tri(ph(" + arg(1, "freq") + "))";
            else rhs = "(" + arg(0, "0.6") + ") * saw(ph(" + arg(1, "freq") + "))";
        } else if (op == "noise" || op == "rand" || op == "pinkish") {
            rhs = "(" + arg(0, "0.5") + ") * noise()";
        } else if (op == "phasor") {
            rhs = "ph(" + arg(0, "freq") + ")";
        } else if (op == "moogladder" || op == "moogvcf" || op == "moogvcf2") {
            rhs = "ladder(" + sanitize_ident(arg(0, "0"), "s") + ", " + arg(1, "1200") + ", (" + arg(2, "0.5") + ")*3.6)";
        } else if (op == "butterlp" || op == "tone" || op == "tonex" || op == "lowpass2") {
            rhs = "lp(" + sanitize_ident(arg(0, "0"), "s") + ", " + arg(1, "1200") + ", 0.707)";
        } else if (op == "butterhp" || op == "atone") {
            rhs = "hp(" + sanitize_ident(arg(0, "0"), "s") + ", " + arg(1, "120") + ", 0.707)";
        } else if (op == "butterbp" || op == "reson" || op == "resonx") {
            rhs = "bp(" + sanitize_ident(arg(0, "0"), "s") + ", " + arg(1, "1200") + ", 2.0)";
        } else if (op == "comb" || op == "vcomb") {
            rhs = "comb(" + sanitize_ident(arg(0, "0"), "s") + ", (" + arg(2, "0.04") + ")*1000, 0.65, 4500)";
            fb = true;
        } else if (op == "alpass") {
            rhs = "apf(" + sanitize_ident(arg(0, "0"), "s") + ", (" + arg(2, "0.03") + ")*1000, 0.6)";
            fb = true;
        } else if (op == "delay" || op == "vdelay" || op == "vdelay3") {
            rhs = "delay(" + sanitize_ident(arg(0, "0"), "s") + ", (" + arg(1, "0.05") + ")*1000)";
        } else if (op == "distort1" || op == "tanh") {
            rhs = "adaa_tanh(" + sanitize_ident(arg(0, "0"), "s") + " * " + arg(1, "2.5") + ")";
        } else if (op == "fold") {
            rhs = "adaa_fold(" + sanitize_ident(arg(0, "0"), "s") + ")";
        } else if (op == "clip" || op == "limit") {
            rhs = "clip(" + sanitize_ident(arg(0, "0"), "s") + ", -0.95, 0.95)";
        } else if (op == "dcblock" || op == "dcblock2") {
            rhs = "dc(" + sanitize_ident(arg(0, "0"), "s") + ")";
        } else if (op == "samphold") {
            rhs = "sah(" + arg(0, "noise()") + ", " + arg(1, "sin(tau*ph(6))") + ")";
        } else if (op == "port" || op == "portk") {
            rhs = "slew(" + arg(0, "0") + ", 18)";
        } else {
            continue;
        }

        if (!rhs.empty()) {
            stages.push_back({lhs, infer_stage_role(rhs, false), rhs, {}, {}, fb});
        }
    }

    if (stages.empty()) {
        out.error_msg = "NO CSOUND OPCODES FOUND";
        return out;
    }

    out.is_fx = detected_fx || hint_fx;
    if (stages.back().id != "out") {
        stages.push_back({"out", "bus", out.is_fx ? stages.back().id : (stages.back().id + " * env"), {}, {}, false});
    } else if (!out.is_fx && stages.back().expr.find("env") == std::string::npos) {
        // Check if any upstream stage already uses env
        bool uses_env = false;
        for (const auto &s : stages) if (s.expr.find("env") != std::string::npos) uses_env = true;
        if (!uses_env) stages.back().expr = "(" + stages.back().expr + ") * env";
    }

    std::ostringstream code;
    for (size_t i = 0; i < stages.size(); ++i) {
        if (i > 0) code << "; ";
        code << stages[i].id << " = " << stages[i].expr;
    }

    out.ok = true;
    out.formel_code = code.str();
    out.raw_box_count = std::max(raw_lines, static_cast<int>(stages.size()));
    out.stage_count = static_cast<int>(stages.size());
    out.param_count = static_cast<int>(reg.params.size());
    out.matrix_json = build_matrix_json(out.title, "CSOUND", out.is_fx, stages, reg.params);
    out.notes = "Imported from Csound (" + out.title + ")";
    char sum[128]{};
    std::snprintf(sum, sizeof(sum), "IMPORTED CSOUND (%d STAGES, %d DIALS)",
                  out.stage_count, out.param_count);
    out.summary = sum;
    return out;
}

} // namespace importer_detail

// ============================================================================
// Public Entry Point: Auto-Detect & Transpile Any Patch Format!
// ============================================================================
class AethelPatchImporter {
public:
    static PatchFormat detect_format(const std::string &src, const std::string &ext_hint = "") {
        const std::string ext = importer_detail::to_lower(ext_hint);
        if (ext == ".pd") return PatchFormat::PureData;
        if (ext == ".gendsp" || ext == ".maxpat") return PatchFormat::MaxGen;
        if (ext == ".scd" || ext == ".sc") return PatchFormat::SuperCollider;
        if (ext == ".csd" || ext == ".orc") return PatchFormat::Csound;

        if (src.find("#N canvas") != std::string::npos ||
            (src.find("#X obj") != std::string::npos && src.find("#X connect") != std::string::npos)) {
            return PatchFormat::PureData;
        }
        // Accept BOTH full `.maxpat`/`.gendsp` files AND raw Max Ctrl+C clipboard JSON snippets (`{"boxes":..., "lines":...}`)!
        if (src.find("\"boxes\"") != std::string::npos &&
            src.find("\"lines\"") != std::string::npos) {
            return PatchFormat::MaxGen;
        }
        if (src.find("SynthDef") != std::string::npos ||
            src.find("Out.ar") != std::string::npos ||
            src.find("SinOsc.ar") != std::string::npos ||
            src.find("Saw.ar") != std::string::npos ||
            src.find("RLPF.ar") != std::string::npos ||
            src.find("MoogFF.ar") != std::string::npos ||
            src.find("EnvGen.kr") != std::string::npos) {
            return PatchFormat::SuperCollider;
        }
        if (src.find("<CsInstruments>") != std::string::npos ||
            (src.find("instr ") != std::string::npos && src.find("endin") != std::string::npos) ||
            src.find("moogladder") != std::string::npos ||
            src.find("vco2") != std::string::npos ||
            src.find("oscili") != std::string::npos) {
            return PatchFormat::Csound;
        }
        return PatchFormat::NativeFormel;
    }

    static PatchImportResult detect_and_transpile(const std::string &src, bool hint_fx,
                                                  const std::string &ext_hint = "") {
        const PatchFormat fmt = detect_format(src, ext_hint);
        switch (fmt) {
            case PatchFormat::PureData:      return importer_detail::import_pure_data(src, hint_fx);
            case PatchFormat::MaxGen:        return importer_detail::import_max_gen(src, hint_fx);
            case PatchFormat::SuperCollider: return importer_detail::import_supercollider(src, hint_fx);
            case PatchFormat::Csound:        return importer_detail::import_csound(src, hint_fx);
            case PatchFormat::NativeFormel:
            default: {
                PatchImportResult r{};
                r.ok = true;
                r.format = PatchFormat::NativeFormel;
                r.format_label = "FORMEL";
                r.formel_code = src;
                r.is_fx = hint_fx;
                return r;
            }
        }
    }
};

} // namespace aethel_formel
