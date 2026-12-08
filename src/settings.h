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
inline constexpr int kMinAutoCommitDelayMs = 500;
inline constexpr int kMaxAutoCommitDelayMs = 5000;
inline constexpr int kDefaultAutoCommitDelayMs = 1200;

struct AppSettings {
    UINT hotkeyModifiers{kDefaultHotkeyModifiers};
    UINT hotkeyVirtualKey{kDefaultHotkeyVirtualKey};
    int panelScalePercent{kDefaultPanelScalePercent};
    int panelTransparencyPercent{kDefaultPanelTransparencyPercent};
    int panelCornerRadius{kDefaultPanelCornerRadius};
    int autoCommitDelayMs{kDefaultAutoCommitDelayMs};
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
