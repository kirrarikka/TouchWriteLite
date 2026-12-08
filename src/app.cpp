#include "app.h"
#include "settings_dialog.h"

#include <psapi.h>
#include <cwctype>
#include <ole2.h>


namespace {
#ifdef TOUCHWRITE_TEST_HOOKS
constexpr ULONG_PTR kTestCandidateCopyData = 0x54574C54;
constexpr UINT kTestTouchMessage = WM_APP + 50;
#endif
void WriteStartupLog(const std::wstring& text) {
    if (GetEnvironmentVariableW(L"TOUCHWRITE_DEBUG", nullptr, 0) == 0) return;
    wchar_t temp[MAX_PATH]{};
    DWORD length = GetTempPathW(MAX_PATH, temp);
    if (!length) return;
    std::wstring path = std::wstring(temp, length) + L"TouchWriteLite-startup.log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)), &written, nullptr);
    const wchar_t newline[] = L"\r\n";
    WriteFile(file, newline, 2 * sizeof(wchar_t), &written, nullptr);
    CloseHandle(file);
}
constexpr int kIconResource = 101;
constexpr UINT kMenuToggle = 1001;
constexpr UINT kMenuAutoStart = 1002;
constexpr UINT kMenuSettings = 1003;
constexpr UINT kMenuAbout = 1004;
constexpr UINT kMenuExit = 1005;
constexpr double kAntiMistouchUnlockLeft = 0.30;
constexpr double kAntiMistouchUnlockRight = 0.70;
constexpr double kAntiMistouchUnlockTop = 0.62;
constexpr double kAntiMistouchUnlockBottom = 0.92;
constexpr uint64_t kAntiMistouchTapMaxMs = 450;
constexpr double kAntiMistouchTapMaxDistanceSq = 0.06 * 0.06;
#define IDI_APPICON MAKEINTRESOURCEW(kIconResource)

PointD NormalizeTouchPosition(const TouchpadSample& sample) {
    if (!sample.positionKnown) return PointD{0.5, 0.5};
    const double width = std::max(1, sample.logicalMaxX - sample.logicalMinX);
    const double height = std::max(1, sample.logicalMaxY - sample.logicalMinY);
    return PointD{
        std::clamp((sample.x - sample.logicalMinX) / width, 0.0, 1.0),
        std::clamp((sample.y - sample.logicalMinY) / height, 0.0, 1.0)};
}

std::wstring WindowText(HWND hwnd) {
    int length = GetWindowTextLengthW(hwnd);
    std::wstring text(static_cast<size_t>(length + 1), L'\0');
    GetWindowTextW(hwnd, text.data(), length + 1);
    text.resize(static_cast<size_t>(length));
    return text;
}

std::wstring WindowClass(HWND hwnd) {
    wchar_t name[128]{};
    int length = GetClassNameW(hwnd, name, static_cast<int>(std::size(name)));
    return length > 0 ? std::wstring(name, static_cast<size_t>(length)) : std::wstring{};
}

bool IsDesktopOrShellWindow(HWND hwnd) {
    if (!hwnd) return true;
    std::wstring className = WindowClass(hwnd);
    return className == L"Progman" || className == L"WorkerW" || className == L"Shell_TrayWnd" ||
           className == L"Shell_SecondaryTrayWnd" || className == L"NotifyIconOverflowWindow";
}

bool IsEditableControl(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    std::wstring className = WindowClass(hwnd);
    if (_wcsicmp(className.c_str(), L"Edit") == 0 || _wcsnicmp(className.c_str(), L"RichEdit", 8) == 0) {
        return true;
    }
    std::transform(className.begin(), className.end(), className.begin(),
                   [](wchar_t ch) { return static_cast<wchar_t>(std::towupper(ch)); });
    return className.find(L"EDIT") != std::wstring::npos;
}

OverlayView MakeSettingsPreviewView() {
    OverlayView view;
    view.status = L"\u5916\u89C2\u9884\u89C8\uFF1A\u62D6\u52A8\u6ED1\u5757\u67E5\u770B\u6548\u679C";
    view.targetLabel = L"\u76EE\u6807\uFF1A\u8F93\u5165\u6846";
    view.targetReady = true;
    view.statusDot = OverlayStatusDot::writingReady;
    view.candidates = {L"\u597D", L"\u4F60", L"\u6211", L"\u5B66"};
    view.touchpadAspect = 1.8;
    view.cursor.visible = true;
    view.cursor.pressed = true;
    view.cursor.position = {0.68, 0.50};

    Stroke horizontal;
    for (int i = 0; i <= 24; ++i) {
        const double t = static_cast<double>(i) / 24.0;
        horizontal.points.push_back(PointD{0.22 + t * 0.52, 0.43 + std::sin(t * 6.283185) * 0.025});
    }
    view.strokes.push_back(std::move(horizontal));

    Stroke vertical;
    for (int i = 0; i <= 16; ++i) {
        const double t = static_cast<double>(i) / 16.0;
        vertical.points.push_back(PointD{0.48 + std::sin(t * 3.14159) * 0.02, 0.25 + t * 0.42});
    }
    view.strokes.push_back(std::move(vertical));
    return view;
}

std::wstring CompactWindowTitle(HWND hwnd) {
    std::wstring title = WindowText(hwnd);
    for (wchar_t& ch : title) {
        if (ch == L'\r' || ch == L'\n' || ch == L'\t') ch = L' ';
    }
    while (!title.empty() && title.front() == L' ') title.erase(title.begin());
    while (!title.empty() && title.back() == L' ') title.pop_back();
    if (title.size() > 16) title = title.substr(0, 16) + L"…";
    return title;
}

std::wstring SummonLabel(const AppSettings& settings) {
    return HotkeyText(settings.hotkeyModifiers, settings.hotkeyVirtualKey);
}

bool SendCharMessages(HWND hwnd, std::wstring_view text) {
    if (!hwnd || !IsWindow(hwnd)) return false;
    for (wchar_t ch : text) {
        DWORD_PTR result = 0;
        LRESULT sent = SendMessageTimeoutW(hwnd, WM_CHAR, static_cast<WPARAM>(ch), 1,
                                           SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, &result);
        if (!sent) {
            WriteStartupLog(L"WM_CHAR fallback failed: " + FormatError(GetLastError()));
            return false;
        }
    }
    return true;
}

bool OpenClipboardWithRetry(HWND owner) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (OpenClipboard(owner)) return true;
        Sleep(15);
    }
    return false;
}

bool SetClipboardText(HWND owner, std::wstring_view text) {
    if (!OpenClipboardWithRetry(owner)) {
        WriteStartupLog(L"clipboard open failed: " + FormatError(GetLastError()));
        return false;
    }
    if (!EmptyClipboard()) {
        WriteStartupLog(L"clipboard empty failed: " + FormatError(GetLastError()));
        CloseClipboard();
        return false;
    }
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) {
        CloseClipboard();
        return false;
    }
    void* target = GlobalLock(memory);
    if (!target) {
        GlobalFree(memory);
        CloseClipboard();
        return false;
    }
    memcpy(target, text.data(), text.size() * sizeof(wchar_t));
    static_cast<wchar_t*>(target)[text.size()] = L'\0';
    GlobalUnlock(memory);
    if (!SetClipboardData(CF_UNICODETEXT, memory)) {
        WriteStartupLog(L"clipboard set failed: " + FormatError(GetLastError()));
        GlobalFree(memory);
        CloseClipboard();
        return false;
    }
    CloseClipboard();
    return true;
}

std::optional<std::wstring> GetClipboardText(HWND owner) {
    if (!OpenClipboardWithRetry(owner)) return std::nullopt;
    std::optional<std::wstring> result;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data) {
        const wchar_t* text = static_cast<const wchar_t*>(GlobalLock(data));
        if (text) {
            result = std::wstring(text);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return result;
}
}

App::App(HINSTANCE instance) : instance_(instance) {
    settings_ = SettingsStore::Load();
    overlay_.SetThemeMode(settings_.themeMode);
    actualHotkeyModifiers_ = settings_.hotkeyModifiers;
    actualHotkeyVirtualKey_ = settings_.hotkeyVirtualKey;
}

App::~App() {
    EndWriting(true);
    UnregisterGlobalHotkey();
    RemoveTrayIcon();
    if (trayMenu_) DestroyMenu(trayMenu_);
}

int App::Run() {
    HRESULT oleResult = OleInitialize(nullptr);
    std::wstring settingsRecoveryError;
    if (!gestureRecovery_.RecoverPending(&settingsRecoveryError)) {
        WriteStartupLog(L"touchpad setting recovery failed: " + settingsRecoveryError);
    }
    int result = 1;
    if (CreateHiddenWindow()) {
        result = 0;
        trayMenu_ = CreatePopupMenu();
        AddTrayIcon();
        if (!RegisterGlobalHotkey()) {
            ShowBalloon(L"\u5FEB\u6377\u952E\u6CE8\u518C\u5931\u8D25",
                        L"\u8BF7\u53F3\u952E\u6258\u76D8\u56FE\u6807\uFF0C\u6253\u5F00\u8BBE\u7F6E\u9009\u62E9\u5176\u4ED6\u7EC4\u5408\u952E\u3002",
                        NIIF_WARNING);
        }
        UpdateTrayTip();

        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        result = static_cast<int>(message.wParam);
    }
    if (SUCCEEDED(oleResult)) OleUninitialize();
    return result;
}

void App::RequestQuit() {
    quitting_ = true;
    if (hwnd_) PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

bool App::CreateHiddenWindow() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance_;
    wc.hIcon = LoadIconW(instance_, IDI_APPICON);
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kAppClass;
    if (!GetClassInfoExW(instance_, kAppClass, &wc)) {
        if (!RegisterClassExW(&wc)) {
            WriteStartupLog(L"RegisterClassExW failed: " + FormatError(GetLastError()));
            return false;
        }
    }
    hwnd_ = CreateWindowExW(WS_EX_TOOLWINDOW, kAppClass, kAppName, WS_POPUP,
                            0, 0, 0, 0, nullptr, nullptr, instance_, this);
    if (!hwnd_) {
        WriteStartupLog(L"CreateWindowExW failed: " + FormatError(GetLastError()));
        return false;
    }
    return true;
}

bool App::RegisterHotkeyExact(UINT modifiers, UINT virtualKey) {
    if (!hwnd_ || !virtualKey) return false;
    modifiers &= (MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_WIN);
    modifiers |= MOD_NOREPEAT;
    if (RegisterHotKey(hwnd_, kHotkeyId, modifiers, virtualKey)) {
        actualHotkeyModifiers_ = modifiers;
        actualHotkeyVirtualKey_ = virtualKey;
        hotkeyRegistered_ = true;
        return true;
    }
    hotkeyRegistered_ = false;
    return false;
}

bool App::RegisterGlobalHotkey() {
    if (!hwnd_) return false;
    UnregisterGlobalHotkey();

    struct Candidate {
        UINT modifiers;
        UINT virtualKey;
    };
    const Candidate candidates[] = {
        {settings_.hotkeyModifiers, settings_.hotkeyVirtualKey},
        {kDefaultHotkeyModifiers, kDefaultHotkeyVirtualKey},
        {MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_SPACE},
    };
    DWORD lastError = ERROR_HOTKEY_ALREADY_REGISTERED;
    for (size_t i = 0; i < std::size(candidates); ++i) {
        bool duplicate = false;
        for (size_t j = 0; j < i; ++j) {
            if ((candidates[i].modifiers & ~MOD_NOREPEAT) == (candidates[j].modifiers & ~MOD_NOREPEAT) &&
                candidates[i].virtualKey == candidates[j].virtualKey) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        if (RegisterHotkeyExact(candidates[i].modifiers, candidates[i].virtualKey)) {
            WriteStartupLog(L"hotkey registered: " + HotkeyText(actualHotkeyModifiers_, actualHotkeyVirtualKey_));
            return true;
        }
        lastError = GetLastError();
    }
    WriteStartupLog(L"hotkey registration failed: " + FormatError(lastError));
    hotkeyRegistered_ = false;
    return false;
}

bool App::ApplySettings(const AppSettings& candidate, std::wstring* error) {
    AppSettings requested = candidate;
    requested.hotkeyModifiers &= (MOD_CONTROL | MOD_SHIFT | MOD_ALT | MOD_WIN);
    requested.hotkeyModifiers |= MOD_NOREPEAT;
    requested.panelScalePercent = std::clamp(requested.panelScalePercent,
                                             kMinPanelScalePercent, kMaxPanelScalePercent);
    requested.panelTransparencyPercent = std::clamp(requested.panelTransparencyPercent,
                                                    kMinPanelTransparencyPercent,
                                                    kMaxPanelTransparencyPercent);
    requested.panelCornerRadius = std::clamp(requested.panelCornerRadius,
                                             kMinPanelCornerRadius, kMaxPanelCornerRadius);
    requested.pointerSizePercent = std::clamp(requested.pointerSizePercent,
                                              kMinPointerSizePercent, kMaxPointerSizePercent);
    requested.pointerTransparencyPercent = std::clamp(requested.pointerTransparencyPercent,
                                                       kMinPointerTransparencyPercent,
                                                       kMaxPointerTransparencyPercent);
    if (!requested.hotkeyVirtualKey || requested.hotkeyVirtualKey > 0xFF) {
        if (error) *error = L"\u8BF7\u9009\u62E9\u4E00\u4E2A\u6709\u6548\u7684\u5FEB\u6377\u952E\u3002";
        return false;
    }

    AppSettings previous = settings_;
    UnregisterGlobalHotkey();
    if (!RegisterHotkeyExact(requested.hotkeyModifiers, requested.hotkeyVirtualKey)) {
        const DWORD registrationError = GetLastError();
        std::wstring restoreError;
        RestoreConfiguredHotkey(previous, &restoreError);
        UpdateTrayTip();
        if (error) {
            *error = L"\u65E0\u6CD5\u6CE8\u518C\u8BE5\u5FEB\u6377\u952E\uFF1A" +
                     FormatError(registrationError) +
                     L"\n\u8BE5\u7EC4\u5408\u952E\u53EF\u80FD\u5DF2\u88AB\u5176\u4ED6\u7A0B\u5E8F\u5360\u7528\u3002";
        }
        return false;
    }

    settings_ = requested;
    overlay_.SetThemeMode(settings_.themeMode);
    if (!SettingsStore::Save(settings_)) {
        ShowBalloon(L"\u8BBE\u7F6E\u672A\u4FDD\u5B58",
                    L"\u8BBE\u7F6E\u5DF2\u751F\u6548\uFF0C\u4F46\u65E0\u6CD5\u5199\u5165\u6CE8\u518C\u8868\u3002",
                    NIIF_WARNING);
    }
    UpdateTrayTip();
    WriteStartupLog(L"settings changed: hotkey=" + HotkeyText(actualHotkeyModifiers_, actualHotkeyVirtualKey_) +
                    L" scale=" + std::to_wstring(settings_.panelScalePercent) +
                    L"% transparency=" + std::to_wstring(settings_.panelTransparencyPercent) +
                    L"% corner=" + std::to_wstring(settings_.panelCornerRadius) +
                    L" pointerSize=" + std::to_wstring(settings_.pointerSizePercent) +
                    L"% pointerTransparency=" + std::to_wstring(settings_.pointerTransparencyPercent) +
                    L"%" +
                    L" autoCommitMs=" + std::to_wstring(settings_.autoCommitDelayMs) +
                    L" theme=" + std::to_wstring(static_cast<int>(settings_.themeMode)) +
                    L" antiMistouch=" + std::to_wstring(settings_.antiMistouchEnabled));
    return true;
}

bool App::StartTouchpadReceiver(std::wstring* error) {
    if (!hwnd_) {
        if (error) *error = L"\u5185\u90E8\u7A97\u53E3\u5C1A\u672A\u521B\u5EFA\u3002";
        return false;
    }
    if (touchpad_.Started()) return true;

    std::wstring localError;
    if (!touchpad_.Ready() && !touchpad_.Initialize(&localError)) {
        if (error) *error = localError;
        return false;
    }
    if (!touchpad_.Start(hwnd_, [this](const TouchpadSample& sample) { OnTouchpadSample(sample); },
                         &localError)) {
        touchpad_.Shutdown();
        if (error) *error = localError;
        return false;
    }
    WriteStartupLog(L"touchpad receiver started");
    return true;
}

void App::StopTouchpadReceiver() {
    if (active_ || !touchpad_.Started()) return;
    touchpad_.Stop();
    touchpad_.Shutdown();
    WriteStartupLog(L"touchpad receiver stopped");
}

bool App::RestoreConfiguredHotkey(const AppSettings& settings, std::wstring* error) {
    UnregisterGlobalHotkey();
    if (RegisterHotkeyExact(settings.hotkeyModifiers, settings.hotkeyVirtualKey)) return true;
    if (error) {
        *error = L"无法恢复快捷键：" + FormatError(GetLastError());
    }
    return false;
}

void App::UnregisterGlobalHotkey() {
    if (hwnd_ && hotkeyRegistered_) UnregisterHotKey(hwnd_, kHotkeyId);
    hotkeyRegistered_ = false;
}

bool App::CaptureTargetWindow(bool log) {
    HWND foreground = GetForegroundWindow();
    targetWindow_ = nullptr;
    targetFocus_ = nullptr;
    if (!foreground || !IsWindowVisible(foreground) || foreground == hwnd_ ||
        foreground == overlay_.Handle() || foreground == overlay_.DragHandle() || IsDesktopOrShellWindow(foreground)) {
        if (log) {
            WriteStartupLog(L"target window unavailable: foreground is TouchWrite, desktop, or empty");
        }
        return false;
    }

    HWND resolved = foreground;
    DWORD threadId = GetWindowThreadProcessId(foreground, nullptr);
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (threadId && GetGUIThreadInfo(threadId, &info)) {
        if (info.hwndActive) resolved = info.hwndActive;
        targetFocus_ = info.hwndFocus;
    }

    if (!resolved || !IsWindow(resolved) || resolved == hwnd_ || resolved == overlay_.Handle() ||
        resolved == overlay_.DragHandle() || IsDesktopOrShellWindow(resolved)) {
        if (log) {
            WriteStartupLog(L"target window unavailable after resolution: resolved=" +
                            std::to_wstring(reinterpret_cast<uintptr_t>(resolved)) + L" class=" + WindowClass(resolved));
        }
        return false;
    }

    targetWindow_ = resolved;
    if (log) {
        WriteStartupLog(L"target window captured: " + std::to_wstring(reinterpret_cast<uintptr_t>(targetWindow_)) +
                        L" focus=" + std::to_wstring(reinterpret_cast<uintptr_t>(targetFocus_)) +
                        L" class=" + WindowClass(targetWindow_) + L" title=\"" + WindowText(targetWindow_) + L"\"");
    }
    return true;
}

bool App::UpdateTargetState() {
    const bool previousReady = targetReady_;
    const std::wstring previousLabel = targetLabel_;
    if (!CaptureTargetWindow(false)) {
        targetReady_ = false;
        targetLabel_ = L"目标：未选中";
    } else {
        targetReady_ = true;
        if (targetFocus_ && IsWindow(targetFocus_) && IsEditableControl(targetFocus_)) {
            targetLabel_ = L"目标：输入框";
        } else {
            std::wstring title = CompactWindowTitle(targetWindow_);
            targetLabel_ = title.empty() ? L"目标：窗口" : L"目标：" + title;
        }
    }
    const bool changed = previousReady != targetReady_ || previousLabel != targetLabel_;
    if (changed && active_ && overlay_.Handle()) RefreshOverlay();
    return changed;
}

bool App::RestoreTargetFocus() {
    if (!targetWindow_ || !IsWindow(targetWindow_)) {
        WriteStartupLog(L"RestoreTargetFocus: target window is no longer available");
        return false;
    }

    HWND foreground = GetForegroundWindow();
    DWORD currentThread = GetCurrentThreadId();
    DWORD targetThread = GetWindowThreadProcessId(targetWindow_, nullptr);
    DWORD foregroundThread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    bool attachedForeground = foregroundThread && foregroundThread != currentThread &&
                              AttachThreadInput(currentThread, foregroundThread, TRUE);
    bool attachedTarget = targetThread && targetThread != currentThread && targetThread != foregroundThread &&
                          AttachThreadInput(currentThread, targetThread, TRUE);

    if (IsIconic(targetWindow_)) ShowWindow(targetWindow_, SW_RESTORE);
    BringWindowToTop(targetWindow_);
    SetForegroundWindow(targetWindow_);
    if (targetFocus_ && IsWindow(targetFocus_)) SetFocus(targetFocus_);

    if (attachedTarget) AttachThreadInput(currentThread, targetThread, FALSE);
    if (attachedForeground) AttachThreadInput(currentThread, foregroundThread, FALSE);
    Sleep(25);

    HWND restoredForeground = GetForegroundWindow();
    HWND restoredFocus = nullptr;
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (targetThread && GetGUIThreadInfo(targetThread, &info)) restoredFocus = info.hwndFocus;
    WriteStartupLog(L"RestoreTargetFocus: foreground=" + std::to_wstring(reinterpret_cast<uintptr_t>(restoredForeground)) +
                    L" expected=" + std::to_wstring(reinterpret_cast<uintptr_t>(targetWindow_)) +
                    L" focus=" + std::to_wstring(reinterpret_cast<uintptr_t>(restoredFocus)) +
                    L" expectedFocus=" + std::to_wstring(reinterpret_cast<uintptr_t>(targetFocus_)));
    return restoredForeground == targetWindow_;
}

void App::AddTrayIcon() {
    if (trayAdded_ || !hwnd_) return;
    trayIcon_ = LoadIconW(instance_, IDI_APPICON);
    if (!trayIcon_) trayIcon_ = LoadIconW(nullptr, IDI_APPLICATION);
    ZeroMemory(&trayData_, sizeof(trayData_));
    trayData_.cbSize = sizeof(trayData_);
    trayData_.hWnd = hwnd_;
    trayData_.uID = kTrayId;
    trayData_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    trayData_.uCallbackMessage = WM_APP_TRAY;
    trayData_.hIcon = trayIcon_;
    wcscpy_s(trayData_.szTip, kAppName);
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &trayData_) != FALSE;
}

void App::RemoveTrayIcon() {
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &trayData_);
        trayAdded_ = false;
    }
    trayIcon_ = nullptr;
}

void App::UpdateTrayTip() {
    if (!trayAdded_) return;
    trayData_.uFlags = NIF_TIP;
    std::wstring tip = std::wstring(kAppName) + L"\n" + SummonLabel(settings_) + L" 呼出";
    wcsncpy_s(trayData_.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &trayData_);
}

void App::ShowBalloon(std::wstring_view title, std::wstring_view message, DWORD flags) {
    if (!trayAdded_) return;
    trayData_.uFlags = NIF_INFO;
    wcsncpy_s(trayData_.szInfoTitle, std::wstring(title).c_str(), _TRUNCATE);
    wcsncpy_s(trayData_.szInfo, std::wstring(message).c_str(), _TRUNCATE);
    trayData_.dwInfoFlags = flags;
    Shell_NotifyIconW(NIM_MODIFY, &trayData_);
}

void App::ShowTrayMenu() {
    if (!trayMenu_) trayMenu_ = CreatePopupMenu();
    while (GetMenuItemCount(trayMenu_) > 0) DeleteMenu(trayMenu_, 0, MF_BYPOSITION);
    std::wstring toggle = active_ ? L"退出手写模式" : L"开始手写";
    toggle += L"\t" + SummonLabel(settings_);
    AppendMenuW(trayMenu_, MF_STRING, kMenuToggle, toggle.c_str());
    AppendMenuW(trayMenu_, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(trayMenu_, MF_STRING | (SettingsStore::IsAutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED),
               kMenuAutoStart, L"开机启动");
    AppendMenuW(trayMenu_, MF_STRING, kMenuSettings, L"\u8BBE\u7F6E\u2026");
    AppendMenuW(trayMenu_, MF_STRING, kMenuAbout, L"关于");
    AppendMenuW(trayMenu_, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(trayMenu_, MF_STRING, kMenuExit, L"退出");

    POINT cursor{};
    GetCursorPos(&cursor);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(trayMenu_, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
                   cursor.x, cursor.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
}

void App::ToggleAutoStart() {
    bool enable = !SettingsStore::IsAutoStartEnabled();
    if (!SettingsStore::SetAutoStart(enable)) {
        ShowBalloon(L"设置失败", L"无法修改开机启动项。", NIIF_ERROR);
    }
}

void App::ShowSettings() {
    if (active_) EndWriting(true);
    if (!hwnd_) return;

    UnregisterGlobalHotkey();

    SettingsDialog::Callbacks callbacks;
    callbacks.created = [this](HWND dialog) { StartSettingsPreview(dialog); };
    callbacks.appearanceChanged = [this](int scalePercent, int transparencyPercent, int cornerRadius,
                                         int pointerSizePercent, int pointerTransparencyPercent) {
        UpdateSettingsPreview(scalePercent, transparencyPercent, cornerRadius,
                              pointerSizePercent, pointerTransparencyPercent);
    };
    callbacks.themeChanged = [this](ThemeMode mode) {
        overlay_.SetThemeMode(mode);
    };
    callbacks.closed = [this] { StopSettingsPreview(); };

    for (;;) {
        AppSettings candidate = settings_;
        const bool accepted = SettingsDialog::Show(hwnd_, candidate, &callbacks);
        StopSettingsPreview();
        if (!accepted) {
            std::wstring restoreError;
            if (!RestoreConfiguredHotkey(settings_, &restoreError)) {
                ShowBalloon(L"快捷键恢复失败", restoreError, NIIF_WARNING);
            }
            UpdateTrayTip();
            return;
        }

        std::wstring error;
        if (ApplySettings(candidate, &error)) {
            ShowBalloon(L"设置已保存",
                        L"呼出快捷键：" + HotkeyText(actualHotkeyModifiers_, actualHotkeyVirtualKey_) + L"\n" +
                        L"面板大小：" + std::to_wstring(settings_.panelScalePercent) +
                        L"%  透明度：" + std::to_wstring(settings_.panelTransparencyPercent) +
                        L"%  圆角：" + std::to_wstring(settings_.panelCornerRadius) +
                        L" px\n自动确认：" +
                        std::to_wstring(settings_.autoCommitDelayMs / 1000.0).substr(0, 3) +
                        L" 秒\n防误触：" + (settings_.antiMistouchEnabled ? L"开启" : L"关闭"),
                        NIIF_INFO);
            return;
        }

        MessageBoxW(hwnd_, error.c_str(), L"无法启用该快捷键", MB_OK | MB_ICONWARNING);
    }
}
void App::StartSettingsPreview(HWND dialog) {
    StopSettingsPreview();
    if (!dialog || !hwnd_) return;
    settingsPreviewDialog_ = dialog;
    std::wstring error;
    overlay_.SetThemeMode(settings_.themeMode);
    overlay_.SetAppearance(settings_.panelScalePercent, settings_.panelTransparencyPercent,
                           settings_.panelCornerRadius, settings_.pointerSizePercent,
                           settings_.pointerTransparencyPercent);
    if (!overlay_.Create(&error)) {
        settingsPreviewDialog_ = nullptr;
        WriteStartupLog(L"settings preview create failed: " + error);
        return;
    }
    overlay_.Update(MakeSettingsPreviewView());
    overlay_.ShowPreview();
    PlaceSettingsPreview(dialog);
}

void App::PlaceSettingsPreview(HWND dialog) {
    if (!dialog || !overlay_.Handle()) return;
    RECT dialogRect{};
    RECT previewRect{};
    if (!GetWindowRect(dialog, &dialogRect) || !GetWindowRect(overlay_.Handle(), &previewRect)) return;
    HMONITOR monitor = MonitorFromWindow(dialog, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return;
    const RECT work = info.rcWork;
    const int dpi = GetDpiForWindow(dialog) ? static_cast<int>(GetDpiForWindow(dialog)) : 96;
    const int margin = std::max(12, MulDiv(16, dpi, 96));
    const int previewWidth = previewRect.right - previewRect.left;
    const int previewHeight = previewRect.bottom - previewRect.top;
    const int dialogHeight = dialogRect.bottom - dialogRect.top;

    int x = dialogRect.right + margin;
    if (x + previewWidth > work.right - margin) {
        x = dialogRect.left - margin - previewWidth;
    }
    if (x < work.left + margin) {
        const int movedDialogX = work.left + margin;
        SetWindowPos(dialog, HWND_TOP, movedDialogX, dialogRect.top, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE);
        if (GetWindowRect(dialog, &dialogRect)) {
            x = dialogRect.right + margin;
        }
    }

    const int minX = static_cast<int>(work.left) + margin;
    const int minY = static_cast<int>(work.top) + margin;
    const int maxX = std::max(minX, static_cast<int>(work.right) - margin - previewWidth);
    const int maxY = std::max(minY, static_cast<int>(work.bottom) - margin - previewHeight);
    const int centeredY = dialogRect.top + (dialogHeight - previewHeight) / 2;
    x = std::clamp(x, minX, maxX);
    const int y = std::clamp(centeredY, minY, maxY);
    SetWindowPos(overlay_.Handle(), HWND_TOPMOST, x, y, 0, 0,
                 SWP_NOSIZE | SWP_NOACTIVATE);
}

void App::UpdateSettingsPreview(int scalePercent, int transparencyPercent, int cornerRadius,
                                int pointerSizePercent, int pointerTransparencyPercent) {
    if (!overlay_.Handle()) return;
    overlay_.SetAppearance(scalePercent, transparencyPercent, cornerRadius,
                           pointerSizePercent, pointerTransparencyPercent);
}

void App::StopSettingsPreview() {
    if (overlay_.Handle()) {
        overlay_.Hide();
        overlay_.Destroy();
    }
    settingsPreviewDialog_ = nullptr;
}

void App::ShowAbout() {
    std::wstring text = L"TouchWrite Lite 1.0.0\n\n";
    text += L"精确式触控板手写输入，原生 Win32 版本。\n";
    text += L"呼出方式：快捷键 " + HotkeyText(actualHotkeyModifiers_, actualHotkeyVirtualKey_) +
            L"（按同一快捷键退出）\n";
    text += L"面板大小：" + std::to_wstring(settings_.panelScalePercent) + L"%  透明度：" +
            std::to_wstring(settings_.panelTransparencyPercent) + L"%\n";
    text += L"圆角：" + std::to_wstring(settings_.panelCornerRadius) + L" px\n";
    text += L"\u4E3B\u9898\uFF1A" + std::wstring(ThemeModeText(settings_.themeMode)) + L"\n";
    text += L"停止书写后自动输入第一个候选，继续书写不会关闭面板。\n";
    text += L"按空格可立即确认，Esc 取消。\n\n";
    text += L"识别引擎：Windows 自带手写识别器\n";
    text += L"识别引擎按需加载；关闭面板后自动释放";
    MessageBoxW(hwnd_, text.c_str(), L"关于 TouchWrite Lite", MB_OK | MB_ICONINFORMATION);
}

bool App::StartRecognizer(bool wait, std::wstring* error) {
    Recognizer::ResultCallback callback = [this](CandidateResult result) {
        auto* payload = new CandidateResult(std::move(result));
        if (!PostMessageW(hwnd_, WM_APP_RECOGNITION, 0, reinterpret_cast<LPARAM>(payload))) delete payload;
    };
    return wait ? recognizer_.Start(std::move(callback), error)
                : recognizer_.StartAsync(std::move(callback), error);
}
bool App::BeginWriting() {
    WriteStartupLog(L"BeginWriting");
    if (active_) {
        EndWriting(false);
        return true;
    }
    if (!hwnd_) return false;

    CaptureTargetWindow();
    UpdateTargetState();
    std::wstring error;
    if (!inputLock_.Enable(hwnd_)) {
        recognizer_.Stop();
        WriteStartupLog(L"input lock failed");
        ShowBalloon(L"无法锁定触控板", L"键盘/鼠标输入挂接失败。", NIIF_ERROR);
        return false;
    }
    overlay_.SetThemeMode(settings_.themeMode);
    overlay_.SetAppearance(settings_.panelScalePercent, settings_.panelTransparencyPercent,
                           settings_.panelCornerRadius, settings_.pointerSizePercent,
                           settings_.pointerTransparencyPercent);
    if (!overlay_.Create(&error)) {
        inputLock_.Disable();
        recognizer_.Stop();
        WriteStartupLog(L"overlay create failed: " + error);
        ShowBalloon(L"无法显示手写面板", error, NIIF_ERROR);
        return false;
    }
    if (!StartTouchpadReceiver(&error)) {
        overlay_.Destroy();
        inputLock_.Disable();
        recognizer_.Stop();
        WriteStartupLog(L"touchpad Start failed: " + error);
        ShowBalloon(L"无法启动触控板", error, NIIF_ERROR);
        return false;
    }

    strokes_.clear();
    strokes_.reserve(8);
    candidates_.clear();
    candidates_.reserve(9);
    fingerContacts_.reserve(5);
    recognitionGeneration_ = 0;
    latestGeneration_ = 0;
    autoCommitDeadline_ = 0;
    activeStrokeIndex_ = -1;
    strokeActive_ = false;
    lastSampleTick_ = GetTickCount64();
    lastPaintTick_ = 0;
    recognitionPending_ = false;
    commitPending_ = false;
    touchpadAspect_ = touchpad_.AspectRatio();
    cursorPoint_ = {0.5, 0.5};
    cursorVisible_ = false;
    cursorPressed_ = false;
    fingerContacts_.clear();
    anonymousContactId_ = 0;
    pendingContactCount_ = 0;
    contactSettleDeadline_ = 0;
    suppressInkUntilRelease_ = false;
    antiMistouchLocked_ = false;
    antiMistouchIgnoreUntilRelease_ = false;
    ResetAntiMistouchTap();
    touchpadPointerBlocked_ = false;
    touchpadPointerAnchorKnown_ = false;
    rawSampleCount_ = 0;
    lastRawSampleTick_ = 0;
    panelShownTick_ = GetTickCount64();
    lastHealthPaintTick_ = 0;
    lastTargetPollTick_ = 0;
    rawInputWarned_ = false;
    activeContactId_ = 0;
    activeContactKnown_ = false;
    active_ = true;
    status_ = targetReady_ ? L"手写模式" : L"请先点击输入框";
    overlay_.Show();
    RefreshOverlay(status_, false);
    SetTimer(hwnd_, kStrokeTimeoutTimer, 100, nullptr);
    WriteStartupLog(L"BeginWriting success, overlay=" +
                    std::to_wstring(reinterpret_cast<uintptr_t>(overlay_.Handle())));
    return true;
}

void App::EndWriting(bool canceled) {
    (void)canceled;
    if (!active_ && !overlay_.Handle()) {
        if (hwnd_) KillTimer(hwnd_, kStrokeTimeoutTimer);
        return;
    }
    if (hwnd_) KillTimer(hwnd_, kStrokeTimeoutTimer);
    ReleaseTouchpadPointerBlock();
    active_ = false;
    commitPending_ = false;
    autoCommitDeadline_ = 0;
    strokeActive_ = false;
    activeStrokeIndex_ = -1;
    activeContactKnown_ = false;
    activeContactId_ = 0;
    recognitionPending_ = false;
    cursorVisible_ = false;
    cursorPressed_ = false;
    fingerContacts_.clear();
    anonymousContactId_ = 0;
    pendingContactCount_ = 0;
    contactSettleDeadline_ = 0;
    suppressInkUntilRelease_ = false;
    antiMistouchLocked_ = false;
    antiMistouchIgnoreUntilRelease_ = false;
    ResetAntiMistouchTap();
    rawSampleCount_ = 0;
    lastRawSampleTick_ = 0;
    panelShownTick_ = 0;
    lastHealthPaintTick_ = 0;
    lastTargetPollTick_ = 0;
    rawInputWarned_ = false;
    targetLabel_.clear();
    targetReady_ = false;
    StopTouchpadReceiver();
    inputLock_.Disable();
    overlay_.Hide();
    overlay_.Destroy();
    recognizer_.Stop();
    EmptyWorkingSet(GetCurrentProcess());
    strokes_.clear();
    candidates_.clear();
    status_.clear();
}

void App::RefreshOverlay(std::wstring_view status, bool busy) {
    if (!active_) return;
    if (!status.empty()) status_ = status;
    if (!antiMistouchLocked_ && autoCommitDeadline_ != 0 && !candidates_.empty() && !recognitionPending_) {
        const uint64_t now = GetTickCount64();
        const uint64_t remaining = autoCommitDeadline_ > now ? autoCommitDeadline_ - now : 0;
        const int tenths = std::max(1, static_cast<int>((remaining + 99) / 100));
        status_ = L"已识别，" + std::to_wstring(tenths / 10) + L"." +
                  std::to_wstring(tenths % 10) + L" 秒后自动输入第一个";
    }
    OverlayView view;
    view.strokes = strokes_;
    view.candidates = candidates_;
    view.status = status_;
    view.targetLabel = targetLabel_;
    view.targetReady = targetReady_;
    const bool hasHandwriting = strokeActive_ || !strokes_.empty() || recognitionPending_ || !candidates_.empty();
    if (!targetReady_) {
        if (hasHandwriting) view.statusDot = OverlayStatusDot::writingNoTarget;
    } else if (strokeActive_) {
        view.statusDot = OverlayStatusDot::writingReady;
    } else if (recognitionPending_ || !candidates_.empty()) {
        view.statusDot = OverlayStatusDot::awaitingSelection;
    }
    if (antiMistouchLocked_) view.statusDot = OverlayStatusDot::none;

    // Bare action keys are captured only while they have meaning for the handwriting panel.
    // Everything else, including normal typing while the panel remains open, goes to the target.
    inputLock_.SetPanelKeyActions(!strokeActive_ && !recognitionPending_ && !candidates_.empty(),
                                  strokeActive_ || !strokes_.empty() || !candidates_.empty(),
                                  !candidates_.empty());
    view.busy = busy || recognitionPending_;
    view.touchpadAspect = touchpadAspect_;
    view.antiMistouchLocked = antiMistouchLocked_;
    if (!antiMistouchLocked_) {
        view.cursor = OverlayCursor{cursorVisible_, cursorPressed_, cursorPoint_};
        if (fingerContacts_.size() >= 2) {
            view.fingerCursors.reserve(fingerContacts_.size());
            for (const auto& contact : fingerContacts_) {
                view.fingerCursors.push_back(OverlayCursor{contact.pressed, contact.pressed, contact.position});
            }
        }
    }
    view.rawSampleCount = rawSampleCount_;
    view.lastRawSampleTick = lastRawSampleTick_;
    view.panelShownTick = panelShownTick_;
    overlay_.Update(std::move(view));
}

void App::OnTouchpadSample(const TouchpadSample& sample) {
    OnTouchSample(sample);
}

void App::OnKeyboardActivity() {
    if (!active_ || !settings_.antiMistouchEnabled || antiMistouchLocked_) return;
    EnterAntiMistouchLock();
}

void App::ResetAntiMistouchTap() {
    antiMistouchTapTracking_ = false;
    antiMistouchTapValid_ = false;
    antiMistouchTapContactKnown_ = false;
    antiMistouchTapContactId_ = 0;
    antiMistouchTapStartTick_ = 0;
    antiMistouchTapStart_ = {0.5, 0.5};
    antiMistouchTapMaxDistanceSq_ = 0.0;
}

void App::EnterAntiMistouchLock() {
    antiMistouchLocked_ = true;
    antiMistouchIgnoreUntilRelease_ = !fingerContacts_.empty();
    ResetAntiMistouchTap();
    autoCommitDeadline_ = 0;

    if (strokeActive_) EndCurrentStroke();
    suppressInkUntilRelease_ = true;
    cursorVisible_ = false;
    cursorPressed_ = false;
    if (!fingerContacts_.empty() && !touchpadPointerBlocked_) {
        touchpadPointerBlocked_ = true;
        touchpadPointerAnchorKnown_ = GetCursorPos(&touchpadPointerAnchor_) != FALSE;
        inputLock_.SetTouchpadContactActive(true);
    }

    status_ = L"防误触已锁定";
    RefreshOverlay(status_, recognitionPending_);
    WriteStartupLog(L"anti-mistouch locked by keyboard activity");
}

void App::UnlockAntiMistouch() {
    if (!antiMistouchLocked_) return;
    antiMistouchLocked_ = false;
    antiMistouchIgnoreUntilRelease_ = false;
    ResetAntiMistouchTap();
    suppressInkUntilRelease_ = false;
    cursorVisible_ = false;
    cursorPressed_ = false;
    if (!candidates_.empty() || recognitionPending_) {
        autoCommitDeadline_ = GetTickCount64() + static_cast<uint64_t>(settings_.autoCommitDelayMs);
    }
    status_ = candidates_.empty() ? L"防误触已解除，可继续书写" : L"防误触已解除";
    RefreshOverlay(status_, recognitionPending_);
    WriteStartupLog(L"anti-mistouch unlocked");
}

void App::HandleAntiMistouchSample(const TouchpadSample& sample, bool multiContact,
                                   bool auxiliaryContactReport) {
    if (sample.touched) {
        if (!touchpadPointerBlocked_) {
            touchpadPointerBlocked_ = true;
            touchpadPointerAnchorKnown_ = GetCursorPos(&touchpadPointerAnchor_) != FALSE;
            inputLock_.SetTouchpadContactActive(true);
        }
        if (touchpadPointerAnchorKnown_) SetCursorPos(touchpadPointerAnchor_.x, touchpadPointerAnchor_.y);
    } else if (touchpadPointerBlocked_) {
        ReleaseTouchpadPointerBlock();
    }

    if (antiMistouchIgnoreUntilRelease_) {
        if (fingerContacts_.empty() && !sample.touched) antiMistouchIgnoreUntilRelease_ = false;
        return;
    }
    if (multiContact || auxiliaryContactReport || fingerContacts_.size() >= 2) {
        ResetAntiMistouchTap();
        return;
    }
    if (sample.touched && !sample.positionKnown) {
        ResetAntiMistouchTap();
        return;
    }

    const PointD position = sample.touched ? NormalizeTouchPosition(sample) : antiMistouchTapStart_;
    const bool inUnlockZone = sample.touched &&
        position.x >= kAntiMistouchUnlockLeft && position.x <= kAntiMistouchUnlockRight &&
        position.y >= kAntiMistouchUnlockTop && position.y <= kAntiMistouchUnlockBottom;

    if (sample.touched) {
        if (!inUnlockZone) {
            ResetAntiMistouchTap();
            return;
        }
        if (!antiMistouchTapTracking_) {
            antiMistouchTapTracking_ = true;
            antiMistouchTapValid_ = true;
            antiMistouchTapContactKnown_ = sample.contactIdKnown;
            antiMistouchTapContactId_ = sample.contactId;
            antiMistouchTapStartTick_ = sample.timestamp;
            antiMistouchTapStart_ = position;
            antiMistouchTapMaxDistanceSq_ = 0.0;
            return;
        }

        if (antiMistouchTapContactKnown_ && sample.contactIdKnown &&
            sample.contactId != antiMistouchTapContactId_) {
            ResetAntiMistouchTap();
            return;
        }
        const double dx = position.x - antiMistouchTapStart_.x;
        const double dy = position.y - antiMistouchTapStart_.y;
        antiMistouchTapMaxDistanceSq_ = std::max(antiMistouchTapMaxDistanceSq_, dx * dx + dy * dy);
        if (sample.timestamp - antiMistouchTapStartTick_ > kAntiMistouchTapMaxMs ||
            antiMistouchTapMaxDistanceSq_ > kAntiMistouchTapMaxDistanceSq) {
            antiMistouchTapValid_ = false;
        }
        return;
    }

    if (!antiMistouchTapTracking_) return;
    const uint64_t duration = sample.timestamp - antiMistouchTapStartTick_;
    const bool completed = antiMistouchTapValid_ && duration <= kAntiMistouchTapMaxMs &&
                           antiMistouchTapMaxDistanceSq_ <= kAntiMistouchTapMaxDistanceSq &&
                           fingerContacts_.empty() && !multiContact;
    ResetAntiMistouchTap();
    if (completed) UnlockAntiMistouch();
}

void App::UpdateFingerContacts(const TouchpadSample& sample) {
    const uint32_t reportedCount = sample.countKnown ? sample.contactCount : 0;
    // ELAN reports the real Contact Count only on the primary contact (ID 0). Auxiliary
    // contact reports carry count=0 while their Tip Switch is still pressed, so count=0
    // alone must never clear all active points.
    if (sample.countKnown && reportedCount == 0 && !sample.touched && !sample.contactIdKnown) {
        ClearFingerContacts();
        return;
    }

    auto removeContact = [&](uint32_t id) {
        std::erase_if(fingerContacts_, [&](const FingerContact& contact) {
            return contact.id == id;
        });
    };

    if (!sample.touched) {
        if (sample.contactIdKnown) {
            removeContact(sample.contactId);
        } else if (!sample.countKnown || (sample.countKnown && reportedCount == 0)) {
            ClearFingerContacts();
            return;
        }
    } else if (sample.positionKnown) {
        const double width = std::max(1, sample.logicalMaxX - sample.logicalMinX);
        const double height = std::max(1, sample.logicalMaxY - sample.logicalMinY);
        const PointD position{
            std::clamp((sample.x - sample.logicalMinX) / width, 0.0, 1.0),
            std::clamp((sample.y - sample.logicalMinY) / height, 0.0, 1.0)};

        uint32_t contactId = 0;
        if (sample.contactIdKnown) {
            contactId = sample.contactId;
        } else {
            // Some HID stacks omit Contact ID while still reporting every finger. Match
            // anonymous reports to the nearest recent point so moving fingers keep their
            // identity instead of multiplying into extra cursors.
            double bestDistance = 0.12 * 0.12;
            for (const auto& contact : fingerContacts_) {
                const double dx = contact.position.x - position.x;
                const double dy = contact.position.y - position.y;
                const double distance = dx * dx + dy * dy;
                if (distance <= bestDistance) {
                    bestDistance = distance;
                    contactId = contact.id;
                }
            }
            if (contactId == 0) contactId = 0x80000000u | (++anonymousContactId_);
        }

        auto existing = std::find_if(fingerContacts_.begin(), fingerContacts_.end(),
                                     [&](const FingerContact& contact) { return contact.id == contactId; });
        if (existing == fingerContacts_.end()) {
            fingerContacts_.push_back(FingerContact{contactId, position, sample.timestamp, true});
        } else {
            existing->position = position;
            existing->lastSeen = sample.timestamp;
            existing->pressed = true;
        }
    }

    // A lower contact count can be a transient report while two/three fingers are
    // actually down. Confirm the smaller count after a short settle period instead of
    // deleting points immediately. Stationary contacts are never aged out merely
    // because another finger keeps moving.
    constexpr uint64_t kContactSettleMs = 180;
    if (sample.countKnown && sample.touched && reportedCount > 0 &&
        fingerContacts_.size() > static_cast<size_t>(reportedCount)) {
        pendingContactCount_ = std::min<uint32_t>(reportedCount, 5);
        contactSettleDeadline_ = sample.timestamp + kContactSettleMs;
    } else {
        pendingContactCount_ = 0;
        contactSettleDeadline_ = 0;
    }

    while (fingerContacts_.size() > 5) {
        auto oldest = std::min_element(fingerContacts_.begin(), fingerContacts_.end(),
                                       [](const FingerContact& lhs, const FingerContact& rhs) {
                                           return lhs.lastSeen < rhs.lastSeen;
                                       });
        if (oldest == fingerContacts_.end()) break;
        fingerContacts_.erase(oldest);
    }
}
void App::SettleFingerContacts(uint64_t now) {
    if (pendingContactCount_ == 0 || contactSettleDeadline_ == 0 || now < contactSettleDeadline_) return;
    const size_t desired = static_cast<size_t>(std::clamp<uint32_t>(pendingContactCount_, 1, 5));
    bool changed = false;
    if (fingerContacts_.size() > desired) {
        std::sort(fingerContacts_.begin(), fingerContacts_.end(),
                  [](const FingerContact& lhs, const FingerContact& rhs) {
                      return lhs.lastSeen > rhs.lastSeen;
                  });
        fingerContacts_.resize(desired);
        changed = true;
    }
    pendingContactCount_ = 0;
    contactSettleDeadline_ = 0;
    if (changed && active_) {
        if (fingerContacts_.size() == 1 && !suppressInkUntilRelease_) {
            cursorPoint_ = fingerContacts_.front().position;
            cursorVisible_ = true;
            cursorPressed_ = true;
        } else {
            cursorVisible_ = false;
            cursorPressed_ = false;
        }
        RefreshOverlay();
    }
}

void App::ClearFingerContacts() {
    fingerContacts_.clear();
    anonymousContactId_ = 0;
    pendingContactCount_ = 0;
    contactSettleDeadline_ = 0;
}

void App::OnTouchSample(const TouchpadSample& sample) {
    if (!active_) return;
    ++rawSampleCount_;
    lastSampleTick_ = sample.timestamp;
    lastRawSampleTick_ = sample.timestamp;

    const size_t contactsBefore = fingerContacts_.size();
    UpdateFingerContacts(sample);
    const bool reportedMultiContact = sample.touched && sample.countKnown && sample.contactCount >= 2;
    const bool multiContact = fingerContacts_.size() >= 2 || reportedMultiContact;
    const bool auxiliaryContactReport = sample.touched && sample.tipKnown && sample.contactIdKnown &&
                                        sample.contactId != 0 && sample.countKnown && sample.contactCount == 0;
    const bool contactLayoutChanged = fingerContacts_.size() != contactsBefore;
    if (antiMistouchLocked_) {
        HandleAntiMistouchSample(sample, multiContact, auxiliaryContactReport);
        return;
    }
    if (sample.touched && !multiContact && !auxiliaryContactReport && !suppressInkUntilRelease_ &&
        !recognizer_.Running()) {
        std::wstring startError;
        StartRecognizer(false, &startError);
    }

    if (multiContact) suppressInkUntilRelease_ = true;

    if (fingerContacts_.empty() && !sample.touched) {
        suppressInkUntilRelease_ = false;
        cursorVisible_ = false;
        cursorPressed_ = false;
        if (contactLayoutChanged) RefreshOverlay();
    } else if (suppressInkUntilRelease_ || multiContact || auxiliaryContactReport) {
        // Multi-finger contacts are visual feedback only. Do not create ink until every
        // finger has been lifted, including during driver reports that briefly show one ID.
        cursorVisible_ = false;
        cursorPressed_ = false;
        const uint64_t now = GetTickCount64();
        if (contactLayoutChanged || multiContact || auxiliaryContactReport ||
            now - lastPaintTick_ >= 16) {
            lastPaintTick_ = now;
            RefreshOverlay();
        }
    } else if (fingerContacts_.size() == 1) {
        cursorPoint_ = fingerContacts_.front().position;
        cursorVisible_ = true;
        cursorPressed_ = fingerContacts_.front().pressed;
        if (contactLayoutChanged) RefreshOverlay();
    } else {
        cursorVisible_ = false;
        cursorPressed_ = false;
        if (contactLayoutChanged) RefreshOverlay();
    }

    if (rawSampleCount_ == 1) {
        WriteStartupLog(L"first raw touchpad sample: x=" + std::to_wstring(sample.x) + L" y=" +
                        std::to_wstring(sample.y) + L" touched=" + (sample.touched ? L"1" : L"0") +
                        L" positionKnown=" + (sample.positionKnown ? L"1" : L"0") +
                        L" contacts=" + std::to_wstring(sample.contactCount));
    }

    if (sample.touched && autoCommitDeadline_ != 0) {
        autoCommitDeadline_ = 0;
        WriteStartupLog(L"auto commit canceled by new touchpad contact");
    }

    // While a finger is physically on the touchpad, freeze the system pointer so the
    // touchpad is used only for handwriting. Mouse users can still move the panel at
    // other times, and keyboard input is never disabled.
    if (sample.touched) {
        if (!touchpadPointerBlocked_) {
            touchpadPointerBlocked_ = true;
            touchpadPointerAnchorKnown_ = GetCursorPos(&touchpadPointerAnchor_) != FALSE;
            inputLock_.SetTouchpadContactActive(true);
        }
        if (touchpadPointerAnchorKnown_) {
            SetCursorPos(touchpadPointerAnchor_.x, touchpadPointerAnchor_.y);
        }
    } else if (touchpadPointerBlocked_) {
        ReleaseTouchpadPointerBlock();
    }

    if (rawInputWarned_) {
        rawInputWarned_ = false;
        status_ = L"触控板原始输入已连接";
    }

    if (suppressInkUntilRelease_ || multiContact || auxiliaryContactReport) return;

    const bool belongsToActiveContact = !strokeActive_ || !activeContactKnown_ || !sample.contactIdKnown ||
                                        sample.contactId == activeContactId_;
    if (!belongsToActiveContact) return;

    if (sample.positionKnown) {
        const double width = std::max(1, sample.logicalMaxX - sample.logicalMinX);
        const double height = std::max(1, sample.logicalMaxY - sample.logicalMinY);
        cursorPoint_ = PointD{
            std::clamp((sample.x - sample.logicalMinX) / width, 0.0, 1.0),
            std::clamp((sample.y - sample.logicalMinY) / height, 0.0, 1.0)};
        cursorVisible_ = true;
    }
    cursorPressed_ = sample.touched;

    if (!sample.touched) {
        if (strokeActive_) {
            EndCurrentStroke();
        } else {
            RefreshOverlay();
        }
        return;
    }

    if (!sample.positionKnown) return;

    if (!strokeActive_) {
        Stroke stroke;
        stroke.active = true;
        stroke.points.push_back(cursorPoint_);
        strokes_.push_back(std::move(stroke));
        activeStrokeIndex_ = static_cast<int>(strokes_.size()) - 1;
        strokeActive_ = true;
        activeContactId_ = sample.contactId;
        activeContactKnown_ = sample.contactIdKnown;
        status_ = L"书写中";
        lastPaintTick_ = 0;
        RefreshOverlay();
        return;
    }

    if (!activeContactKnown_ && sample.contactIdKnown) {
        activeContactId_ = sample.contactId;
        activeContactKnown_ = true;
    }
    if (activeStrokeIndex_ < 0 || static_cast<size_t>(activeStrokeIndex_) >= strokes_.size()) return;
    auto& stroke = strokes_[static_cast<size_t>(activeStrokeIndex_)];
    if (!stroke.points.empty()) {
        const auto& previous = stroke.points.back();
        const double dx = (cursorPoint_.x - previous.x) * 820.0;
        const double dy = (cursorPoint_.y - previous.y) * 500.0;
        if (dx * dx + dy * dy < 0.9) return;
    }
    stroke.points.push_back(cursorPoint_);
    const uint64_t now = GetTickCount64();
    if (now - lastPaintTick_ >= 16) {
        lastPaintTick_ = now;
        RefreshOverlay();
    }
}

void App::EndCurrentStroke() {
    ReleaseTouchpadPointerBlock();
    if (!strokeActive_ || activeStrokeIndex_ < 0) return;
    if (static_cast<size_t>(activeStrokeIndex_) < strokes_.size()) {
        strokes_[static_cast<size_t>(activeStrokeIndex_)].active = false;
    }
    strokeActive_ = false;
    activeStrokeIndex_ = -1;
    activeContactKnown_ = false;
    activeContactId_ = 0;
    RequestRecognition();
}

void App::ReleaseTouchpadPointerBlock() {
    if (!touchpadPointerBlocked_) return;
    touchpadPointerBlocked_ = false;
    touchpadPointerAnchorKnown_ = false;
    inputLock_.SetTouchpadContactActive(false);
}

void App::RequestRecognition() {
    std::vector<Stroke> completed;
    completed.reserve(strokes_.size());
    for (const auto& stroke : strokes_) {
        if (!stroke.active && !stroke.points.empty()) completed.push_back(stroke);
    }
    if (completed.empty()) {
        autoCommitDeadline_ = 0;
        candidates_.clear();
        status_ = L"在触控板上书写一个汉字";
        RefreshOverlay(status_, false);
        return;
    }
    std::wstring recognizerError;
    const bool recognizerReady = recognizer_.Running()
        ? recognizer_.WaitReady(&recognizerError)
        : StartRecognizer(true, &recognizerError);
    if (!recognizerReady) {
        autoCommitDeadline_ = 0;
        recognitionPending_ = false;
        status_ = recognizerError;
        RefreshOverlay(status_, false);
        ShowBalloon(L"无法启动手写识别", recognizerError, NIIF_ERROR);
        return;
    }
    ++recognitionGeneration_;
    latestGeneration_ = recognitionGeneration_;
    recognitionPending_ = true;
    autoCommitDeadline_ = antiMistouchLocked_ ? 0 :
        GetTickCount64() + static_cast<uint64_t>(settings_.autoCommitDelayMs);
    candidates_.clear();
    status_ = L"正在识别…";
    RefreshOverlay(status_, true);
    recognizer_.Recognize(latestGeneration_, std::move(completed));
}

void App::OnRecognitionResult(CandidateResult result) {
    if (!active_) return;
    if (result.generation != latestGeneration_) return;
    recognitionPending_ = false;
    candidates_ = std::move(result.candidates);
    WriteStartupLog(L"recognition result: generation=" + std::to_wstring(result.generation) + L" candidates=" +
                    std::to_wstring(candidates_.size()) + L" error=" + result.error);
    if (candidates_.empty()) {
        autoCommitDeadline_ = 0;
        status_ = result.error.empty() ? L"没有识别出文字，请重写" : result.error;
    } else {
        status_ = L"已识别，按空格立即确认";
    }
    if (antiMistouchLocked_) autoCommitDeadline_ = 0;
    if (commitPending_) {
        commitPending_ = false;
        if (!candidates_.empty()) {
            FinishCommit(candidates_.front(), true);
            return;
        }
    }
    if (autoCommitDeadline_ != 0 && !candidates_.empty()) {
        const uint64_t now = GetTickCount64();
        if (now >= autoCommitDeadline_) {
            TryAutoCommit(now);
            return;
        }
    }
    RefreshOverlay(status_, false);
}

void App::OnHookKey(UINT vk) {
    if (!active_) return;
    if (vk == VK_ESCAPE) {
        EndWriting(true);
        return;
    }
    if (vk == VK_SPACE || vk == VK_RETURN) {
        WriteStartupLog(L"hook commit key received: " + std::to_wstring(vk));
        RequestCommit();
        return;
    }
    if (vk == VK_BACK) {
        autoCommitDeadline_ = 0;
        commitPending_ = false;
        ++recognitionGeneration_;
        latestGeneration_ = recognitionGeneration_;
        recognitionPending_ = false;
        if (strokeActive_) {
            strokes_.pop_back();
            strokeActive_ = false;
            activeStrokeIndex_ = -1;
        } else if (!strokes_.empty()) {
            strokes_.pop_back();
        }
        candidates_.clear();
        if (strokes_.empty()) {
            status_ = L"在触控板上书写一个汉字";
            RefreshOverlay(status_, false);
        } else {
            RequestRecognition();
        }
        return;
    }
    if (vk >= L'1' && vk <= L'9') {
        size_t index = static_cast<size_t>(vk - L'1');
        if (index < candidates_.size()) CommitCandidate(index);
    }
}

void App::RequestCommit() {
    if (!active_) return;
    WriteStartupLog(L"RequestCommit: strokes=" + std::to_wstring(strokes_.size()) + L" candidates=" +
                    std::to_wstring(candidates_.size()) + L" pending=" + std::to_wstring(recognitionPending_) +
                    L" strokeActive=" + std::to_wstring(strokeActive_));
    if (strokeActive_) EndCurrentStroke();
    autoCommitDeadline_ = 0;
    if (!candidates_.empty()) {
        FinishCommit(candidates_.front(), true);
        return;
    }
    if (recognitionPending_) {
        commitPending_ = true;
        status_ = L"正在识别，稍候…";
        RefreshOverlay(status_, true);
        return;
    }
    if (strokes_.empty()) {
        EndWriting(false);
    } else {
        status_ = L"没有识别出文字，请重写或按 Esc 取消";
        RefreshOverlay(status_, false);
    }
}

bool App::TryAutoCommit(uint64_t now) {
    if (!active_ || antiMistouchLocked_ || autoCommitDeadline_ == 0 || now < autoCommitDeadline_) return false;
    if (recognitionPending_) return false;
    autoCommitDeadline_ = 0;
    if (candidates_.empty()) {
        status_ = L"没有可自动输入的文字，请继续书写";
        RefreshOverlay(status_, false);
        return false;
    }
    std::wstring text = candidates_.front();
    WriteStartupLog(L"auto commit first candidate: \"" + text + L"\"");
    FinishCommit(std::move(text), true);
    return true;
}

bool App::CommitCandidate(size_t index) {
    if (index >= candidates_.size()) return false;
    std::wstring text = candidates_[index];
    FinishCommit(std::move(text), true);
    return true;
}

void App::FinishCommit(std::wstring text, bool keepWriting) {
    autoCommitDeadline_ = 0;
    commitPending_ = false;
    if (text.empty()) {
        if (!keepWriting) {
            EndWriting(false);
        } else if (active_) {
            status_ = L"没有可输入的文字，请继续书写";
            RefreshOverlay(status_, false);
        }
        return;
    }
    if (!CaptureTargetWindow()) {
        targetReady_ = false;
        targetLabel_ = L"目标：未选中";
        status_ = L"请先点击输入框";
        RefreshOverlay(status_, false);
        WriteStartupLog(L"FinishCommit blocked: no usable target window");
        return;
    }
    UpdateTargetState();
    WriteStartupLog(L"FinishCommit: \"" + text + L"\" keepWriting=" +
                    std::to_wstring(keepWriting));
    if (!keepWriting) {
        EndWriting(false);
    } else if (active_) {
        ReleaseTouchpadPointerBlock();
        recognitionPending_ = false;
    }
    bool focusRestored = RestoreTargetFocus();
    Sleep(focusRestored ? 35 : 90);

    bool editable = targetFocus_ && IsWindow(targetFocus_) && IsEditableControl(targetFocus_);
    bool delivered = false;

    // 优先把文字直接交给标准输入控件，避免焦点恢复后 SendInput 被前台窗口吞掉。
    if (editable) {
        delivered = SendCharMessages(targetFocus_, text);
        WriteStartupLog(std::wstring(L"direct WM_CHAR: ") + (delivered ? L"ok" : L"failed") +
                        L" editable=1");
    }
    if (!delivered) {
        bool sent = SendUnicodeText(text);
        delivered = sent;
        WriteStartupLog(std::wstring(L"SendUnicodeText result: ") + (sent ? L"ok" : L"failed") +
                        L" editable=" + std::to_wstring(editable));
    }
    if (!delivered) {
        delivered = SendClipboardPaste(text);
        WriteStartupLog(std::wstring(L"clipboard fallback: ") + (delivered ? L"ok" : L"failed"));
    }

    if (!delivered) {
        std::wstring message = focusRestored
            ? L"目标窗口没有接收到文字。请确认输入框仍处于可编辑状态。"
            : L"无法把焦点恢复到原输入框。请确认目标程序没有以更高权限运行。";
        ShowBalloon(L"文字上屏失败", message, NIIF_WARNING);
    }

    if (keepWriting && active_) {
        if (delivered) {
            strokes_.clear();
            candidates_.clear();
            strokeActive_ = false;
            activeStrokeIndex_ = -1;
            activeContactKnown_ = false;
            activeContactId_ = 0;
            recognitionPending_ = false;
            latestGeneration_ = recognitionGeneration_;
            status_ = L"已输入，继续书写";
        } else {
            status_ = L"上屏失败，请点击输入框后按空格重试";
        }
        overlay_.Show();
        RefreshOverlay(status_, false);
    }
}

bool App::SendUnicodeText(const std::wstring& text) const {
    if (text.empty()) return false;
    std::vector<INPUT> inputs(text.size() * 2);
    for (size_t i = 0; i < text.size(); ++i) {
        INPUT& down = inputs[i * 2];
        down.type = INPUT_KEYBOARD;
        down.ki.wVk = 0;
        down.ki.wScan = text[i];
        down.ki.dwFlags = KEYEVENTF_UNICODE;
        inputs[i * 2 + 1] = down;
        inputs[i * 2 + 1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    }
    UINT expected = static_cast<UINT>(inputs.size());
    UINT sent = SendInput(expected, inputs.data(), sizeof(INPUT));
    if (sent != expected) {
        WriteStartupLog(L"SendInput failed: " + FormatError(GetLastError()) + L" sent=" +
                        std::to_wstring(sent) + L"/" + std::to_wstring(expected));
        return false;
    }
    return true;
}

bool App::SendClipboardPaste(const std::wstring& text) {
    std::optional<std::wstring> previousText = GetClipboardText(hwnd_);
    if (!SetClipboardText(hwnd_, text)) return false;

    RestoreTargetFocus();
    Sleep(30);
    INPUT input[4]{};
    for (INPUT& key : input) key.type = INPUT_KEYBOARD;
    input[0].ki.wVk = VK_CONTROL;
    input[1].ki.wVk = L'V';
    input[2].ki.wVk = L'V';
    input[2].ki.dwFlags = KEYEVENTF_KEYUP;
    input[3].ki.wVk = VK_CONTROL;
    input[3].ki.dwFlags = KEYEVENTF_KEYUP;
    UINT sent = SendInput(4, input, sizeof(INPUT));
    bool pasted = sent == 4;
    if (!pasted) {
        WriteStartupLog(L"clipboard Ctrl+V failed: " + FormatError(GetLastError()) + L" sent=" +
                        std::to_wstring(sent));
    }
    Sleep(220);

    if (previousText && !SetClipboardText(hwnd_, *previousText)) {
        WriteStartupLog(L"clipboard text restore failed");
    }
    return pasted;
}
LRESULT CALLBACK App::WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    App* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<App*>(create->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self) return self->HandleMessage(message, wParam, lParam);
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT App::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_HOTKEY:
        if (wParam == kHotkeyId) BeginWriting();
        return 0;
    case WM_INPUT:
        touchpad_.HandleRawInput(reinterpret_cast<HRAWINPUT>(lParam));
        return 0;
    case WM_APP_HOOK_KEY:
        OnHookKey(static_cast<UINT>(wParam));
        return 0;
    case WM_APP_KEYBOARD_ACTIVITY:
        OnKeyboardActivity();
        return 0;
    case WM_APP_RECOGNITION: {
        std::unique_ptr<CandidateResult> result(reinterpret_cast<CandidateResult*>(lParam));
        if (result) OnRecognitionResult(std::move(*result));
        return 0;
    }
    case WM_TIMER:
        if (wParam == kStrokeTimeoutTimer && active_) {
            uint64_t now = GetTickCount64();
            SettleFingerContacts(now);
            if (autoCommitDeadline_ != 0 && now >= autoCommitDeadline_) {
                TryAutoCommit(now);
                if (!active_) return 0;
                now = GetTickCount64();
            }
            if (strokeActive_ && now - lastSampleTick_ > kStrokeIdleMs) {
                EndCurrentStroke();
            } else if (!antiMistouchLocked_ && rawSampleCount_ == 0 && !rawInputWarned_ &&
                       panelShownTick_ && now - panelShownTick_ > kRawInputWarningDelayMs) {
                rawInputWarned_ = true;
                status_ = L"面板已打开，但还没有收到触控板原始输入";
                RefreshOverlay(status_, false);
                WriteStartupLog(L"raw input warning: no touchpad samples after panel shown");
            }
            if (now - lastTargetPollTick_ >= 200) {
                lastTargetPollTick_ = now;
                UpdateTargetState();
            }
            if (now - lastHealthPaintTick_ >= 500) {
                lastHealthPaintTick_ = now;
                RefreshOverlay();
            }
        }
        return 0;
#ifdef TOUCHWRITE_TEST_HOOKS
    case kTestTouchMessage: {
        TouchpadSample sample;
        sample.contactCount = static_cast<uint32_t>(LOWORD(wParam));
        sample.countKnown = true;
        sample.contactIdKnown = true;
        const WORD encodedId = HIWORD(wParam);
        sample.contactId = (encodedId & 0x7fff) ? (encodedId & 0x7fff) : 1;
        sample.touched = sample.contactCount > 0 || (encodedId & 0x8000) != 0;
        sample.positionKnown = sample.touched;
        sample.x = GET_X_LPARAM(lParam);
        sample.y = GET_Y_LPARAM(lParam);
        sample.logicalMinX = 0;
        sample.logicalMaxX = 1000;
        sample.logicalMinY = 0;
        sample.logicalMaxY = 1000;
        sample.tipKnown = true;
        sample.timestamp = GetTickCount64();
        OnTouchpadSample(sample);
        return 0;
    }
    case WM_COPYDATA: {
        const auto* copy = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
        if (!active_ || !copy || copy->dwData != kTestCandidateCopyData || !copy->lpData ||
            copy->cbData < sizeof(wchar_t)) {
            return FALSE;
        }
        const size_t count = copy->cbData / sizeof(wchar_t);
        std::wstring text(static_cast<const wchar_t*>(copy->lpData), count);
        while (!text.empty() && text.back() == L'\0') text.pop_back();
        if (text.empty()) return TRUE;
        autoCommitDeadline_ = GetTickCount64() + static_cast<uint64_t>(settings_.autoCommitDelayMs);
        OnRecognitionResult(CandidateResult{latestGeneration_, {text}, {}});
        return TRUE;
    }
#endif
    case WM_APP_TRAY:
        switch (LOWORD(lParam)) {
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            ShowTrayMenu();
            break;
        case WM_LBUTTONDBLCLK:
            BeginWriting();
            break;
        default:
            break;
        }
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case kMenuToggle:
            BeginWriting();
            break;
        case kMenuAutoStart:
            ToggleAutoStart();
            break;
        case kMenuSettings:
            ShowSettings();
            break;
        case kMenuAbout:
            ShowAbout();
            break;
        case kMenuExit:
            RequestQuit();
            break;
        default:
            break;
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if (active_) overlay_.Show();
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        EndWriting(true);
        UnregisterGlobalHotkey();
        RemoveTrayIcon();
        PostQuitMessage(0);
        return 0;
    case WM_NCDESTROY: {
        HWND dyingWindow = hwnd_;
        LRESULT result = DefWindowProcW(dyingWindow, message, wParam, lParam);
        hwnd_ = nullptr;
        return result;
    }
    default:
        return DefWindowProcW(hwnd_, message, wParam, lParam);
    }
}
namespace {
bool WriteUtf8File(const std::wstring& path, const std::wstring& text) {
    std::string utf8 = ToUtf8(text);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr) != FALSE && written == utf8.size();
    CloseHandle(file);
    return ok;
}

Stroke MakeTestStroke() {
    Stroke stroke;
    for (int i = 0; i <= 20; ++i) {
        double t = static_cast<double>(i) / 20.0;
        stroke.points.push_back(PointD{0.16 + t * 0.68, 0.48 + std::sin(t * 3.14159) * 0.018});
    }
    return stroke;
}
struct TestCapture {
    std::mutex mutex;
    std::condition_variable cv;
    std::optional<CandidateResult> result;
};

std::wstring TestRecognition(std::wstring& recognizerName, int iterations = 1, bool showCandidates = true) {
    std::wstring output;
    Recognizer recognizer;
    TestCapture capture;
    std::wstring error;
    bool started = recognizer.Start([&capture](CandidateResult result) {
        {
            std::lock_guard lock(capture.mutex);
            capture.result = std::move(result);
        }
        capture.cv.notify_all();
    }, &error);
    if (!started) return L"\u8BC6\u522B\u5668\u542F\u52A8\u5931\u8D25\uFF1A" + error + L"\r\n";

    recognizerName = recognizer.Name();
    int completed = 0;
    std::wstring failure;
    CandidateResult lastResult;
    for (int index = 0; index < iterations; ++index) {
        {
            std::lock_guard lock(capture.mutex);
            capture.result.reset();
        }
        recognizer.Recognize(static_cast<uint64_t>(index + 1), {MakeTestStroke()});
        std::unique_lock lock(capture.mutex);
        bool received = capture.cv.wait_for(lock, std::chrono::seconds(8),
                                            [&capture] { return capture.result.has_value(); });
        if (!received) {
            failure = L"\u7B2C " + std::to_wstring(index + 1) + L" \u6B21\u8BC6\u522B\u8D85\u65F6\u3002";
            break;
        }
        CandidateResult result = std::move(*capture.result);
        lock.unlock();
        if (!result.error.empty()) {
            failure = L"\u7B2C " + std::to_wstring(index + 1) + L" \u6B21\u8BC6\u522B\u5931\u8D25\uFF1A" + result.error;
            break;
        }
        lastResult = std::move(result);
        ++completed;
    }
    recognizer.Stop();

    if (iterations > 1) {
        output += L"\u8FDE\u7EED\u8BC6\u522B\u538B\u529B\u6D4B\u8BD5\uFF1A" +
                  std::to_wstring(completed) + L" / " + std::to_wstring(iterations);
        output += failure.empty()
            ? L"\uFF08\u901A\u8FC7\uFF0C\u8BC6\u522B\u5668\u5B9E\u4F8B\u5DF2\u590D\u7528\uFF09\r\n"
            : L"\uFF08\u5931\u8D25\uFF09\r\n";
    }
    if (!failure.empty()) {
        output += iterations > 1
            ? L"\u538B\u529B\u6D4B\u8BD5\u5931\u8D25\uFF1A" + failure + L"\r\n"
            : L"\u5408\u6210\u7B14\u8FF9\u8BC6\u522B\uFF1A" + failure + L"\r\n";
    }
    if (showCandidates && failure.empty()) {
        output += L"\u5408\u6210\u7B14\u8FF9\u8BC6\u522B\u5019\u9009\uFF1A";
        for (size_t i = 0; i < lastResult.candidates.size(); ++i) {
            if (i) output += L" | ";
            output += lastResult.candidates[i];
        }
        output += L"\r\n";
    }
    return output;
}
}
bool App::RunDiagnostics(const std::wstring& outputPath, std::wstring* error) {
    std::wstring report;
    report += L"TouchWrite Lite 1.0.0 诊断报告\r\n";
    report += L"程序：" + GetModulePath() + L"\r\n";

    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory))) {
        report += L"工作集：" + std::to_wstring(memory.WorkingSetSize / 1024) + L" KB\r\n";
        report += L"私有内存：" + std::to_wstring(memory.PrivateUsage / 1024) + L" KB\r\n";
    }

    auto devices = Touchpad::EnumerateDevices();
    report += L"\r\n精确式触控板设备数：" + std::to_wstring(devices.size()) + L"\r\n";
    for (size_t i = 0; i < devices.size(); ++i) {
        const auto& device = devices[i];
        report += L"[" + std::to_wstring(i + 1) + L"] " + (device.product.empty() ? L"(无产品名)" : device.product) + L"\r\n";
        report += L"    UsagePage=" + std::to_wstring(device.usagePage) + L" Usage=" + std::to_wstring(device.usage) +
                  L" InputReport=" + std::to_wstring(device.inputReportLength) + L" ValueCaps=" + std::to_wstring(device.valueCaps) + L"\r\n";
        report += L"    " + device.deviceName + L"\r\n";
    }

    Touchpad touchpad;
    std::wstring touchpadError;
    if (touchpad.Initialize(&touchpadError)) {
        report += L"已选择：" + touchpad.Product() + L"\r\n";
        report += L"设备路径：" + touchpad.DeviceName() + L"\r\n";
        report += L"输入值能力：\r\n" + touchpad.DescribeValueCaps();
        report += L"输入按钮能力：\r\n" + touchpad.DescribeButtonCaps();
        report += L"触控板宽高比：" + std::to_wstring(touchpad.AspectRatio()) + L"\r\n";
    } else {
        report += L"触控板初始化失败：" + touchpadError + L"\r\n";
    }

    report += L"\r\n";
    std::wstring recognizerName;
    report += TestRecognition(recognizerName);
    report += L"识别器：" + recognizerName + L"\r\n";
    report += L"诊断完成。\r\n";

    if (!WriteUtf8File(outputPath, report)) {
        if (error) *error = L"无法写入诊断文件：" + outputPath + L"\r\n" + FormatError(GetLastError());
        return false;
    }
    return true;
}

bool App::RunSelfTest(const std::wstring& outputPath, std::wstring* error) {
    std::wstring report = L"TouchWrite Lite 自检\r\n";
    std::wstring recognizerName;
    report += TestRecognition(recognizerName, 100, false);
    report += L"识别器：" + recognizerName + L"\r\n";
    if (!WriteUtf8File(outputPath, report)) {
        if (error) *error = L"无法写入自检文件：" + outputPath + L"\r\n" + FormatError(GetLastError());
        return false;
    }
    return true;
}












































