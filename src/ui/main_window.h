#pragma once

#include "common/types.h"
#include "core/config_store.h"
#include "core/focus_engine.h"
#include <webview2/webview2_min.h>

#include <shellapi.h>

#include <memory>
#include <string>

namespace focus {

class MainWindow {
public:
    static constexpr UINT kMsgActivate = WM_APP + 11;

    MainWindow(ConfigStore& store, FocusEngine& engine);
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool create(HINSTANCE hinst);
    int run_message_loop();

private:
    static constexpr UINT kMsgTray = WM_APP + 10;
    static constexpr UINT_PTR kTimerTick = 1;
    static constexpr UINT_PTR kTimerCloakFallback = 2;
    static constexpr UINT kTrayOpenId = 1001;
    static constexpr UINT kTrayExitId = 1002;

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    void init_webview2();
    void on_webview_env_created(HRESULT hr, wv2::ICoreWebView2Environment* env);
    void on_webview_controller_created(HRESULT hr, wv2::ICoreWebView2Controller* ctrl);
    void on_webview_message_received(wv2::ICoreWebView2WebMessageReceivedEventArgs* args);
    void cleanup_webview2();
    void resize_webview();
    void reveal_window();
    void activate_window();
    void apply_titlebar_theme();
    void setup_tray_icon();
    void remove_tray_icon();
    void show_tray_menu();
    void show_tray_balloon(const std::wstring& title, const std::wstring& body);

    void post_json(const Json& msg);
    void push_status_event();
    void handle_web_message(const std::string& json_text);
    Json dispatch_action(const std::string& action, const Json& payload);
    void on_engine_status(const FocusStatus& st, bool finished);

    ConfigStore& store_;
    FocusEngine& engine_;
    AppConfig config_;

    HINSTANCE hinst_ = nullptr;
    HWND hwnd_ = nullptr;
    NOTIFYICONDATAW tray_data_{};
    bool tray_added_ = false;
    bool cloaked_ = true;
    bool allow_exit_ = false;
    int last_pushed_blocks_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    wv2::ICoreWebView2Environment* env_ = nullptr;
    wv2::ICoreWebView2Controller* controller_ = nullptr;
    wv2::ICoreWebView2* webview_ = nullptr;
    wv2::EventRegistrationToken msg_token_{};
};

} // namespace focus
