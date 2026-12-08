#pragma once
#include "common.h"

class InputLock {
public:
    InputLock() = default;
    ~InputLock();

    InputLock(const InputLock&) = delete;
    InputLock& operator=(const InputLock&) = delete;

    bool Enable(HWND notifyWindow);
    void Disable();
    void SetPanelKeyActions(bool commit, bool undo, bool selectCandidate);
    void SetTouchpadContactActive(bool active);
    bool Enabled() const { return enabled_; }

private:
    static LRESULT CALLBACK KeyboardProc(int code, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK MouseProc(int code, WPARAM wParam, LPARAM lParam);
    static InputLock* instance_;

    HWND notifyWindow_{};
    HHOOK keyboardHook_{};
    HHOOK mouseHook_{};
    bool enabled_{};
    bool captureCommitKeys_{};
    bool captureUndoKey_{};
    bool captureCandidateKeys_{};
    bool touchpadContactActive_{};
    uint64_t mouseBlockGraceUntil_{};
};
