#pragma once

#include "common/util.h"

#include <cstdint>
#include <string>

struct IUIAutomation;
struct IUIAutomationElement;

namespace focus {

struct BrowserProbe {
    std::string url;
    bool editing_address_bar = false;
};

// 纯用户态浏览器网址读取器（基于 Windows UI Automation ControlViewWalker 有界 BFS）
// 遇到 UIA_DocumentControlTypeId 立即剪枝，不遍历网页 DOM，确保单线程事件循环低延迟
class WebInspector {
public:
    WebInspector() = default;
    ~WebInspector();
    WebInspector(const WebInspector&) = delete;
    WebInspector& operator=(const WebInspector&) = delete;

    static bool is_browser_exe(const std::string& exe_name);
    static bool is_internal_browser_url(const std::string& url);
    static bool is_new_tab_title(const std::string& clean_title);
    static bool looks_like_url(const std::string& text);

    // 提取指定浏览器前景窗口当前活动标签页的 URL 与地址栏编辑态（带同标题缓存与防串窗）
    BrowserProbe probe_active_tab(HWND hwnd, const std::string& window_title, uint64_t now_ms);
    void clear_cache();

private:
    static void inspect_edit_element(IUIAutomationElement* elem, BrowserProbe& result, std::string& fallback_url);
    bool ensure_uia();
    BrowserProbe query_address_bar_uia(HWND hwnd);

    IUIAutomation* uia_ = nullptr;
    bool uia_failed_ = false;

    HWND cached_hwnd_ = nullptr;
    std::string cached_title_;
    BrowserProbe cached_probe_;
    uint64_t last_query_ms_ = 0;
};

} // namespace focus
