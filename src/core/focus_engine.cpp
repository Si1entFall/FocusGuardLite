#include "core/focus_engine.h"

#include "common/util.h"

#include <algorithm>

namespace focus {

FocusEngine* FocusEngine::active_hook_instance_ = nullptr;

FocusEngine::FocusEngine() : self_pid_(GetCurrentProcessId()) {}

FocusEngine::~FocusEngine() {
    uninstall_hooks();
}

void FocusEngine::apply_config(const AppConfig& cfg) {
    config_ = cfg;
    if (!status_.active) {
        status_.mode = cfg.mode;
        status_.hardcore_lock = cfg.hardcore_lock;
    }
    refresh_matcher();
}

void FocusEngine::refresh_matcher() {
    Mode m = status_.active ? status_.mode : config_.mode;
    web_matcher_.set_rules(config_.web_rules, m);
}

bool FocusEngine::start_session(int duration_minutes, Mode mode, bool hardcore_lock, uint64_t now_ms) {
    if (status_.active) return false;
    int clamped = std::clamp(duration_minutes, 1, 720);
    status_ = FocusStatus{};
    status_.active = true;
    status_.mode = mode;
    status_.hardcore_lock = hardcore_lock;
    status_.total_seconds = clamped * 60;
    status_.remaining_seconds = clamped * 60;
    deadline_ms_ = now_ms + static_cast<uint64_t>(clamped) * 60ULL * 1000ULL;
    last_block_ms_ = 0;
    last_blocked_hwnd_ = nullptr;
    last_blocked_key_.clear();
    same_target_attempts_ = 0;
    web_inspector_.clear_cache();
    refresh_matcher();

    if (on_status_) on_status_(status_, false);
    return true;
}

bool FocusEngine::stop_session(bool force) {
    if (!status_.active) return false;
    if (status_.hardcore_lock && !force) return false;
    status_.active = false;
    status_.remaining_seconds = 0;
    status_.hardcore_lock = false;
    deadline_ms_ = 0;
    last_blocked_hwnd_ = nullptr;
    last_blocked_key_.clear();
    same_target_attempts_ = 0;
    web_inspector_.clear_cache();
    if (on_status_) on_status_(status_, false);
    return true;
}

void FocusEngine::finish_session() {
    status_.active = false;
    status_.remaining_seconds = 0;
    status_.hardcore_lock = false;
    deadline_ms_ = 0;
    last_blocked_hwnd_ = nullptr;
    last_blocked_key_.clear();
    same_target_attempts_ = 0;
    web_inspector_.clear_cache();
    if (on_status_) on_status_(status_, true);
}

void FocusEngine::install_hooks() {
    if (hook_fg_ || hook_name_) return;
    active_hook_instance_ = this;
    hook_fg_ = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, win_event_proc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    hook_name_ = SetWinEventHook(
        EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE,
        nullptr, win_event_proc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void FocusEngine::uninstall_hooks() {
    if (hook_fg_) {
        UnhookWinEvent(hook_fg_);
        hook_fg_ = nullptr;
    }
    if (hook_name_) {
        UnhookWinEvent(hook_name_);
        hook_name_ = nullptr;
    }
    if (active_hook_instance_ == this) active_hook_instance_ = nullptr;
}

void CALLBACK FocusEngine::win_event_proc(
    HWINEVENTHOOK, DWORD event, HWND hwnd, LONG id_object, LONG id_child, DWORD, DWORD) {
    auto* self = active_hook_instance_;
    if (!self || !self->status_.active) return;
    if (event == EVENT_OBJECT_NAMECHANGE) {
        if (id_object != OBJID_WINDOW || id_child != CHILDID_SELF) return;
        if (hwnd != GetForegroundWindow()) return;
    }
    self->inspect_foreground_window(GetTickCount64());
}

void FocusEngine::on_tick(uint64_t now_ms) {
    if (!status_.active) return;
    if (now_ms >= deadline_ms_) {
        finish_session();
        return;
    }
    int rem = static_cast<int>((deadline_ms_ - now_ms + 999ULL) / 1000ULL);
    status_.remaining_seconds = std::max(0, rem);
    inspect_foreground_window(now_ms);
    if (on_status_) on_status_(status_, false);
}

std::string FocusEngine::query_exe_name(DWORD pid) {
    if (pid == 0) return {};
    ScopedHandle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!h.valid()) return {};
    wchar_t buf[MAX_PATH]{};
    DWORD len = MAX_PATH;
    if (!QueryFullProcessImageNameW(h.get(), 0, buf, &len) || len == 0) return {};
    return base_exe_name(wide_to_utf8(std::wstring(buf, len)));
}

std::string FocusEngine::query_window_title(HWND hwnd) {
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0 || len > 1024) return {};
    std::wstring buf(static_cast<size_t>(len + 1), L'\0');
    int copied = GetWindowTextW(hwnd, buf.data(), len + 1);
    buf.resize(copied > 0 ? static_cast<size_t>(copied) : 0);
    return wide_to_utf8(buf);
}

bool FocusEngine::should_exempt_whitelist_browser(const BrowserProbe& probe, const std::string& window_title) {
    if (probe.editing_address_bar) return true;
    if (!probe.url.empty() && WebInspector::is_internal_browser_url(probe.url)) return true;
    if (probe.url.empty() && WebInspector::is_new_tab_title(strip_browser_title_suffix(window_title))) return true;
    return false;
}

bool FocusEngine::any_modifier_key_down() {
    return (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_MENU) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 ||
           (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;
}

bool FocusEngine::close_active_tab(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || GetForegroundWindow() != hwnd) return false;

    INPUT inputs[4]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CONTROL;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = 'W';
    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = 'W';
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[3].type = INPUT_KEYBOARD;
    inputs[3].ki.wVk = VK_CONTROL;
    inputs[3].ki.dwFlags = KEYEVENTF_KEYUP;
    return SendInput(4, inputs, sizeof(INPUT)) == 4;
}

void FocusEngine::gentle_minimize(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || IsIconic(hwnd)) return;
    ShowWindowAsync(hwnd, SW_MINIMIZE);
}

FocusEngine::BlockDecision FocusEngine::evaluate_browser_probe(
    const BrowserProbe& probe, const std::string& window_title) const {
    BlockDecision decision;
    MatchResult web_hit = web_matcher_.match_browser(probe.url, window_title);
    if (status_.mode == Mode::Blacklist) {
        if (!probe.editing_address_bar && web_hit.matched) {
            decision.should_block = true;
            decision.target_label = web_hit.rule_label;
            decision.reason = probe.url.empty() ? "网页黑名单（标题识别）" : ("网页黑名单：" + web_hit.detail);
            decision.block_key = probe.url + "\n" + window_title;
        }
    } else {
        if (!web_hit.matched && !should_exempt_whitelist_browser(probe, window_title)) {
            decision.should_block = true;
            decision.target_label = probe.url.empty() ? strip_browser_title_suffix(window_title) : probe.url;
            decision.reason = "不在网页白名单";
            decision.block_key = probe.url + "\n" + window_title;
        }
    }
    return decision;
}

bool FocusEngine::will_degrade_minimize(HWND hwnd, const std::string& block_key) const {
    return hwnd == last_blocked_hwnd_ && block_key == last_blocked_key_ && same_target_attempts_ >= 2;
}

FocusEngine::BlockAction FocusEngine::next_block_action(HWND hwnd, const std::string& block_key) {
    if (hwnd != last_blocked_hwnd_ || block_key != last_blocked_key_) {
        last_blocked_hwnd_ = hwnd;
        last_blocked_key_ = block_key;
        same_target_attempts_ = 0;
    }
    if (same_target_attempts_ < 2) {
        ++same_target_attempts_;
        return BlockAction::CloseTab;
    }
    same_target_attempts_ = 0;
    return BlockAction::MinimizeWindow;
}

void FocusEngine::record_event(const std::string& target, const std::string& reason, bool minimized) {
    BlockEvent ev{current_time_hms(), target, reason, minimized};
    status_.recent_events.insert(status_.recent_events.begin(), std::move(ev));
    if (status_.recent_events.size() > 30) status_.recent_events.resize(30);
}

void FocusEngine::inspect_foreground_window(uint64_t now_ms) {
    if (!status_.active || inspecting_) return;
    struct ReentrancyGuard {
        bool& flag;
        explicit ReentrancyGuard(bool& f) : flag(f) { flag = true; }
        ~ReentrancyGuard() { flag = false; }
    } guard(inspecting_);

    HWND hwnd = GetForegroundWindow();
    if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == self_pid_) return;

    // 纯网页专注模式：非浏览器窗口直接放行（绝不干扰 IDE / 终端 / 桌面软件）
    std::string exe = query_exe_name(pid);
    if (exe.empty() || !WebInspector::is_browser_exe(exe)) return;

    if (hwnd == last_blocked_hwnd_ && (now_ms - last_block_ms_) < 900) return;

    std::string title = query_window_title(hwnd);
    BrowserProbe probe = web_inspector_.probe_active_tab(hwnd, title, now_ms);
    if (!status_.active || GetForegroundWindow() != hwnd) return;

    if (!probe.url.empty()) status_.last_browser_url = probe.url;
    BlockDecision decision = evaluate_browser_probe(probe, title);
    if (decision.should_block) {
        if (!will_degrade_minimize(hwnd, decision.block_key) && any_modifier_key_down()) {
            // 若用户此刻正按着修饰键（如 Shift/Ctrl/Alt），延后一个节拍且不计次，避免误触发 Ctrl+Shift+W 关闭整个浏览器
            return;
        }

        BlockAction action = next_block_action(hwnd, decision.block_key);
        bool degraded_minimize = false;
        if (action == BlockAction::CloseTab) {
            // 优先仅关闭当前分心标签页（Ctrl+W），保留浏览器与其他工作标签正常可用；
            // 若 SendInput 失败（如权限隔离），同样正常计次并在连续 2 次后降级最小化窗口
            (void)close_active_tab(hwnd);
        } else {
            // 若页面弹出 beforeunload 确认框或 SendInput 受限导致连续关闭失败，才降级最小化窗口兜底
            gentle_minimize(hwnd);
            degraded_minimize = true;
            decision.reason += " · 已降级最小化窗口";
        }

        web_inspector_.clear_cache();
        status_.block_count++;
        last_block_ms_ = now_ms;
        record_event(decision.target_label, decision.reason, degraded_minimize);
        if (on_status_) on_status_(status_, false);
    } else {
        same_target_attempts_ = 0;
        last_blocked_key_.clear();
    }
}

} // namespace focus
