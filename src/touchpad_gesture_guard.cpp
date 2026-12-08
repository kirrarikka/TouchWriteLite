#include "touchpad_gesture_guard.h"

namespace {
constexpr wchar_t kPrecisionTouchpadKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad";
constexpr wchar_t kStatusKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad\\Status";
constexpr wchar_t kBackupKey[] = L"Software\\TouchWriteLite\\GestureBackup";
constexpr wchar_t kActiveValue[] = L"Active";
constexpr wchar_t kStatusEnabledValue[] = L"Enabled";
constexpr wchar_t kStatusBackupPresent[] = L"StatusEnabledPresent";
constexpr wchar_t kStatusBackupValue[] = L"StatusEnabledValue";
constexpr DWORD kRefreshPauseMs = 70;
}

TouchpadGestureGuard::~TouchpadGestureGuard() {
    if (active_) {
        Release();
    } else {
        RestoreFromBackup(nullptr);
    }
}

bool TouchpadGestureGuard::ReadDword(HKEY key, const wchar_t* name, bool* present, DWORD* value,
                                     std::wstring* error) {
    DWORD type = 0;
    DWORD size = sizeof(DWORD);
    DWORD data = 0;
    LONG result = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&data), &size);
    if (result == ERROR_FILE_NOT_FOUND) {
        *present = false;
        *value = 0;
        return true;
    }
    if (result != ERROR_SUCCESS) {
        if (error) *error = L"无法读取触控板设置 \"" + std::wstring(name) + L"\"：" + FormatError(result);
        return false;
    }
    if (type != REG_DWORD || size != sizeof(DWORD)) {
        if (error) *error = L"触控板设置 \"" + std::wstring(name) + L"\" 不是预期的 DWORD 类型。";
        return false;
    }
    *present = true;
    *value = data;
    return true;
}

bool TouchpadGestureGuard::WriteDword(HKEY key, const wchar_t* name, DWORD value, std::wstring* error) {
    LONG result = RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    if (result != ERROR_SUCCESS) {
        if (error) *error = L"无法写入触控板设置 \"" + std::wstring(name) + L"\"：" + FormatError(result);
        return false;
    }
    return true;
}

bool TouchpadGestureGuard::DeleteValue(HKEY key, const wchar_t* name, std::wstring* error) {
    LONG result = RegDeleteValueW(key, name);
    if (result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND) return true;
    if (error) *error = L"无法恢复触控板设置 \"" + std::wstring(name) + L"\"：" + FormatError(result);
    return false;
}

bool TouchpadGestureGuard::WriteActive(HKEY backupKey, DWORD value, std::wstring* error) {
    return WriteDword(backupKey, kActiveValue, value, error);
}

bool TouchpadGestureGuard::ReadStatus(bool* present, DWORD* value, std::wstring* error) {
    HKEY statusKey{};
    LONG openResult = RegOpenKeyExW(HKEY_CURRENT_USER, kStatusKey, 0, KEY_QUERY_VALUE, &statusKey);
    if (openResult == ERROR_FILE_NOT_FOUND) {
        *present = false;
        *value = 1;
        return true;
    }
    if (openResult != ERROR_SUCCESS) {
        if (error) *error = L"无法读取触控板开关：" + FormatError(openResult);
        return false;
    }
    bool localPresent = false;
    DWORD localValue = 1;
    bool ok = ReadDword(statusKey, kStatusEnabledValue, &localPresent, &localValue, error);
    RegCloseKey(statusKey);
    if (ok) {
        *present = localPresent;
        *value = localPresent ? localValue : 1;
    }
    return ok;
}

bool TouchpadGestureGuard::WriteStatus(DWORD value, std::wstring* error) {
    HKEY statusKey{};
    LONG openResult = RegOpenKeyExW(HKEY_CURRENT_USER, kStatusKey, 0,
                                    KEY_QUERY_VALUE | KEY_SET_VALUE, &statusKey);
    if (openResult != ERROR_SUCCESS) {
        if (error) *error = L"无法打开触控板开关：" + FormatError(openResult);
        return false;
    }
    bool ok = WriteDword(statusKey, kStatusEnabledValue, value, error);
    RegCloseKey(statusKey);
    return ok;
}

void TouchpadGestureGuard::NotifyTouchpadSettingsChanged() {
    DWORD_PTR result = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        reinterpret_cast<LPARAM>(L"PrecisionTouchPad"),
                        SMTO_ABORTIFHUNG, 100, &result);
}

bool TouchpadGestureGuard::RefreshTouchpadSettings(DWORD statusValue, bool statusKnown,
                                                   std::wstring* error) {
    // Some Windows builds do not re-read the individual gesture values until the
    // touchpad is toggled. Toggle it briefly and always leave it enabled if it was
    // enabled before we started. Raw HID reports become available again immediately.
    if (statusKnown) {
        if (statusValue == 0) {
            if (!WriteStatus(0, error)) return false;
            NotifyTouchpadSettingsChanged();
            return true;
        }
        if (!WriteStatus(0, error)) return false;
        Sleep(kRefreshPauseMs);
        if (!WriteStatus(1, error)) {
            NotifyTouchpadSettingsChanged();
            return false;
        }
        Sleep(20);
        NotifyTouchpadSettingsChanged();
        return true;
    }
    NotifyTouchpadSettingsChanged();
    return true;
}

bool TouchpadGestureGuard::SaveBackup(HKEY backupKey, bool statusPresent, DWORD statusValue,
                                      std::wstring* error) {
    for (const auto& entry : backup_) {
        const std::wstring presentName = std::wstring(entry.name) + L"Present";
        const std::wstring valueName = std::wstring(entry.name) + L"Value";
        if (!WriteDword(backupKey, presentName.c_str(), entry.present ? 1u : 0u, error) ||
            !WriteDword(backupKey, valueName.c_str(), entry.value, error)) {
            return false;
        }
    }
    if (statusPresent) {
        return WriteDword(backupKey, kStatusBackupPresent, 1u, error) &&
               WriteDword(backupKey, kStatusBackupValue, statusValue, error);
    }
    return DeleteValue(backupKey, kStatusBackupPresent, error) &&
           DeleteValue(backupKey, kStatusBackupValue, error);
}

bool TouchpadGestureGuard::RestoreFromBackup(std::wstring* error) {
    HKEY backupKey{};
    LONG openResult = RegOpenKeyExW(HKEY_CURRENT_USER, kBackupKey, 0,
                                    KEY_QUERY_VALUE | KEY_SET_VALUE, &backupKey);
    if (openResult == ERROR_FILE_NOT_FOUND) {
        active_ = false;
        return true;
    }
    if (openResult != ERROR_SUCCESS) {
        if (error) *error = L"无法打开手势备份：" + FormatError(openResult);
        return false;
    }

    bool backupPresent = false;
    DWORD active = 0;
    std::wstring localError;
    bool ok = ReadDword(backupKey, kActiveValue, &backupPresent, &active, &localError);
    if (ok && (!backupPresent || active == 0)) {
        RegCloseKey(backupKey);
        active_ = false;
        return true;
    }

    std::array<BackupValue, kValueCount> saved{};
    std::array<bool, kValueCount> savedKnown{};
    bool savedStatusPresent = false;
    bool savedStatusKnown = false;
    DWORD savedStatusValue = 1;
    if (ok) {
        for (size_t i = 0; i < backup_.size(); ++i) {
            saved[i].name = backup_[i].name;
            const std::wstring presentName = std::wstring(saved[i].name) + L"Present";
            const std::wstring valueName = std::wstring(saved[i].name) + L"Value";
            bool presentFieldExists = false;
            bool valueFieldExists = false;
            DWORD presentFlag = 0;
            if (!ReadDword(backupKey, presentName.c_str(), &presentFieldExists, &presentFlag, &localError) ||
                !ReadDword(backupKey, valueName.c_str(), &valueFieldExists, &saved[i].value, &localError)) {
                ok = false;
                break;
            }
            // Backups created by older versions contain only the original four three/four-finger
            // values. Missing pairs mean that entry was never changed by that version.
            if (!presentFieldExists && !valueFieldExists) continue;
            if (!presentFieldExists || !valueFieldExists) {
                localError = L"手势备份数据不完整，已停止恢复以避免覆盖用户设置。";
                ok = false;
                break;
            }
            savedKnown[i] = true;
            saved[i].present = presentFlag != 0;
        }

        if (ok) {
            bool statusPresentExists = false;
            bool statusValueExists = false;
            DWORD statusPresentFlag = 0;
            if (!ReadDword(backupKey, kStatusBackupPresent, &statusPresentExists, &statusPresentFlag, &localError) ||
                !ReadDword(backupKey, kStatusBackupValue, &statusValueExists, &savedStatusValue, &localError)) {
                ok = false;
            } else if (statusPresentExists && statusValueExists) {
                savedStatusKnown = true;
                savedStatusPresent = statusPresentFlag != 0;
            } else if (statusPresentExists || statusValueExists) {
                localError = L"触控板开关备份不完整，已停止恢复。";
                ok = false;
            }
        }
    }

    HKEY touchpadKey{};
    if (ok) {
        LONG result = RegOpenKeyExW(HKEY_CURRENT_USER, kPrecisionTouchpadKey, 0,
                                    KEY_QUERY_VALUE | KEY_SET_VALUE, &touchpadKey);
        if (result != ERROR_SUCCESS) {
            localError = L"无法打开触控板设置：" + FormatError(result);
            ok = false;
        }
    }

    bool changed = false;
    if (ok) {
        for (size_t i = 0; i < saved.size(); ++i) {
            if (!savedKnown[i]) continue;
            const auto& entry = saved[i];
            bool currentPresent = false;
            DWORD current = 0;
            if (!ReadDword(touchpadKey, entry.name, &currentPresent, &current, &localError)) {
                ok = false;
                break;
            }
            const bool looksLikeOurDisable = !currentPresent || current == 0;
            if (!looksLikeOurDisable) continue;
            if (entry.present) {
                if (!WriteDword(touchpadKey, entry.name, entry.value, &localError)) {
                    ok = false;
                    break;
                }
            } else if (!DeleteValue(touchpadKey, entry.name, &localError)) {
                ok = false;
                break;
            }
            changed = true;
        }
    }

    bool statusChanged = false;
    if (ok && savedStatusKnown) {
        bool currentPresent = false;
        DWORD current = 1;
        if (!ReadStatus(&currentPresent, &current, &localError)) {
            ok = false;
        } else {
            const DWORD target = savedStatusPresent ? savedStatusValue : 1;
            if (!currentPresent || current != target) {
                if (!WriteStatus(target, &localError)) {
                    ok = false;
                } else {
                    statusChanged = true;
                }
            }
        }
    }

    if (ok) {
        if (savedStatusKnown) {
            const DWORD target = savedStatusPresent ? savedStatusValue : 1;
            if (!RefreshTouchpadSettings(target, true, &localError)) {
                ok = false;
            }
        } else if (changed || statusChanged) {
            NotifyTouchpadSettingsChanged();
        }
    }

    if (touchpadKey) RegCloseKey(touchpadKey);
    if (ok) ok = WriteActive(backupKey, 0, &localError);
    RegCloseKey(backupKey);
    if (ok) {
        active_ = false;
        if (error) error->clear();
        return true;
    }
    if (error) *error = localError;
    return false;
}

bool TouchpadGestureGuard::RecoverPending(std::wstring* error) {
    if (active_) return true;
    return RestoreFromBackup(error);
}

bool TouchpadGestureGuard::Acquire(std::wstring* error) {
    if (active_) return true;

    std::wstring localError;
    if (!RestoreFromBackup(&localError)) {
        if (error) *error = localError;
        return false;
    }

    HKEY touchpadKey{};
    LONG openResult = RegOpenKeyExW(HKEY_CURRENT_USER, kPrecisionTouchpadKey, 0,
                                    KEY_QUERY_VALUE | KEY_SET_VALUE, &touchpadKey);
    if (openResult != ERROR_SUCCESS) {
        if (error) *error = L"无法打开精确式触控板设置：" + FormatError(openResult);
        return false;
    }

    bool ok = true;
    for (auto& entry : backup_) {
        if (!ReadDword(touchpadKey, entry.name, &entry.present, &entry.value, &localError)) {
            ok = false;
            break;
        }
    }

    bool statusPresent = false;
    DWORD statusValue = 1;
    if (ok) ok = ReadStatus(&statusPresent, &statusValue, &localError);

    HKEY backupKey{};
    if (ok) {
        DWORD disposition = 0;
        LONG result = RegCreateKeyExW(HKEY_CURRENT_USER, kBackupKey, 0, nullptr, 0,
                                      KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &backupKey, &disposition);
        if (result != ERROR_SUCCESS) {
            localError = L"无法创建手势备份：" + FormatError(result);
            ok = false;
        }
    }
    if (ok) ok = SaveBackup(backupKey, statusPresent, statusValue, &localError);
    if (ok) ok = WriteActive(backupKey, 1, &localError);

    if (ok) {
        for (const auto& entry : backup_) {
            if (!WriteDword(touchpadKey, entry.name, 0, &localError)) {
                ok = false;
                break;
            }
        }
    }

    if (backupKey) RegCloseKey(backupKey);
    RegCloseKey(touchpadKey);

    if (ok) ok = RefreshTouchpadSettings(statusValue, statusPresent, &localError);

    if (!ok) {
        RestoreFromBackup(nullptr);
        if (error) *error = localError.empty() ? L"无法暂时禁用手势。" : localError;
        return false;
    }

    active_ = true;
    return true;
}

void TouchpadGestureGuard::Release() {
    std::wstring error;
    if (!RestoreFromBackup(&error) && active_) {
        // Keep the backup active so the next launch can retry recovery.
        return;
    }
    active_ = false;
}


