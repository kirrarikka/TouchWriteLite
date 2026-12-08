#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winnt.h>
#include <windowsx.h>
#include <shellapi.h>
#include <hidusage.h>
#include <hidsdi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

constexpr wchar_t kAppName[] = L"TouchWrite Lite";
constexpr wchar_t kAppClass[] = L"TouchWriteLite.HiddenWindow";
constexpr wchar_t kOverlayClass[] = L"TouchWriteLite.Overlay";
constexpr wchar_t kMutexName[] = L"Local\\TouchWriteLite.SingleInstance";
constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"TouchWriteLite";
constexpr wchar_t kSettingsKey[] = L"Software\\TouchWriteLite";

constexpr UINT WM_APP_RECOGNITION = WM_APP + 10;
constexpr UINT WM_APP_HOOK_KEY = WM_APP + 12;
constexpr UINT WM_APP_KEYBOARD_ACTIVITY = WM_APP + 13;
constexpr UINT WM_APP_TRAY = WM_APP + 11;
constexpr UINT_PTR kHotkeyId = 1;
constexpr UINT_PTR kStrokeTimeoutTimer = 2;
constexpr uint64_t kStrokeIdleMs = 900;
constexpr uint64_t kRawInputWarningDelayMs = 3000;
constexpr UINT kTrayId = 1;

struct PointD {
    double x{};
    double y{};
};

struct Stroke {
    std::vector<PointD> points;
    bool active{};
};

struct CandidateResult {
    uint64_t generation{};
    std::vector<std::wstring> candidates;
    std::wstring error;
};

inline std::wstring ToWide(std::string_view value) {
    if (value.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    std::wstring result(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), size);
    return result;
}

inline std::string ToUtf8(std::wstring_view value) {
    if (value.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), size, nullptr, nullptr);
    return result;
}

inline std::wstring GetModulePath() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) return {};
        if (length < buffer.size() - 1) {
            buffer.resize(length);
            return buffer;
        }
        buffer.resize(buffer.size() * 2);
    }
}

inline std::wstring GetModuleDirectory() {
    std::wstring path = GetModulePath();
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring{} : path.substr(0, slash);
}

inline bool FileExists(const std::wstring& path) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

inline std::wstring FormatError(DWORD error) {
    wchar_t* message = nullptr;
    DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD length = FormatMessageW(flags, nullptr, error, 0, reinterpret_cast<LPWSTR>(&message), 0, nullptr);
    std::wstring result = length && message ? std::wstring(message, length) : L"错误 " + std::to_wstring(error);
    if (message) LocalFree(message);
    while (!result.empty() && (result.back() == L'\r' || result.back() == L'\n' || result.back() == L' ')) result.pop_back();
    return result;
}

inline std::wstring HotkeyText(UINT modifiers, UINT vk) {
    std::wstring text;
    if (modifiers & MOD_CONTROL) text += L"Ctrl+";
    if (modifiers & MOD_SHIFT) text += L"Shift+";
    if (modifiers & MOD_ALT) text += L"Alt+";
    if (modifiers & MOD_WIN) text += L"Win+";
    wchar_t name[64]{};
    if (vk == VK_SPACE) {
        text += L"Space";
    } else if (GetKeyNameTextW(static_cast<LONG>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16), name, 64) > 0) {
        text += name;
    } else {
        text += std::to_wstring(vk);
    }
    return text;
}


