#include "settings_dialog.h"

#include <commctrl.h>

#include "resource.h"

namespace {
constexpr UINT kModifierMask = MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_WIN;

struct DialogState {
    AppSettings settings;
    HWND dialog{};
    HWND edit{};
    WNDPROC oldEditProc{};
    const SettingsDialog::Callbacks* callbacks{};
    bool initializing{};
};

UINT CurrentModifiers() {
    auto isDown = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    UINT modifiers = 0;
    if (isDown(VK_CONTROL)) modifiers |= MOD_CONTROL;
    if (isDown(VK_SHIFT)) modifiers |= MOD_SHIFT;
    if (isDown(VK_MENU)) modifiers |= MOD_ALT;
    if (isDown(VK_LWIN) || isDown(VK_RWIN)) modifiers |= MOD_WIN;
    return modifiers;
}

bool IsModifierKey(UINT vk) {
    switch (vk) {
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN:
    case VK_CAPITAL:
    case VK_NUMLOCK:
    case VK_SCROLL:
        return true;
    default:
        return false;
    }
}

bool IsFunctionKey(UINT vk) {
    return vk >= VK_F1 && vk <= VK_F24;
}

bool IsUsableKey(UINT vk) {
    if ((vk >= L'A' && vk <= L'Z') || (vk >= L'0' && vk <= L'9')) return true;
    if (IsFunctionKey(vk)) return true;
    if (vk >= VK_OEM_1 && vk <= VK_OEM_102) return true;
    switch (vk) {
    case VK_SPACE:
    case VK_BACK:
    case VK_TAB:
    case VK_RETURN:
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
    case VK_INSERT:
    case VK_DELETE:
        return true;
    default:
        return false;
    }
}

bool IsValidHotkey(UINT modifiers, UINT vk) {
    modifiers &= kModifierMask;
    if (!IsUsableKey(vk)) return false;
    if (modifiers == 0 && !IsFunctionKey(vk)) return false;
    if (modifiers == MOD_ALT && vk == VK_F4) return false;
    return true;
}

void UpdateHotkeyText(DialogState& state) {
    std::wstring text = HotkeyText(state.settings.hotkeyModifiers | MOD_NOREPEAT,
                                   state.settings.hotkeyVirtualKey);
    SetWindowTextW(state.edit, text.c_str());
    SendMessageW(state.edit, EM_SETSEL, 0, -1);
}

std::wstring FormatDelayText(int milliseconds) {
    const int tenths = (std::clamp(milliseconds, 0, 99999) + 50) / 100;
    return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10) + L" 秒";
}

void UpdateAppearanceLabels(const DialogState& state) {
    SetWindowTextW(GetDlgItem(state.dialog, IDC_PANEL_SIZE_VALUE),
                   (std::to_wstring(state.settings.panelScalePercent) + L"%").c_str());
    SetWindowTextW(GetDlgItem(state.dialog, IDC_PANEL_TRANSPARENCY_VALUE),
                   (std::to_wstring(state.settings.panelTransparencyPercent) + L"%").c_str());
    SetWindowTextW(GetDlgItem(state.dialog, IDC_PANEL_CORNER_VALUE),
                   (std::to_wstring(state.settings.panelCornerRadius) + L" px").c_str());
    const std::wstring delay = FormatDelayText(state.settings.autoCommitDelayMs);
    SetWindowTextW(GetDlgItem(state.dialog, IDC_AUTO_COMMIT_VALUE), delay.c_str());
}

void NotifyAppearanceChanged(const DialogState& state) {
    if (!state.callbacks || !state.callbacks->appearanceChanged) return;
    state.callbacks->appearanceChanged(state.settings.panelScalePercent,
                                       state.settings.panelTransparencyPercent,
                                       state.settings.panelCornerRadius);
}

void SetTrackbar(HWND dialog, int id, int minimum, int maximum, int tickFrequency,
                 int pageSize, int lineSize, int position) {
    HWND trackbar = GetDlgItem(dialog, id);
    if (!trackbar) return;
    SendMessageW(trackbar, TBM_SETRANGE, TRUE, MAKELPARAM(minimum, maximum));
    SendMessageW(trackbar, TBM_SETTICFREQ, tickFrequency, 0);
    SendMessageW(trackbar, TBM_SETPAGESIZE, 0, pageSize);
    SendMessageW(trackbar, TBM_SETLINESIZE, 0, lineSize);
    SendMessageW(trackbar, TBM_SETPOS, TRUE, position);
}

void SyncAppearanceFromControls(DialogState& state) {
    state.settings.panelScalePercent = std::clamp(
        static_cast<int>(SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_SIZE), TBM_GETPOS, 0, 0)),
        kMinPanelScalePercent, kMaxPanelScalePercent);
    state.settings.panelTransparencyPercent = std::clamp(
        static_cast<int>(SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_TRANSPARENCY), TBM_GETPOS, 0, 0)),
        kMinPanelTransparencyPercent, kMaxPanelTransparencyPercent);
    state.settings.panelCornerRadius = std::clamp(
        static_cast<int>(SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_CORNER), TBM_GETPOS, 0, 0)),
        kMinPanelCornerRadius, kMaxPanelCornerRadius);
    const int autoCommitPosition =
        static_cast<int>(SendMessageW(GetDlgItem(state.dialog, IDC_AUTO_COMMIT_DELAY), TBM_GETPOS, 0, 0));
    state.settings.autoCommitDelayMs = std::clamp(((autoCommitPosition + 50) / 100) * 100,
                                                  kMinAutoCommitDelayMs, kMaxAutoCommitDelayMs);
    state.settings.antiMistouchEnabled =
        IsDlgButtonChecked(state.dialog, IDC_ANTI_MISTOUCH) == BST_CHECKED;
    UpdateAppearanceLabels(state);
}

void ResetDefaults(DialogState& state) {
    state.settings.hotkeyModifiers = kDefaultHotkeyModifiers;
    state.settings.hotkeyVirtualKey = kDefaultHotkeyVirtualKey;
    state.settings.panelScalePercent = kDefaultPanelScalePercent;
    state.settings.panelTransparencyPercent = kDefaultPanelTransparencyPercent;
    state.settings.panelCornerRadius = kDefaultPanelCornerRadius;
    state.settings.autoCommitDelayMs = kDefaultAutoCommitDelayMs;
    state.settings.antiMistouchEnabled = false;
    UpdateHotkeyText(state);
    SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_SIZE), TBM_SETPOS, TRUE,
                 kDefaultPanelScalePercent);
    SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_TRANSPARENCY), TBM_SETPOS, TRUE,
                 kDefaultPanelTransparencyPercent);
    SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_CORNER), TBM_SETPOS, TRUE,
                 kDefaultPanelCornerRadius);
    SendMessageW(GetDlgItem(state.dialog, IDC_AUTO_COMMIT_DELAY), TBM_SETPOS, TRUE,
                 kDefaultAutoCommitDelayMs);
    CheckDlgButton(state.dialog, IDC_ANTI_MISTOUCH,
                   state.settings.antiMistouchEnabled ? BST_CHECKED : BST_UNCHECKED);
    UpdateAppearanceLabels(state);
    NotifyAppearanceChanged(state);
}

bool CommitAndClose(HWND hwnd, DialogState* state) {
    if (!state) return false;
    SyncAppearanceFromControls(*state);
    if (!IsValidHotkey(state->settings.hotkeyModifiers, state->settings.hotkeyVirtualKey)) {
        MessageBoxW(hwnd,
                    L"请先点击快捷键框，然后按下一个有效的组合键。",
                    L"TouchWrite Lite", MB_OK | MB_ICONINFORMATION);
        if (state->edit) SetFocus(state->edit);
        return false;
    }
    EndDialog(hwnd, IDOK);
    return true;
}

LRESULT CALLBACK HotkeyEditProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!state || !state->oldEditProc) return DefWindowProcW(hwnd, message, wParam, lParam);

    if (message == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
    if (message == WM_KEYDOWN || message == WM_SYSKEYDOWN) {
        UINT vk = static_cast<UINT>(wParam);
        if (vk == VK_TAB) {
            bool previous = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            SendMessageW(GetParent(hwnd), WM_NEXTDLGCTL, previous ? 1 : 0, 0);
            return 0;
        }
        if (vk == VK_ESCAPE) {
            SendMessageW(GetParent(hwnd), WM_COMMAND, IDCANCEL, 0);
            return 0;
        }

        UINT modifiers = CurrentModifiers();
        if (vk == VK_RETURN && modifiers == 0) {
            SendMessageW(GetParent(hwnd), WM_COMMAND, IDOK, 0);
            return 0;
        }
        if (IsModifierKey(vk)) return 0;
        if (!IsValidHotkey(modifiers, vk)) return 0;

        state->settings.hotkeyModifiers = (modifiers & kModifierMask) | MOD_NOREPEAT;
        state->settings.hotkeyVirtualKey = vk;
        UpdateHotkeyText(*state);
        return 0;
    }

    if (message == WM_CHAR || message == WM_SYSCHAR) return 0;
    return CallWindowProcW(state->oldEditProc, hwnd, message, wParam, lParam);
}

INT_PTR CALLBACK SettingsDialogProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (message) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<DialogState*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        state->dialog = hwnd;
        state->initializing = true;
        SetTrackbar(hwnd, IDC_PANEL_SIZE, kMinPanelScalePercent, kMaxPanelScalePercent, 10, 10, 1,
                    state->settings.panelScalePercent);
        SetTrackbar(hwnd, IDC_PANEL_TRANSPARENCY, kMinPanelTransparencyPercent,
                    kMaxPanelTransparencyPercent, 10, 10, 1, state->settings.panelTransparencyPercent);
        SetTrackbar(hwnd, IDC_PANEL_CORNER, kMinPanelCornerRadius, kMaxPanelCornerRadius,
                    8, 8, 1, state->settings.panelCornerRadius);
        SetTrackbar(hwnd, IDC_AUTO_COMMIT_DELAY, kMinAutoCommitDelayMs, kMaxAutoCommitDelayMs,
                    500, 500, 100, state->settings.autoCommitDelayMs);
        CheckDlgButton(hwnd, IDC_ANTI_MISTOUCH,
                       state->settings.antiMistouchEnabled ? BST_CHECKED : BST_UNCHECKED);
        UpdateAppearanceLabels(*state);
        state->edit = GetDlgItem(hwnd, IDC_HOTKEY_EDIT);
        state->oldEditProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(state->edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HotkeyEditProc)));
        SetWindowLongPtrW(state->edit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        SendMessageW(state->edit, EM_SETLIMITTEXT, 64, 0);
        UpdateHotkeyText(*state);
        SetFocus(state->edit);
        state->initializing = false;
        if (state->callbacks && state->callbacks->created) state->callbacks->created(hwnd);
        return TRUE;
    }
    case WM_HSCROLL:
        if (state) {
            if (state->initializing) return TRUE;
            int id = GetDlgCtrlID(reinterpret_cast<HWND>(lParam));
            if (id == IDC_PANEL_SIZE || id == IDC_PANEL_TRANSPARENCY || id == IDC_PANEL_CORNER) {
                SyncAppearanceFromControls(*state);
                NotifyAppearanceChanged(*state);
                return TRUE;
            }
            if (id == IDC_AUTO_COMMIT_DELAY) {
                SyncAppearanceFromControls(*state);
                return TRUE;
            }
        }
        return FALSE;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_RESET_HOTKEY:
            if (state) ResetDefaults(*state);
            return TRUE;
        case IDOK:
        case IDCANCEL:
            CommitAndClose(hwnd, state);
            return TRUE;
        default:
            return FALSE;
        }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wParam);
        HWND control = reinterpret_cast<HWND>(lParam);
        int id = control ? GetDlgCtrlID(control) : 0;
        bool primary = id == IDC_HOTKEY_LABEL || id == IDC_PANEL_SIZE_LABEL ||
                       id == IDC_PANEL_SIZE_VALUE || id == IDC_PANEL_TRANSPARENCY_LABEL ||
                       id == IDC_PANEL_TRANSPARENCY_VALUE || id == IDC_PANEL_CORNER_LABEL ||
                       id == IDC_PANEL_CORNER_VALUE || id == IDC_AUTO_COMMIT_LABEL ||
                       id == IDC_AUTO_COMMIT_VALUE;
        SetTextColor(dc, GetSysColor(primary ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT));
        SetBkMode(dc, TRANSPARENT);
        return reinterpret_cast<INT_PTR>(GetSysColorBrush(COLOR_3DFACE));
    }
    case WM_CLOSE:
        CommitAndClose(hwnd, state);
        return TRUE;
    case WM_DESTROY:
        if (state && state->callbacks && state->callbacks->closed) state->callbacks->closed();
        if (state && state->edit && state->oldEditProc) {
            SetWindowLongPtrW(state->edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(state->oldEditProc));
            SetWindowLongPtrW(state->edit, GWLP_USERDATA, 0);
            state->oldEditProc = nullptr;
        }
        return TRUE;
    default:
        return FALSE;
    }
}
}

bool SettingsDialog::Show(HWND owner, AppSettings& settings, const Callbacks* callbacks) {
    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_BAR_CLASSES;
    InitCommonControlsEx(&controls);

    DialogState state;
    state.settings = settings;
    state.callbacks = callbacks;
    INT_PTR result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_SETTINGS), owner,
                                     SettingsDialogProc, reinterpret_cast<LPARAM>(&state));
    if (result != IDOK) return false;
    settings = state.settings;
    return true;
}
