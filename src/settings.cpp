#include "settings.h"

namespace {
DWORD ReadDword(HKEY key, const wchar_t* name, DWORD fallback) {
    DWORD value{};
    DWORD size = sizeof(value);
    DWORD type{};
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_DWORD, &type, &value, &size) == ERROR_SUCCESS && type == REG_DWORD) {
        return value;
    }
    return fallback;
}
}

AppSettings SettingsStore::Load() {
    AppSettings settings;
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        settings.hotkeyModifiers = ReadDword(key, L"HotkeyModifiers", settings.hotkeyModifiers);
        settings.hotkeyVirtualKey = ReadDword(key, L"HotkeyVirtualKey", settings.hotkeyVirtualKey);
        settings.panelScalePercent = static_cast<int>(ReadDword(key, L"PanelScalePercent", settings.panelScalePercent));
        settings.panelTransparencyPercent = static_cast<int>(ReadDword(key, L"PanelTransparencyPercent", settings.panelTransparencyPercent));
        settings.panelCornerRadius = static_cast<int>(ReadDword(key, L"PanelCornerRadius", settings.panelCornerRadius));
        settings.pointerSizePercent = static_cast<int>(ReadDword(key, L"PointerSizePercent", settings.pointerSizePercent));
        settings.pointerTransparencyPercent = static_cast<int>(ReadDword(key, L"PointerTransparencyPercent", settings.pointerTransparencyPercent));
        settings.autoCommitDelayMs = static_cast<int>(ReadDword(key, L"AutoCommitDelayMs", settings.autoCommitDelayMs));
        settings.themeMode = NormalizeThemeMode(static_cast<int>(ReadDword(key, L"ThemeMode", static_cast<DWORD>(settings.themeMode))));
        settings.antiMistouchEnabled = ReadDword(key, L"AntiMistouchEnabled", 0) != 0;
        settings.showTrayHints = ReadDword(key, L"ShowTrayHints", 1) != 0;
        RegCloseKey(key);
    }
    settings.hotkeyModifiers &= (MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_WIN);
    settings.hotkeyModifiers |= MOD_NOREPEAT;
    if (settings.hotkeyVirtualKey == 0 || settings.hotkeyVirtualKey > 0xFF) settings.hotkeyVirtualKey = VK_SPACE;
    settings.panelScalePercent = std::clamp(settings.panelScalePercent, kMinPanelScalePercent, kMaxPanelScalePercent);
    settings.panelTransparencyPercent = std::clamp(settings.panelTransparencyPercent,
                                                  kMinPanelTransparencyPercent, kMaxPanelTransparencyPercent);
    settings.panelCornerRadius = std::clamp(settings.panelCornerRadius,
                                            kMinPanelCornerRadius, kMaxPanelCornerRadius);
    settings.pointerSizePercent = std::clamp(settings.pointerSizePercent,
                                             kMinPointerSizePercent, kMaxPointerSizePercent);
    settings.pointerTransparencyPercent = std::clamp(settings.pointerTransparencyPercent,
                                                      kMinPointerTransparencyPercent,
                                                      kMaxPointerTransparencyPercent);
    settings.autoCommitDelayMs = std::clamp(settings.autoCommitDelayMs,
                                            kMinAutoCommitDelayMs, kMaxAutoCommitDelayMs);
    return settings;
}

bool SettingsStore::Save(const AppSettings& settings) {
    HKEY key{};
    DWORD disposition{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kSettingsKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, &disposition) != ERROR_SUCCESS) {
        return false;
    }
    AppSettings normalized = settings;
    normalized.panelScalePercent = std::clamp(normalized.panelScalePercent,
                                              kMinPanelScalePercent, kMaxPanelScalePercent);
    normalized.panelTransparencyPercent = std::clamp(normalized.panelTransparencyPercent,
                                                     kMinPanelTransparencyPercent, kMaxPanelTransparencyPercent);
    normalized.panelCornerRadius = std::clamp(normalized.panelCornerRadius,
                                              kMinPanelCornerRadius, kMaxPanelCornerRadius);
    normalized.pointerSizePercent = std::clamp(normalized.pointerSizePercent,
                                               kMinPointerSizePercent, kMaxPointerSizePercent);
    normalized.pointerTransparencyPercent = std::clamp(normalized.pointerTransparencyPercent,
                                                        kMinPointerTransparencyPercent,
                                                        kMaxPointerTransparencyPercent);
    normalized.autoCommitDelayMs = std::clamp(normalized.autoCommitDelayMs,
                                              kMinAutoCommitDelayMs, kMaxAutoCommitDelayMs);
    normalized.themeMode = NormalizeThemeMode(static_cast<int>(normalized.themeMode));
    DWORD modifiers = normalized.hotkeyModifiers;
    DWORD vk = normalized.hotkeyVirtualKey;
    DWORD scale = static_cast<DWORD>(normalized.panelScalePercent);
    DWORD transparency = static_cast<DWORD>(normalized.panelTransparencyPercent);
    DWORD cornerRadius = static_cast<DWORD>(normalized.panelCornerRadius);
    DWORD pointerSize = static_cast<DWORD>(normalized.pointerSizePercent);
    DWORD pointerTransparency = static_cast<DWORD>(normalized.pointerTransparencyPercent);
    DWORD autoCommitDelay = static_cast<DWORD>(normalized.autoCommitDelayMs);
    DWORD themeMode = static_cast<DWORD>(normalized.themeMode);
    DWORD antiMistouch = normalized.antiMistouchEnabled ? 1 : 0;
    DWORD hints = normalized.showTrayHints ? 1 : 0;

    bool ok = true;
    ok = RegSetValueExW(key, L"HotkeyModifiers", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&modifiers), sizeof(modifiers)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"HotkeyVirtualKey", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&vk), sizeof(vk)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"PanelScalePercent", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&scale), sizeof(scale)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"PanelTransparencyPercent", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&transparency), sizeof(transparency)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"PanelCornerRadius", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&cornerRadius), sizeof(cornerRadius)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"PointerSizePercent", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&pointerSize), sizeof(pointerSize)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"PointerTransparencyPercent", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&pointerTransparency), sizeof(pointerTransparency)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"AutoCommitDelayMs", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&autoCommitDelay), sizeof(autoCommitDelay)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"ThemeMode", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&themeMode), sizeof(themeMode)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"AntiMistouchEnabled", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&antiMistouch), sizeof(antiMistouch)) == ERROR_SUCCESS && ok;
    ok = RegSetValueExW(key, L"ShowTrayHints", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&hints), sizeof(hints)) == ERROR_SUCCESS && ok;

    const LONG triggerRemoved = RegDeleteValueW(key, L"TriggerMode");
    const LONG blurRemoved = RegDeleteValueW(key, L"PanelBlurStrength");
    if (triggerRemoved != ERROR_SUCCESS && triggerRemoved != ERROR_FILE_NOT_FOUND) ok = false;
    if (blurRemoved != ERROR_SUCCESS && blurRemoved != ERROR_FILE_NOT_FOUND) ok = false;

    RegCloseKey(key);
    return ok;
}

bool SettingsStore::IsAutoStartEnabled() {
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return false;
    wchar_t value[1024]{};
    DWORD size = sizeof(value);
    DWORD type{};
    bool enabled = RegQueryValueExW(key, kRunValue, nullptr, &type, reinterpret_cast<LPBYTE>(value), &size) == ERROR_SUCCESS && type == REG_SZ;
    RegCloseKey(key);
    return enabled;
}

bool SettingsStore::SetAutoStart(bool enabled) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return false;
    bool ok = true;
    if (enabled) {
        std::wstring command = L"\"" + GetModulePath() + L"\" --background";
        ok = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()), static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    } else {
        LONG result = RegDeleteValueW(key, kRunValue);
        ok = result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
    }
    RegCloseKey(key);
    return ok;
}
