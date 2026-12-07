#pragma once

#include "common/types.h"
#include "core/rule_matcher.h"
#include "core/web_inspector.h"

#include <cstdint>
#include <functional>

namespace focus {

// 纯单线程事件驱动网页专注内核：
// - 仅对浏览器前景窗口运行 UIA 网址感知与规则判定，绝不干扰任何桌面软件与开发工具
// - 零后台线程、零互斥锁、零特权操作
class FocusEngine {
public:
    using StatusCallback = std::function<void(const FocusStatus&, bool session_finished)>;

    enum class BlockAction {
        CloseTab,
        MinimizeWindow
    };

    struct BlockDecision {
        bool should_block = false;
        std::string target_label;
        std::string reason;
        std::string block_key;
    };

    FocusEngine();
    ~FocusEngine();
    FocusEngine(const FocusEngine&) = delete;
    FocusEngine& operator=(const FocusEngine&) = delete;

    void set_status_callback(StatusCallback cb) { on_status_ = std::move(cb); }
    void apply_config(const AppConfig& cfg);

    bool start_session(int duration_minutes, Mode mode, bool hardcore_lock,
                       uint64_t now_ms = GetTickCount64());
    bool stop_session(bool force = false);

    void install_hooks();
    void uninstall_hooks();

    void on_tick(uint64_t now_ms = GetTickCount64());
    void inspect_foreground_window(uint64_t now_ms = GetTickCount64());

    const FocusStatus& status() const { return status_; }
    BlockDecision evaluate_browser_probe(const BrowserProbe& probe, const std::string& window_title) const;
    BlockAction next_block_action(HWND hwnd, const std::string& block_key);
    static bool should_exempt_whitelist_browser(const BrowserProbe& probe, const std::string& window_title);

private:
    static void CALLBACK win_event_proc(
        HWINEVENTHOOK hook, DWORD event, HWND hwnd,
        LONG id_object, LONG id_child, DWORD event_thread, DWORD event_time);

    static std::string query_exe_name(DWORD pid);
    static std::string query_window_title(HWND hwnd);
    static bool any_modifier_key_down();
    static bool close_active_tab(HWND hwnd);
    static void gentle_minimize(HWND hwnd);

    bool will_degrade_minimize(HWND hwnd, const std::string& block_key) const;
    void record_event(const std::string& target, const std::string& reason, bool minimized = false);
    void refresh_matcher();
    void finish_session();

    static FocusEngine* active_hook_instance_;

    AppConfig config_;
    FocusStatus status_;
    WebRuleMatcher web_matcher_;
    WebInspector web_inspector_;
    StatusCallback on_status_;

    HWINEVENTHOOK hook_fg_ = nullptr;
    HWINEVENTHOOK hook_name_ = nullptr;
    uint64_t deadline_ms_ = 0;
    uint64_t last_block_ms_ = 0;
    HWND last_blocked_hwnd_ = nullptr;
    std::string last_blocked_key_;
    int same_target_attempts_ = 0;
    DWORD self_pid_ = 0;
    bool inspecting_ = false;
};

} // namespace focus
