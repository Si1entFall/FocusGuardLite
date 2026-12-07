#include "common/util.h"

#include <shlobj.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace focus {

std::wstring utf8_to_wide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string wide_to_utf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    int needed = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string trim_ascii(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && static_cast<unsigned char>(s[b]) <= 0x20) ++b;
    size_t e = s.size();
    while (e > b && static_cast<unsigned char>(s[e - 1]) <= 0x20) --e;
    return s.substr(b, e - b);
}

std::string base_exe_name(const std::string& path_or_name) {
    std::string s = trim_ascii(path_or_name);
    size_t pos = s.find_last_of("\\/");
    if (pos != std::string::npos) s = s.substr(pos + 1);
    return to_lower_ascii(s);
}

std::string current_time_hms() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
    return buf;
}

std::string current_datetime_str() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u",
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute);
    return buf;
}

std::wstring get_exe_dir() {
    wchar_t buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf, n);
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

std::wstring get_data_dir() {
    PWSTR local_app = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local_app)) && local_app) {
        base = local_app;
        CoTaskMemFree(local_app);
    } else {
        base = get_exe_dir();
    }
    std::wstring dir = base + L"\\FocusGuardLite";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::wstring get_ui_dir() {
    namespace fs = std::filesystem;
    fs::path exe = get_exe_dir();
    for (const fs::path& candidate : {exe / L"ui", exe.parent_path() / L"ui"}) {
        std::error_code ec;
        if (fs::exists(candidate / L"index.html", ec)) {
            return fs::weakly_canonical(candidate, ec).wstring();
        }
    }
    return (exe / L"ui").wstring();
}

bool is_windows_dark_mode() {
    DWORD val = 1;
    DWORD sz = sizeof(val);
    LONG rc = RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",
        RRF_RT_REG_DWORD,
        nullptr,
        &val,
        &sz);
    return rc == ERROR_SUCCESS && val == 0;
}

std::string read_text_file(const std::wstring& path) {
    std::ifstream ifs(std::filesystem::path(path), std::ios::binary);
    if (!ifs) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

bool write_text_file_atomic(const std::wstring& path, const std::string& content) {
    std::error_code ec;
    std::filesystem::path target(path);
    if (target.has_parent_path()) {
        std::filesystem::create_directories(target.parent_path(), ec);
    }
    std::wstring tmp = path + L".tmp";
    {
        std::ofstream ofs(std::filesystem::path(tmp), std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs.good()) return false;
    }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

bool parse_json_safe(const std::string& input, Json& out) {
    Json parsed = Json::parse(input, nullptr, false);
    if (parsed.is_discarded()) return false;
    out = std::move(parsed);
    return true;
}

bool json_bool(const Json& obj, const char* key, bool def) {
    if (!obj.is_object() || !obj.contains(key)) return def;
    const auto& v = obj[key];
    return v.is_boolean() ? v.get<bool>() : def;
}

int64_t json_int(const Json& obj, const char* key, int64_t def) {
    if (!obj.is_object() || !obj.contains(key)) return def;
    const auto& v = obj[key];
    if (v.is_number_unsigned()) {
        uint64_t u = v.get<uint64_t>();
        return u > static_cast<uint64_t>(INT64_MAX) ? INT64_MAX : static_cast<int64_t>(u);
    }
    if (v.is_number_integer()) return v.get<int64_t>();
    if (v.is_number_float()) {
        double d = v.get<double>();
        if (!std::isfinite(d)) return def;
        if (d >= 9e18) return INT64_MAX;
        if (d <= -9e18) return INT64_MIN;
        return static_cast<int64_t>(std::llround(d));
    }
    return def;
}

std::string json_str(const Json& obj, const char* key, const std::string& def) {
    if (!obj.is_object() || !obj.contains(key)) return def;
    const auto& v = obj[key];
    return v.is_string() ? v.get<std::string>() : def;
}

} // namespace focus
