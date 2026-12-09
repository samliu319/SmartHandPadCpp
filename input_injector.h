#pragma once
#include <windows.h>
#include <string>

namespace shp {

constexpr ULONG_PTR kInjectedExtraInfo = 0x53485001ULL;

constexpr UINT WM_SHP_NEXT_CAND    = WM_APP + 20;
constexpr UINT WM_SHP_PREV_CAND    = WM_APP + 21;
constexpr UINT WM_SHP_CONFIRM_CAND = WM_APP + 22;
constexpr UINT WM_SHP_CANCEL_CAND     = WM_APP + 23;
constexpr UINT WM_SHP_PASS_CONFIRM    = WM_APP + 24;
constexpr UINT WM_SHP_PICK_CAND       = WM_APP + 25;
constexpr UINT WM_SHP_OUTSIDE_INTERACT = WM_APP + 26;

enum class KeyAction {
    PassThrough,
    NextCand,
    PrevCand,
    PickCand,
    SwallowNoOp,
    Confirm,
    Cancel,
    PassAndConfirm
};

class InputInjector {
public:
    static void SendText(const std::wstring& text);
    static void SendBackspace(int count);
    static void SendVirtualKey(WORD vk);

    static bool InstallHook(HWND targetHwnd);
    static void UninstallHook();
    static bool IsHookInstalled();
    static DWORD LastHookError();

    static void SetSelectionActive(bool active, int candCount = 0, HWND targetFgHwnd = nullptr);
    static bool IsSelectionActive();
    static void SetOverlayVisible(bool visible, HWND targetFgHwnd = nullptr);

    static KeyAction ClassifyKey(DWORD vk, bool anyMod, int candCount, int& outCandIdx);

private:
    static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam);
    static void CALLBACK ForegroundWinEventProc(HWINEVENTHOOK hHook, DWORD event, HWND hwnd,
                                                LONG idObject, LONG idChild, DWORD idThread, DWORD time);
};

} // namespace shp
