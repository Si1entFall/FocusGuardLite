#include "core/web_inspector.h"

#include "core/rule_matcher.h"

#include <oleauto.h>
#include <uiautomation.h>

#include <algorithm>
#include <deque>

namespace focus {

namespace {

template <typename T>
void safe_release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

bool is_file_like_tld(const std::string& tld) {
    static const char* kFileExts[] = {
        "json", "md", "txt", "cpp", "hpp", "cxx", "exe", "dll", "log",
        "png", "jpg", "jpeg", "gif", "webp", "svg", "pdf", "zip", "rar",
        "7z", "tar", "gz", "ini", "cfg", "toml", "yaml", "yml", "xml",
        "csv", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "mp4", "mp3"
    };
    for (const char* ext : kFileExts) {
        if (tld == ext) return true;
    }
    return false;
}

bool has_valid_public_tld(const std::string& host) {
    if (host == "localhost" || is_ipv4_host(host)) return true;
    size_t dot = host.rfind('.');
    if (dot == std::string::npos || dot + 1 >= host.size()) return false;
    std::string tld = host.substr(dot + 1);
    if (tld.size() < 2) return false;
    if (is_file_like_tld(tld)) return false;
    if (tld.rfind("xn--", 0) == 0 && tld.size() > 4) return true;
    return std::all_of(tld.begin(), tld.end(), [](char c) { return c >= 'a' && c <= 'z'; });
}

bool is_address_bar_name(const std::string& name_lower) {
    return name_lower.find("address") != std::string::npos ||
           name_lower.find("地址") != std::string::npos ||
           name_lower.find("搜索或输入") != std::string::npos ||
           name_lower.find("search or enter") != std::string::npos ||
           name_lower.find("location") != std::string::npos;
}

bool is_local_file_url(const std::string& raw) {
    std::string s = trim_ascii(raw);
    if (s.size() < 3 || s.size() > 2048) return false;
    if (s.find('\n') != std::string::npos || s.find('\r') != std::string::npos ||
        s.find('\t') != std::string::npos) {
        return false;
    }
    std::string low = to_lower_ascii(s);
    if (low.rfind("file://", 0) == 0) return s.size() > 7;
    // Edge / Chrome 地址栏未聚焦时会隐藏 file:///，直接显示 C:/... 或 D:\... 裸盘符路径
    const bool drive_letter = (low[0] >= 'a' && low[0] <= 'z');
    if (drive_letter && s[1] == ':' && (s[2] == '/' || s[2] == '\\')) return true;
    // Windows UNC 本地/局域网文件路径（\\server\share\...）
    if (s.rfind("\\\\", 0) == 0) return s.size() > 3;
    return false;
}

} // namespace

WebInspector::~WebInspector() {
    safe_release(uia_);
}

bool WebInspector::is_browser_exe(const std::string& exe_name) {
    const std::string exe = base_exe_name(exe_name);
    static const char* kBrowsers[] = {
        "msedge.exe", "chrome.exe", "firefox.exe", "brave.exe",
        "opera.exe", "vivaldi.exe", "arc.exe", "chromium.exe",
        "360chrome.exe", "qqbrowser.exe"
    };
    for (const char* b : kBrowsers) {
        if (exe == b) return true;
    }
    return false;
}

bool WebInspector::is_internal_browser_url(const std::string& url) {
    if (is_local_file_url(url)) return true;
    std::string low = to_lower_ascii(trim_ascii(url));
    static const char* kPrefixes[] = {
        "edge://", "chrome://", "about:", "brave://", "vivaldi://", "opera://", "arc://",
        "chrome-extension://"
    };
    for (const char* pre : kPrefixes) {
        if (low.rfind(pre, 0) == 0) return true;
    }
    return false;
}

bool WebInspector::is_new_tab_title(const std::string& clean_title) {
    std::string low = to_lower_ascii(trim_ascii(clean_title));
    if (low.empty()) return true;
    static const char* kNewTabs[] = {
        "新标签页", "新建标签页", "起始页", "主页", "无痕新标签页", "inprivate 新建标签页",
        "new tab", "start page", "speed dial", "inprivate", "incognito",
        "microsoft edge", "google chrome", "mozilla firefox", "brave", "vivaldi", "opera", "arc"
    };
    for (const char* nt : kNewTabs) {
        std::string key(nt);
        if (low == key || low.rfind(key + " - ", 0) == 0) return true;
    }
    return false;
}

bool WebInspector::looks_like_url(const std::string& text) {
    std::string s = trim_ascii(text);
    if (s.empty() || s.size() > 2048) return false;
    if (s.find('\n') != std::string::npos || s.find('\r') != std::string::npos ||
        s.find('\t') != std::string::npos) {
        return false;
    }
    // 本地文件（含 Edge/Chrome 隐藏 file:/// 后的 C:/... 或带空格/中文路径）直接放行识别以便统一豁免
    if (is_local_file_url(s)) return true;
    if (s.find(' ') != std::string::npos) return false;
    if (is_internal_browser_url(s)) return true;

    std::string low = to_lower_ascii(s);
    if (low.rfind("http://", 0) == 0 || low.rfind("https://", 0) == 0) {
        ParsedUrl p = parse_user_url(s, UrlScope::ExactUrl);
        return p.valid;
    }
    // 裸域名/路径（Chromium 地址栏常隐藏 https://）：必须通过严格域名校验且具备合法公网 TLD
    ParsedUrl p = parse_user_url(s, UrlScope::ExactUrl);
    return p.valid && has_valid_public_tld(p.host);
}

void WebInspector::clear_cache() {
    cached_hwnd_ = nullptr;
    cached_title_.clear();
    cached_probe_ = {};
    last_query_ms_ = 0;
}

bool WebInspector::ensure_uia() {
    if (uia_) return true;
    if (uia_failed_) return false;
    HRESULT hr = CoCreateInstance(
        CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
        IID_IUIAutomation, reinterpret_cast<void**>(&uia_));
    if (FAILED(hr) || !uia_) {
        uia_failed_ = true;
        return false;
    }
    return true;
}

void WebInspector::inspect_edit_element(
    IUIAutomationElement* elem, BrowserProbe& result, std::string& fallback_url) {
    BOOL focused = FALSE;
    elem->get_CurrentHasKeyboardFocus(&focused);

    std::string ctrl_name;
    BSTR name_bstr = nullptr;
    if (SUCCEEDED(elem->get_CurrentName(&name_bstr)) && name_bstr) {
        ctrl_name = to_lower_ascii(wide_to_utf8(std::wstring(name_bstr, SysStringLen(name_bstr))));
        SysFreeString(name_bstr);
    }
    bool named_addr = is_address_bar_name(ctrl_name);
    if (named_addr && focused) result.editing_address_bar = true;

    IUIAutomationValuePattern* val_pat = nullptr;
    if (SUCCEEDED(elem->GetCurrentPatternAs(
            UIA_ValuePatternId, IID_IUIAutomationValuePattern,
            reinterpret_cast<void**>(&val_pat))) && val_pat) {
        BSTR bstr = nullptr;
        if (SUCCEEDED(val_pat->get_CurrentValue(&bstr)) && bstr) {
            std::string candidate = trim_ascii(wide_to_utf8(std::wstring(bstr, SysStringLen(bstr))));
            SysFreeString(bstr);
            if (looks_like_url(candidate)) {
                if (named_addr) {
                    result.url = std::move(candidate);
                } else if (fallback_url.empty()) {
                    fallback_url = std::move(candidate);
                }
            }
        }
        safe_release(val_pat);
    }
}

BrowserProbe WebInspector::query_address_bar_uia(HWND hwnd) {
    BrowserProbe result;
    if (!hwnd || !ensure_uia()) return result;

    IUIAutomationElement* root = nullptr;
    if (FAILED(uia_->ElementFromHandle(hwnd, &root)) || !root) return result;

    IUIAutomationTreeWalker* walker = nullptr;
    if (FAILED(uia_->get_ControlViewWalker(&walker)) || !walker) {
        safe_release(root);
        return result;
    }

    // 有界广度优先遍历：遇到 UIA_DocumentControlTypeId 立即剪枝，绝不深入网页 DOM 表单
    struct Node {
        IUIAutomationElement* elem;
        int depth;
    };
    std::deque<Node> queue;
    queue.push_back({root, 0});

    constexpr int kMaxDepth = 12;
    constexpr int kMaxVisited = 260;
    int visited = 0;
    std::string fallback_url;

    while (!queue.empty() && visited < kMaxVisited) {
        Node cur = queue.front();
        queue.pop_front();
        ++visited;

        CONTROLTYPEID ctype = 0;
        cur.elem->get_CurrentControlType(&ctype);

        // 剪枝网页内容区与多标签栏，避免慢速跨进程遍历及页内 <input> 假冒地址栏
        if (ctype == UIA_DocumentControlTypeId || ctype == UIA_TabControlTypeId) {
            safe_release(cur.elem);
            continue;
        }

        if (ctype == UIA_EditControlTypeId) {
            inspect_edit_element(cur.elem, result, fallback_url);
            safe_release(cur.elem);
            if (!result.url.empty()) break;
            continue;
        }

        if (cur.depth < kMaxDepth) {
            IUIAutomationElement* child = nullptr;
            if (SUCCEEDED(walker->GetFirstChildElement(cur.elem, &child)) && child) {
                while (child) {
                    queue.push_back({child, cur.depth + 1});
                    IUIAutomationElement* next = nullptr;
                    if (FAILED(walker->GetNextSiblingElement(child, &next))) next = nullptr;
                    child = next;
                }
            }
        }
        safe_release(cur.elem);
    }

    while (!queue.empty()) {
        safe_release(queue.front().elem);
        queue.pop_front();
    }
    safe_release(walker);

    if (result.url.empty() && !fallback_url.empty()) {
        result.url = std::move(fallback_url);
    }
    return result;
}

BrowserProbe WebInspector::probe_active_tab(HWND hwnd, const std::string& window_title, uint64_t now_ms) {
    if (!hwnd) return {};
    // 仅在同一窗口且标题完全未变时命中缓存（避免切标签页返回旧 URL）
    if (hwnd == cached_hwnd_ && window_title == cached_title_) {
        if ((now_ms - last_query_ms_) < 1200) return cached_probe_;
    }

    // 先完成跨进程 COM 查询，最后一次性原子提交缓存（防止 STA 重入破坏四元组一致性）
    BrowserProbe fresh = query_address_bar_uia(hwnd);
    cached_hwnd_ = hwnd;
    cached_title_ = window_title;
    cached_probe_ = fresh;
    last_query_ms_ = now_ms;
    return fresh;
}

} // namespace focus
