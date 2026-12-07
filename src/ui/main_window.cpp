#include "ui/main_window.h"

#include "common/util.h"
#include "core/rule_matcher.h"

#include <dwmapi.h>

#include <algorithm>

namespace focus {

namespace {

constexpr wchar_t kWndClass[] = L"FocusGuardLiteWindowClass";
constexpr wchar_t kVirtualHost[] = L"app.focusguard.local";

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

} // namespace

MainWindow::MainWindow(ConfigStore& store, FocusEngine& engine)
    : store_(store), engine_(engine) {
    config_ = store_.load();
    engine_.apply_config(config_);
    engine_.set_status_callback([this](const FocusStatus& st, bool finished) {
        on_engine_status(st, finished);
    });
}

MainWindow::~MainWindow() {
    *alive_ = false;
    engine_.uninstall_hooks();
    remove_tray_icon();
    cleanup_webview2();
}

void MainWindow::cleanup_webview2() {
    if (webview_ && msg_token_.value != 0) {
        webview_->remove_WebMessageReceived(msg_token_);
        msg_token_.value = 0;
    }
    if (controller_) {
        controller_->Close();
        controller_->Release();
        controller_ = nullptr;
    }
    if (webview_) {
        webview_->Release();
        webview_ = nullptr;
    }
    if (env_) {
        env_->Release();
        env_ = nullptr;
    }
}

bool MainWindow::create(HINSTANCE hinst) {
    hinst_ = hinst;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hIcon = LoadIconW(hinst, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    HDC hdc = GetDC(nullptr);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    int w = MulDiv(980, dpi, 96);
    int h = MulDiv(700, dpi, 96);
    int x = wa.left + ((wa.right - wa.left) - w) / 2;
    int y = wa.top + ((wa.bottom - wa.top) - h) / 2;

    hwnd_ = CreateWindowExW(
        0, kWndClass, L"FocusGuard Lite", WS_OVERLAPPEDWINDOW,
        x, y, w, h, nullptr, nullptr, hinst, this);
    if (!hwnd_) return false;

    BOOL cloak = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_CLOAK, &cloak, sizeof(cloak));
    cloaked_ = true;
    apply_titlebar_theme();
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);

    setup_tray_icon();
    engine_.install_hooks();
    SetTimer(hwnd_, kTimerTick, 1000, nullptr);
    SetTimer(hwnd_, kTimerCloakFallback, 1800, nullptr);
    init_webview2();
    return true;
}

int MainWindow::run_message_loop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    // 严格在消息循环结束后、CoUninitialize() 之前释放 WebView2，绝不在 WM_DESTROY 内同步 Close()
    *alive_ = false;
    cleanup_webview2();
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK MainWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->handle_message(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT MainWindow::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE:
            resize_webview();
            return 0;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            UINT dpi = GetDpiForWindow(hwnd_);
            if (dpi == 0) dpi = 96;
            mmi->ptMinTrackSize.x = MulDiv(780, static_cast<int>(dpi), 96);
            mmi->ptMinTrackSize.y = MulDiv(560, static_cast<int>(dpi), 96);
            return 0;
        }
        case WM_DPICHANGED: {
            const auto* suggested = reinterpret_cast<const RECT*>(lp);
            if (suggested) {
                SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                             suggested->right - suggested->left, suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            resize_webview();
            return 0;
        }
        case WM_TIMER:
            if (wp == kTimerTick) {
                engine_.on_tick();
            } else if (wp == kTimerCloakFallback) {
                KillTimer(hwnd_, kTimerCloakFallback);
                reveal_window();
            }
            return 0;
        case WM_SETTINGCHANGE:
            if (config_.theme.mode == "system") {
                apply_titlebar_theme();
                post_json({{"event", "system_theme_changed"}});
            }
            return 0;
        case kMsgActivate:
            activate_window();
            return 0;
        case kMsgTray:
            if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK) {
                activate_window();
            } else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) {
                show_tray_menu();
            }
            return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == kTrayOpenId) {
                activate_window();
            } else if (LOWORD(wp) == kTrayExitId) {
                if (engine_.status().active && engine_.status().hardcore_lock) {
                    show_tray_balloon(L"FocusGuard Lite", L"不可取消模式进行中，倒计时结束后可退出。");
                } else {
                    allow_exit_ = true;
                    DestroyWindow(hwnd_);
                }
            }
            return 0;
        case WM_CLOSE:
            if (engine_.status().active && !allow_exit_) {
                ShowWindow(hwnd_, SW_HIDE);
                show_tray_balloon(L"FocusGuard Lite 已最小化到托盘", L"网页专注守护仍在后台安静运行。");
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            *alive_ = false;
            KillTimer(hwnd_, kTimerTick);
            KillTimer(hwnd_, kTimerCloakFallback);
            engine_.uninstall_hooks();
            remove_tray_icon();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

void MainWindow::reveal_window() {
    if (!cloaked_ || !hwnd_) return;
    cloaked_ = false;
    BOOL cloak = FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_CLOAK, &cloak, sizeof(cloak));
}

void MainWindow::activate_window() {
    if (!hwnd_) return;
    reveal_window();
    if (!IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_SHOW);
    if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void MainWindow::apply_titlebar_theme() {
    if (!hwnd_) return;
    bool dark = config_.theme.mode == "dark" ||
                (config_.theme.mode == "system" && is_windows_dark_mode());
    BOOL use_dark = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &use_dark, sizeof(use_dark));
    if (controller_) {
        wv2::ICoreWebView2Controller2* ctrl2 = nullptr;
        if (SUCCEEDED(controller_->QueryInterface(wv2::kIID_ICoreWebView2Controller2,
                                                  reinterpret_cast<void**>(&ctrl2))) && ctrl2) {
            wv2::COREWEBVIEW2_COLOR bg = dark ? wv2::COREWEBVIEW2_COLOR{255, 21, 27, 42}
                                              : wv2::COREWEBVIEW2_COLOR{255, 255, 255, 255};
            ctrl2->put_DefaultBackgroundColor(bg);
            ctrl2->Release();
        }
    }
}

void MainWindow::setup_tray_icon() {
    tray_data_.cbSize = sizeof(tray_data_);
    tray_data_.hWnd = hwnd_;
    tray_data_.uID = 1;
    tray_data_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray_data_.uCallbackMessage = kMsgTray;
    tray_data_.hIcon = LoadIconW(hinst_, MAKEINTRESOURCEW(101));
    wcscpy_s(tray_data_.szTip, L"FocusGuard Lite");
    tray_added_ = Shell_NotifyIconW(NIM_ADD, &tray_data_) != FALSE;
}

void MainWindow::remove_tray_icon() {
    if (tray_added_) {
        Shell_NotifyIconW(NIM_DELETE, &tray_data_);
        tray_added_ = false;
    }
}

void MainWindow::show_tray_menu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kTrayOpenId, L"打开 FocusGuard Lite");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayExitId, L"退出");
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void MainWindow::show_tray_balloon(const std::wstring& title, const std::wstring& body) {
    if (!tray_added_) return;
    NOTIFYICONDATAW nid = tray_data_;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, body.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void MainWindow::resize_webview() {
    if (!controller_ || !hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    controller_->put_Bounds(rc);
}

void MainWindow::init_webview2() {
    std::wstring user_data = get_data_dir() + L"\\WebView2";
    auto alive = alive_;
    MainWindow* self = this;
    auto* env_handler = new wv2::EnvHandler(
        [alive, self](HRESULT hr, wv2::ICoreWebView2Environment* env) -> HRESULT {
            if (!*alive) return S_OK;
            self->on_webview_env_created(hr, env);
            return S_OK;
        });

    HRESULT hr = wv2::create_environment_direct(user_data, env_handler);
    env_handler->Release();
    if (FAILED(hr)) {
        reveal_window();
        MessageBoxW(hwnd_, L"未检测到 Microsoft Edge WebView2 Runtime，请确认系统已启用 WebView2。",
                    L"FocusGuard Lite", MB_ICONERROR);
    }
}

void MainWindow::on_webview_env_created(HRESULT hr, wv2::ICoreWebView2Environment* env) {
    if (FAILED(hr) || !env) {
        reveal_window();
        return;
    }
    env_ = env;
    env_->AddRef();
    auto alive = alive_;
    MainWindow* self = this;
    auto* ctrl_handler = new wv2::CtrlHandler(
        [alive, self](HRESULT hr2, wv2::ICoreWebView2Controller* ctrl) -> HRESULT {
            if (!*alive) {
                if (ctrl) ctrl->Close();
                return S_OK;
            }
            self->on_webview_controller_created(hr2, ctrl);
            return S_OK;
        });
    HRESULT hr_ctrl = env_->CreateCoreWebView2Controller(hwnd_, ctrl_handler);
    ctrl_handler->Release();
    if (FAILED(hr_ctrl)) reveal_window();
}

void MainWindow::on_webview_controller_created(HRESULT hr, wv2::ICoreWebView2Controller* ctrl) {
    if (FAILED(hr) || !ctrl) {
        reveal_window();
        return;
    }
    controller_ = ctrl;
    controller_->AddRef();
    controller_->get_CoreWebView2(&webview_);
    apply_titlebar_theme();
    resize_webview();
    controller_->put_IsVisible(TRUE);
    if (!webview_) {
        reveal_window();
        return;
    }

    wv2::ICoreWebView2Settings* settings = nullptr;
    if (SUCCEEDED(webview_->get_Settings(&settings)) && settings) {
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_IsZoomControlEnabled(FALSE);
        settings->Release();
    }
    wv2::ICoreWebView2_3* wv3 = nullptr;
    if (SUCCEEDED(webview_->QueryInterface(wv2::kIID_ICoreWebView2_3,
                                           reinterpret_cast<void**>(&wv3))) && wv3) {
        wv3->SetVirtualHostNameToFolderMapping(
            kVirtualHost, get_ui_dir().c_str(),
            wv2::COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
        wv3->Release();
    }
    auto alive = alive_;
    MainWindow* self = this;
    auto* msg_handler = new wv2::WebMessageHandler(
        [alive, self](wv2::ICoreWebView2*, wv2::ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
            if (!*alive || !args) return S_OK;
            self->on_webview_message_received(args);
            return S_OK;
        });
    webview_->add_WebMessageReceived(msg_handler, &msg_token_);
    msg_handler->Release();
    webview_->Navigate(L"https://app.focusguard.local/index.html");
}

void MainWindow::on_webview_message_received(wv2::ICoreWebView2WebMessageReceivedEventArgs* args) {
    LPWSTR src = nullptr;
    if (FAILED(args->get_Source(&src)) || !src) return;
    std::wstring origin(src);
    CoTaskMemFree(src);
    if (origin.rfind(L"https://app.focusguard.local/", 0) != 0) return;
    LPWSTR raw = nullptr;
    if (SUCCEEDED(args->get_WebMessageAsJson(&raw)) && raw) {
        std::string json_text = wide_to_utf8(raw);
        CoTaskMemFree(raw);
        handle_web_message(json_text);
    }
}

void MainWindow::post_json(const Json& msg) {
    if (!webview_ || !*alive_) return;
    std::wstring w = utf8_to_wide(msg.dump(-1, ' ', false, Json::error_handler_t::replace));
    webview_->PostWebMessageAsJson(w.c_str());
}

void MainWindow::push_status_event() {
    post_json({
        {"event", "status_push"},
        {"status", ConfigStore::status_to_json(engine_.status())},
        {"config", ConfigStore::config_to_json(config_)},
    });
}

void MainWindow::on_engine_status(const FocusStatus& st, bool finished) {
    const bool new_block = st.active && st.block_count > last_pushed_blocks_ && !st.recent_events.empty();
    last_pushed_blocks_ = st.block_count;

    if (finished) {
        int mins = std::max(1, st.total_seconds / 60);
        config_.stats.total_sessions += 1;
        config_.stats.total_focus_minutes += mins;
        config_.stats.total_blocks += st.block_count;
        HistoryEntry he{current_datetime_str(), mode_to_string(st.mode), mins, st.block_count};
        config_.stats.history.insert(config_.stats.history.begin(), std::move(he));
        if (config_.stats.history.size() > 20) config_.stats.history.resize(20);
        store_.save(config_);
        show_tray_balloon(L"专注完成", L"本次网页专注已结束，统计记录已更新。");
    } else if (new_block) {
        const auto& ev = st.recent_events.front();
        const wchar_t* balloon_title = ev.minimized ? L"已最小化分心浏览器窗口" : L"已关闭分心网页标签";
        show_tray_balloon(balloon_title, utf8_to_wide(ev.target + "（" + ev.reason + "）"));
    }
    push_status_event();
}

void MainWindow::handle_web_message(const std::string& json_text) {
    Json req;
    if (!parse_json_safe(json_text, req) || !req.is_object()) return;
    std::string id = json_str(req, "id");
    std::string action = json_str(req, "action");
    Json payload = req.contains("payload") ? req["payload"] : Json::object();
    Json resp = dispatch_action(action, payload);
    if (!id.empty()) resp["id"] = id;
    post_json(resp);
}

Json MainWindow::dispatch_action(const std::string& action, const Json& p) {
    Json res = {{"ok", true}};

    if (action == "init") {
        res["config"] = ConfigStore::config_to_json(config_);
        res["status"] = ConfigStore::status_to_json(engine_.status());
        res["data_dir"] = wide_to_utf8(get_data_dir());
        return res;
    }
    if (action == "ui_ready") {
        KillTimer(hwnd_, kTimerCloakFallback);
        reveal_window();
        return res;
    }
    if (action == "start_focus") {
        if (engine_.status().active) {
            res["ok"] = false;
            res["error"] = "专注已在进行中";
            res["status"] = ConfigStore::status_to_json(engine_.status());
            res["config"] = ConfigStore::config_to_json(config_);
            return res;
        }
        int64_t mins = std::clamp<int64_t>(json_int(p, "duration_minutes", config_.duration_minutes), 1, 720);
        std::string mode_str = json_str(p, "mode");
        Mode m = (mode_str == "blacklist" || mode_str == "whitelist") ? mode_from_string(mode_str) : config_.mode;
        bool lock = json_bool(p, "hardcore_lock", config_.hardcore_lock);
        config_.duration_minutes = static_cast<int>(mins);
        config_.mode = m;
        config_.hardcore_lock = lock;
        store_.save(config_);
        engine_.apply_config(config_);
        last_pushed_blocks_ = 0;
        engine_.start_session(config_.duration_minutes, m, lock);
        res["status"] = ConfigStore::status_to_json(engine_.status());
        res["config"] = ConfigStore::config_to_json(config_);
        return res;
    }
    if (action == "stop_focus") {
        if (!engine_.stop_session(false)) {
            res["ok"] = false;
            res["error"] = engine_.status().hardcore_lock ? "已启用不可取消锁定" : "当前未在专注中";
        }
        res["status"] = ConfigStore::status_to_json(engine_.status());
        return res;
    }
    if (action == "update_prefs") {
        bool locked = engine_.status().active;
        if (!locked) {
            if (p.contains("mode")) {
                std::string m = json_str(p, "mode");
                if (m == "blacklist" || m == "whitelist") {
                    config_.mode = mode_from_string(m);
                }
            }
            if (p.contains("duration_minutes")) {
                config_.duration_minutes = static_cast<int>(
                    std::clamp<int64_t>(json_int(p, "duration_minutes", config_.duration_minutes), 1, 720));
            }
            if (p.contains("hardcore_lock")) config_.hardcore_lock = json_bool(p, "hardcore_lock", config_.hardcore_lock);
        }
        if (p.contains("theme") && p["theme"].is_object()) {
            const auto& th = p["theme"];
            std::string tm = json_str(th, "mode", config_.theme.mode);
            if (tm == "system" || tm == "light" || tm == "dark") config_.theme.mode = tm;
            std::string sc = json_str(th, "seed_color", config_.theme.seed_color);
            if (!sc.empty() && sc.size() <= 16) config_.theme.seed_color = sc;
            apply_titlebar_theme();
        }
        store_.save(config_);
        engine_.apply_config(config_);
        res["config"] = ConfigStore::config_to_json(config_);
        res["status"] = ConfigStore::status_to_json(engine_.status());
        return res;
    }
    if (action == "save_web_rule") {
        if (engine_.status().active) {
            res["ok"] = false;
            res["error"] = "专注进行中不可修改网站规则";
            return res;
        }
        UrlScope scope = scope_from_string(json_str(p, "scope", "domain"));
        std::string raw = trim_ascii(json_str(p, "raw_input", json_str(p, "normalized_pattern")));
        ParsedUrl parsed = parse_user_url(raw, scope);
        if (!parsed.valid) {
            res["ok"] = false;
            res["error"] = parsed.error;
            return res;
        }
        bool enabled = json_bool(p, "enabled", true);
        std::string explicit_label = trim_ascii(json_str(p, "label"));
        const bool has_explicit_label = !explicit_label.empty();
        auto it = std::find_if(config_.web_rules.begin(), config_.web_rules.end(),
                               [&](const WebRule& w) {
                                   return w.normalized_pattern == parsed.normalized && w.scope == scope;
                               });
        if (it != config_.web_rules.end()) {
            it->set_enabled_for(config_.mode, enabled);
            if (has_explicit_label) it->label = explicit_label;
        } else {
            WebRule w{raw, parsed.normalized, has_explicit_label ? explicit_label : parsed.host, scope, false, false};
            w.set_enabled_for(config_.mode, enabled);
            config_.web_rules.push_back(std::move(w));
        }
        store_.save(config_);
        engine_.apply_config(config_);
        res["config"] = ConfigStore::config_to_json(config_);
        return res;
    }
    if (action == "remove_web_rule") {
        if (engine_.status().active) {
            res["ok"] = false;
            res["error"] = "专注进行中不可删除网站规则";
            return res;
        }
        std::string pat = trim_ascii(json_str(p, "normalized_pattern"));
        UrlScope sc = scope_from_string(json_str(p, "scope", "domain"));
        config_.web_rules.erase(
            std::remove_if(config_.web_rules.begin(), config_.web_rules.end(),
                           [&](const WebRule& w) { return w.normalized_pattern == pat && w.scope == sc; }),
            config_.web_rules.end());
        store_.save(config_);
        engine_.apply_config(config_);
        res["config"] = ConfigStore::config_to_json(config_);
        return res;
    }
    if (action == "parse_url") {
        UrlScope sc = scope_from_string(json_str(p, "scope", "domain"));
        ParsedUrl parsed = parse_user_url(json_str(p, "raw_input"), sc);
        res["ok"] = parsed.valid;
        res["host"] = parsed.host;
        res["path"] = parsed.path;
        res["normalized_pattern"] = parsed.normalized;
        res["suggested_scope"] = scope_to_string(parsed.suggested_scope);
        res["error"] = parsed.error;
        return res;
    }
    if (action == "open_data_dir") {
        ShellExecuteW(hwnd_, L"open", get_data_dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return res;
    }

    res["ok"] = false;
    res["error"] = "未知指令：" + action;
    return res;
}

} // namespace focus
