#include "core/config.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace keepalive::core {

namespace {

int ClampInt(int value, int min_val, int max_val) {
    return std::max(min_val, std::min(value, max_val));
}

std::string TrimWhitespace(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

std::string ExtractFilename(std::string_view raw) {
    std::string trimmed = TrimWhitespace(raw);
    const size_t pos = trimmed.find_last_of("\\/");
    if (pos != std::string::npos) {
        return trimmed.substr(pos + 1);
    }
    return trimmed;
}

std::string EscapeJsonString(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    // Skip raw control characters
                } else {
                    out += c;
                }
                break;
        }
    }
    return out;
}

class MiniJsonParser {
public:
    explicit MiniJsonParser(std::string_view src) : src_(src) {}

    bool ParseConfigObject(Config& cfg, std::string* error_msg) {
        SkipWhitespace();
        if (!Consume('{')) {
            return Fail("Expected '{' at start of config JSON", error_msg);
        }

        SkipWhitespace();
        if (Peek() == '}') {
            ++pos_;
            return true;
        }

        while (true) {
            SkipWhitespace();
            std::string key;
            if (!ParseString(key, error_msg)) {
                return false;
            }
            SkipWhitespace();
            if (!Consume(':')) {
                return Fail("Expected ':' after object key", error_msg);
            }
            SkipWhitespace();

            if (key == "workload_mode") {
                std::string mode_str;
                if (!ParseString(mode_str, error_msg)) return false;
                cfg.workload_mode = WorkloadModeFromString(mode_str);
            } else if (key == "poll_interval_ms") {
                int val = 300;
                if (!ParseInt(val, error_msg)) return false;
                cfg.poll_interval_ms = ClampInt(val, 100, 2000);
            } else if (key == "auto_pause_on_fullscreen_d3d") {
                bool val = true;
                if (!ParseBool(val, error_msg)) return false;
                cfg.auto_pause_on_fullscreen_d3d = val;
            } else if (key == "allow_on_battery") {
                bool val = false;
                if (!ParseBool(val, error_msg)) return false;
                cfg.allow_on_battery = val;
            } else if (key == "battery_pause_below_percent") {
                int val = 25;
                if (!ParseInt(val, error_msg)) return false;
                cfg.battery_pause_below_percent = ClampInt(val, 0, 100);
            } else if (key == "start_minimized") {
                bool val = false;
                if (!ParseBool(val, error_msg)) return false;
                cfg.start_minimized = val;
            } else if (key == "enable_hotkey") {
                bool val = false;
                if (!ParseBool(val, error_msg)) return false;
                cfg.enable_hotkey = val;
            } else if (key == "game_whitelist") {
                std::vector<std::string> list;
                if (!ParseStringArray(list, error_msg)) return false;
                cfg.game_whitelist.clear();
                for (const auto& item : list) {
                    AddWhitelistEntry(cfg, item);
                }
            } else {
                if (!SkipValue(error_msg)) return false;
            }

            SkipWhitespace();
            if (Consume(',')) {
                continue;
            }
            if (Consume('}')) {
                break;
            }
            return Fail("Expected ',' or '}' in config object", error_msg);
        }

        return true;
    }

private:
    char Peek() const {
        return pos_ < src_.size() ? src_[pos_] : '\0';
    }

    bool Consume(char expected) {
        if (pos_ < src_.size() && src_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    void SkipWhitespace() {
        // Strip UTF-8 BOM if at start
        if (pos_ == 0 && src_.size() >= 3 &&
            static_cast<unsigned char>(src_[0]) == 0xEF &&
            static_cast<unsigned char>(src_[1]) == 0xBB &&
            static_cast<unsigned char>(src_[2]) == 0xBF) {
            pos_ = 3;
        }
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    bool Fail(std::string_view msg, std::string* error_msg) {
        if (error_msg != nullptr) {
            *error_msg = std::string(msg) + " at offset " + std::to_string(pos_);
        }
        return false;
    }

    bool ParseString(std::string& out, std::string* error_msg) {
        if (!Consume('"')) {
            return Fail("Expected string literal", error_msg);
        }
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    return Fail("Unterminated escape sequence", error_msg);
                }
                char esc = src_[pos_++];
                switch (esc) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case '/': out += '/'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    default: out += esc; break;
                }
            } else {
                out += c;
            }
        }
        return Fail("Unterminated string literal", error_msg);
    }

    bool ParseBool(bool& out, std::string* error_msg) {
        if (src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out = true;
            return true;
        }
        if (src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out = false;
            return true;
        }
        return Fail("Expected boolean value", error_msg);
    }

    bool ParseInt(int& out, std::string* error_msg) {
        size_t start = pos_;
        if (Peek() == '-') {
            ++pos_;
        }
        size_t digits = 0;
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
            ++digits;
        }
        if (digits == 0) {
            return Fail("Expected integer value", error_msg);
        }
        try {
            out = std::stoi(std::string(src_.substr(start, pos_ - start)));
        } catch (...) {
            return Fail("Integer out of range", error_msg);
        }
        return true;
    }

    bool ParseStringArray(std::vector<std::string>& out, std::string* error_msg) {
        if (!Consume('[')) {
            return Fail("Expected '[' for string array", error_msg);
        }
        out.clear();
        SkipWhitespace();
        if (Consume(']')) {
            return true;
        }
        while (true) {
            SkipWhitespace();
            std::string elem;
            if (!ParseString(elem, error_msg)) {
                return false;
            }
            out.push_back(std::move(elem));
            SkipWhitespace();
            if (Consume(',')) {
                continue;
            }
            if (Consume(']')) {
                return true;
            }
            return Fail("Expected ',' or ']' in array", error_msg);
        }
    }

    bool SkipValue(std::string* error_msg) {
        SkipWhitespace();
        char c = Peek();
        if (c == '"') {
            std::string dummy;
            return ParseString(dummy, error_msg);
        }
        if (c == '{') {
            ++pos_;
            SkipWhitespace();
            if (Consume('}')) return true;
            while (true) {
                SkipWhitespace();
                std::string dummy_key;
                if (!ParseString(dummy_key, error_msg)) return false;
                SkipWhitespace();
                if (!Consume(':')) return Fail("Expected ':' in nested object", error_msg);
                if (!SkipValue(error_msg)) return false;
                SkipWhitespace();
                if (Consume(',')) continue;
                if (Consume('}')) return true;
                return Fail("Expected ',' or '}' in nested object", error_msg);
            }
        }
        if (c == '[') {
            ++pos_;
            SkipWhitespace();
            if (Consume(']')) return true;
            while (true) {
                if (!SkipValue(error_msg)) return false;
                SkipWhitespace();
                if (Consume(',')) continue;
                if (Consume(']')) return true;
                return Fail("Expected ',' or ']' in nested array", error_msg);
            }
        }
        if (src_.substr(pos_, 4) == "true") {
            pos_ += 4;
            return true;
        }
        if (src_.substr(pos_, 5) == "false") {
            pos_ += 5;
            return true;
        }
        if (src_.substr(pos_, 4) == "null") {
            pos_ += 4;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            if (c == '-') ++pos_;
            while (pos_ < src_.size() &&
                   (std::isdigit(static_cast<unsigned char>(src_[pos_])) ||
                    src_[pos_] == '.' || src_[pos_] == 'e' || src_[pos_] == 'E' ||
                    src_[pos_] == '+' || src_[pos_] == '-')) {
                ++pos_;
            }
            return true;
        }
        return Fail("Unexpected token in JSON", error_msg);
    }

    std::string_view src_;
    size_t pos_ = 0;
};

} // namespace

Config DefaultConfig() {
    Config cfg;
    cfg.workload_mode = WorkloadMode::Continuous;
    cfg.poll_interval_ms = 300;
    cfg.auto_pause_on_fullscreen_d3d = true;
    cfg.allow_on_battery = false;
    cfg.battery_pause_below_percent = 25;
    cfg.start_minimized = false;
    cfg.enable_hotkey = false;
    cfg.game_whitelist = {
        "osu!.exe",
        "RobloxPlayerBeta.exe",
        "GeometryDash.exe",
        "bf1.exe",
        "reverse1999.exe",
        "javaw.exe",
        "Adobe Premiere Pro.exe"
    };
    return cfg;
}

std::string ToLowerAscii(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::string WorkloadModeToString(WorkloadMode mode) {
    switch (mode) {
        case WorkloadMode::Relax:
            return "relax";
        case WorkloadMode::Pulsed:
            return "pulsed";
        case WorkloadMode::Continuous:
        default:
            return "continuous";
    }
}

WorkloadMode WorkloadModeFromString(std::string_view text) {
    const std::string lower = ToLowerAscii(text);
    if (lower == "relax") {
        return WorkloadMode::Relax;
    }
    if (lower == "pulsed") {
        return WorkloadMode::Pulsed;
    }
    return WorkloadMode::Continuous;
}

bool AddWhitelistEntry(Config& cfg, std::string_view entry) {
    std::string normalized = ExtractFilename(entry);
    if (normalized.empty()) {
        return false;
    }
    std::string lower_new = ToLowerAscii(normalized);
    for (const auto& existing : cfg.game_whitelist) {
        if (ToLowerAscii(existing) == lower_new) {
            return false;
        }
    }
    cfg.game_whitelist.push_back(std::move(normalized));
    return true;
}

bool RemoveWhitelistEntry(Config& cfg, std::string_view entry) {
    std::string lower_target = ToLowerAscii(TrimWhitespace(entry));
    auto it = std::remove_if(
        cfg.game_whitelist.begin(),
        cfg.game_whitelist.end(),
        [&](const std::string& existing) {
            return ToLowerAscii(existing) == lower_target;
        });
    if (it == cfg.game_whitelist.end()) {
        return false;
    }
    cfg.game_whitelist.erase(it, cfg.game_whitelist.end());
    return true;
}

std::string SerializeConfig(const Config& cfg) {
    std::ostringstream os;
    os << "{\n";
    os << "  \"workload_mode\": \"" << WorkloadModeToString(cfg.workload_mode) << "\",\n";
    os << "  \"poll_interval_ms\": " << ClampInt(cfg.poll_interval_ms, 100, 2000) << ",\n";
    os << "  \"auto_pause_on_fullscreen_d3d\": " << (cfg.auto_pause_on_fullscreen_d3d ? "true" : "false") << ",\n";
    os << "  \"allow_on_battery\": " << (cfg.allow_on_battery ? "true" : "false") << ",\n";
    os << "  \"battery_pause_below_percent\": " << ClampInt(cfg.battery_pause_below_percent, 0, 100) << ",\n";
    os << "  \"start_minimized\": " << (cfg.start_minimized ? "true" : "false") << ",\n";
    os << "  \"enable_hotkey\": " << (cfg.enable_hotkey ? "true" : "false") << ",\n";
    os << "  \"game_whitelist\": [\n";
    for (size_t i = 0; i < cfg.game_whitelist.size(); ++i) {
        os << "    \"" << EscapeJsonString(cfg.game_whitelist[i]) << "\"";
        if (i + 1 < cfg.game_whitelist.size()) {
            os << ",";
        }
        os << "\n";
    }
    os << "  ]\n";
    os << "}\n";
    return os.str();
}

bool ParseConfig(std::string_view json_text, Config& out_cfg, std::string* error_msg) {
    Config parsed = DefaultConfig();
    MiniJsonParser parser(json_text);
    if (!parser.ParseConfigObject(parsed, error_msg)) {
        return false;
    }
    out_cfg = std::move(parsed);
    return true;
}

bool SaveConfig(const std::filesystem::path& path, const Config& cfg, std::string* error_msg) {
    std::filesystem::path temp_path = path;
    temp_path += ".tmp";

    {
        std::ofstream file(temp_path, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            if (error_msg != nullptr) {
                *error_msg = "Failed to open temporary config file for writing: " + temp_path.string();
            }
            return false;
        }
        const std::string content = SerializeConfig(cfg);
        file.write(content.data(), static_cast<std::streamsize>(content.size()));
        file.flush();
        if (!file.good()) {
            if (error_msg != nullptr) {
                *error_msg = "Failed to write temporary config file: " + temp_path.string();
            }
            return false;
        }
    }

    std::error_code ec;
    std::filesystem::rename(temp_path, path, ec);
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(path, rm_ec);
        ec.clear();
        std::filesystem::rename(temp_path, path, ec);
        if (ec) {
            std::filesystem::remove(temp_path, rm_ec);
            if (error_msg != nullptr) {
                *error_msg = "Failed to commit config file: " + ec.message();
            }
            return false;
        }
    }
    return true;
}

bool LoadOrCreateConfig(
    const std::filesystem::path& path,
    Config& out_cfg,
    bool* created_new,
    std::string* error_msg) {
    if (created_new != nullptr) {
        *created_new = false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        out_cfg = DefaultConfig();
        if (created_new != nullptr) {
            *created_new = true;
        }
        return SaveConfig(path, out_cfg, error_msg);
    }

    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        out_cfg = DefaultConfig();
        if (error_msg != nullptr) {
            *error_msg = "Failed to open config file for reading: " + path.string();
        }
        return false;
    }

    std::ostringstream buffer;
    buffer << file.rdbuf();
    out_cfg = DefaultConfig();
    return ParseConfig(buffer.str(), out_cfg, error_msg);
}

} // namespace keepalive::core
