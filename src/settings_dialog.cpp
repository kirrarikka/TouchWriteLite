#include "settings_dialog.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <uxtheme.h>

#include "resource.h"

namespace {
constexpr UINT kModifierMask = MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_WIN;
constexpr UINT_PTR kPreviewPlacementTimer = 1;
constexpr wchar_t kCheckboxClass[] = L"TouchWriteLite.SettingsCheckbox";

struct DialogState;
struct TrackbarState {
    HWND hwnd{};
    int id{};
    WNDPROC oldProc{};
    DialogState* dialog{};
    int minimum{};
    int maximum{100};
    int value{};
    int lineSize{1};
    int pageSize{10};
    bool dragging{};
};

struct DialogTheme {
    COLORREF background{};
    COLORREF surface{};
    COLORREF surfaceHover{};
    COLORREF border{};
    COLORREF text{};
    COLORREF secondary{};
    COLORREF accent{};
    COLORREF accentText{};
    COLORREF trackEmpty{};
};

struct DialogState {
    AppSettings settings;
    HWND dialog{};
    HWND edit{};
    WNDPROC oldEditProc{};
    bool initialSizeApplied{};
    bool createdCallbackSent{};
    const SettingsDialog::Callbacks* callbacks{};
    HFONT normalFont{};
    HFONT strongFont{};
    HFONT sectionFont{};
    HFONT smallFont{};
    bool initializing{};
    bool layoutReady{};
    bool darkTheme{};
    bool highContrast{};
    DialogTheme theme{};
    HBRUSH backgroundBrush{};
    HBRUSH surfaceBrush{};
    std::vector<std::unique_ptr<TrackbarState>> trackbars;
};

void ApplyDialogTheme(DialogState& state);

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

constexpr int kThemeControlIds[] = {
    IDC_THEME_SYSTEM,
    IDC_THEME_DARK,
    IDC_THEME_LIGHT,
};

int ThemeControlId(ThemeMode mode) {
    switch (mode) {
    case ThemeMode::dark: return IDC_THEME_DARK;
    case ThemeMode::light: return IDC_THEME_LIGHT;
    default: return IDC_THEME_SYSTEM;
    }
}

ThemeMode ThemeModeFromControl(int id) {
    if (id == IDC_THEME_DARK) return ThemeMode::dark;
    if (id == IDC_THEME_LIGHT) return ThemeMode::light;
    return ThemeMode::system;
}

ThemeMode SelectedThemeMode(const DialogState& state) {
    for (int id : kThemeControlIds) {
        if (IsDlgButtonChecked(state.dialog, id) == BST_CHECKED) return ThemeModeFromControl(id);
    }
    return ThemeMode::system;
}

void SyncThemeControls(const DialogState& state) {
    const int selectedId = ThemeControlId(state.settings.themeMode);
    for (int id : kThemeControlIds) {
        HWND control = GetDlgItem(state.dialog, id);
        if (!control) continue;
        SendMessageW(control, BM_SETCHECK, id == selectedId ? BST_CHECKED : BST_UNCHECKED, 0);
        InvalidateRect(control, nullptr, FALSE);
    }
}

void InitializeThemeControls(const DialogState& state) {
    SetWindowTextW(GetDlgItem(state.dialog, IDC_THEME_LABEL), L"\u4E3B\u9898");
    SetWindowTextW(GetDlgItem(state.dialog, IDC_THEME_SYSTEM), L"\u8DDF\u968F\u7CFB\u7EDF");
    SetWindowTextW(GetDlgItem(state.dialog, IDC_THEME_DARK), L"\u6DF1\u8272\u6A21\u5F0F");
    SetWindowTextW(GetDlgItem(state.dialog, IDC_THEME_LIGHT), L"\u6D45\u8272\u6A21\u5F0F");
    SyncThemeControls(state);
}

void UpdateAppearanceLabels(const DialogState& state) {
    SetWindowTextW(GetDlgItem(state.dialog, IDC_PANEL_SIZE_VALUE),
                   (std::to_wstring(state.settings.panelScalePercent) + L"%").c_str());
    SetWindowTextW(GetDlgItem(state.dialog, IDC_PANEL_TRANSPARENCY_VALUE),
                   (std::to_wstring(state.settings.panelTransparencyPercent) + L"%").c_str());
    SetWindowTextW(GetDlgItem(state.dialog, IDC_PANEL_CORNER_VALUE),
                   (std::to_wstring(state.settings.panelCornerRadius) + L" px").c_str());
    SetWindowTextW(GetDlgItem(state.dialog, IDC_POINTER_SIZE_VALUE),
                   (std::to_wstring(state.settings.pointerSizePercent) + L"%").c_str());
    SetWindowTextW(GetDlgItem(state.dialog, IDC_POINTER_TRANSPARENCY_VALUE),
                   (std::to_wstring(state.settings.pointerTransparencyPercent) + L"%").c_str());
    const std::wstring delay = FormatDelayText(state.settings.autoCommitDelayMs);
    SetWindowTextW(GetDlgItem(state.dialog, IDC_AUTO_COMMIT_VALUE), delay.c_str());
}

void NotifyAppearanceChanged(const DialogState& state) {
    if (!state.callbacks || !state.callbacks->appearanceChanged) return;
    state.callbacks->appearanceChanged(state.settings.panelScalePercent,
                                       state.settings.panelTransparencyPercent,
                                       state.settings.panelCornerRadius,
                                       state.settings.pointerSizePercent,
                                       state.settings.pointerTransparencyPercent);
}

void NotifyThemeChanged(const DialogState& state) {
    if (!state.callbacks || !state.callbacks->themeChanged) return;
    state.callbacks->themeChanged(state.settings.themeMode);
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
    state.settings.pointerSizePercent = std::clamp(
        static_cast<int>(SendMessageW(GetDlgItem(state.dialog, IDC_POINTER_SIZE), TBM_GETPOS, 0, 0)),
        kMinPointerSizePercent, kMaxPointerSizePercent);
    state.settings.pointerTransparencyPercent = std::clamp(
        static_cast<int>(SendMessageW(GetDlgItem(state.dialog, IDC_POINTER_TRANSPARENCY), TBM_GETPOS, 0, 0)),
        kMinPointerTransparencyPercent, kMaxPointerTransparencyPercent);
    const int autoCommitPosition =
        static_cast<int>(SendMessageW(GetDlgItem(state.dialog, IDC_AUTO_COMMIT_DELAY), TBM_GETPOS, 0, 0));
    state.settings.autoCommitDelayMs = std::clamp(((autoCommitPosition + 50) / 100) * 100,
                                                  kMinAutoCommitDelayMs, kMaxAutoCommitDelayMs);
    state.settings.themeMode = SelectedThemeMode(state);
    UpdateAppearanceLabels(state);
}

void ResetDefaults(DialogState& state) {
    state.settings.hotkeyModifiers = kDefaultHotkeyModifiers;
    state.settings.hotkeyVirtualKey = kDefaultHotkeyVirtualKey;
    state.settings.panelScalePercent = kDefaultPanelScalePercent;
    state.settings.panelTransparencyPercent = kDefaultPanelTransparencyPercent;
    state.settings.panelCornerRadius = kDefaultPanelCornerRadius;
    state.settings.pointerSizePercent = kDefaultPointerSizePercent;
    state.settings.pointerTransparencyPercent = kDefaultPointerTransparencyPercent;
    state.settings.autoCommitDelayMs = kDefaultAutoCommitDelayMs;
    state.settings.themeMode = kDefaultThemeMode;
    state.settings.antiMistouchEnabled = false;
    UpdateHotkeyText(state);
    SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_SIZE), TBM_SETPOS, TRUE,
                 kDefaultPanelScalePercent);
    SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_TRANSPARENCY), TBM_SETPOS, TRUE,
                 kDefaultPanelTransparencyPercent);
    SendMessageW(GetDlgItem(state.dialog, IDC_PANEL_CORNER), TBM_SETPOS, TRUE,
                 kDefaultPanelCornerRadius);
    SendMessageW(GetDlgItem(state.dialog, IDC_POINTER_SIZE), TBM_SETPOS, TRUE,
                 kDefaultPointerSizePercent);
    SendMessageW(GetDlgItem(state.dialog, IDC_POINTER_TRANSPARENCY), TBM_SETPOS, TRUE,
                 kDefaultPointerTransparencyPercent);
    SendMessageW(GetDlgItem(state.dialog, IDC_AUTO_COMMIT_DELAY), TBM_SETPOS, TRUE,
                 kDefaultAutoCommitDelayMs);
    SyncThemeControls(state);
    InvalidateRect(GetDlgItem(state.dialog, IDC_ANTI_MISTOUCH), nullptr, FALSE);
    UpdateAppearanceLabels(state);
    ApplyDialogTheme(state);
    NotifyAppearanceChanged(state);
    NotifyThemeChanged(state);
}

bool CommitAndClose(HWND hwnd, DialogState* state) {
    if (!state) return false;
    SyncAppearanceFromControls(*state);
    if (!IsValidHotkey(state->settings.hotkeyModifiers, state->settings.hotkeyVirtualKey)) {
        MessageBoxW(hwnd,
                    L"\u8BF7\u5148\u70B9\u51FB\u5FEB\u6377\u952E\u6846\uFF0C\u7136\u540E\u6309\u4E0B\u4E00\u4E2A\u6709\u6548\u7684\u7EC4\u5408\u952E\u3002",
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

HFONT CreateUiFont(HWND hwnd, int points, int weight) {
    UINT dpi = GetDpiForWindow(hwnd);
    if (!dpi) dpi = 96;
    return CreateFontW(-MulDiv(points, static_cast<int>(dpi), 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}

void SetControlFont(HWND dialog, int id, HFONT font) {
    HWND control = GetDlgItem(dialog, id);
    if (control && font) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

void ReleaseFonts(DialogState& state) {
    if (state.normalFont) DeleteObject(state.normalFont);
    if (state.strongFont) DeleteObject(state.strongFont);
    if (state.sectionFont) DeleteObject(state.sectionFont);
    if (state.smallFont) DeleteObject(state.smallFont);
    state.normalFont = state.strongFont = state.sectionFont = state.smallFont = nullptr;
}

BOOL CALLBACK ApplyBaseFontProc(HWND child, LPARAM param) {
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(param), TRUE);
    return TRUE;
}

void ApplyFonts(HWND hwnd, DialogState& state) {
    ReleaseFonts(state);
    state.normalFont = CreateUiFont(hwnd, 9, FW_NORMAL);
    state.strongFont = CreateUiFont(hwnd, 9, FW_SEMIBOLD);
    state.sectionFont = CreateUiFont(hwnd, 10, FW_SEMIBOLD);
    state.smallFont = CreateUiFont(hwnd, 8, FW_NORMAL);

    EnumChildWindows(hwnd, ApplyBaseFontProc, reinterpret_cast<LPARAM>(state.normalFont));

    const int strongControls[] = {
        IDC_THEME_LABEL,
        IDC_PANEL_SIZE_LABEL,
        IDC_PANEL_SIZE_VALUE,
        IDC_PANEL_TRANSPARENCY_LABEL,
        IDC_PANEL_TRANSPARENCY_VALUE,
        IDC_PANEL_CORNER_LABEL,
        IDC_PANEL_CORNER_VALUE,
        IDC_POINTER_SIZE_LABEL,
        IDC_POINTER_SIZE_VALUE,
        IDC_POINTER_TRANSPARENCY_LABEL,
        IDC_POINTER_TRANSPARENCY_VALUE,
        IDC_AUTO_COMMIT_LABEL,
        IDC_AUTO_COMMIT_VALUE,
    };
    for (int id : strongControls) SetControlFont(hwnd, id, state.strongFont);

    const int sectionControls[] = {
        IDC_HOTKEY_SECTION,
        IDC_APPEARANCE_SECTION,
        IDC_BEHAVIOR_SECTION,
    };
    for (int id : sectionControls) SetControlFont(hwnd, id, state.sectionFont);

    const int smallControls[] = {
        IDC_HOTKEY_HELP,
        IDC_ANTI_MISTOUCH_HELP,
        IDC_FOOTER_HELP,
    };
    for (int id : smallControls) SetControlFont(hwnd, id, state.smallFont);
}

bool IsPrimaryLabel(int id) {
    switch (id) {
    case IDC_THEME_LABEL:
    case IDC_HOTKEY_SECTION:
    case IDC_APPEARANCE_SECTION:
    case IDC_BEHAVIOR_SECTION:
    case IDC_PANEL_SIZE_LABEL:
    case IDC_PANEL_SIZE_VALUE:
    case IDC_PANEL_TRANSPARENCY_LABEL:
    case IDC_PANEL_TRANSPARENCY_VALUE:
    case IDC_PANEL_CORNER_LABEL:
    case IDC_PANEL_CORNER_VALUE:
    case IDC_POINTER_SIZE_LABEL:
    case IDC_POINTER_SIZE_VALUE:
    case IDC_POINTER_TRANSPARENCY_LABEL:
    case IDC_POINTER_TRANSPARENCY_VALUE:
    case IDC_AUTO_COMMIT_LABEL:
    case IDC_AUTO_COMMIT_VALUE:
        return true;
    default:
        return false;
    }
}
bool IsHighContrastEnabled() {
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

bool IsDarkSystemTheme() {
    DWORD lightTheme = 1;
    DWORD size = sizeof(lightTheme);
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
        RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, nullptr,
                         reinterpret_cast<LPBYTE>(&lightTheme), &size);
        RegCloseKey(key);
    }
    return lightTheme == 0;
}

int ScaleForWindow(HWND hwnd, int value) {
    UINT dpi = hwnd ? GetDpiForWindow(hwnd) : 96;
    if (!dpi) dpi = 96;
    return MulDiv(value, static_cast<int>(dpi), 96);
}

COLORREF BlendThemeColor(COLORREF from, COLORREF to, int percent) {
    const int amount = std::clamp(percent, 0, 100);
    const auto mix = [amount](BYTE a, BYTE b) {
        return static_cast<BYTE>((static_cast<int>(a) * (100 - amount) +
                                  static_cast<int>(b) * amount + 50) / 100);
    };
    return RGB(mix(GetRValue(from), GetRValue(to)),
               mix(GetGValue(from), GetGValue(to)),
               mix(GetBValue(from), GetBValue(to)));
}

void FillRoundedRect(HDC dc, RECT rect, int radius, COLORREF fill,
                     COLORREF border, int borderWidth = 1) {
    if (!dc || rect.right <= rect.left || rect.bottom <= rect.top) return;
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = borderWidth > 0
        ? CreatePen(PS_SOLID, std::max(1, borderWidth), border)
        : static_cast<HPEN>(GetStockObject(NULL_PEN));
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    const int diameter = std::max(0, radius) * 2;
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, diameter, diameter);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    if (borderWidth > 0) DeleteObject(pen);
    DeleteObject(brush);
}

void ReleaseThemeBrushes(DialogState& state) {
    if (state.backgroundBrush) DeleteObject(state.backgroundBrush);
    if (state.surfaceBrush) DeleteObject(state.surfaceBrush);
    state.backgroundBrush = state.surfaceBrush = nullptr;
}

void ApplyDialogTheme(DialogState& state) {
    state.highContrast = IsHighContrastEnabled();
    state.darkTheme = !state.highContrast &&
                      (state.settings.themeMode == ThemeMode::dark ||
                       (state.settings.themeMode == ThemeMode::system && IsDarkSystemTheme()));

    if (state.highContrast) {
        state.theme.background = GetSysColor(COLOR_WINDOW);
        state.theme.surface = GetSysColor(COLOR_WINDOW);
        state.theme.surfaceHover = GetSysColor(COLOR_BTNFACE);
        state.theme.border = GetSysColor(COLOR_WINDOWFRAME);
        state.theme.text = GetSysColor(COLOR_WINDOWTEXT);
        state.theme.secondary = GetSysColor(COLOR_WINDOWTEXT);
        state.theme.accent = GetSysColor(COLOR_HIGHLIGHT);
        state.theme.accentText = GetSysColor(COLOR_HIGHLIGHTTEXT);
        state.theme.trackEmpty = GetSysColor(COLOR_BTNSHADOW);
    } else if (state.darkTheme) {
        state.theme.background = RGB(30, 31, 34);
        state.theme.surface = RGB(39, 40, 44);
        state.theme.surfaceHover = RGB(48, 50, 55);
        state.theme.border = RGB(60, 63, 70);
        state.theme.text = RGB(243, 244, 247);
        state.theme.secondary = RGB(166, 171, 180);
        state.theme.accent = RGB(105, 169, 255);
        state.theme.accentText = RGB(9, 22, 39);
        state.theme.trackEmpty = RGB(62, 65, 72);
    } else {
        state.theme.background = RGB(247, 248, 250);
        state.theme.surface = RGB(255, 255, 255);
        state.theme.surfaceHover = RGB(239, 242, 246);
        state.theme.border = RGB(218, 222, 228);
        state.theme.text = RGB(28, 30, 34);
        state.theme.secondary = RGB(103, 108, 117);
        state.theme.accent = RGB(0, 95, 184);
        state.theme.accentText = RGB(255, 255, 255);
        state.theme.trackEmpty = RGB(222, 226, 232);
    }

    ReleaseThemeBrushes(state);
    state.backgroundBrush = CreateSolidBrush(state.theme.background);
    state.surfaceBrush = CreateSolidBrush(state.theme.surface);

    if (!state.dialog) return;
    BOOL darkTitleBar = state.darkTheme ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(state.dialog, 20, &darkTitleBar, sizeof(darkTitleBar)))) {
        DwmSetWindowAttribute(state.dialog, 19, &darkTitleBar, sizeof(darkTitleBar));
    }
    HWND edit = GetDlgItem(state.dialog, IDC_HOTKEY_EDIT);
    if (edit) {
        SetWindowTheme(edit, state.darkTheme ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        InvalidateRect(edit, nullptr, TRUE);
    }
    for (int id : {IDC_PANEL_SIZE, IDC_PANEL_TRANSPARENCY, IDC_PANEL_CORNER,
                   IDC_POINTER_SIZE, IDC_POINTER_TRANSPARENCY, IDC_AUTO_COMMIT_DELAY}) {
        HWND trackbar = GetDlgItem(state.dialog, id);
        if (trackbar) SetWindowTheme(trackbar, L"", L"");
    }
    RedrawWindow(state.dialog, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

std::wstring ControlText(HWND control) {
    const int length = control ? GetWindowTextLengthW(control) : 0;
    std::wstring text(static_cast<size_t>(length + 1), L'\0');
    if (length > 0) GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<size_t>(length));
    return text;
}


void DrawOwnerButton(const DialogState& state, const DRAWITEMSTRUCT& item) {
    RECT itemRect = item.rcItem;
    FillRect(item.hDC, &itemRect,
             state.backgroundBrush ? state.backgroundBrush : GetSysColorBrush(COLOR_BTNFACE));
    if (item.CtlID == IDC_HEADER_SEPARATOR || item.CtlID == IDC_FOOTER_SEPARATOR) {
        RECT rect = item.rcItem;
        const int y = (rect.top + rect.bottom) / 2;
        RECT line{rect.left, y, rect.right, y + std::max(1, ScaleForWindow(item.hwndItem, 1))};
        HBRUSH brush = CreateSolidBrush(state.theme.border);
        FillRect(item.hDC, &line, brush);
        DeleteObject(brush);
        return;
    }

    if (item.CtlID == IDC_ANTI_MISTOUCH) {
        RECT rect = item.rcItem;
        const int size = ScaleForWindow(item.hwndItem, 18);
        const int top = rect.top + (rect.bottom - rect.top - size) / 2;
        RECT box{rect.left, top, rect.left + size, top + size};
        const bool checked = state.settings.antiMistouchEnabled;
        FillRoundedRect(item.hDC, box, ScaleForWindow(item.hwndItem, 4),
                        checked ? state.theme.accent : state.theme.surface,
                        checked ? state.theme.accent : state.theme.border,
                        std::max(1, ScaleForWindow(item.hwndItem, 1)));
        if (checked) {
            HPEN pen = CreatePen(PS_SOLID, std::max(1, ScaleForWindow(item.hwndItem, 2)),
                                 state.theme.accentText);
            HGDIOBJ oldPen = SelectObject(item.hDC, pen);
            const int x1 = box.left + size / 4;
            const int y1 = box.top + size / 2;
            const int x2 = box.left + size * 5 / 12;
            const int y2 = box.top + size * 3 / 4;
            const int x3 = box.right - size / 4;
            const int y3 = box.top + size / 3;
            MoveToEx(item.hDC, x1, y1, nullptr);
            LineTo(item.hDC, x2, y2);
            LineTo(item.hDC, x3, y3);
            SelectObject(item.hDC, oldPen);
            DeleteObject(pen);
        }
        RECT textRect{box.right + ScaleForWindow(item.hwndItem, 8), rect.top,
                      rect.right, rect.bottom};
        HGDIOBJ oldFont = SelectObject(item.hDC, state.normalFont);
        SetTextColor(item.hDC, state.theme.text);
        SetBkMode(item.hDC, TRANSPARENT);
        std::wstring text = ControlText(item.hwndItem);
        DrawTextW(item.hDC, text.c_str(), static_cast<int>(text.size()), &textRect,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item.hDC, oldFont);
        return;
    }

    const bool themeButton = item.CtlID == IDC_THEME_SYSTEM || item.CtlID == IDC_THEME_DARK ||
                             item.CtlID == IDC_THEME_LIGHT;
    const bool primary = item.CtlID == IDOK;
    const bool selected = themeButton && ThemeModeFromControl(item.CtlID) == state.settings.themeMode;
    COLORREF fill = selected || primary ? state.theme.accent : state.theme.surface;
    COLORREF border = selected || primary ? state.theme.accent : state.theme.border;
    COLORREF textColor = selected || primary ? state.theme.accentText : state.theme.text;
    if (item.itemState & ODS_SELECTED) {
        fill = BlendThemeColor(fill, state.darkTheme ? RGB(0, 0, 0) : RGB(255, 255, 255),
                               state.darkTheme ? 14 : 20);
    } else if ((item.itemState & ODS_HOTLIGHT) && !selected && !primary) {
        fill = state.theme.surfaceHover;
        border = state.theme.border;
    }

    RECT rect = item.rcItem;
    FillRoundedRect(item.hDC, rect, ScaleForWindow(item.hwndItem, themeButton ? 9 : 8),
                    fill, border, std::max(1, ScaleForWindow(item.hwndItem, 1)));
    HGDIOBJ oldFont = SelectObject(item.hDC,
                                   (selected || primary) && state.strongFont
                                       ? state.strongFont
                                       : state.normalFont);
    SetTextColor(item.hDC, textColor);
    SetBkMode(item.hDC, TRANSPARENT);
    std::wstring text = ControlText(item.hwndItem);
    DrawTextW(item.hDC, text.c_str(), static_cast<int>(text.size()), &rect,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(item.hDC, oldFont);
}

void TrackbarMetrics(const TrackbarState& track, int width, int& left, int& right, int& thumbSize) {
    thumbSize = std::max(12, ScaleForWindow(track.hwnd, 15));
    left = thumbSize / 2 + ScaleForWindow(track.hwnd, 1);
    right = std::max(left + 1, width - left);
}

void NotifyTrackbarChanged(TrackbarState& track, WPARAM code) {
    if (!track.dialog || !track.dialog->dialog) return;
    SendMessageW(track.dialog->dialog, WM_HSCROLL,
                 MAKEWPARAM(static_cast<WORD>(code), static_cast<WORD>(track.value)),
                 reinterpret_cast<LPARAM>(track.hwnd));
}

void SetTrackbarValue(TrackbarState& track, int value, bool notify, WPARAM code) {
    const int next = std::clamp(value, track.minimum, track.maximum);
    if (next == track.value) return;
    track.value = next;
    InvalidateRect(track.hwnd, nullptr, FALSE);
    if (notify) NotifyTrackbarChanged(track, code);
}

void SetTrackbarValueFromPoint(TrackbarState& track, int x, WPARAM code) {
    RECT client{};
    if (!GetClientRect(track.hwnd, &client)) return;
    int left = 0;
    int right = 0;
    int thumbSize = 0;
    TrackbarMetrics(track, static_cast<int>(client.right), left, right, thumbSize);
    const double ratio = std::clamp(static_cast<double>(x - left) / std::max(1, right - left), 0.0, 1.0);
    const int value = track.minimum +
        static_cast<int>(std::lround(ratio * static_cast<double>(track.maximum - track.minimum)));
    SetTrackbarValue(track, value, true, code);
}

void DrawTrackbar(const TrackbarState& track, HDC dc) {
    RECT client{};
    GetClientRect(track.hwnd, &client);
    FillRect(dc, &client, track.dialog->backgroundBrush);

    const double ratio = track.maximum > track.minimum
        ? static_cast<double>(track.value - track.minimum) /
          static_cast<double>(track.maximum - track.minimum)
        : 0.0;
    int left = 0;
    int right = 0;
    int thumbSize = 0;
    TrackbarMetrics(track, static_cast<int>(client.right), left, right, thumbSize);
    const int centerY = (client.top + client.bottom) / 2;
    const int trackHeight = std::max(3, ScaleForWindow(track.hwnd, 4));
    const int thumbCenter = left + static_cast<int>(std::lround(ratio * (right - left)));

    RECT emptyTrack{left, centerY - trackHeight / 2, right, centerY - trackHeight / 2 + trackHeight};
    FillRoundedRect(dc, emptyTrack, trackHeight / 2, track.dialog->theme.trackEmpty,
                    track.dialog->theme.trackEmpty, 0);
    if (thumbCenter > left) {
        RECT filledTrack{left, emptyTrack.top, thumbCenter, emptyTrack.bottom};
        FillRoundedRect(dc, filledTrack, trackHeight / 2, track.dialog->theme.accent,
                        track.dialog->theme.accent, 0);
    }

    RECT thumb{thumbCenter - thumbSize / 2, centerY - thumbSize / 2,
               thumbCenter - thumbSize / 2 + thumbSize, centerY - thumbSize / 2 + thumbSize};
    const COLORREF thumbFill = GetFocus() == track.hwnd
        ? BlendThemeColor(track.dialog->theme.surface, track.dialog->theme.accent,
                          track.dialog->darkTheme ? 18 : 10)
        : track.dialog->theme.surface;
    FillRoundedRect(dc, thumb, thumbSize / 2, thumbFill,
                    track.dialog->theme.accent, std::max(1, ScaleForWindow(track.hwnd, 2)));
}

LRESULT CALLBACK ThemedTrackbarProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* track = reinterpret_cast<TrackbarState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!track || !track->oldProc) return DefWindowProcW(hwnd, message, wParam, lParam);
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        DrawTrackbar(*track, dc);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        DrawTrackbar(*track, reinterpret_cast<HDC>(wParam));
        return 0;
    case WM_NCPAINT:
    case WM_UPDATEUISTATE:
        return 0;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_ENABLE:
    case WM_THEMECHANGED:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        track->dragging = true;
        SetCapture(hwnd);
        SetTrackbarValueFromPoint(*track, GET_X_LPARAM(lParam), TB_THUMBTRACK);
        return 0;
    case WM_MOUSEMOVE:
        if (track->dragging && (wParam & MK_LBUTTON)) {
            SetTrackbarValueFromPoint(*track, GET_X_LPARAM(lParam), TB_THUMBTRACK);
        }
        return 0;
    case WM_LBUTTONUP:
        if (track->dragging) {
            SetTrackbarValueFromPoint(*track, GET_X_LPARAM(lParam), TB_THUMBPOSITION);
            track->dragging = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            NotifyTrackbarChanged(*track, TB_THUMBPOSITION);
        }
        return 0;
    case WM_CAPTURECHANGED:
        track->dragging = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_MOUSEWHEEL: {
        const int steps = GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        SetTrackbarValue(*track, track->value + steps * track->lineSize, true, TB_THUMBPOSITION);
        return 0;
    }
    case WM_KEYDOWN:
        switch (wParam) {
        case VK_LEFT:
        case VK_DOWN:
            SetTrackbarValue(*track, track->value - track->lineSize, true, TB_LINEUP);
            return 0;
        case VK_RIGHT:
        case VK_UP:
            SetTrackbarValue(*track, track->value + track->lineSize, true, TB_LINEDOWN);
            return 0;
        case VK_PRIOR:
            SetTrackbarValue(*track, track->value + track->pageSize, true, TB_PAGEUP);
            return 0;
        case VK_NEXT:
            SetTrackbarValue(*track, track->value - track->pageSize, true, TB_PAGEDOWN);
            return 0;
        case VK_HOME:
            SetTrackbarValue(*track, track->minimum, true, TB_THUMBPOSITION);
            return 0;
        case VK_END:
            SetTrackbarValue(*track, track->maximum, true, TB_THUMBPOSITION);
            return 0;
        default:
            break;
        }
        break;
    case WM_CHAR:
        return 0;
    case TBM_GETPOS:
        return track->value;
    case TBM_GETRANGEMIN:
        return track->minimum;
    case TBM_GETRANGEMAX:
        return track->maximum;
    case TBM_GETPAGESIZE:
        return track->pageSize;
    case TBM_GETLINESIZE:
        return track->lineSize;
    case TBM_SETPOS:
        if (wParam) InvalidateRect(hwnd, nullptr, FALSE);
        track->value = std::clamp(static_cast<int>(lParam), track->minimum, track->maximum);
        return 0;
    case TBM_SETRANGE:
        track->minimum = static_cast<int>(LOWORD(lParam));
        track->maximum = std::max(track->minimum, static_cast<int>(HIWORD(lParam)));
        track->value = std::clamp(track->value, track->minimum, track->maximum);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case TBM_SETPAGESIZE:
        track->pageSize = std::max(1, static_cast<int>(lParam));
        return 0;
    case TBM_SETLINESIZE:
        track->lineSize = std::max(1, static_cast<int>(lParam));
        return 0;
    case TBM_SETTICFREQ:
        return 0;
    case WM_NCDESTROY: {
        if (GetCapture() == hwnd) ReleaseCapture();
        WNDPROC oldProc = track->oldProc;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(oldProc));
        return CallWindowProcW(oldProc, hwnd, message, wParam, lParam);
    }
    default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void InstallTrackbarSubclasses(DialogState& state) {
    state.trackbars.clear();
    for (int id : {IDC_PANEL_SIZE, IDC_PANEL_TRANSPARENCY, IDC_PANEL_CORNER,
                   IDC_POINTER_SIZE, IDC_POINTER_TRANSPARENCY, IDC_AUTO_COMMIT_DELAY}) {
        HWND control = GetDlgItem(state.dialog, id);
        if (!control) continue;
        auto track = std::make_unique<TrackbarState>();
        track->hwnd = control;
        track->id = id;
        track->dialog = &state;
        track->minimum = static_cast<int>(SendMessageW(control, TBM_GETRANGEMIN, 0, 0));
        track->maximum = static_cast<int>(SendMessageW(control, TBM_GETRANGEMAX, 0, 0));
        track->value = static_cast<int>(SendMessageW(control, TBM_GETPOS, 0, 0));
        track->lineSize = std::max(1, static_cast<int>(SendMessageW(control, TBM_GETLINESIZE, 0, 0)));
        track->pageSize = std::max(1, static_cast<int>(SendMessageW(control, TBM_GETPAGESIZE, 0, 0)));
        SetWindowLongPtrW(control, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(track.get()));
        track->oldProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(control, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(ThemedTrackbarProc)));
        if (track->oldProc) state.trackbars.push_back(std::move(track));
    }
}

void SetAntiMistouchChecked(DialogState& state, bool checked) {
    state.settings.antiMistouchEnabled = checked;
    InvalidateRect(GetDlgItem(state.dialog, IDC_ANTI_MISTOUCH), nullptr, FALSE);
}

LRESULT CALLBACK SettingsCheckboxProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(hwnd, &paint);
        RECT client{};
        GetClientRect(hwnd, &client);
        if (state) {
            DRAWITEMSTRUCT item{};
            item.CtlType = ODT_BUTTON;
            item.CtlID = static_cast<UINT>(GetDlgCtrlID(hwnd));
            item.hwndItem = hwnd;
            item.hDC = dc;
            item.rcItem = client;
            DrawOwnerButton(*state, item);
        } else {
            FillRect(dc, &client, GetSysColorBrush(COLOR_BTNFACE));
        }
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    case WM_GETDLGCODE:
        return DLGC_BUTTON | DLGC_WANTCHARS;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        SetCapture(hwnd);
        return 0;
    case WM_LBUTTONUP: {
        const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        RECT client{};
        GetClientRect(hwnd, &client);
        const bool inside = PtInRect(&client, point) != FALSE;
        if (GetCapture() == hwnd) ReleaseCapture();
        if (state && inside) {
            SetAntiMistouchChecked(*state, !state->settings.antiMistouchEnabled);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_SPACE) return 0;
        break;
    case WM_KEYUP:
        if (wParam == VK_SPACE && state) {
            SetAntiMistouchChecked(*state, !state->settings.antiMistouchEnabled);
            return 0;
        }
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void SetControlRect(HWND dialog, int id, int x, int y, int width, int height) {
    HWND control = GetDlgItem(dialog, id);
    if (!control) return;
    SetWindowPos(control, nullptr, x, y, std::max(1, width), std::max(1, height),
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

void LayoutSettings(HWND hwnd) {
    if (!hwnd) return;
    UINT dpi = GetDpiForWindow(hwnd);
    if (!dpi) dpi = 96;
    auto S = [dpi](int value) {
        return MulDiv(value, static_cast<int>(dpi), 96);
    };

    RECT client{};
    GetClientRect(hwnd, &client);
    const int width = client.right;
    const int height = client.bottom;
    const int margin = S(20);
    const int contentRight = std::max(margin + S(200), width - margin);
    const int contentWidth = std::max(S(200), contentRight - margin);

    const int themeTop = S(16);
    const int themeHeight = S(34);
    const int themeLabelWidth = S(44);
    const int segmentGap = S(7);
    const int segmentStart = margin + themeLabelWidth + S(10);
    const int segmentSpace = std::max(S(240), contentRight - segmentStart);
    const int segmentWidth = std::max(S(76), (segmentSpace - segmentGap * 2) / 3);
    const int themeLabelY = themeTop + (themeHeight - S(18)) / 2;

    SetControlRect(hwnd, IDC_THEME_LABEL, margin, themeLabelY, themeLabelWidth, S(18));
    SetControlRect(hwnd, IDC_THEME_SYSTEM, segmentStart, themeTop, segmentWidth, themeHeight);
    SetControlRect(hwnd, IDC_THEME_DARK, segmentStart + segmentWidth + segmentGap, themeTop,
                   segmentWidth, themeHeight);
    SetControlRect(hwnd, IDC_THEME_LIGHT, segmentStart + (segmentWidth + segmentGap) * 2, themeTop,
                   segmentWidth, themeHeight);

    const int headerSeparatorY = themeTop + themeHeight + S(14);
    SetControlRect(hwnd, IDC_HEADER_SEPARATOR, margin, headerSeparatorY, contentWidth, S(2));

    const int hotkeySectionY = headerSeparatorY + S(14);
    SetControlRect(hwnd, IDC_HOTKEY_SECTION, margin, hotkeySectionY, contentWidth, S(20));
    const int hotkeyEditY = hotkeySectionY + S(24);
    SetControlRect(hwnd, IDC_HOTKEY_EDIT, margin, hotkeyEditY, contentWidth, S(36));
    const int hotkeyHelpY = hotkeyEditY + S(42);
    SetControlRect(hwnd, IDC_HOTKEY_HELP, margin, hotkeyHelpY, contentWidth, S(18));

    const int columnsTop = hotkeyHelpY + S(24);
    const int columnGap = S(18);
    const int columnWidth = std::max(S(150), (contentWidth - columnGap) / 2);
    const int leftX = margin;
    const int rightX = margin + columnWidth + columnGap;
    const int sectionHeight = S(20);
    const int row1LabelY = columnsTop + S(26);
    const int row1TrackY = columnsTop + S(48);
    const int row2LabelY = columnsTop + S(84);
    const int row2TrackY = columnsTop + S(106);
    const int row3LabelY = columnsTop + S(142);
    const int row3TrackY = columnsTop + S(164);
    const int row4LabelY = columnsTop + S(200);
    const int row4TrackY = columnsTop + S(222);
    const int trackHeight = S(28);
    const int labelHeight = S(18);
    const int valueWidth = S(58);
    const int labelWidth = std::max(S(60), columnWidth - valueWidth - S(8));

    SetControlRect(hwnd, IDC_APPEARANCE_SECTION, leftX, columnsTop, columnWidth, sectionHeight);
    SetControlRect(hwnd, IDC_PANEL_SIZE_LABEL, leftX, row1LabelY, labelWidth, labelHeight);
    SetControlRect(hwnd, IDC_PANEL_SIZE_VALUE, leftX + columnWidth - valueWidth, row1LabelY,
                   valueWidth, labelHeight);
    SetControlRect(hwnd, IDC_PANEL_SIZE, leftX, row1TrackY, columnWidth, trackHeight);

    SetControlRect(hwnd, IDC_PANEL_TRANSPARENCY_LABEL, leftX, row2LabelY, labelWidth, labelHeight);
    SetControlRect(hwnd, IDC_PANEL_TRANSPARENCY_VALUE, leftX + columnWidth - valueWidth, row2LabelY,
                   valueWidth, labelHeight);
    SetControlRect(hwnd, IDC_PANEL_TRANSPARENCY, leftX, row2TrackY, columnWidth, trackHeight);

    SetControlRect(hwnd, IDC_PANEL_CORNER_LABEL, leftX, row3LabelY, labelWidth, labelHeight);
    SetControlRect(hwnd, IDC_PANEL_CORNER_VALUE, leftX + columnWidth - valueWidth, row3LabelY,
                   valueWidth, labelHeight);
    SetControlRect(hwnd, IDC_PANEL_CORNER, leftX, row3TrackY, columnWidth, trackHeight);

    SetControlRect(hwnd, IDC_POINTER_SIZE_LABEL, leftX, row4LabelY, labelWidth, labelHeight);
    SetControlRect(hwnd, IDC_POINTER_SIZE_VALUE, leftX + columnWidth - valueWidth, row4LabelY,
                   valueWidth, labelHeight);
    SetControlRect(hwnd, IDC_POINTER_SIZE, leftX, row4TrackY, columnWidth, trackHeight);

    SetControlRect(hwnd, IDC_BEHAVIOR_SECTION, rightX, columnsTop, columnWidth, sectionHeight);
    SetControlRect(hwnd, IDC_AUTO_COMMIT_LABEL, rightX, row1LabelY, labelWidth, labelHeight);
    SetControlRect(hwnd, IDC_AUTO_COMMIT_VALUE, rightX + columnWidth - valueWidth, row1LabelY,
                   valueWidth, labelHeight);
    SetControlRect(hwnd, IDC_AUTO_COMMIT_DELAY, rightX, row1TrackY, columnWidth, trackHeight);
    SetControlRect(hwnd, IDC_ANTI_MISTOUCH, rightX, columnsTop + S(92), columnWidth, S(24));
    SetControlRect(hwnd, IDC_ANTI_MISTOUCH_HELP, rightX, columnsTop + S(120), columnWidth, S(42));
    SetControlRect(hwnd, IDC_POINTER_TRANSPARENCY_LABEL, rightX, row4LabelY, labelWidth, labelHeight);
    SetControlRect(hwnd, IDC_POINTER_TRANSPARENCY_VALUE, rightX + columnWidth - valueWidth,
                   row4LabelY, valueWidth, labelHeight);
    SetControlRect(hwnd, IDC_POINTER_TRANSPARENCY, rightX, row4TrackY, columnWidth, trackHeight);

    const int footerButtonHeight = S(36);
    const int footerButtonY = height - margin - footerButtonHeight;
    const int footerHelpY = footerButtonY - S(24);
    const int footerSeparatorY = footerHelpY - S(12);
    SetControlRect(hwnd, IDC_FOOTER_SEPARATOR, margin, footerSeparatorY, contentWidth, S(2));
    SetControlRect(hwnd, IDC_FOOTER_HELP, margin, footerHelpY, contentWidth, S(18));

    const int resetWidth = S(98);
    const int closeWidth = S(122);
    SetControlRect(hwnd, IDC_RESET_HOTKEY, margin, footerButtonY, resetWidth, footerButtonHeight);
    SetControlRect(hwnd, IDOK, contentRight - closeWidth, footerButtonY, closeWidth, footerButtonHeight);
}

void SetDefaultDialogSize(HWND hwnd) {
    UINT dpi = GetDpiForWindow(hwnd);
    if (!dpi) dpi = GetDpiForSystem();
    if (!dpi) dpi = 96;
    RECT desired{0, 0, MulDiv(440, static_cast<int>(dpi), 96),
                 MulDiv(560, static_cast<int>(dpi), 96)};
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
    AdjustWindowRectExForDpi(&desired, style, FALSE, exStyle, dpi);

    RECT current{};
    GetWindowRect(hwnd, &current);
    HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    const int width = desired.right - desired.left;
    const int height = desired.bottom - desired.top;
    const int x = info.rcWork.left + (info.rcWork.right - info.rcWork.left - width) / 2;
    const int y = info.rcWork.top + (info.rcWork.bottom - info.rcWork.top - height) / 2;
    SetWindowPos(hwnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}

INT_PTR CALLBACK SettingsDialogProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (message) {
    case WM_INITDIALOG: {
        state = reinterpret_cast<DialogState*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        state->dialog = hwnd;
        state->initializing = true;

        ApplyFonts(hwnd, *state);
        SetTrackbar(hwnd, IDC_PANEL_SIZE, kMinPanelScalePercent, kMaxPanelScalePercent, 10, 10, 1,
                    state->settings.panelScalePercent);
        SetTrackbar(hwnd, IDC_PANEL_TRANSPARENCY, kMinPanelTransparencyPercent,
                    kMaxPanelTransparencyPercent, 10, 10, 1, state->settings.panelTransparencyPercent);
        SetTrackbar(hwnd, IDC_PANEL_CORNER, kMinPanelCornerRadius, kMaxPanelCornerRadius,
                    8, 8, 1, state->settings.panelCornerRadius);
        SetTrackbar(hwnd, IDC_POINTER_SIZE, kMinPointerSizePercent, kMaxPointerSizePercent,
                    10, 10, 5, state->settings.pointerSizePercent);
        SetTrackbar(hwnd, IDC_POINTER_TRANSPARENCY, kMinPointerTransparencyPercent,
                    kMaxPointerTransparencyPercent, 10, 10, 1,
                    state->settings.pointerTransparencyPercent);
        SetTrackbar(hwnd, IDC_AUTO_COMMIT_DELAY, kMinAutoCommitDelayMs, kMaxAutoCommitDelayMs,
                    500, 500, 100, state->settings.autoCommitDelayMs);
        InstallTrackbarSubclasses(*state);
        HWND checkbox = GetDlgItem(hwnd, IDC_ANTI_MISTOUCH);
        if (checkbox) {
            SetWindowLongPtrW(checkbox, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        }
        InitializeThemeControls(*state);
        UpdateAppearanceLabels(*state);

        state->edit = GetDlgItem(hwnd, IDC_HOTKEY_EDIT);
        state->oldEditProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(state->edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HotkeyEditProc)));
        SetWindowLongPtrW(state->edit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        SendMessageW(state->edit, EM_SETLIMITTEXT, 64, 0);
        UpdateHotkeyText(*state);
        ApplyDialogTheme(*state);
        SendMessageW(hwnd, DM_SETDEFID, IDOK, 0);

        LayoutSettings(hwnd);
        state->layoutReady = true;
        SetFocus(state->edit);
        state->initializing = false;
        return TRUE;
    }
    case WM_SHOWWINDOW:
        if (wParam && state && !state->initialSizeApplied) {
            state->initialSizeApplied = true;
            SetDefaultDialogSize(hwnd);
            LayoutSettings(hwnd);
            SetTimer(hwnd, kPreviewPlacementTimer, 30, nullptr);
        }
        return TRUE;
    case WM_TIMER:
        if (state && wParam == kPreviewPlacementTimer) {
            KillTimer(hwnd, kPreviewPlacementTimer);
            if (!state->createdCallbackSent) {
                state->createdCallbackSent = true;
                if (state->callbacks && state->callbacks->created) state->callbacks->created(hwnd);
            }
            return TRUE;
        }
        return FALSE;
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
        if (!info) return 0;
        UINT dpi = GetDpiForWindow(hwnd);
        if (!dpi) dpi = 96;
        RECT minimum{0, 0, MulDiv(400, static_cast<int>(dpi), 96),
                     MulDiv(540, static_cast<int>(dpi), 96)};
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE));
        const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
        AdjustWindowRectExForDpi(&minimum, style, FALSE, exStyle, dpi);
        info->ptMinTrackSize.x = minimum.right - minimum.left;
        info->ptMinTrackSize.y = minimum.bottom - minimum.top;
        return 0;
    }
    case WM_SIZE:
        if (state && state->layoutReady) LayoutSettings(hwnd);
        return TRUE;
    case WM_DPICHANGED:
        if (state) {
            ApplyFonts(hwnd, *state);
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                             suggested->right - suggested->left, suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            LayoutSettings(hwnd);
        }
        return 0;
    case WM_HSCROLL:
        if (state) {
            if (state->initializing) return TRUE;
            int id = GetDlgCtrlID(reinterpret_cast<HWND>(lParam));
            if (id == IDC_PANEL_SIZE || id == IDC_PANEL_TRANSPARENCY || id == IDC_PANEL_CORNER ||
                id == IDC_POINTER_SIZE || id == IDC_POINTER_TRANSPARENCY) {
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
        case IDC_THEME_SYSTEM:
        case IDC_THEME_DARK:
        case IDC_THEME_LIGHT:
            if (state && HIWORD(wParam) == BN_CLICKED) {
                const ThemeMode previous = state->settings.themeMode;
                state->settings.themeMode = ThemeModeFromControl(LOWORD(wParam));
                SyncThemeControls(*state);
                ApplyDialogTheme(*state);
                if (state->settings.themeMode != previous) NotifyThemeChanged(*state);
                return TRUE;
            }
            return FALSE;

        case IDOK:
        case IDCANCEL:
            CommitAndClose(hwnd, state);
            return TRUE;
        default:
            return FALSE;
        }
    case WM_ERASEBKGND:
        if (state && state->backgroundBrush) {
            RECT client{};
            GetClientRect(hwnd, &client);
            FillRect(reinterpret_cast<HDC>(wParam), &client, state->backgroundBrush);
            return TRUE;
        }
        return FALSE;
    case WM_CTLCOLORDLG:
        return state ? reinterpret_cast<INT_PTR>(state->backgroundBrush) : FALSE;
    case WM_CTLCOLORSTATIC: {
        if (!state) return FALSE;
        HDC dc = reinterpret_cast<HDC>(wParam);
        HWND control = reinterpret_cast<HWND>(lParam);
        int id = control ? GetDlgCtrlID(control) : 0;
        wchar_t className[32]{};
        if (control) GetClassNameW(control, className, static_cast<int>(std::size(className)));
        const bool editControl = _wcsicmp(className, L"Edit") == 0;
        SetTextColor(dc, editControl ? state->theme.text
                                     : (IsPrimaryLabel(id) ? state->theme.text : state->theme.secondary));
        SetBkColor(dc, editControl ? state->theme.surface : state->theme.background);
        SetBkMode(dc, editControl ? OPAQUE : TRANSPARENT);
        return reinterpret_cast<INT_PTR>(editControl ? state->surfaceBrush : state->backgroundBrush);
    }
    case WM_CTLCOLOREDIT: {
        if (!state) return FALSE;
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetTextColor(dc, state->theme.text);
        SetBkColor(dc, state->theme.surface);
        SetBkMode(dc, OPAQUE);
        return reinterpret_cast<INT_PTR>(state->surfaceBrush);
    }
    case WM_CTLCOLORBTN:
        return state ? reinterpret_cast<INT_PTR>(state->backgroundBrush) : FALSE;
    case WM_DRAWITEM:
        if (state && lParam) {
            const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            DrawOwnerButton(*state, *item);
            return TRUE;
        }
        return FALSE;
    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED:
        if (state && state->settings.themeMode == ThemeMode::system) {
            ApplyDialogTheme(*state);
            return TRUE;
        }
        return FALSE;
    case WM_CLOSE:
        CommitAndClose(hwnd, state);
        return TRUE;
    case WM_DESTROY:
        KillTimer(hwnd, kPreviewPlacementTimer);
        if (state && state->callbacks && state->callbacks->closed) state->callbacks->closed();
        if (state && state->edit && state->oldEditProc) {
            SetWindowLongPtrW(state->edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(state->oldEditProc));
            SetWindowLongPtrW(state->edit, GWLP_USERDATA, 0);
            state->oldEditProc = nullptr;
        }
        if (state) {
            ReleaseThemeBrushes(*state);
            state->trackbars.clear();
            ReleaseFonts(*state);
        }
        return TRUE;
    default:
        return FALSE;
    }
}
}

bool SettingsDialog::Show(HWND owner, AppSettings& settings, const SettingsDialog::Callbacks* callbacks) {
    WNDCLASSEXW checkboxClass{};
    checkboxClass.cbSize = sizeof(checkboxClass);
    checkboxClass.lpfnWndProc = SettingsCheckboxProc;
    checkboxClass.hInstance = GetModuleHandleW(nullptr);
    checkboxClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    checkboxClass.lpszClassName = kCheckboxClass;
    if (!GetClassInfoExW(checkboxClass.hInstance, kCheckboxClass, &checkboxClass) &&
        !RegisterClassExW(&checkboxClass)) {
        return false;
    }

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
