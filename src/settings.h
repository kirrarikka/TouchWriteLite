#pragma once

#include "common.h"

inline constexpr UINT kDefaultHotkeyModifiers = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
inline constexpr UINT kDefaultHotkeyVirtualKey = VK_SPACE;
inline constexpr int kMinPanelScalePercent = 60;
inline constexpr int kMaxPanelScalePercent = 140;
inline constexpr int kDefaultPanelScalePercent = 90;
inline constexpr int kMinPanelTransparencyPercent = 0;
inline constexpr int kMaxPanelTransparencyPercent = 85;
inline constexpr int kDefaultPanelTransparencyPercent = 10;
inline constexpr int kMinPanelCornerRadius = 0;
inline constexpr int kMaxPanelCornerRadius = 64;
inline constexpr int kDefaultPanelCornerRadius = 24;
inline constexpr int kMinPointerSizePercent = 50;
inline constexpr int kMaxPointerSizePercent = 250;
inline constexpr int kDefaultPointerSizePercent = 100;
inline constexpr int kMinPointerTransparencyPercent = 0;
inline constexpr int kMaxPointerTransparencyPercent = 85;
inline constexpr int kDefaultPointerTransparencyPercent = 0;
inline constexpr int kMinAutoCommitDelayMs = 500;
inline constexpr int kMaxAutoCommitDelayMs = 5000;
inline constexpr int kDefaultAutoCommitDelayMs = 1200;

enum class ThemeMode : int {
    system = 0,
    dark = 1,
    light = 2,
};

inline constexpr ThemeMode kDefaultThemeMode = ThemeMode::system;

inline ThemeMode NormalizeThemeMode(int value) {
    if (value < static_cast<int>(ThemeMode::system) || value > static_cast<int>(ThemeMode::light)) {
        return kDefaultThemeMode;
    }
    return static_cast<ThemeMode>(value);
}

inline const wchar_t* ThemeModeText(ThemeMode mode) {
    switch (mode) {
    case ThemeMode::dark: return L"\u6DF1\u8272\u6A21\u5F0F";
    case ThemeMode::light: return L"\u6D45\u8272\u6A21\u5F0F";
    default: return L"\u8DDF\u968F\u7CFB\u7EDF";
    }
}

struct AppSettings {
    UINT hotkeyModifiers{kDefaultHotkeyModifiers};
    UINT hotkeyVirtualKey{kDefaultHotkeyVirtualKey};
    int panelScalePercent{kDefaultPanelScalePercent};
    int panelTransparencyPercent{kDefaultPanelTransparencyPercent};
    int panelCornerRadius{kDefaultPanelCornerRadius};
    int pointerSizePercent{kDefaultPointerSizePercent};
    int pointerTransparencyPercent{kDefaultPointerTransparencyPercent};
    int autoCommitDelayMs{kDefaultAutoCommitDelayMs};
    ThemeMode themeMode{kDefaultThemeMode};
    bool antiMistouchEnabled{false};
    bool showTrayHints{true};
};

class SettingsStore {
public:
    static AppSettings Load();
    static bool Save(const AppSettings& settings);
    static bool IsAutoStartEnabled();
    static bool SetAutoStart(bool enabled);
};
