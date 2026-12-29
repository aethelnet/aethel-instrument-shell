#pragma once

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace aethel_ui {

struct UserPresetEntry {
    std::string name;
    std::string file_path;
    std::vector<double> values;
    int routing{0};
    bool hq_2x{false};
    bool has_shell{false};
};

// ============================================================================
// PresetStore — Zero-Dependency Cross-Platform User Presets & UI Preferences
//
// Paths:
//   - Windows: %APPDATA%\AethelAudio\presets\<catalog_id>\
//   - macOS:   ~/Library/Application Support/AethelAudio/presets/<catalog_id>/
//   - Linux:   $XDG_CONFIG_HOME/aethel-audio/presets/<catalog_id>/ (or ~/.config/...)
// ============================================================================
class PresetStore {
public:
    static std::filesystem::path base_config_dir() {
        namespace fs = std::filesystem;
#if defined(_WIN32)
        if (const char *ap = std::getenv("APPDATA"); ap && *ap) {
            return fs::path(ap) / "AethelAudio";
        }
        return fs::temp_directory_path() / "AethelAudio";
#elif defined(__APPLE__)
        if (const char *home = std::getenv("HOME"); home && *home) {
            return fs::path(home) / "Library" / "Application Support" / "AethelAudio";
        }
        return fs::temp_directory_path() / "AethelAudio";
#else
        if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
            return fs::path(xdg) / "aethel-audio";
        }
        if (const char *home = std::getenv("HOME"); home && *home) {
            return fs::path(home) / ".config" / "aethel-audio";
        }
        return fs::temp_directory_path() / "aethel-audio";
#endif
    }

    static std::string sanitize_id(const char *raw) {
        std::string out;
        if (!raw) return "P00";
        for (const char *p = raw; *p; ++p) {
            const unsigned char ch = static_cast<unsigned char>(*p);
            if (std::isalnum(ch) || ch == '_' || ch == '-') out.push_back(static_cast<char>(ch));
        }
        return out.empty() ? "P00" : out;
    }

    static std::filesystem::path plugin_preset_dir(const char *catalog_id) {
        return base_config_dir() / "presets" / sanitize_id(catalog_id);
    }

    static std::filesystem::path prefs_file_path() {
        return base_config_dir() / "ui_prefs.cfg";
    }

    static bool load_theme_pref(const char *catalog_id, bool fallback_light) {
        std::error_code ec;
        const auto fp = prefs_file_path();
        if (!std::filesystem::exists(fp, ec)) return fallback_light;
        std::ifstream in(fp);
        if (!in) return fallback_light;
        const std::string key = "theme." + sanitize_id(catalog_id) + "=";
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind(key, 0) == 0) {
                const std::string val = line.substr(key.size());
                if (val == "light" || val == "1") return true;
                if (val == "dark" || val == "0") return false;
            }
        }
        return fallback_light;
    }

    static void save_theme_pref(const char *catalog_id, bool is_light) {
        std::error_code ec;
        const auto fp = prefs_file_path();
        std::filesystem::create_directories(fp.parent_path(), ec);
        const std::string key = "theme." + sanitize_id(catalog_id) + "=";
        std::vector<std::string> lines;
        bool updated = false;
        if (std::filesystem::exists(fp, ec)) {
            std::ifstream in(fp);
            std::string line;
            while (std::getline(in, line)) {
                if (line.empty()) continue;
                if (line.rfind(key, 0) == 0) {
                    lines.push_back(key + (is_light ? "light" : "dark"));
                    updated = true;
                } else {
                    lines.push_back(line);
                }
            }
        }
        if (!updated) lines.push_back(key + (is_light ? "light" : "dark"));
        std::ofstream out(fp, std::ios::trunc);
        if (!out) return;
        for (const auto &l : lines) out << l << "\n";
    }

    static std::vector<UserPresetEntry> load_user_presets(const char *catalog_id) {
        namespace fs = std::filesystem;
        std::vector<UserPresetEntry> result;
        std::error_code ec;
        const auto dir = plugin_preset_dir(catalog_id);
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return result;

        std::vector<fs::path> files;
        for (const auto &de : fs::directory_iterator(dir, ec)) {
            if (de.is_regular_file(ec) && de.path().extension() == ".aethelpreset") {
                files.push_back(de.path());
            }
        }
        std::sort(files.begin(), files.end());

        for (const auto &fp : files) {
            std::ifstream in(fp);
            if (!in) continue;
            UserPresetEntry entry{};
            entry.file_path = fp.string();
            entry.name = fp.stem().string();
            std::string line;
            while (std::getline(in, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
                const auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                const std::string k = line.substr(0, eq);
                const std::string v = line.substr(eq + 1);
                if (k == "name" && !v.empty()) {
                    entry.name = v;
                } else if (k == "routing") {
                    entry.routing = std::clamp(std::atoi(v.c_str()), 0, 2);
                    entry.has_shell = true;
                } else if (k == "hq_2x") {
                    entry.hq_2x = (std::atoi(v.c_str()) != 0);
                    entry.has_shell = true;
                } else if (k == "values") {
                    entry.values.clear();
                    std::stringstream ss(v);
                    std::string item;
                    while (std::getline(ss, item, ',')) {
                        if (!item.empty()) entry.values.push_back(std::strtod(item.c_str(), nullptr));
                    }
                }
            }
            if (!entry.values.empty()) {
                result.push_back(std::move(entry));
            }
        }
        return result;
    }

    static bool save_user_preset(const char *catalog_id,
                                 const std::string &display_name,
                                 const std::vector<double> &values,
                                 int routing, bool hq_2x,
                                 UserPresetEntry *out_entry = nullptr) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const auto dir = plugin_preset_dir(catalog_id);
        fs::create_directories(dir, ec);
        if (ec) return false;

        std::string slug;
        for (char c : display_name) {
            const unsigned char uc = static_cast<unsigned char>(c);
            if (std::isalnum(uc)) slug.push_back(static_cast<char>(std::tolower(uc)));
            else if (c == ' ' || c == '_' || c == '-') slug.push_back('_');
        }
        if (slug.empty()) slug = "user_preset";

        fs::path fp = dir / (slug + ".aethelpreset");
        for (int n = 2; fs::exists(fp, ec) && n < 999; ++n) {
            fp = dir / (slug + "_" + std::to_string(n) + ".aethelpreset");
        }

        std::ofstream out(fp, std::ios::trunc);
        if (!out) return false;
        out << "format=aethel-preset-v1\n";
        out << "plugin=" << sanitize_id(catalog_id) << "\n";
        out << "name=" << display_name << "\n";
        out << "routing=" << std::clamp(routing, 0, 2) << "\n";
        out << "hq_2x=" << (hq_2x ? 1 : 0) << "\n";
        out << "values=";
        for (size_t i = 0; i < values.size(); ++i) {
            if (i > 0) out << ",";
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "%.6f", values[i]);
            out << buf;
        }
        out << "\n";
        out.flush();
        if (!out.good()) return false;

        if (out_entry) {
            out_entry->name = display_name;
            out_entry->file_path = fp.string();
            out_entry->values = values;
            out_entry->routing = routing;
            out_entry->hq_2x = hq_2x;
            out_entry->has_shell = true;
        }
        return true;
    }

    static bool delete_user_preset(const std::string &file_path) {
        if (file_path.empty()) return false;
        std::error_code ec;
        return std::filesystem::remove(std::filesystem::path(file_path), ec);
    }
};

} // namespace aethel_ui
