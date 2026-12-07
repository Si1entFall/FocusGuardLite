#pragma once

#include <string>
#include <vector>

namespace focus {

enum class Mode {
    Blacklist,
    Whitelist
};

enum class UrlScope {
    Domain,
    PathPrefix,
    ExactUrl
};

struct WebRule {
    std::string raw_input;
    std::string normalized_pattern;
    std::string label;
    UrlScope scope = UrlScope::Domain;
    bool blacklist_enabled = true;
    bool whitelist_enabled = false;

    bool enabled_for(Mode m) const {
        return m == Mode::Blacklist ? blacklist_enabled : whitelist_enabled;
    }
    void set_enabled_for(Mode m, bool v) {
        if (m == Mode::Blacklist) blacklist_enabled = v;
        else whitelist_enabled = v;
    }
};

struct ThemeConfig {
    std::string mode = "system";
    std::string seed_color = "#2563eb";
};

struct HistoryEntry {
    std::string finished_at;
    std::string mode;
    int duration_minutes = 0;
    int blocks = 0;
};

struct FocusStats {
    int total_sessions = 0;
    int total_focus_minutes = 0;
    int total_blocks = 0;
    std::vector<HistoryEntry> history;
};

struct AppConfig {
    Mode mode = Mode::Blacklist;
    int duration_minutes = 30;
    bool hardcore_lock = false;
    std::vector<WebRule> web_rules;
    ThemeConfig theme;
    FocusStats stats;
};

struct BlockEvent {
    std::string timestamp;
    std::string target;
    std::string reason;
    bool minimized = false;
};

struct FocusStatus {
    bool active = false;
    bool hardcore_lock = false;
    Mode mode = Mode::Blacklist;
    int remaining_seconds = 0;
    int total_seconds = 0;
    int block_count = 0;
    std::string last_browser_url;
    std::vector<BlockEvent> recent_events;
};

struct ParsedUrl {
    bool valid = false;
    std::string host;
    std::string path;
    std::string query;
    std::string normalized;
    UrlScope suggested_scope = UrlScope::Domain;
    std::string error;
};

struct MatchResult {
    bool matched = false;
    std::string rule_label;
    std::string detail;
};

inline std::string mode_to_string(Mode m) {
    return m == Mode::Whitelist ? "whitelist" : "blacklist";
}

inline Mode mode_from_string(const std::string& s) {
    return s == "whitelist" ? Mode::Whitelist : Mode::Blacklist;
}

inline std::string scope_to_string(UrlScope s) {
    if (s == UrlScope::PathPrefix) return "path";
    if (s == UrlScope::ExactUrl) return "exact";
    return "domain";
}

inline UrlScope scope_from_string(const std::string& s) {
    if (s == "path") return UrlScope::PathPrefix;
    if (s == "exact") return UrlScope::ExactUrl;
    return UrlScope::Domain;
}

} // namespace focus
