#pragma once

#include "common.h"

#include <array>

class TouchpadGestureGuard {
public:
    TouchpadGestureGuard() = default;
    ~TouchpadGestureGuard();

    TouchpadGestureGuard(const TouchpadGestureGuard&) = delete;
    TouchpadGestureGuard& operator=(const TouchpadGestureGuard&) = delete;

    bool RecoverPending(std::wstring* error = nullptr);
    bool Acquire(std::wstring* error = nullptr);
    void Release();
    bool Active() const { return active_; }

private:
    struct BackupValue {
        const wchar_t* name;
        bool present{};
        DWORD value{};
    };

    static constexpr size_t kValueCount = 8;
    static bool ReadDword(HKEY key, const wchar_t* name, bool* present, DWORD* value,
                          std::wstring* error);
    static bool WriteDword(HKEY key, const wchar_t* name, DWORD value, std::wstring* error);
    static bool DeleteValue(HKEY key, const wchar_t* name, std::wstring* error);
    static bool WriteActive(HKEY backupKey, DWORD active, std::wstring* error);
    static bool ReadStatus(bool* present, DWORD* value, std::wstring* error);
    static bool WriteStatus(DWORD value, std::wstring* error);
    static bool RefreshTouchpadSettings(DWORD statusValue, bool statusKnown, std::wstring* error);
    static void NotifyTouchpadSettingsChanged();

    bool RestoreFromBackup(std::wstring* error);
    bool SaveBackup(HKEY backupKey, bool statusPresent, DWORD statusValue, std::wstring* error);

    std::array<BackupValue, kValueCount> backup_{{
        {L"TapsEnabled"},
        {L"TwoFingerTapEnabled"},
        {L"PanEnabled"},
        {L"ZoomEnabled"},
        {L"ThreeFingerTapEnabled"},
        {L"FourFingerTapEnabled"},
        {L"ThreeFingerSlideEnabled"},
        {L"FourFingerSlideEnabled"},
    }};
    bool active_{};
};
