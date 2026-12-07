#include "core/rule_matcher.h"

#include "common/util.h"
#include "core/web_inspector.h"

#include <algorithm>
#include <unordered_map>

namespace focus {

bool is_ipv4_host(const std::string& host) {
    int parts = 0;
    size_t i = 0;
    while (i < host.size()) {
        if (parts >= 4) return false;
        size_t start = i;
        int val = 0;
        while (i < host.size() && host[i] != '.') {
            if (host[i] < '0' || host[i] > '9') return false;
            val = val * 10 + (host[i] - '0');
            if (val > 255) return false;
            ++i;
        }
        size_t len = i - start;
        if (len == 0 || (len > 1 && host[start] == '0')) return false;
        ++parts;
        if (i < host.size()) {
            ++i;
            if (i == host.size()) return false;
        }
    }
    return parts == 4;
}

namespace {

bool is_valid_dns_host(const std::string& host) {
    if (host.empty() || host.size() > 253) return false;
    if (host.front() == '.' || host.back() == '.') return false;
    bool all_digits_or_dots = true;
    bool has_dot = false;
    size_t label_len = 0;
    for (size_t i = 0; i < host.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(host[i]);
        if (c == '.') {
            if (label_len == 0 || host[i - 1] == '-') return false;
            has_dot = true;
            label_len = 0;
            continue;
        }
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok) return false;
        if (c < '0' || c > '9') all_digits_or_dots = false;
        if (label_len == 0 && c == '-') return false;
        if (++label_len > 63) return false;
    }
    if (label_len == 0 || host.back() == '-') return false;
    if (all_digits_or_dots) return is_ipv4_host(host);
    return has_dot || host == "localhost";
}

std::string registrable_stem(const std::string& host) {
    std::vector<std::string> labels;
    size_t start = 0;
    while (start <= host.size()) {
        size_t dot = host.find('.', start);
        if (dot == std::string::npos) {
            labels.push_back(host.substr(start));
            break;
        }
        labels.push_back(host.substr(start, dot - start));
        start = dot + 1;
    }
    if (labels.size() < 2) return host;
    static const char* kSecondLevel[] = {"com", "net", "org", "edu", "gov", "co", "ac"};
    size_t idx = labels.size() - 2;
    if (labels.size() >= 3 && labels.back().size() == 2) {
        for (const char* sld : kSecondLevel) {
            if (labels[idx] == sld) {
                idx = labels.size() - 3;
                break;
            }
        }
    }
    return labels[idx];
}

bool is_ascii_word_char(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

bool is_host_boundary_char(unsigned char c) {
    return is_ascii_word_char(c) || c == '.' || c == '-';
}

bool is_pure_ascii(const std::string& s) {
    for (char ch : s) {
        if (static_cast<unsigned char>(ch) >= 0x80) return false;
    }
    return true;
}

size_t utf8_codepoint_count(const std::string& s) {
    size_t count = 0;
    for (char ch : s) {
        if ((static_cast<unsigned char>(ch) & 0xC0) != 0x80) ++count;
    }
    return count;
}

bool contains_token_safe(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return false;
    if (!is_pure_ascii(needle)) {
        return haystack.find(needle) != std::string::npos;
    }
    size_t pos = 0;
    while ((pos = haystack.find(needle, pos)) != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ascii_word_char(static_cast<unsigned char>(haystack[pos - 1]));
        size_t end = pos + needle.size();
        bool right_ok = (end >= haystack.size()) || !is_ascii_word_char(static_cast<unsigned char>(haystack[end]));
        if (left_ok && right_ok) return true;
        pos += 1;
    }
    return false;
}

bool contains_host_safe(const std::string& haystack, const std::string& host) {
    if (host.empty()) return false;
    size_t pos = 0;
    while ((pos = haystack.find(host, pos)) != std::string::npos) {
        bool left_ok = (pos == 0) || !is_host_boundary_char(static_cast<unsigned char>(haystack[pos - 1]));
        size_t end = pos + host.size();
        bool right_ok = (end >= haystack.size()) || !is_host_boundary_char(static_cast<unsigned char>(haystack[end]));
        if (left_ok && right_ok) return true;
        pos += 1;
    }
    return false;
}

const std::unordered_map<std::string, std::vector<std::string>>& site_aliases() {
    static const std::unordered_map<std::string, std::vector<std::string>> kAliases = {
        {"bilibili.com",   {"bilibili", "哔哩哔哩", "b站"}},
        {"zhihu.com",      {"zhihu", "知乎"}},
        {"douyin.com",     {"douyin", "抖音"}},
        {"weibo.com",      {"weibo", "微博"}},
        {"youtube.com",    {"youtube"}},
        {"xiaohongshu.com",{"xiaohongshu", "小红书"}},
        {"github.com",     {"github"}},
        {"stackoverflow.com", {"stackoverflow", "stack overflow"}},
        {"chatgpt.com",    {"chatgpt", "openai"}},
        {"claude.ai",      {"claude"}},
        {"deepseek.com",   {"deepseek"}},
        {"leetcode.cn",    {"leetcode", "力扣"}},
        {"leetcode.com",   {"leetcode"}},
        {"tieba.baidu.com",{"百度贴吧", "贴吧"}},
        {"huya.com",       {"虎牙"}},
        {"douyu.com",      {"斗鱼"}},
        {"taobao.com",     {"淘宝"}},
        {"jd.com",         {"京东"}},
        {"reddit.com",     {"reddit"}},
        {"x.com",          {" / x", "twitter"}},
        {"twitter.com",    {"twitter", " / x"}},
    };
    return kAliases;
}

bool is_browser_brand_stem(const std::string& stem) {
    static const char* kBrands[] = {"edge", "chrome", "firefox", "brave", "opera", "vivaldi", "arc"};
    for (const char* b : kBrands) {
        if (stem == b) return true;
    }
    return false;
}

} // namespace

ParsedUrl parse_user_url(const std::string& raw_input, UrlScope requested_scope) {
    ParsedUrl res;
    std::string s = trim_ascii(raw_input);
    if (s.empty()) {
        res.error = "网址不能为空";
        return res;
    }
    // 去掉 scheme（http:// 或 https://）
    std::string lower = to_lower_ascii(s);
    if (lower.rfind("https://", 0) == 0) {
        s = s.substr(8);
    } else if (lower.rfind("http://", 0) == 0) {
        s = s.substr(7);
    } else {
        size_t scheme_pos = lower.find("://");
        size_t delim_pos = lower.find_first_of("/?#");
        if (scheme_pos != std::string::npos && (delim_pos == std::string::npos || scheme_pos < delim_pos)) {
            res.error = "仅支持 http/https 网址或域名";
            return res;
        }
    }
    // 去掉 fragment (#...)
    size_t hash_pos = s.find('#');
    if (hash_pos != std::string::npos) s = s.substr(0, hash_pos);

    // 拆分 host / path / query
    size_t slash_pos = s.find('/');
    size_t q_pos = s.find('?');
    size_t host_end = std::min(slash_pos, q_pos);
    std::string authority = host_end == std::string::npos ? s : s.substr(0, host_end);
    std::string rest = host_end == std::string::npos ? "" : s.substr(host_end);

    // 去掉端口（严格要求 1..65535 纯数字端口，拒绝 mailto:/javascript:/伪造 userinfo）
    if (authority.find('@') != std::string::npos) {
        res.error = "不支持包含用户名信息的网址";
        return res;
    }
    size_t colon_pos = authority.find(':');
    if (colon_pos != std::string::npos) {
        std::string port_str = authority.substr(colon_pos + 1);
        if (port_str.empty() || port_str.size() > 5 ||
            !std::all_of(port_str.begin(), port_str.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            res.error = "仅支持 http/https 网址或合法域名";
            return res;
        }
        int port_num = std::stoi(port_str);
        if (port_num < 1 || port_num > 65535) {
            res.error = "端口号无效";
            return res;
        }
        authority = authority.substr(0, colon_pos);
    }

    std::string host = to_lower_ascii(trim_ascii(authority));
    if (host.rfind("www.", 0) == 0 && host.find('.', 4) != std::string::npos) {
        std::string stripped = host.substr(4);
        if (!is_ipv4_host(stripped)) {
            host = std::move(stripped);
        }
    }
    if (!is_valid_dns_host(host)) {
        res.error = "域名格式无效，请输入类似 bilibili.com 的合法域名";
        return res;
    }

    std::string path;
    std::string query;
    if (!rest.empty()) {
        size_t rq = rest.find('?');
        if (rq != std::string::npos) {
            path = rest.substr(0, rq);
            query = rest.substr(rq + 1);
        } else {
            path = rest;
        }
        if (!path.empty() && path.front() != '/') path = "/" + path;
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        if (path == "/") path.clear();
    }

    res.valid = true;
    res.host = host;
    res.path = to_lower_ascii(path);
    res.query = query;
    if (!query.empty()) res.suggested_scope = UrlScope::ExactUrl;
    else if (!res.path.empty()) res.suggested_scope = UrlScope::PathPrefix;
    else res.suggested_scope = UrlScope::Domain;

    if (requested_scope == UrlScope::Domain) {
        res.normalized = host;
    } else if (requested_scope == UrlScope::PathPrefix) {
        res.normalized = host + res.path;
    } else {
        res.normalized = host + res.path + (query.empty() ? "" : "?" + query);
    }
    return res;
}

std::string strip_browser_title_suffix(const std::string& title) {
    static const char* kSuffixes[] = {
        " - personal",
        " - work",
        " - 个人",
        " - 工作",
        " - inprivate",
        " - google chrome",
        " - microsoft edge",
        " - microsoft\xE2\x80\x8B edge",
        " - mozilla firefox",
        " - brave",
        " - opera",
        " - vivaldi",
        " - chromium",
        " - arc",
        " - 360极速浏览器",
        " - qq浏览器",
        " — mozilla firefox"
    };
    std::string out = trim_ascii(title);
    bool changed = true;
    while (changed) {
        changed = false;
        std::string low = to_lower_ascii(out);
        for (const char* suf : kSuffixes) {
            std::string sf(suf);
            if (low.size() > sf.size() &&
                low.compare(low.size() - sf.size(), sf.size(), sf) == 0) {
                out = trim_ascii(out.substr(0, out.size() - sf.size()));
                changed = true;
                break;
            }
        }
        // 处理中文/英文 Edge 尾部多标签提示："和另外 N 个页面" / "and N more page(s)"
        low = to_lower_ascii(out);
        size_t extra_cn = out.rfind(" 和另外 ");
        if (extra_cn != std::string::npos && out.find("个页面", extra_cn) != std::string::npos) {
            out = trim_ascii(out.substr(0, extra_cn));
            changed = true;
            continue;
        }
        size_t extra_en = low.rfind(" and ");
        if (extra_en != std::string::npos && low.find(" more page", extra_en) != std::string::npos) {
            out = trim_ascii(out.substr(0, extra_en));
            changed = true;
        }
    }
    return out;
}

void WebRuleMatcher::set_rules(const std::vector<WebRule>& rules, Mode mode) {
    active_rules_.clear();
    for (const auto& r : rules) {
        if (r.enabled_for(mode)) active_rules_.push_back(r);
    }
}

bool WebRuleMatcher::host_matches_domain(const std::string& actual_host, const std::string& rule_host) {
    if (actual_host == rule_host) return true;
    if (is_ipv4_host(rule_host)) return false;
    if (actual_host.size() > rule_host.size() + 1) {
        size_t pos = actual_host.size() - rule_host.size();
        return actual_host[pos - 1] == '.' && actual_host.compare(pos, rule_host.size(), rule_host) == 0;
    }
    return false;
}

bool WebRuleMatcher::url_matches_rule(const ParsedUrl& actual, const WebRule& rule) {
    ParsedUrl rp = parse_user_url(rule.normalized_pattern, rule.scope);
    if (!rp.valid) return false;

    if (rule.scope == UrlScope::Domain) {
        return host_matches_domain(actual.host, rp.host);
    }
    std::string ap = to_lower_ascii(actual.path);
    std::string rpath = to_lower_ascii(rp.path);
    if (rule.scope == UrlScope::PathPrefix) {
        if (!host_matches_domain(actual.host, rp.host)) return false;
        if (rpath.empty()) return true;
        return ap == rpath || (ap.size() > rpath.size() && ap.rfind(rpath, 0) == 0 && ap[rpath.size()] == '/');
    }
    // ExactUrl：精确匹配主机名、路径与查询串
    if (actual.host != rp.host) return false;
    if (ap != rpath) return false;
    return to_lower_ascii(actual.query) == to_lower_ascii(rp.query);
}

bool WebRuleMatcher::title_matches_rule(const std::string& clean_title_lower, const WebRule& rule) {
    // 路径级/精确页规则无法仅凭窗口标题安全判定，禁止降级为整站匹配
    if (clean_title_lower.empty() || rule.scope != UrlScope::Domain) return false;
    ParsedUrl rp = parse_user_url(rule.normalized_pattern, rule.scope);
    if (!rp.valid) return false;

    if (contains_host_safe(clean_title_lower, rp.host)) return true;

    const auto& aliases = site_aliases();
    auto it = aliases.find(rp.host);
    if (it != aliases.end()) {
        for (const auto& kw : it->second) {
            if (contains_token_safe(clean_title_lower, to_lower_ascii(kw))) return true;
        }
    }

    std::string lbl = to_lower_ascii(trim_ascii(rule.label));
    const size_t min_cp = is_pure_ascii(lbl) ? 3 : 2;
    if (utf8_codepoint_count(lbl) >= min_cp && lbl != rp.host &&
        contains_token_safe(clean_title_lower, lbl)) {
        return true;
    }

    std::string stem = registrable_stem(rp.host);
    if (stem.size() >= 4 && !is_browser_brand_stem(stem) &&
        contains_token_safe(clean_title_lower, stem)) {
        return true;
    }
    return false;
}

MatchResult WebRuleMatcher::match(const std::string& url_or_title) const {
    ParsedUrl parsed = parse_user_url(url_or_title, UrlScope::ExactUrl);
    if (parsed.valid) {
        return match_browser(url_or_title, "");
    }
    return match_browser("", url_or_title);
}

MatchResult WebRuleMatcher::match_browser(const std::string& active_url, const std::string& window_title) const {
    if (!active_url.empty() && WebInspector::is_internal_browser_url(active_url)) {
        return {};
    }
    ParsedUrl parsed = active_url.empty() ? ParsedUrl{} : parse_user_url(active_url, UrlScope::ExactUrl);
    if (parsed.valid) {
        for (const auto& r : active_rules_) {
            if (url_matches_rule(parsed, r)) {
                return {true, r.label.empty() ? r.normalized_pattern : r.label, parsed.host + parsed.path};
            }
        }
        return {};
    }
    // UIA 未取到地址栏 URL（如全屏视频/特殊内核）时，降级到去后缀标题匹配
    std::string clean_lower = to_lower_ascii(strip_browser_title_suffix(window_title));
    for (const auto& r : active_rules_) {
        if (title_matches_rule(clean_lower, r)) {
            return {true, r.label.empty() ? r.normalized_pattern : r.label, strip_browser_title_suffix(window_title)};
        }
    }
    return {};
}

} // namespace focus
