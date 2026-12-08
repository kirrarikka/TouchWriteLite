#include "input_lock.h"

InputLock* InputLock::instance_ = nullptr;

namespace {
bool IsModifierOrToggleKey(UINT vk) {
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
}

InputLock::~InputLock() {
    Disable();
}

bool InputLock::Enable(HWND notifyWindow) {
    if (enabled_) return true;
    instance_ = this;
    notifyWindow_ = notifyWindow;
    keyboardHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, GetModuleHandleW(nullptr), 0);
    if (!keyboardHook_) {
        Disable();
        return false;
    }
    mouseHook_ = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, GetModuleHandleW(nullptr), 0);
    enabled_ = true;
    return true;
}

void InputLock::Disable() {
    enabled_ = false;
    if (keyboardHook_) {
        UnhookWindowsHookEx(keyboardHook_);
        keyboardHook_ = nullptr;
    }
    if (mouseHook_) {
        UnhookWindowsHookEx(mouseHook_);
        mouseHook_ = nullptr;
    }
    if (instance_ == this) instance_ = nullptr;
    notifyWindow_ = nullptr;
    captureCommitKeys_ = false;
    captureUndoKey_ = false;
    captureCandidateKeys_ = false;
    touchpadContactActive_ = false;
    mouseBlockGraceUntil_ = 0;
}

void InputLock::SetPanelKeyActions(bool commit, bool undo, bool selectCandidate) {
    captureCommitKeys_ = commit;
    captureUndoKey_ = undo;
    captureCandidateKeys_ = selectCandidate;
}

void InputLock::SetTouchpadContactActive(bool active) {
    if (touchpadContactActive_ == active) return;
    touchpadContactActive_ = active;
    if (active) {
        mouseBlockGraceUntil_ = 0;
    } else {
        mouseBlockGraceUntil_ = GetTickCount64() + 180;
    }
}

LRESULT CALLBACK InputLock::KeyboardProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code < 0 || !instance_ || !instance_->enabled_) {
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    const bool down = wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;
    const auto* keyboard = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
    const auto vk = static_cast<UINT>(keyboard->vkCode);

    // Normal typing always goes to the focused application. Modified shortcuts also pass through so
    // the configurable summon hotkey and application shortcuts keep working.
    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    const bool win = (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 || (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;

    bool handled = false;
    if (vk == VK_ESCAPE) {
        handled = true;
    } else if (vk == VK_SPACE || vk == VK_RETURN) {
        handled = instance_->captureCommitKeys_;
    } else if (vk == VK_BACK) {
        handled = instance_->captureUndoKey_;
    } else if (vk >= L'1' && vk <= L'9') {
        handled = instance_->captureCandidateKeys_;
    }

    const bool injected = (keyboard->flags & (LLKHF_INJECTED | LLKHF_LOWER_IL_INJECTED)) != 0;
    if (down && !injected && !IsModifierOrToggleKey(vk) && !handled) {
        PostMessageW(instance_->notifyWindow_, WM_APP_KEYBOARD_ACTIVITY, vk, 0);
    }

    if (ctrl || shift || alt || win) {
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    if (!handled) {
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    if (down) {
        PostMessageW(instance_->notifyWindow_, WM_APP_HOOK_KEY, vk, 0);
    }
    return 1;
}

LRESULT CALLBACK InputLock::MouseProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code < 0 || !instance_ || !instance_->enabled_) {
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    uint64_t now = GetTickCount64();
    if (instance_->mouseBlockGraceUntil_ && now >= instance_->mouseBlockGraceUntil_) {
        instance_->mouseBlockGraceUntil_ = 0;
    }
    if (instance_->touchpadContactActive_ || instance_->mouseBlockGraceUntil_) {
        return 1;
    }
    return CallNextHookEx(instance_->mouseHook_, code, wParam, lParam);
}
