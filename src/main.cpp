#include "common/util.h"
#include "core/config_store.h"
#include "core/focus_engine.h"
#include "core/rule_matcher.h"
#include "core/web_inspector.h"
#include "ui/main_window.h"

#include <filesystem>
#include <string>

namespace {

void print_line(const std::string& line) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    std::string text = line + "\n";
    if (out && out != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(out, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    }
}

struct SelfTestRunner {
    int passed = 0;
    int failed = 0;

    void check(bool cond, const std::string& name) {
        if (cond) {
            ++passed;
            print_line("[PASS] " + name);
        } else {
            ++failed;
            print_line("[FAIL] " + name);
        }
    }
};

int run_self_tests() {
    using namespace focus;
    SelfTestRunner t;

    // 1. nlohmann::json 安全解析与边界校验
    Json obj = {{"name", "纯网页专注"}, {"mins", 45}, {"ok", true}};
    Json parsed;
    t.check(parse_json_safe(obj.dump(), parsed) &&
            json_str(parsed, "name") == "纯网页专注" &&
            json_int(parsed, "mins") == 45 &&
            json_bool(parsed, "ok") == true,
            "Json roundtrip UTF-8 & safe accessors");
    Json bad;
    t.check(!parse_json_safe("{invalid", bad) && !parse_json_safe("\"\\uD800\"", bad) &&
            !parse_json_safe("01", bad),
            "Json rejects malformed syntax, lone surrogate, and leading zero");
    Json big_u = {{"u", UINT64_MAX}, {"f", 1e30}};
    t.check(json_int(big_u, "u") == INT64_MAX && json_int(big_u, "f") == INT64_MAX,
            "json_int saturates large uint64 and huge doubles to INT64_MAX");
    Json dirty_utf8 = {{"s", std::string("ok\xFF\xFE")}};
    t.check(!dirty_utf8.dump(-1, ' ', false, Json::error_handler_t::replace).empty(),
            "Json::dump with error_handler_t::replace never throws on invalid UTF-8");

    // 2. URL 规范化与 RFC 主机名校验
    ParsedUrl u1 = parse_user_url("https://www.Bilibili.com/video/BV1xx?p=2#top", UrlScope::Domain);
    t.check(u1.valid && u1.normalized == "bilibili.com" && u1.suggested_scope == UrlScope::ExactUrl,
            "parse_user_url domain normalization");
    ParsedUrl u2 = parse_user_url("https://github.com/OpenAI/Codex/", UrlScope::PathPrefix);
    t.check(u2.valid && u2.normalized == "github.com/openai/codex",
            "parse_user_url path prefix lowercases & strips trailing slash");
    t.check(parse_user_url("https://www.com", UrlScope::Domain).valid &&
            parse_user_url("https://www.com", UrlScope::Domain).normalized == "www.com",
            "parse_user_url preserves www.com domain");
    t.check(!parse_user_url("javascript:alert(1)", UrlScope::Domain).valid &&
            !parse_user_url("mailto:user@bilibili.com", UrlScope::Domain).valid &&
            !parse_user_url("evil.js:alert(1)", UrlScope::Domain).valid &&
            !parse_user_url("bilibili.com:notaport/v", UrlScope::Domain).valid,
            "parse_user_url rejects scheme/userinfo/invalid-port spoofing");
    t.check(!parse_user_url("bad_host!.com", UrlScope::Domain).valid,
            "parse_user_url rejects invalid DNS characters");
    t.check(parse_user_url("zhihu.com/link?target=https://example.com", UrlScope::ExactUrl).valid &&
            WebInspector::looks_like_url("zhihu.com/link?target=https://example.com"),
            "parse_user_url allows :// inside bare URL query string");
    ParsedUrl u_www_ip = parse_user_url("http://www.115.156.107.145/", UrlScope::Domain);
    t.check(u_www_ip.valid && u_www_ip.host == "www.115.156.107.145" && !is_ipv4_host(u_www_ip.host) &&
            !WebInspector::looks_like_url("www.115.156.107.145"),
            "parse_user_url preserves www. prefix before IPv4 literal");

    // 3. 网页规则匹配引擎（子域名、路径、精确页、标题兜底与误伤防护）
    WebRuleMatcher wm;
    wm.set_rules({
        {"bilibili.com", "bilibili.com", "B 站", UrlScope::Domain, true, false},
        {"github.com/gaming", "github.com/gaming", "游戏库", UrlScope::PathPrefix, true, false},
        {"youtube.com/watch", "youtube.com/watch", "特定页", UrlScope::ExactUrl, true, false},
        {"docs.python.org", "docs.python.org", "Python 文档", UrlScope::Domain, true, false},
        {"edge.com", "edge.com", "Edge 官网", UrlScope::Domain, true, false},
        {"ai.example.org", "ai.example.org", "AI", UrlScope::Domain, true, false},
    }, Mode::Blacklist);

    t.check(wm.match_browser("https://space.bilibili.com/12345", "个人空间 - Microsoft Edge").matched &&
            !wm.match_browser("https://evilbilibili.com/12345", "Fake").matched,
            "WebRuleMatcher domain matches subdomain and rejects spoofed suffix");
    t.check(wm.match_browser("https://github.com/gaming/repo", "GitHub").matched &&
            !wm.match_browser("https://github.com/gaming2/repo", "GitHub").matched,
            "WebRuleMatcher PathPrefix boundary check");
    t.check(wm.match_browser("https://youtube.com/watch", "YT").matched &&
            !wm.match_browser("https://youtube.com/watch?v=abc", "YT").matched &&
            !wm.match_browser("https://sub.youtube.com/watch", "YT").matched,
            "WebRuleMatcher ExactUrl requires exact host, path, and query");
    t.check(wm.match_browser("", "数学复习 - 哔哩哔哩_bilibili - Microsoft Edge").matched,
            "WebRuleMatcher falls back to title alias for Domain rules");
    t.check(!wm.match_browser("", "Work Repo PR #42 - GitHub - Microsoft Edge").matched,
            "WebRuleMatcher does not widen PathPrefix/ExactUrl to title fallback");
    t.check(!wm.match_browser("", "Google Docs - Architecture Spec - Microsoft Edge").matched &&
            !wm.match_browser("", "Email Inbox - Microsoft Edge").matched,
            "WebRuleMatcher avoids subdomain stem & short ASCII substring collisions");
    t.check(strip_browser_title_suffix("Notes and 3 more pages - Personal - Microsoft Edge") == "Notes",
            "strip_browser_title_suffix strips English Edge multi-tab & profile suffixes");
    t.check(!wm.match_browser("", "线性代数笔记 - Microsoft Edge").matched,
            "WebRuleMatcher strips browser suffix & avoids brand stem collision");
    t.check(!wm.match_browser("edge://history", "历史记录 - 哔哩哔哩 - Microsoft Edge").matched &&
            !wm.match_browser("file:///E:/notes/bilibili_notes.html", "哔哩哔哩笔记 - Microsoft Edge").matched &&
            !wm.match_browser("C:/Users/demo/bilibili_notes.html", "哔哩哔哩笔记 - Microsoft Edge").matched,
            "WebRuleMatcher skips title fallback for internal browser & local file paths");
    const IRuleMatcher& poly_matcher = wm;
    t.check(poly_matcher.match("https://space.bilibili.com/99").matched &&
            poly_matcher.match("高数复习 - 哔哩哔哩 - Microsoft Edge").matched &&
            !poly_matcher.match("https://en.cppreference.com/w/").matched &&
            !poly_matcher.match("C++ Reference - Microsoft Edge").matched,
            "IRuleMatcher::match polymorphic URL and title fallback dispatch");

    // 4. WebInspector 静态判定与白名单新标签页豁免
    t.check(WebInspector::is_browser_exe("msedge.exe") && WebInspector::is_browser_exe("CHROME.EXE") &&
            !WebInspector::is_browser_exe("code.exe"),
            "WebInspector browser detection");
    t.check(WebInspector::looks_like_url("https://zhihu.com/question/1") &&
            WebInspector::looks_like_url("bilibili.com/video/BV1") &&
            WebInspector::looks_like_url("115.156.107.145") &&
            WebInspector::looks_like_url("115.156.107.145/login") &&
            WebInspector::looks_like_url("115.156.107.145:8080/course") &&
            WebInspector::looks_like_url("edge://newtab") &&
            WebInspector::looks_like_url("chrome://newtab") &&
            WebInspector::looks_like_url("about:blank") &&
            WebInspector::looks_like_url("file:///E:/demo/index.html") &&
            WebInspector::looks_like_url("file:///E:/My Notes/实验报告.html") &&
            WebInspector::looks_like_url("C:/Users/demo/local%20test/index.html") &&
            WebInspector::looks_like_url("E:\\My Notes\\实验报告.html") &&
            WebInspector::looks_like_url("\\\\fileserver\\docs\\index.html") &&
            !WebInspector::looks_like_url("file://") &&
            !WebInspector::looks_like_url("c:bilibili.com"),
            "WebInspector accepts real URLs, bare IPv4, internal schemes, and local file/drive paths");
    t.check(!WebInspector::looks_like_url("hello world") &&
            !WebInspector::looks_like_url("3.14") &&
            !WebInspector::looks_like_url("999.1.2.3") &&
            !WebInspector::looks_like_url("1.2.3") &&
            !WebInspector::looks_like_url("config.json") &&
            !WebInspector::looks_like_url("README.md") &&
            !WebInspector::looks_like_url("https://") &&
            !WebInspector::looks_like_url("http://bad!host"),
            "WebInspector rejects numbers, invalid IPs, filenames, and malformed URLs");
    WebRuleMatcher ip_wm;
    ip_wm.set_rules({{"http://115.156.107.145/", "115.156.107.145", "校园网服务", UrlScope::Domain, false, true}},
                    Mode::Whitelist);
    t.check(ip_wm.match_browser("115.156.107.145/index.html", "课程系统 - Microsoft Edge").matched &&
            ip_wm.match_browser("http://115.156.107.145:8080/", "课程系统").matched &&
            !ip_wm.match_browser("http://www.115.156.107.145/", "Fake IP").matched,
            "WebRuleMatcher whitelist matches real IPv4 URLs and rejects www.<ipv4>");
    t.check(ip_wm.match_browser("", "115.156.107.145 - 教务系统 - Microsoft Edge").matched &&
            !ip_wm.match_browser("", "1.115.156.107.145 - Microsoft Edge").matched &&
            !ip_wm.match_browser("", "115.156.107.145.evil.com - Microsoft Edge").matched &&
            !ip_wm.match_browser("", "not-115.156.107.145 - Microsoft Edge").matched,
            "WebRuleMatcher title fallback enforces host dot/hyphen boundaries");
    t.check(FocusEngine::should_exempt_whitelist_browser({"edge://newtab", false}, "新标签页 - Microsoft Edge") &&
            FocusEngine::should_exempt_whitelist_browser({"file:///E:/My Notes/index.html", false}, "本地预览 - Microsoft Edge") &&
            FocusEngine::should_exempt_whitelist_browser({"C:/Users/demo/index.html", false}, "本地预览 - Microsoft Edge") &&
            FocusEngine::should_exempt_whitelist_browser({"", false}, "New Tab - Google Chrome") &&
            FocusEngine::should_exempt_whitelist_browser({"", false}, "新标签页 - Profile 1 - Microsoft Edge") &&
            FocusEngine::should_exempt_whitelist_browser({"", true}, "gith - Microsoft Edge") &&
            !FocusEngine::should_exempt_whitelist_browser({"https://bilibili.com", false}, "哔哩哔哩"),
            "FocusEngine exempts whitelist New Tab / custom profile / internal / file:// / editing address bar");

    // 5. ConfigStore 原子读写往返与防 int32 截断
    Json ovf = {
        {"duration_minutes", static_cast<int64_t>(4294967300LL)},
        {"stats", {{"total_sessions", static_cast<int64_t>(2147483648LL)}}},
    };
    AppConfig clamped_cfg = ConfigStore::config_from_json(ovf);
    t.check(clamped_cfg.duration_minutes == 720 && clamped_cfg.stats.total_sessions == 10000000,
            "ConfigStore clamps int64 before narrowing to int");

    wchar_t tmp_buf[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp_buf);
    std::wstring tmp_dir = std::wstring(tmp_buf) + L"fg_lite_test_" + std::to_wstring(GetCurrentProcessId());
    {
        ConfigStore store(tmp_dir);
        AppConfig cfg = ConfigStore::make_default_config();
        cfg.duration_minutes = 55;
        cfg.mode = Mode::Whitelist;
        cfg.stats.total_sessions = 3;
        cfg.stats.history.push_back({"2026-12-07 20:00", "whitelist", 55, 2});
        t.check(store.save(cfg), "ConfigStore atomic save");
        AppConfig loaded = store.load();
        t.check(loaded.duration_minutes == 55 && loaded.mode == Mode::Whitelist &&
                loaded.stats.total_sessions == 3 && !loaded.web_rules.empty() &&
                loaded.stats.history.size() == 1 &&
                loaded.stats.history[0].finished_at == "2026-12-07 20:00" &&
                loaded.stats.history[0].duration_minutes == 55 &&
                loaded.stats.history[0].blocks == 2,
                "ConfigStore load roundtrip including stats history");

        FocusStatus st;
        st.active = true;
        st.mode = Mode::Blacklist;
        st.remaining_seconds = 1200;
        st.total_seconds = 1800;
        st.block_count = 2;
        st.last_browser_url = "https://www.bilibili.com/video/BV1";
        st.recent_events.push_back({"21:00:01", "哔哩哔哩 B 站", "网页黑名单：bilibili.com", false});
        st.recent_events.push_back({"21:00:05", "哔哩哔哩 B 站", "网页黑名单：bilibili.com · 已降级最小化窗口", true});
        Json sj = ConfigStore::status_to_json(st);
        t.check(json_bool(sj, "active") && json_str(sj, "mode") == "blacklist" &&
                json_int(sj, "block_count") == 2 &&
                json_str(sj, "last_browser_url") == "https://www.bilibili.com/video/BV1" &&
                sj.contains("recent_events") && sj["recent_events"].is_array() &&
                sj["recent_events"].size() == 2 &&
                !json_bool(sj["recent_events"][0], "minimized", true) &&
                json_bool(sj["recent_events"][1], "minimized", false),
                "ConfigStore::status_to_json serializes status and recent_events");
    }
    std::error_code ec;
    std::filesystem::remove_all(tmp_dir, ec);

    // 6. FocusEngine 纯网页单线程状态机
    FocusEngine engine;
    engine.apply_config(ConfigStore::make_default_config());
    bool finished_called = false;
    engine.set_status_callback([&](const FocusStatus&, bool fin) {
        if (fin) finished_called = true;
    });
    const uint64_t t0 = 100000;
    t.check(engine.start_session(2, Mode::Blacklist, true, t0) && engine.status().active,
            "FocusEngine start_session enters active state");
    t.check(!engine.stop_session(false), "FocusEngine hardcore_lock blocks user stop");
    engine.on_tick(t0 + 60000);
    t.check(engine.status().active && engine.status().remaining_seconds == 60,
            "FocusEngine monotonic countdown mid-session");
    engine.on_tick(t0 + 120001);
    t.check(!engine.status().active && finished_called,
            "FocusEngine finishes session cleanly at deadline");

    // 7. P2 回归自检：黑名单编辑地址栏防误关 + 连续不同同站标签不误降级最小化
    t.check(engine.start_session(10, Mode::Blacklist, false, t0 + 200000),
            "FocusEngine restarts cleanly for P2 regression tests");
    auto edit_dec = engine.evaluate_browser_probe(
        {"https://www.bilibili.com", true}, "GitHub - Pull Requests - Microsoft Edge");
    auto nav_dec = engine.evaluate_browser_probe(
        {"https://www.bilibili.com", false}, "哔哩哔哩 - Microsoft Edge");
    t.check(!edit_dec.should_block && nav_dec.should_block,
            "P2-2: Blacklist skips autocomplete URL while editing address bar");

    auto tab1 = engine.evaluate_browser_probe(
        {"https://www.bilibili.com/video/BV1", false}, "视频一 - 哔哩哔哩 - Microsoft Edge");
    auto tab2 = engine.evaluate_browser_probe(
        {"https://www.bilibili.com/video/BV2", false}, "视频二 - 哔哩哔哩 - Microsoft Edge");
    auto tab3 = engine.evaluate_browser_probe(
        {"https://www.bilibili.com/video/BV3", false}, "视频三 - 哔哩哔哩 - Microsoft Edge");
    HWND fake_hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1234));
    bool diff_tabs_close_only =
        tab1.should_block && tab2.should_block && tab3.should_block &&
        tab1.target_label == tab2.target_label && tab2.target_label == tab3.target_label &&
        engine.next_block_action(fake_hwnd, tab1.block_key) == FocusEngine::BlockAction::CloseTab &&
        engine.next_block_action(fake_hwnd, tab2.block_key) == FocusEngine::BlockAction::CloseTab &&
        engine.next_block_action(fake_hwnd, tab3.block_key) == FocusEngine::BlockAction::CloseTab;
    bool same_tab_degrades =
        engine.next_block_action(fake_hwnd, tab3.block_key) == FocusEngine::BlockAction::CloseTab &&
        engine.next_block_action(fake_hwnd, tab3.block_key) == FocusEngine::BlockAction::MinimizeWindow;
    t.check(diff_tabs_close_only && same_tab_degrades,
            "P2-1: Distinct tabs on same site stay CloseTab; 3 consecutive same-tab hits degrade to MinimizeWindow");
    engine.stop_session(true);

    print_line("SUMMARY: " + std::to_string(t.passed) + " passed, " + std::to_string(t.failed) + " failed");
    return t.failed == 0 ? 0 : 1;
}

std::wstring single_instance_mutex_name() {
    std::wstring suffix = L"Default";
    HDESK desk = GetThreadDesktop(GetCurrentThreadId());
    if (desk) {
        wchar_t buf[128]{};
        DWORD needed = 0;
        if (GetUserObjectInformationW(desk, UOI_NAME, buf, sizeof(buf) - sizeof(wchar_t), &needed) &&
            buf[0] != L'\0') {
            suffix.assign(buf);
        }
    }
    return L"Local\\FocusGuardLite_SingleInstance_" + suffix;
}

bool acquire_single_instance(focus::ScopedHandle& mutex) {
    const std::wstring mutex_name = single_instance_mutex_name();
    // 若上一实例正处于退出收尾阶段，短重试等待互斥锁释放；若确实存在运行窗口则可靠唤醒
    for (int attempt = 0; attempt < 10; ++attempt) {
        mutex.reset(CreateMutexW(nullptr, TRUE, mutex_name.c_str()));
        DWORD err = GetLastError();
        if (mutex.valid() && err != ERROR_ALREADY_EXISTS) return true;
        HWND existing = FindWindowW(L"FocusGuardLiteWindowClass", nullptr);
        if (existing) {
            DWORD pid = 0;
            GetWindowThreadProcessId(existing, &pid);
            if (pid != 0) AllowSetForegroundWindow(pid);
            PostMessageW(existing, focus::MainWindow::kMsgActivate, 0, 0);
            return false;
        }
        mutex.reset();
        Sleep(80);
    }
    return false;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR cmd_line, int) {
    if (cmd_line && std::wstring(cmd_line).find(L"--self-test") != std::wstring::npos) {
        return run_self_tests();
    }

    focus::ScopedHandle mutex;
    if (!acquire_single_instance(mutex)) {
        return 0;
    }

    HRESULT hr_com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int exit_code = 0;
    {
        focus::ConfigStore store(focus::get_data_dir());
        focus::FocusEngine engine;
        focus::MainWindow window(store, engine);
        if (window.create(hinst)) {
            exit_code = window.run_message_loop();
        } else {
            exit_code = 1;
        }
    }
    // 在 CoUninitialize 前释放单实例互斥锁，防止双击重启被退出收尾阻塞
    mutex.reset();
    if (SUCCEEDED(hr_com)) CoUninitialize();
    return exit_code;
}
