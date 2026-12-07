#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>

namespace focus {

using Json = nlohmann::json;

class ScopedHandle {
public:
    ScopedHandle() = default;
    explicit ScopedHandle(HANDLE h) : handle_(h) {}
    ~ScopedHandle() { reset(); }
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;
    ScopedHandle(ScopedHandle&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    ScopedHandle& operator=(ScopedHandle&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HANDLE get() const { return handle_; }
    bool valid() const { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }
    void reset(HANDLE h = nullptr) {
        if (valid()) CloseHandle(handle_);
        handle_ = h;
    }

private:
    HANDLE handle_ = nullptr;
};

// UTF-8 / UTF-16 与字符串工具
std::wstring utf8_to_wide(const std::string& utf8);
std::string wide_to_utf8(const std::wstring& wide);
std::string to_lower_ascii(std::string s);
std::string trim_ascii(const std::string& s);
std::string base_exe_name(const std::string& path_or_name);
std::string current_time_hms();
std::string current_datetime_str();

// 路径与系统查询（免管理员）
std::wstring get_exe_dir();
std::wstring get_data_dir();
std::wstring get_ui_dir();
bool is_windows_dark_mode();
std::string read_text_file(const std::wstring& path);
bool write_text_file_atomic(const std::wstring& path, const std::string& content);

// nlohmann::json 安全取值包装（防止字段类型不匹配抛异常）
bool parse_json_safe(const std::string& input, Json& out);
bool json_bool(const Json& obj, const char* key, bool def = false);
int64_t json_int(const Json& obj, const char* key, int64_t def = 0);
std::string json_str(const Json& obj, const char* key, const std::string& def = "");

} // namespace focus
