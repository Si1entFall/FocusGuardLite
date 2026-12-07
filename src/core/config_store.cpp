#include "core/config_store.h"

#include "core/rule_matcher.h"

#include <algorithm>

namespace focus {

ConfigStore::ConfigStore(std::wstring data_dir) : data_dir_(std::move(data_dir)) {}

std::wstring ConfigStore::config_path() const {
    return data_dir_ + L"\\config.json";
}

AppConfig ConfigStore::make_default_config() {
    AppConfig c;
    c.mode = Mode::Blacklist;
    c.duration_minutes = 30;
    c.hardcore_lock = false;
    c.web_rules = {
        {"https://www.bilibili.com",   "bilibili.com",      "哔哩哔哩 B 站", UrlScope::Domain, true,  false},
        {"https://www.zhihu.com",      "zhihu.com",         "知乎",          UrlScope::Domain, true,  false},
        {"https://www.douyin.com",     "douyin.com",        "抖音",          UrlScope::Domain, true,  false},
        {"https://weibo.com",          "weibo.com",         "微博",          UrlScope::Domain, true,  false},
        {"https://www.xiaohongshu.com","xiaohongshu.com",   "小红书",        UrlScope::Domain, true,  false},
        {"https://github.com",         "github.com",        "GitHub",        UrlScope::Domain, false, true},
        {"https://stackoverflow.com",  "stackoverflow.com", "Stack Overflow",UrlScope::Domain, false, true},
        {"https://leetcode.cn",        "leetcode.cn",       "力扣 LeetCode", UrlScope::Domain, false, true},
    };
    c.theme = {"system", "#2563eb"};
    return c;
}

Json ConfigStore::config_to_json(const AppConfig& cfg) {
    Json webs = Json::array();
    for (const auto& w : cfg.web_rules) {
        webs.push_back({
            {"raw_input", w.raw_input},
            {"normalized_pattern", w.normalized_pattern},
            {"label", w.label},
            {"scope", scope_to_string(w.scope)},
            {"blacklist_enabled", w.blacklist_enabled},
            {"whitelist_enabled", w.whitelist_enabled},
            {"enabled", w.enabled_for(cfg.mode)},
        });
    }
    Json hist = Json::array();
    for (const auto& h : cfg.stats.history) {
        hist.push_back({
            {"finished_at", h.finished_at},
            {"mode", h.mode},
            {"duration_minutes", h.duration_minutes},
            {"blocks", h.blocks},
        });
    }
    return {
        {"mode", mode_to_string(cfg.mode)},
        {"duration_minutes", cfg.duration_minutes},
        {"hardcore_lock", cfg.hardcore_lock},
        {"web_rules", std::move(webs)},
        {"theme", {{"mode", cfg.theme.mode}, {"seed_color", cfg.theme.seed_color}}},
        {"stats", {
            {"total_sessions", cfg.stats.total_sessions},
            {"total_focus_minutes", cfg.stats.total_focus_minutes},
            {"total_blocks", cfg.stats.total_blocks},
            {"history", std::move(hist)},
        }},
    };
}

AppConfig ConfigStore::config_from_json(const Json& j) {
    AppConfig c = make_default_config();
    if (!j.is_object()) return c;

    c.mode = mode_from_string(json_str(j, "mode", "blacklist"));
    c.duration_minutes = static_cast<int>(std::clamp<int64_t>(json_int(j, "duration_minutes", 30), 1, 720));
    c.hardcore_lock = json_bool(j, "hardcore_lock", false);

    if (j.contains("web_rules") && j["web_rules"].is_array()) {
        c.web_rules.clear();
        for (const auto& v : j["web_rules"]) {
            if (!v.is_object()) continue;
            WebRule w;
            w.scope = scope_from_string(json_str(v, "scope", "domain"));
            w.raw_input = trim_ascii(json_str(v, "raw_input"));
            std::string pat = trim_ascii(json_str(v, "normalized_pattern"));
            ParsedUrl p = parse_user_url(pat.empty() ? w.raw_input : pat, w.scope);
            if (!p.valid) continue;
            w.normalized_pattern = p.normalized;
            if (w.raw_input.empty()) w.raw_input = w.normalized_pattern;
            w.label = json_str(v, "label", p.host);
            w.blacklist_enabled = json_bool(v, "blacklist_enabled", false);
            w.whitelist_enabled = json_bool(v, "whitelist_enabled", false);
            c.web_rules.push_back(std::move(w));
        }
    }

    if (j.contains("theme") && j["theme"].is_object()) {
        const auto& th = j["theme"];
        std::string m = json_str(th, "mode", "system");
        if (m == "system" || m == "light" || m == "dark") c.theme.mode = m;
        std::string sc = json_str(th, "seed_color", "#2563eb");
        if (!sc.empty() && sc.size() <= 16) c.theme.seed_color = sc;
    }

    if (j.contains("stats") && j["stats"].is_object()) {
        const auto& st = j["stats"];
        c.stats.total_sessions = static_cast<int>(std::clamp<int64_t>(json_int(st, "total_sessions", 0), 0, 10000000));
        c.stats.total_focus_minutes = static_cast<int>(std::clamp<int64_t>(json_int(st, "total_focus_minutes", 0), 0, 100000000));
        c.stats.total_blocks = static_cast<int>(std::clamp<int64_t>(json_int(st, "total_blocks", 0), 0, 100000000));
        if (st.contains("history") && st["history"].is_array()) {
            c.stats.history.clear();
            for (const auto& h : st["history"]) {
                if (!h.is_object()) continue;
                c.stats.history.push_back({
                    json_str(h, "finished_at"),
                    json_str(h, "mode", "blacklist"),
                    static_cast<int>(std::clamp<int64_t>(json_int(h, "duration_minutes", 0), 0, 720)),
                    static_cast<int>(std::clamp<int64_t>(json_int(h, "blocks", 0), 0, 1000000)),
                });
            }
        }
    }
    return c;
}

Json ConfigStore::status_to_json(const FocusStatus& st) {
    Json evs = Json::array();
    for (const auto& e : st.recent_events) {
        evs.push_back({
            {"timestamp", e.timestamp},
            {"target", e.target},
            {"reason", e.reason},
            {"minimized", e.minimized},
        });
    }
    return {
        {"active", st.active},
        {"hardcore_lock", st.hardcore_lock},
        {"mode", mode_to_string(st.mode)},
        {"remaining_seconds", st.remaining_seconds},
        {"total_seconds", st.total_seconds},
        {"block_count", st.block_count},
        {"last_browser_url", st.last_browser_url},
        {"recent_events", std::move(evs)},
    };
}

AppConfig ConfigStore::load() const {
    std::string raw = read_text_file(config_path());
    if (raw.empty()) {
        AppConfig def = make_default_config();
        save(def);
        return def;
    }
    Json parsed;
    if (!parse_json_safe(raw, parsed)) return make_default_config();
    return config_from_json(parsed);
}

bool ConfigStore::save(const AppConfig& cfg) const {
    return write_text_file_atomic(
        config_path(), config_to_json(cfg).dump(2, ' ', false, Json::error_handler_t::replace));
}

} // namespace focus
