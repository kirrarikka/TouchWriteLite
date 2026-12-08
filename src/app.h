#pragma once

#include "common.h"
#include "input_lock.h"
#include "overlay.h"
#include "recognizer.h"
#include "settings.h"
#include "touchpad.h"
#include "touchpad_gesture_guard.h"

class App {
public:
    explicit App(HINSTANCE instance);
    ~App();

    int Run();
    void RequestQuit();

    static bool RunDiagnostics(const std::wstring& outputPath, std::wstring* error);
    static bool RunSelfTest(const std::wstring& outputPath, std::wstring* error);

private:
    struct FingerContact {
        uint32_t id{};
        PointD position{};
        uint64_t lastSeen{};
        bool pressed{};
    };
    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    bool CreateHiddenWindow();
    bool RegisterGlobalHotkey();
    bool RegisterHotkeyExact(UINT modifiers, UINT virtualKey);
    bool ApplySettings(const AppSettings& candidate, std::wstring* error);
    void UnregisterGlobalHotkey();
    bool CaptureTargetWindow(bool log = true);
    bool UpdateTargetState();
    bool RestoreTargetFocus();
    void AddTrayIcon();
    void RemoveTrayIcon();
    void ShowTrayMenu();
    void ShowBalloon(std::wstring_view title, std::wstring_view message, DWORD flags = NIIF_INFO);
    void UpdateTrayTip();

    bool StartRecognizer(bool wait, std::wstring* error = nullptr);
    bool BeginWriting();
    void EndWriting(bool canceled);
    void OnTouchpadSample(const TouchpadSample& sample);
    void OnTouchSample(const TouchpadSample& sample);
    void OnKeyboardActivity();
    void EnterAntiMistouchLock();
    void UnlockAntiMistouch();
    void HandleAntiMistouchSample(const TouchpadSample& sample, bool multiContact,
                                  bool auxiliaryContactReport);
    void ResetAntiMistouchTap();
    void UpdateFingerContacts(const TouchpadSample& sample);
    void SettleFingerContacts(uint64_t now);
    void ClearFingerContacts();
    bool StartTouchpadReceiver(std::wstring* error = nullptr);
    void StopTouchpadReceiver();
    bool RestoreConfiguredHotkey(const AppSettings& settings, std::wstring* error = nullptr);
    void EndCurrentStroke();
    void ReleaseTouchpadPointerBlock();
    void RequestRecognition();
    void OnRecognitionResult(CandidateResult result);
    void OnHookKey(UINT vk);
    void RequestCommit();
    bool CommitCandidate(size_t index);
    bool TryAutoCommit(uint64_t now);
    void FinishCommit(std::wstring text, bool keepWriting = false);
    void RefreshOverlay(std::wstring_view status = {}, bool busy = false);

    bool SendUnicodeText(const std::wstring& text) const;
    bool SendClipboardPaste(const std::wstring& text);
    void ToggleAutoStart();
    void ShowSettings();
    void StartSettingsPreview(HWND dialog);
    void PlaceSettingsPreview(HWND dialog);
    void UpdateSettingsPreview(int scalePercent, int transparencyPercent, int cornerRadius,
                               int pointerSizePercent, int pointerTransparencyPercent);
    void StopSettingsPreview();
    void ShowAbout();

    HINSTANCE instance_{};
    HWND hwnd_{};
    HMENU trayMenu_{};
    HICON trayIcon_{};
    NOTIFYICONDATAW trayData_{};
    bool trayAdded_{};

    AppSettings settings_;
    UINT actualHotkeyModifiers_{};
    UINT actualHotkeyVirtualKey_{};
    bool hotkeyRegistered_{};

    Touchpad touchpad_;
    Overlay overlay_;
    Recognizer recognizer_;
    InputLock inputLock_;
    TouchpadGestureGuard gestureRecovery_;

    std::vector<Stroke> strokes_;
    std::vector<std::wstring> candidates_;
    uint64_t recognitionGeneration_{};
    uint64_t latestGeneration_{};
    uint64_t autoCommitDeadline_{};
    int activeStrokeIndex_{-1};
    bool strokeActive_{};
    bool recognitionPending_{};
    uint64_t lastSampleTick_{};
    uint64_t lastPaintTick_{};

    double touchpadAspect_{1.8};
    PointD cursorPoint_{0.5, 0.5};
    bool cursorVisible_{};
    bool cursorPressed_{};
    std::vector<FingerContact> fingerContacts_;
    uint32_t anonymousContactId_{};
    uint32_t pendingContactCount_{};
    uint64_t contactSettleDeadline_{};
    bool touchpadPointerBlocked_{};
    bool touchpadPointerAnchorKnown_{};
    POINT touchpadPointerAnchor_{};
    uint64_t rawSampleCount_{};
    uint64_t lastRawSampleTick_{};
    uint64_t panelShownTick_{};
    uint64_t lastHealthPaintTick_{};
    uint64_t lastTargetPollTick_{};
    bool rawInputWarned_{};
    uint32_t activeContactId_{};
    bool activeContactKnown_{};
    bool antiMistouchLocked_{};
    bool antiMistouchIgnoreUntilRelease_{};
    bool antiMistouchTapTracking_{};
    bool antiMistouchTapValid_{};
    bool antiMistouchTapContactKnown_{};
    uint32_t antiMistouchTapContactId_{};
    uint64_t antiMistouchTapStartTick_{};
    PointD antiMistouchTapStart_{};
    double antiMistouchTapMaxDistanceSq_{};

    HWND targetWindow_{};
    HWND targetFocus_{};
    std::wstring targetLabel_;
    bool targetReady_{};
    bool active_{};
    bool commitPending_{};
    bool suppressInkUntilRelease_{};
    bool quitting_{};
    HWND settingsPreviewDialog_{};
    std::wstring status_;
};
