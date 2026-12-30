// ============================================================================
// aethel_transpile — Universal DSP Patch Transpiler CLI
//
// Converts Pure Data (.pd), SuperCollider (.scd), Max/MSP & gen~ (.gendsp /
// .maxpat) and Csound (.csd) patches into:
//   - Valid, hardware-safe Aethel FORMEL (.aethel) code (default)
//   - Outside-In Aethel MATRIX JSON (--matrix)
//   - Live zero-restart Renoise hot-swap (--live -> live_synth/live_fx.aethel)
// ============================================================================

#include "plugins/aethel_formel/aethel_formel_dsp.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr,
            "Usage: aethel_transpile <patch.pd|.scd|.gendsp|.maxpat|.csd> [--aethel | --matrix | --live] [--fx]\n");
        return 1;
    }

    std::filesystem::path in_path = argv[1];
    std::string mode = "aethel";
    bool force_fx = false;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--matrix") mode = "matrix";
        else if (a == "--live") mode = "live";
        else if (a == "--aethel") mode = "aethel";
        else if (a == "--fx") force_fx = true;
    }

    std::ifstream in(in_path);
    if (!in) {
        std::fprintf(stderr, "Error: cannot open '%s'\n", in_path.c_str());
        return 2;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string src = ss.str();

    const auto res = aethel_formel::AethelPatchImporter::detect_and_transpile(
        src, force_fx, in_path.extension().string());
    if (!res.ok) {
        std::fprintf(stderr, "Transpile error (%s): %s\n", res.format_label.c_str(), res.error_msg.c_str());
        return 3;
    }

    const auto cf = aethel_formel::FormulaCompiler::compile(res.formel_code);
    if (!cf.valid) {
        std::fprintf(stderr, "Generated formula failed compiler audit: %s\n  Code: %s\n",
                     cf.error_msg, res.formel_code.c_str());
        return 4;
    }

    if (mode == "matrix") {
        std::cout << res.matrix_json;
        return 0;
    }

    std::ostringstream aethel_doc;
    aethel_doc << "name=09 IMPORT / " << res.title << "\n"
               << "kind=" << (res.is_fx ? "fx" : "synth") << "\n"
               << "os=2\n"
               << "notes=" << res.notes << "\n"
               << "formula=" << res.formel_code << "\n";

    if (mode == "live") {
        const auto dir = aethel_ui::PresetStore::base_config_dir() / "formulas";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const auto live_fp = dir / (res.is_fx ? "live_fx.aethel" : "live_synth.aethel");
        std::ofstream out(live_fp, std::ios::trunc);
        if (!out) {
            std::fprintf(stderr, "Error: cannot write live file '%s'\n", live_fp.c_str());
            return 5;
        }
        out << aethel_doc.str();
        std::fprintf(stderr, "[LIVE HOT-SWAP] %s -> %s (%d ops, %d dials)\n",
                     res.summary.c_str(), live_fp.c_str(), cf.num_ops, cf.num_vars);
        return 0;
    }

    std::cout << aethel_doc.str();
    std::fprintf(stderr, "[OK] %s (%d ops, %d dials, %d state)\n",
                 res.summary.c_str(), cf.num_ops, cf.num_vars, cf.num_state_slots + cf.num_delay_slots);
    return 0;
}
