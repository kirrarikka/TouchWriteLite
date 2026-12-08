#pragma once

#include "common.h"
#include "settings.h"

class SettingsDialog {
public:
    struct Callbacks {
        std::function<void(HWND)> created;
        std::function<void(int, int, int, int, int)> appearanceChanged;
        std::function<void(ThemeMode)> themeChanged;
        std::function<void()> closed;
    };

    static bool Show(HWND owner, AppSettings& settings, const Callbacks* callbacks = nullptr);
};
