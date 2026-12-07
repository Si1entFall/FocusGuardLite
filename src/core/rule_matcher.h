#pragma once

#include "common/types.h"

#include <string>
#include <vector>

namespace focus {

// 网页规则匹配抽象基类（OOP 多态接口）
class IRuleMatcher {
public:
    virtual ~IRuleMatcher() = default;
    virtual MatchResult match(const std::string& subject) const = 0;
};

// 严格 RFC 主机名字符校验 + IPv4 判定 + URL 规范化解析
bool is_ipv4_host(const std::string& host);
ParsedUrl parse_user_url(const std::string& raw_input, UrlScope requested_scope = UrlScope::Domain);
std::string strip_browser_title_suffix(const std::string& title);

// 网页规则匹配器（优先真实 URL 匹配，无 URL 时仅对整站规则降级到窗口标题/站点别名匹配）
class WebRuleMatcher : public IRuleMatcher {
public:
    void set_rules(const std::vector<WebRule>& rules, Mode mode);
    MatchResult match(const std::string& url_or_title) const override;
    MatchResult match_browser(const std::string& active_url, const std::string& window_title) const;

private:
    static bool host_matches_domain(const std::string& actual_host, const std::string& rule_host);
    static bool url_matches_rule(const ParsedUrl& actual, const WebRule& rule);
    static bool title_matches_rule(const std::string& clean_title_lower, const WebRule& rule);

    std::vector<WebRule> active_rules_;
};

} // namespace focus
