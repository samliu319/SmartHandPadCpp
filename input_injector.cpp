#include "input_injector.h"
#include <atomic>
#include <vector>

namespace shp {

namespace {
HHOOK g_kbHook = nullptr;
HHOOK g_mouseHook = nullptr;
HWINEVENTHOOK g_fgEventHook = nullptr;
HWND g_targetHwnd = nullptr;
DWORD g_lastHookError = 0;
std::atomic<bool> g_selectionActive{false};
std::atomic<int> g_candCount{0};
std::atomic<HWND> g_targetFgHwnd{nullptr};
std::atomic<bool> g_overlayVisible{false};
std::atomic<HWND> g_overlayFgHwnd{nullptr};
std::atomic<bool> g_swallowedVks[256]{};

bool IsModifierOrToggleKey(DWORD vk) {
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
    case VK_KANA:
    case VK_KANJI:
    case VK_IME_ON:
    case VK_IME_OFF:
        return true;
    default:
        return false;
    }
}
} // namespace

void InputInjector::SendText(const std::wstring& text) {
    if (text.empty()) return;
    std::vector<INPUT> inputs;
    inputs.reserve(text.size() * 2);

    for (wchar_t ch : text) {
        INPUT down{};
        down.type = INPUT_KEYBOARD;
        down.ki.wVk = 0;
        down.ki.wScan = static_cast<WORD>(ch);
        down.ki.dwFlags = KEYEVENTF_UNICODE;
        down.ki.dwExtraInfo = kInjectedExtraInfo;
        inputs.push_back(down);

        INPUT up{};
        up.type = INPUT_KEYBOARD;
        up.ki.wVk = 0;
        up.ki.wScan = static_cast<WORD>(ch);
        up.ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        up.ki.dwExtraInfo = kInjectedExtraInfo;
        inputs.push_back(up);
    }

    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

void InputInjector::SendBackspace(int count) {
    if (count <= 0) return;
    std::vector<INPUT> inputs;
    inputs.reserve(static_cast<size_t>(count) * 2);

    for (int i = 0; i < count; ++i) {
        INPUT down{};
        down.type = INPUT_KEYBOARD;
        down.ki.wVk = VK_BACK;
        down.ki.dwExtraInfo = kInjectedExtraInfo;
        inputs.push_back(down);

        INPUT up{};
        up.type = INPUT_KEYBOARD;
        up.ki.wVk = VK_BACK;
        up.ki.dwFlags = KEYEVENTF_KEYUP;
        up.ki.dwExtraInfo = kInjectedExtraInfo;
        inputs.push_back(up);
    }

    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

void InputInjector::SendVirtualKey(WORD vk) {
    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[0].ki.dwExtraInfo = kInjectedExtraInfo;

    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[1].ki.dwExtraInfo = kInjectedExtraInfo;

    SendInput(2, inputs, sizeof(INPUT));
}

bool InputInjector::InstallHook(HWND targetHwnd) {
    g_targetHwnd = targetHwnd;
    if (!g_kbHook) {
        SetLastError(0);
        g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleW(nullptr), 0);
        if (!g_kbHook) {
            SetLastError(0);
            g_kbHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, nullptr, 0);
        }
        g_lastHookError = g_kbHook ? 0 : GetLastError();
    } else {
        g_lastHookError = 0;
    }

    if (!g_mouseHook) {
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, GetModuleHandleW(nullptr), 0);
        if (!g_mouseHook) {
            g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, nullptr, 0);
        }
    }

    if (!g_fgEventHook) {
        g_fgEventHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                        nullptr, ForegroundWinEventProc, 0, 0,
                                        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }

    return g_kbHook != nullptr;
}

void InputInjector::UninstallHook() {
    g_selectionActive.store(false, std::memory_order_release);
    g_candCount.store(0, std::memory_order_release);
    g_targetFgHwnd.store(nullptr, std::memory_order_release);
    g_overlayVisible.store(false, std::memory_order_release);
    g_overlayFgHwnd.store(nullptr, std::memory_order_release);
    for (auto& flag : g_swallowedVks) {
        flag.store(false, std::memory_order_release);
    }
    if (g_fgEventHook) {
        UnhookWinEvent(g_fgEventHook);
        g_fgEventHook = nullptr;
    }
    if (g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
    if (g_kbHook) {
        UnhookWindowsHookEx(g_kbHook);
        g_kbHook = nullptr;
    }
    g_targetHwnd = nullptr;
}

bool InputInjector::IsHookInstalled() {
    return g_kbHook != nullptr;
}

DWORD InputInjector::LastHookError() {
    return g_lastHookError;
}

void InputInjector::SetSelectionActive(bool active, int candCount, HWND targetFgHwnd) {
    g_candCount.store(active ? candCount : 0, std::memory_order_release);
    g_targetFgHwnd.store(active ? targetFgHwnd : nullptr, std::memory_order_release);
    g_selectionActive.store(active, std::memory_order_release);
}

bool InputInjector::IsSelectionActive() {
    return g_selectionActive.load(std::memory_order_acquire);
}

void InputInjector::SetOverlayVisible(bool visible, HWND targetFgHwnd) {
    g_overlayFgHwnd.store(visible ? targetFgHwnd : nullptr, std::memory_order_release);
    g_overlayVisible.store(visible, std::memory_order_release);
}

KeyAction InputInjector::ClassifyKey(DWORD vk, bool anyMod, int candCount, int& outCandIdx) {
    outCandIdx = -1;
    if (IsModifierOrToggleKey(vk)) {
        return KeyAction::PassThrough;
    }

    if (!anyMod) {
        if (vk == VK_DOWN || vk == VK_RIGHT) {
            return KeyAction::NextCand;
        }
        if (vk == VK_UP || vk == VK_LEFT) {
            return KeyAction::PrevCand;
        }
        if (candCount > 0) {
            int idx = -1;
            if (vk >= '1' && vk <= '9') {
                idx = static_cast<int>(vk - '1');
            } else if (vk >= VK_NUMPAD1 && vk <= VK_NUMPAD9) {
                idx = static_cast<int>(vk - VK_NUMPAD1);
            }
            if (idx >= 0) {
                if (idx < candCount) {
                    outCandIdx = idx;
                    return KeyAction::PickCand;
                }
                return KeyAction::SwallowNoOp;
            }
        }
        if (vk == VK_RETURN) {
            return KeyAction::Confirm;
        }
        if (vk == VK_ESCAPE) {
            return KeyAction::Cancel;
        }
    }

    return KeyAction::PassAndConfirm;
}

LRESULT CALLBACK InputInjector::LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION || !lParam) {
        return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
    }

    const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
    if (!kb) {
        return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
    }

    DWORD vk = kb->vkCode;

    // 1. Ignore all injected/synthetic/IME-processed events first
    if ((kb->flags & LLKHF_INJECTED) != 0 ||
        kb->dwExtraInfo == kInjectedExtraInfo ||
        vk == VK_PACKET ||
        vk == VK_PROCESSKEY) {
        return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
    }

    // 2. Swallow matching key-ups even if selection just ended on key-down
    if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
        if (vk < 256 && g_swallowedVks[vk].exchange(false, std::memory_order_acq_rel)) {
            return 1;
        }
        return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
    }

    if (!g_selectionActive.load(std::memory_order_acquire)) {
        return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
    }

    // 3. Foreground window guard: if user switched windows, release selection cleanly
    HWND expectedFg = g_targetFgHwnd.load(std::memory_order_acquire);
    if (expectedFg && GetForegroundWindow() != expectedFg) {
        g_selectionActive.store(false, std::memory_order_release);
        if (g_targetHwnd) PostMessageW(g_targetHwnd, WM_SHP_PASS_CONFIRM, 0, 0);
        return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
    }

    if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
        bool anyMod = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) ||
                      ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) ||
                      ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) ||
                      ((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
                      ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0);

        int candIdx = -1;
        KeyAction act = ClassifyKey(vk, anyMod, g_candCount.load(std::memory_order_acquire), candIdx);
        switch (act) {
        case KeyAction::NextCand:
            if (vk < 256) g_swallowedVks[vk].store(true, std::memory_order_release);
            if (g_targetHwnd) PostMessageW(g_targetHwnd, WM_SHP_NEXT_CAND, 0, 0);
            return 1;
        case KeyAction::PrevCand:
            if (vk < 256) g_swallowedVks[vk].store(true, std::memory_order_release);
            if (g_targetHwnd) PostMessageW(g_targetHwnd, WM_SHP_PREV_CAND, 0, 0);
            return 1;
        case KeyAction::PickCand:
            if (vk < 256) g_swallowedVks[vk].store(true, std::memory_order_release);
            if (g_targetHwnd) PostMessageW(g_targetHwnd, WM_SHP_PICK_CAND, static_cast<WPARAM>(candIdx), 0);
            return 1;
        case KeyAction::SwallowNoOp:
            if (vk < 256) g_swallowedVks[vk].store(true, std::memory_order_release);
            return 1;
        case KeyAction::Confirm:
            if (vk < 256) g_swallowedVks[vk].store(true, std::memory_order_release);
            if (g_targetHwnd) PostMessageW(g_targetHwnd, WM_SHP_CONFIRM_CAND, 0, 0);
            return 1;
        case KeyAction::Cancel:
            if (vk < 256) g_swallowedVks[vk].store(true, std::memory_order_release);
            if (g_targetHwnd) PostMessageW(g_targetHwnd, WM_SHP_CANCEL_CAND, 0, 0);
            return 1;
        case KeyAction::PassThrough:
            return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
        case KeyAction::PassAndConfirm:
            g_selectionActive.store(false, std::memory_order_release);
            if (g_targetHwnd) PostMessageW(g_targetHwnd, WM_SHP_PASS_CONFIRM, 0, 0);
            return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
        }
    }

    return CallNextHookEx(g_kbHook, nCode, wParam, lParam);
}

LRESULT CALLBACK InputInjector::LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_overlayVisible.load(std::memory_order_acquire) && lParam) {
        if (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN ||
            wParam == WM_MBUTTONDOWN || wParam == WM_XBUTTONDOWN ||
            wParam == WM_MOUSEWHEEL || wParam == WM_MOUSEHWHEEL) {
            const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
            if (ms) {
                RECT wr{};
                bool inOverlay = (g_targetHwnd && GetWindowRect(g_targetHwnd, &wr) && PtInRect(&wr, ms->pt));
                if (!inOverlay) {
                    HWND under = WindowFromPoint(ms->pt);
                    DWORD pid = 0;
                    if (under) GetWindowThreadProcessId(under, &pid);
                    if (pid != GetCurrentProcessId() && g_targetHwnd) {
                        PostMessageW(g_targetHwnd, WM_SHP_OUTSIDE_INTERACT, 0, 0);
                    }
                }
            }
        }
    }
    return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
}

void CALLBACK InputInjector::ForegroundWinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd,
                                                      LONG, LONG, DWORD, DWORD) {
    if (event != EVENT_SYSTEM_FOREGROUND || !g_overlayVisible.load(std::memory_order_acquire)) return;
    if (!hwnd || hwnd == g_targetHwnd) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId()) return;

    HWND expectedFg = g_overlayFgHwnd.load(std::memory_order_acquire);
    if (expectedFg && hwnd == expectedFg) return;

    if (g_targetHwnd) {
        PostMessageW(g_targetHwnd, WM_SHP_OUTSIDE_INTERACT, 1, 0);
    }
}

} // namespace shp
