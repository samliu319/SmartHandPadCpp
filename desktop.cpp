#include "caret_detector.h"
#include "hid_tablet.h"
#include "ink_recognizer.h"
#include "input_injector.h"
#include "phrase_engine.h"
#include "presenter.h"
#include "ui_overlay.h"
#include "updater.h"
#include "version.h"

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace shp {

namespace {

constexpr UINT kTrayIconId = 1;
constexpr UINT WM_SHP_TRAY = WM_APP + 1;

constexpr UINT_PTR kTimerRecog = 1;
constexpr UINT_PTR kTimerIdleHide = 2;
constexpr UINT_PTR kTimerStartupUpdate = 3;

constexpr UINT kCmdToggleShow     = 1001;
constexpr UINT kCmdToggleCaret    = 1002;
constexpr UINT kCmdToggleAutoRun  = 1003;
constexpr UINT kCmdDiag           = 1004;
constexpr UINT kCmdExit           = 1005;
constexpr UINT kCmdInstallZhTw    = 1006;
constexpr UINT kCmdReloadRec      = 1007;
constexpr UINT kCmdInstallZhCn    = 1008;
constexpr UINT kCmdCheckUpdate    = 1009;
constexpr UINT kCmdIdleBase       = 1100;
constexpr UINT kCmdRecBase        = 1200;
constexpr UINT kCmdScaleBase      = 1300;
constexpr UINT kCmdScriptBase     = 1400;
constexpr UINT kCmdDelayBase      = 1500;

constexpr UINT WM_SHP_CHECK_LANG     = WM_APP + 30;
constexpr UINT WM_SHP_LANG_INSTALLED = WM_APP + 31;

constexpr wchar_t kRunRegPath[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"SmartHandPadCpp";

std::wstring GetExeDir() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s(path);
    size_t pos = s.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : s.substr(0, pos);
}

std::wstring GetExePath() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::wstring(path);
}

std::wstring GetAppDataDir() {
    wchar_t localApp[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return GetExeDir();
    std::wstring dir = std::wstring(localApp) + L"\\SmartHandPadCpp";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

std::wstring ShortenRecognizerName(const std::wstring& full) {
    if (full.find(L"繁體") != std::wstring::npos || full.find(L"Traditional") != std::wstring::npos ||
        full.find(L"zh-TW") != std::wstring::npos) return L"繁中";
    if (full.find(L"簡體") != std::wstring::npos || full.find(L"简体") != std::wstring::npos ||
        full.find(L"Simplified") != std::wstring::npos || full.find(L"zh-CN") != std::wstring::npos) return L"簡中";
    if (full.find(L"English") != std::wstring::npos) return L"英文";
    return full.substr(0, std::min<size_t>(full.size(), 8));
}

int CountCodePoints(const std::wstring& s) {
    int count = 0;
    for (wchar_t ch : s) {
        if (ch >= 0xDC00 && ch <= 0xDFFF) continue;
        ++count;
    }
    return count;
}

bool IsAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;
    wchar_t buf[MAX_PATH * 2]{};
    DWORD sz = sizeof(buf);
    DWORD type = 0;
    LONG rc = RegQueryValueExW(hKey, kRunValueName, nullptr, &type, reinterpret_cast<BYTE*>(buf), &sz);
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS && buf[0] != L'\0';
}

void SetAutoStart(bool enable) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) return;
    if (enable) {
        std::wstring cmd = L"\"" + GetExePath() + L"\" --minimized";
        RegSetValueExW(hKey, kRunValueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                       static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, kRunValueName);
    }
    RegCloseKey(hKey);
}

HICON CreatePenTrayIcon() {
    HDC screenDc = GetDC(nullptr);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 32;
    bi.bmiHeader.biHeight = -32;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    uint32_t* pixels = nullptr;
    HBITMAP hColor = CreateDIBSection(screenDc, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&pixels), nullptr, 0);
    HBITMAP hMask = CreateBitmap(32, 32, 1, 1, nullptr);
    ReleaseDC(nullptr, screenDc);

    if (pixels) {
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                int dx = (x < 6) ? (6 - x) : ((x > 25) ? (x - 25) : 0);
                int dy = (y < 6) ? (6 - y) : ((y > 25) ? (y - 25) : 0);
                if (dx * dx + dy * dy <= 25) {
                    uint8_t r = static_cast<uint8_t>(30 + x / 2);
                    uint8_t g = static_cast<uint8_t>(105 + y);
                    uint8_t b = 245;
                    pixels[y * 32 + x] = (0xFFu << 24) | (r << 16) | (g << 8) | b;
                } else {
                    pixels[y * 32 + x] = 0;
                }
            }
        }
        // Draw crisp white diagonal pen & ink curve
        auto setPx = [&](int px, int py, uint32_t col) {
            if (px >= 2 && px < 30 && py >= 2 && py < 30) pixels[py * 32 + px] = col;
        };
        for (int t = 0; t <= 14; ++t) {
            int px = 9 + t;
            int py = 22 - t;
            for (int ox = -1; ox <= 1; ++ox) {
                for (int oy = -1; oy <= 1; ++oy) {
                    if (ox * ox + oy * oy <= 1) setPx(px + ox, py + oy, 0xFFFFFFFFu);
                }
            }
        }
        for (int x = 10; x <= 23; ++x) {
            int y = 24 - static_cast<int>(std::sin((x - 10) * 0.25) * 2.0);
            setPx(x, y, 0xFFA5D6FFu);
            setPx(x, y + 1, 0xFFA5D6FFu);
        }
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = hColor;
    ii.hbmMask = hMask;
    HICON hIcon = CreateIconIndirect(&ii);
    if (hColor) DeleteObject(hColor);
    if (hMask) DeleteObject(hMask);
    return hIcon;
}

class HostApp {
public:
    bool Init(HINSTANCE hInst, bool startMinimized) {
        _hInst = hInst;
        _phrases.Load(GetExeDir() + L"\\phrases_zh_tw.txt", GetAppDataDir() + L"\\user_phrases.txt");
        LoadSettings();

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc = &HostApp::WndProcStatic;
        wc.hInstance = hInst;
        wc.hIcon = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON),
                                                 LR_DEFAULTCOLOR | LR_SHARED));
        wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                                   LR_DEFAULTCOLOR | LR_SHARED));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"SmartHandPadCppClass";
        if (!RegisterClassExW(&wc)) return false;

        _dpi = 96.0f;
        HDC hdc = GetDC(nullptr);
        if (hdc) {
            _dpi = static_cast<float>(GetDeviceCaps(hdc, LOGPIXELSX));
            ReleaseDC(nullptr, hdc);
        }

        int pxW = WindowWidthPx();
        int pxH = WindowHeightPx();

        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        int maxW = std::max(280, static_cast<int>(wa.right - wa.left - 24));
        int maxH = std::max(220, static_cast<int>(wa.bottom - wa.top - 24));
        float maxScale = std::min(static_cast<float>(maxW) / (UiOverlay::kLogicalWidth * _dpi / 96.0f),
                                  static_cast<float>(maxH) / (UiOverlay::kLogicalHeight * _dpi / 96.0f));
        _uiScale = std::max(0.80f, std::min({2.20f, maxScale, _uiScale}));
        pxW = WindowWidthPx();
        pxH = WindowHeightPx();

        int initX = wa.right - pxW - 16;
        int initY = wa.bottom - pxH - 16;

        DWORD exStyle = WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP;
        _hwnd = CreateWindowExW(exStyle, wc.lpszClassName, L"智慧手寫板 C++",
                                WS_POPUP, initX, initY, pxW, pxH,
                                nullptr, nullptr, hInst, this);
        if (!_hwnd) return false;

        if (!_presenter.Initialize(_hwnd, static_cast<uint32_t>(pxW), static_cast<uint32_t>(pxH), EffectiveDpi())) {
            return false;
        }

        _recognizer.Start(_hwnd);
        if (!_preferredRecognizer.empty()) {
            _recognizer.SetRecognizer(_preferredRecognizer);
        }
        _state.recognizerShort = ShortenRecognizerName(_recognizer.ActiveRecognizerName());
        _state.caretGateEnabled = _caretGateEnabled;
        _state.hintText = L"在輸入框點出游標後書寫，1~9 或 ↑↓←→ 選字";

        _tablet.Start(_hwnd);
        InputInjector::InstallHook(_hwnd);

        InitTrayIcon();
        RenderFrame();

        if (!startMinimized) {
            ShowNearBottomRight();
        }
        SetTimer(_hwnd, kTimerStartupUpdate, 4000, nullptr);
        if (!_recognizer.HasTraditionalChinese()) {
            PostMessageW(_hwnd, WM_SHP_CHECK_LANG, 0, 0);
        }
        return true;
    }

    int RunMessageLoop() {
        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return static_cast<int>(msg.wParam);
    }

    void Shutdown() {
        InputInjector::UninstallHook();
        RemoveTrayIcon();
        _tablet.Stop();
        _recognizer.Stop();
        _overlay.ReleaseResources();
        _presenter.Shutdown();
        if (_trayHIcon) {
            DestroyIcon(_trayHIcon);
            _trayHIcon = nullptr;
        }
        if (_hwnd) {
            DestroyWindow(_hwnd);
            _hwnd = nullptr;
        }
    }

private:
    HINSTANCE _hInst = nullptr;
    HWND _hwnd = nullptr;
    HICON _trayHIcon = nullptr;
    NOTIFYICONDATAW _nid{};

    float _dpi = 96.0f;
    float _uiScale = 1.0f;
    bool _visible = false;
    bool _caretGateEnabled = true;
    int _idleHideMs = 8000;
    int _recogDelayMs = 650;
    std::wstring _preferredRecognizer;

    Presenter _presenter;
    UiOverlay _overlay;
    OverlayViewState _state;

    HidTabletReader _tablet;
    InkRecognizer _recognizer;
    CaretDetector _caretDetector;
    PhraseEngine _phrases;

    bool _isPenDown = false;
    bool _isMouseDrawing = false;
    bool _dragging = false;
    bool _resizing = false;
    bool _suppressCurrentStroke = false;
    HitKind _lastHoverKind = HitKind::None;
    int _lastHoverIndex = -1;
    POINT _dragStartCursor{};
    POINT _dragStartWin{};
    POINT _resizeStartCursor{};
    float _resizeStartScale = 1.0f;

    int _recogGen = 0;
    int _lastInsertedLen = 0;
    size_t _lastInsertedWchars = 0;
    int _outputScript = 0; // 0=raw, 1=toTraditional, 2=toSimplified
    std::wstring _lastConfirmedText;
    std::wstring _contextBuf;
    std::wstring _pendingInstallLang = L"zh-TW";
    HWND _targetFgHwnd = nullptr;
    bool _langInstallRunning = false;
    bool _mouseInside = false;
    ULONGLONG _lastHoverActivityTick = 0;
    ULONGLONG _lastOutsideHideTick = 0;
    ULONGLONG _shownTick = 0;
    bool _updateBusy = false;
    bool _updatePromptOpen = false;
    bool _hasUpdateAvailable = false;
    std::wstring _latestTag;
    std::wstring _latestDownloadUrl;
    std::wstring _latestHtmlUrl;
    std::vector<std::wstring> _recentCaretLogs;

    void ShowTrayBalloon(const std::wstring& title, const std::wstring& info) {
        if (!_nid.hWnd) return;
        _nid.uFlags = NIF_INFO;
        _nid.dwInfoFlags = NIIF_INFO;
        wcsncpy_s(_nid.szInfoTitle, title.c_str(), _TRUNCATE);
        wcsncpy_s(_nid.szInfo, info.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &_nid);
        _nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    }

    void PromptAndStartUpdate() {
        if (_updateBusy || _updatePromptOpen || !_hasUpdateAvailable || _latestDownloadUrl.empty()) return;
        _updatePromptOpen = true;
        std::wstring msg = L"偵測到 GitHub 有新版本！\r\n\r\n"
                           L"目前版本：" + std::wstring(SHP_VERSION_STR) + L"\r\n"
                           L"最新版本：" + _latestTag + L"\r\n\r\n"
                           L"是否立即下載並自動更新重新啟動？";
        int ans = MessageBoxW(nullptr, msg.c_str(), L"智慧手寫板 C++ - 軟體更新",
                              MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
        _updatePromptOpen = false;
        if (ans == IDYES) {
            if (Updater::DownloadAndStageAsync(_hwnd, _latestDownloadUrl)) {
                _updateBusy = true;
                ShowTrayBalloon(L"正在下載更新 " + _latestTag, L"下載完成後將自動覆寫並重新啟動，請稍候...");
            }
        }
    }

    std::wstring ApplyOutputScript(const std::wstring& s) const {
        if (_outputScript == 1) return PhraseEngine::ConvertChineseScript(s, true);
        if (_outputScript == 2) return PhraseEngine::ConvertChineseScript(s, false);
        return s;
    }

    void AppendContext(const std::wstring& s) {
        if (s.empty()) return;
        _contextBuf += s;
        if (_contextBuf.size() > 8) {
            _contextBuf = _contextBuf.substr(_contextBuf.size() - 8);
        }
    }

    void PopContextChars(size_t n) {
        if (n >= _contextBuf.size()) _contextBuf.clear();
        else _contextBuf.resize(_contextBuf.size() - n);
    }

    std::vector<std::wstring> QueryContextRelated() const {
        if (_contextBuf.empty()) return {};
        std::vector<std::wstring> rel = _phrases.QueryRelated(_contextBuf, 8);
        if (_outputScript == 0) return rel;
        std::vector<std::wstring> conv;
        conv.reserve(rel.size());
        for (const auto& item : rel) {
            std::wstring c = ApplyOutputScript(item);
            if (!c.empty() && std::find(conv.begin(), conv.end(), c) == conv.end()) {
                conv.push_back(std::move(c));
            }
        }
        return conv;
    }

    void RecordCaretLog(const CaretInfo& ci) {
        std::wstring entry = (ci.canType ? L"[可輸入] " : L"[阻擋] ") + ci.debugDetail;
        _recentCaretLogs.push_back(std::move(entry));
        if (_recentCaretLogs.size() > 6) {
            _recentCaretLogs.erase(_recentCaretLogs.begin());
        }
    }

    void StartInstallHandwritingPack(const std::wstring& langTag) {
        if (_langInstallRunning) return;
        _langInstallRunning = true;
        _pendingInstallLang = langTag;
        bool isZhCn = (langTag == L"zh-CN");
        std::wstring params = L"-NoProfile -ExecutionPolicy Bypass -Command \""
                              L"Write-Host '正在從 Windows 官方安裝" + std::wstring(isZhCn ? L"簡體中文" : L"繁體中文") +
                              L"語言與手寫辨識器 (需要網路連線)...'; "
                              L"dism /Online /Add-Capability /CapabilityName:Language.Basic~~~" + langTag + L"~0.0.1.0; "
                              L"dism /Online /Add-Capability /CapabilityName:Language.Handwriting~~~" + langTag + L"~0.0.1.0; "
                              L"$ec = $LASTEXITCODE; "
                              L"Write-Host ('完成，結束代碼: ' + $ec); "
                              L"exit $ec\"";

        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = L"runas";
        sei.lpFile = L"powershell.exe";
        sei.lpParameters = params.c_str();
        sei.nShow = SW_SHOW;

        if (!ShellExecuteExW(&sei) || !sei.hProcess) {
            _langInstallRunning = false;
            MessageBoxW(nullptr, L"已取消或無法取得系統管理員權限，未執行自動安裝。",
                        L"智慧手寫板 C++", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
            return;
        }

        HANDLE hProc = sei.hProcess;
        HWND notify = _hwnd;
        std::thread([hProc, notify]() {
            WaitForSingleObject(hProc, INFINITE);
            DWORD code = 1;
            GetExitCodeProcess(hProc, &code);
            CloseHandle(hProc);
            if (notify && IsWindow(notify)) {
                PostMessageW(notify, WM_SHP_LANG_INSTALLED, static_cast<WPARAM>(code), 0);
            }
        }).detach();
    }

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        HostApp* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<HostApp*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->_hwnd = hwnd;
        } else {
            self = reinterpret_cast<HostApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }
        return self ? self->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
    }

    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;

        case WM_DPICHANGED: {
            _dpi = static_cast<float>(LOWORD(wp));
            const auto* suggested = reinterpret_cast<const RECT*>(lp);
            int pxW = WindowWidthPx();
            int pxH = WindowHeightPx();
            SetWindowPos(hwnd, HWND_TOPMOST, suggested->left, suggested->top, pxW, pxH, SWP_NOACTIVATE | SWP_NOZORDER);
            _presenter.Resize(static_cast<uint32_t>(pxW), static_cast<uint32_t>(pxH), EffectiveDpi());
            RenderFrame();
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            EndPaint(hwnd, &ps);
            RenderFrame();
            return 0;
        }

        case WM_LBUTTONDOWN:
            OnMouseDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_MOUSEMOVE:
            OnMouseMove(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_LBUTTONUP:
            OnMouseUp(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;

        case WM_MOUSELEAVE: {
            _mouseInside = false;
            bool needRender = (_lastHoverKind != HitKind::None || _lastHoverIndex != -1);
            _lastHoverKind = HitKind::None;
            _lastHoverIndex = -1;
            _overlay.SetHover(HitKind::None, -1);
            if (needRender && _visible) RenderFrame();
            RestartIdleTimer();
            return 0;
        }

        case WM_TIMER:
            if (wp == kTimerRecog) {
                KillTimer(hwnd, kTimerRecog);
                TriggerRecognition();
            } else if (wp == kTimerIdleHide) {
                if (_idleHideMs <= 0 || !_visible || _isPenDown || _isMouseDrawing || _dragging || _resizing || !_state.strokes.empty()) {
                    return 0;
                }
                POINT cur{};
                GetCursorPos(&cur);
                RECT wr{};
                bool cursorInWin = (_hwnd && GetWindowRect(_hwnd, &wr) && PtInRect(&wr, cur) != FALSE);
                if (cursorInWin) {
                    ULONGLONG hoverTimeout = static_cast<ULONGLONG>(std::max(_idleHideMs * 3, 25000));
                    if (GetTickCount64() - _lastHoverActivityTick < hoverTimeout) {
                        SetTimer(hwnd, kTimerIdleHide, 2000, nullptr);
                        return 0;
                    }
                }
                KillTimer(hwnd, kTimerIdleHide);
                HideWindow();
            } else if (wp == kTimerStartupUpdate) {
                KillTimer(hwnd, kTimerStartupUpdate);
                if (!_updateBusy && !_updatePromptOpen) {
                    _updateBusy = Updater::CheckLatestAsync(_hwnd, SHP_VERSION_STR, SHP_GITHUB_REPO, false);
                }
            }
            return 0;

        case WM_SHP_HID_PACKET: {
            std::vector<PenPacket> batch = _tablet.DrainPackets();
            if (!batch.empty()) {
                HandleTabletBatch(batch);
            }
            return 0;
        }

        case WM_SHP_HID_CONN:
            _state.tabletConnected = (wp != 0);
            _state.deviceInfo = _tablet.ConnectedDeviceInfo();
            UpdateTrayTooltip();
            if (_visible) RenderFrame();
            return 0;

        case WM_SHP_RECOG_DONE: {
            auto* payload = reinterpret_cast<RecogResultPayload*>(lp);
            if (payload) {
                HandleRecogResult(*payload);
                delete payload;
            }
            return 0;
        }

        case WM_SHP_NEXT_CAND:
            CycleCandidate(+1);
            return 0;

        case WM_SHP_PREV_CAND:
            CycleCandidate(-1);
            return 0;

        case WM_SHP_CONFIRM_CAND:
            ConfirmSelection(true);
            return 0;

        case WM_SHP_CANCEL_CAND:
            CancelSelection();
            return 0;

        case WM_SHP_PASS_CONFIRM:
            ConfirmSelection(false);
            return 0;

        case WM_SHP_PICK_CAND:
            SelectCandidateAt(static_cast<int>(wp), false);
            return 0;

        case WM_SHP_OUTSIDE_INTERACT:
            if (!_visible || _isPenDown || _isMouseDrawing || _dragging || _resizing) return 0;
            if (GetTickCount64() - _shownTick < 150) return 0;
            _lastOutsideHideTick = GetTickCount64();
            HideWindow();
            return 0;

        case WM_SHP_CHECK_LANG:
            if (!_recognizer.HasTraditionalChinese() && !_langInstallRunning) {
                int ans = MessageBoxW(
                    nullptr,
                    L"系統尚未安裝「Microsoft 中文(繁體)手寫辨識器」，目前無法辨識繁體中文手寫。\r\n\r\n"
                    L"是否立即自動從 Windows 官方下載並安裝？（需要網路連線與系統管理員權限）",
                    L"智慧手寫板 C++ - 缺少繁體中文辨識器",
                    MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
                if (ans == IDYES) {
                    StartInstallHandwritingPack(L"zh-TW");
                }
            }
            return 0;

        case WM_SHP_LANG_INSTALLED: {
            _langInstallRunning = false;
            DWORD exitCode = static_cast<DWORD>(wp);
            _recognizer.Reload();
            bool wantZhCn = (_pendingInstallLang == L"zh-CN");
            std::vector<std::wstring> recs = _recognizer.GetRecognizerNames();
            for (const auto& name : recs) {
                bool match = wantZhCn
                    ? (name.find(L"簡體") != std::wstring::npos || name.find(L"简体") != std::wstring::npos ||
                       name.find(L"Simplified") != std::wstring::npos || name.find(L"zh-CN") != std::wstring::npos)
                    : (name.find(L"繁體") != std::wstring::npos || name.find(L"Traditional") != std::wstring::npos);
                if (match) {
                    _recognizer.SetRecognizer(name);
                    _preferredRecognizer = name;
                    break;
                }
            }
            _state.recognizerShort = ShortenRecognizerName(_recognizer.ActiveRecognizerName());
            SaveSettings();
            if (_visible) RenderFrame();
            bool hasTarget = wantZhCn ? _recognizer.HasSimplifiedChinese() : _recognizer.HasTraditionalChinese();
            if (exitCode == 0 && hasTarget) {
                std::wstring okMsg = std::wstring(wantZhCn ? L"「Microsoft 中文(簡體)手寫辨識器」" : L"「Microsoft 中文(繁體)手寫辨識器」") +
                                     L"已安裝完成！\r\n目前使用辨識器：" + _recognizer.ActiveRecognizerName();
                MessageBoxW(nullptr, okMsg.c_str(), L"智慧手寫板 C++", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
            } else {
                wchar_t buf[512]{};
                swprintf_s(buf,
                           L"自動安裝未完成 (結束代碼：%lu)。\r\n"
                           L"請確認網路連線正常，或前往 Windows「設定 → 時間與語言 → 語言與地區 → %ls → 手寫」手動下載安裝。",
                           static_cast<unsigned long>(exitCode),
                           wantZhCn ? L"中文(簡體)" : L"中文(繁體)");
                MessageBoxW(nullptr, buf, L"智慧手寫板 C++ - 安裝提示", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
            }
            return 0;
        }

        case WM_SHP_UPDATE_CHECKED: {
            auto* res = reinterpret_cast<UpdateCheckResult*>(lp);
            _updateBusy = false;
            if (res) {
                if (res->ok && res->hasUpdate) {
                    _hasUpdateAvailable = true;
                    _latestTag = res->latestTag;
                    _latestDownloadUrl = res->downloadUrl;
                    _latestHtmlUrl = res->htmlUrl;
                    if (res->manual) {
                        PromptAndStartUpdate();
                    } else {
                        ShowTrayBalloon(
                            L"智慧手寫板有新版本 " + _latestTag,
                            L"目前版本 " SHP_VERSION_STR L"，請在右下角圖示按右鍵點選立即更新。");
                    }
                } else if (res->manual) {
                    _updatePromptOpen = true;
                    if (res->ok) {
                        std::wstring upToDate = L"目前已是最新版本 (" + std::wstring(SHP_VERSION_STR) + L")！";
                        MessageBoxW(nullptr, upToDate.c_str(), L"智慧手寫板 C++ - 檢查更新",
                                    MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
                    } else {
                        std::wstring errMsg = L"檢查更新失敗：" + res->errorMsg;
                        MessageBoxW(nullptr, errMsg.c_str(), L"智慧手寫板 C++ - 檢查更新",
                                    MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
                    }
                    _updatePromptOpen = false;
                }
                delete res;
            }
            return 0;
        }

        case WM_SHP_UPDATE_DOWNLOADED: {
            auto* res = reinterpret_cast<UpdateDownloadResult*>(lp);
            _updateBusy = false;
            if (res) {
                if (res->ok) {
                    if (Updater::LaunchApplyUpdateAndPrepareExit(res->stageDir, GetExePath(), GetCurrentProcessId())) {
                        delete res;
                        PostQuitMessage(0);
                        return 0;
                    } else {
                        MessageBoxW(nullptr, L"無法啟動自動更新覆寫程式（請確認權限）。",
                                    L"智慧手寫板 C++ - 更新失敗", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
                    }
                } else {
                    std::wstring msg = L"下載或驗證更新失敗：" + res->errorMsg;
                    if (!_latestHtmlUrl.empty()) {
                        msg += L"\r\n\r\n是否改為開啟瀏覽器前往 GitHub Release 頁面手動下載？";
                        if (MessageBoxW(nullptr, msg.c_str(), L"智慧手寫板 C++ - 更新失敗",
                                        MB_YESNO | MB_ICONWARNING | MB_SETFOREGROUND) == IDYES) {
                            ShellExecuteW(nullptr, L"open", _latestHtmlUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                        }
                    } else {
                        MessageBoxW(nullptr, msg.c_str(), L"智慧手寫板 C++ - 更新失敗",
                                    MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
                    }
                }
                delete res;
            }
            return 0;
        }

        case WM_SHP_TRAY:
            if (LOWORD(lp) == WM_LBUTTONUP) {
                if (!_visible && (GetTickCount64() - _lastOutsideHideTick < 400)) {
                    return 0;
                }
                if (_visible) HideWindow();
                else ShowNearCaretOrBottomRight();
            } else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) {
                ShowTrayContextMenu();
            }
            return 0;

        case WM_COMMAND:
            HandleMenuCommand(LOWORD(wp));
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    float EffectiveDpi() const {
        return _dpi * _uiScale;
    }

    int WindowWidthPx() const {
        return static_cast<int>(std::lround(UiOverlay::kLogicalWidth * EffectiveDpi() / 96.0f));
    }

    int WindowHeightPx() const {
        return static_cast<int>(std::lround(UiOverlay::kLogicalHeight * EffectiveDpi() / 96.0f));
    }

    float PxToDip(int px) const {
        return static_cast<float>(px) * 96.0f / EffectiveDpi();
    }

    void ApplyScale(float newScale, bool persist) {
        if (!_hwnd) return;
        HMONITOR mon = MonitorFromWindow(_hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(MONITORINFO);
        GetMonitorInfoW(mon, &mi);

        int maxW = std::max(280, static_cast<int>(mi.rcWork.right - mi.rcWork.left - 16));
        int maxH = std::max(220, static_cast<int>(mi.rcWork.bottom - mi.rcWork.top - 16));
        float maxScale = std::min(static_cast<float>(maxW) / (UiOverlay::kLogicalWidth * _dpi / 96.0f),
                                  static_cast<float>(maxH) / (UiOverlay::kLogicalHeight * _dpi / 96.0f));
        float clamped = std::max(0.80f, std::min({2.20f, maxScale, newScale}));
        if (std::fabs(clamped - _uiScale) < 0.005f) {
            if (persist) SaveSettings();
            return;
        }
        _uiScale = clamped;
        int pxW = WindowWidthPx();
        int pxH = WindowHeightPx();

        RECT wr{};
        GetWindowRect(_hwnd, &wr);
        int x = std::max<int>(mi.rcWork.left + 8, std::min<int>(wr.left, mi.rcWork.right - pxW - 8));
        int y = std::max<int>(mi.rcWork.top + 8, std::min<int>(wr.top, mi.rcWork.bottom - pxH - 8));

        SetWindowPos(_hwnd, HWND_TOPMOST, x, y, pxW, pxH, SWP_NOACTIVATE | SWP_NOZORDER);
        _presenter.Resize(static_cast<uint32_t>(pxW), static_cast<uint32_t>(pxH), EffectiveDpi());
        RenderFrame();
        RestartIdleTimer();
        if (persist) SaveSettings();
    }

    void RenderFrame() {
        if (_presenter.BeginDraw()) {
            _overlay.Render(_presenter, _state);
            _presenter.EndDraw();
        }
    }

    void ShowAtPoint(int xPx, int yPx) {
        if (!_hwnd) return;
        int pxW = WindowWidthPx();
        int pxH = WindowHeightPx();

        POINT pt{xPx, yPx};
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(MONITORINFO);
        GetMonitorInfoW(mon, &mi);

        int x = std::max<int>(mi.rcWork.left + 8, std::min<int>(xPx, mi.rcWork.right - pxW - 8));
        int y = std::max<int>(mi.rcWork.top + 8, std::min<int>(yPx, mi.rcWork.bottom - pxH - 8));

        SetWindowPos(_hwnd, HWND_TOPMOST, x, y, pxW, pxH, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        _visible = true;
        _shownTick = GetTickCount64();
        _lastHoverActivityTick = _shownTick;
        {
            HWND fg = GetForegroundWindow();
            if (fg) {
                DWORD pid = 0;
                GetWindowThreadProcessId(fg, &pid);
                if (pid == GetCurrentProcessId()) fg = nullptr;
            }
            InputInjector::SetOverlayVisible(true, fg);
        }
        RenderFrame();
        RestartIdleTimer();
    }

    void ShowNearBottomRight() {
        RECT wa{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        int pxW = WindowWidthPx();
        int pxH = WindowHeightPx();
        ShowAtPoint(wa.right - pxW - 16, wa.bottom - pxH - 16);
    }

    void ShowNearCaretOrBottomRight() {
        CaretInfo ci = _caretDetector.Detect(_hwnd);
        if (ci.canType) {
            ShowNearCaretRect(ci);
        } else {
            ShowNearBottomRight();
        }
    }

    void ShowNearCaretRect(const CaretInfo& ci) {
        int pxW = WindowWidthPx();
        int pxH = WindowHeightPx();

        POINT anchor{ci.rect.left, ci.rect.bottom};
        HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(MONITORINFO);
        GetMonitorInfoW(mon, &mi);

        int x = ci.rect.left;
        int y = ci.rect.bottom + 10;

        if (!ci.hasExactRect && (ci.rect.bottom - ci.rect.top) > 140) {
            x = ci.rect.right - pxW - 16;
            y = ci.rect.bottom - pxH - 16;
        } else {
            if (y + pxH > mi.rcWork.bottom - 8) {
                int aboveY = ci.rect.top - pxH - 10;
                if (aboveY >= mi.rcWork.top + 8) {
                    y = aboveY;
                } else {
                    y = mi.rcWork.bottom - pxH - 8;
                }
            }
            if (x + pxW > mi.rcWork.right - 8) {
                x = mi.rcWork.right - pxW - 8;
            }
            if (x < mi.rcWork.left + 8) x = mi.rcWork.left + 8;
        }

        ShowAtPoint(x, y);
    }

    void HideWindow() {
        KillTimer(_hwnd, kTimerRecog);
        KillTimer(_hwnd, kTimerIdleHide);
        _mouseInside = false;
        _suppressCurrentStroke = false;
        _lastHoverKind = HitKind::None;
        _lastHoverIndex = -1;
        _overlay.SetHover(HitKind::None, -1);
        _contextBuf.clear();
        InputInjector::SetOverlayVisible(false, nullptr);
        ConfirmSelection(false);
        ShowWindow(_hwnd, SW_HIDE);
        _visible = false;
    }

    void RestartIdleTimer() {
        KillTimer(_hwnd, kTimerIdleHide);
        if (_idleHideMs > 0 && _visible) {
            SetTimer(_hwnd, kTimerIdleHide, static_cast<UINT>(_idleHideMs), nullptr);
        }
    }

    void HandleTabletBatch(const std::vector<PenPacket>& batch) {
        bool dirty = false;
        bool wasPenDown = _isPenDown;
        float cw = UiOverlay::kCanvasRight - UiOverlay::kCanvasLeft;
        float ch = UiOverlay::kCanvasBottom - UiOverlay::kCanvasTop;
        float boxH = ch - 8.0f;
        float boxW = std::min(cw - 8.0f, boxH * 1.15f);
        float boxLeft = UiOverlay::kCanvasLeft + (cw - boxW) * 0.5f;
        float boxTop = UiOverlay::kCanvasTop + (ch - boxH) * 0.5f;

        for (const auto& pkt : batch) {
            if (pkt.penDown) {
                if (_suppressCurrentStroke) {
                    continue;
                }
                if (!_isPenDown && _state.strokes.empty()) {
                    if (_caretGateEnabled) {
                        CaretInfo ci = _caretDetector.Detect(_hwnd);
                        RecordCaretLog(ci);
                        if (!ci.canType) {
                            _suppressCurrentStroke = true;
                            continue;
                        }
                        ShowNearCaretRect(ci);
                    } else if (!_visible) {
                        ShowNearCaretOrBottomRight();
                    }
                }

                float fx = boxLeft + (static_cast<float>(pkt.rawX) / std::max(pkt.maxX, 1)) * boxW;
                float fy = boxTop + (static_cast<float>(pkt.rawY) / std::max(pkt.maxY, 1)) * boxH;
                fx = std::max(UiOverlay::kCanvasLeft + 2.0f, std::min(UiOverlay::kCanvasRight - 2.0f, fx));
                fy = std::max(UiOverlay::kCanvasTop + 2.0f, std::min(UiOverlay::kCanvasBottom - 2.0f, fy));
                if (AddStrokePoint(fx, fy, true, true)) {
                    dirty = true;
                }
            } else {
                _suppressCurrentStroke = false;
                EndStroke();
            }
        }

        if (_isPenDown) {
            if (!wasPenDown) {
                KillTimer(_hwnd, kTimerRecog);
            }
            RestartIdleTimer();
        }
        if (dirty && _visible) {
            RenderFrame();
        }
    }

    bool AddStrokePoint(float dipX, float dipY, bool startNewAllowed, bool deferRender = false) {
        if (!deferRender) {
            KillTimer(_hwnd, kTimerRecog);
            RestartIdleTimer();
        }

        if (!_isPenDown && startNewAllowed) {
            if (_state.selectionActive) {
                ConfirmSelection(false);
            }
            _isPenDown = true;
            _state.strokes.emplace_back();
            _state.strokes.back().push_back(InkPoint{dipX, dipY});
            _state.hintText = L"書寫中...";
            if (!deferRender) RenderFrame();
            return true;
        }

        if (_isPenDown && !_state.strokes.empty()) {
            auto& cur = _state.strokes.back();
            const auto& last = cur.back();
            float dx = dipX - last.x;
            float dy = dipY - last.y;
            if (dx * dx + dy * dy >= 2.25f) {
                cur.push_back(InkPoint{dipX, dipY});
                if (!deferRender) RenderFrame();
                return true;
            }
        }
        return false;
    }

    void EndStroke() {
        if (!_isPenDown) return;
        _isPenDown = false;
        KillTimer(_hwnd, kTimerRecog);
        SetTimer(_hwnd, kTimerRecog, static_cast<UINT>(_recogDelayMs), nullptr);
        RestartIdleTimer();
    }

    void TriggerRecognition() {
        if (_state.strokes.empty()) return;
        std::vector<std::vector<InkPoint>> normalized;
        normalized.reserve(_state.strokes.size());
        for (const auto& s : _state.strokes) {
            std::vector<InkPoint> ns;
            ns.reserve(s.size());
            for (const auto& p : s) {
                ns.push_back(InkPoint{p.x - UiOverlay::kCanvasLeft, p.y - UiOverlay::kCanvasTop});
            }
            normalized.push_back(std::move(ns));
        }
        ++_recogGen;
        _recognizer.RequestRecognize(_recogGen, normalized);
    }

    void HandleRecogResult(const RecogResultPayload& payload) {
        if (payload.generation != _recogGen || _isPenDown || _state.strokes.empty()) return;

        if (!payload.errorMsg.empty()) {
            _state.hintText = L"辨識錯誤：" + payload.errorMsg;
            RenderFrame();
            return;
        }

        if (payload.candidates.empty()) {
            _state.hintText = L"無法辨識此筆畫，請重寫或按清除";
            RenderFrame();
            return;
        }

        std::vector<std::wstring> converted;
        converted.reserve(payload.candidates.size());
        for (const auto& c : payload.candidates) {
            std::wstring out = ApplyOutputScript(c);
            if (!out.empty() && std::find(converted.begin(), converted.end(), out) == converted.end()) {
                converted.push_back(std::move(out));
            }
        }
        if (converted.empty()) {
            _state.hintText = L"無法辨識此筆畫，請重寫或按清除";
            RenderFrame();
            return;
        }

        _state.candidates = std::move(converted);
        _state.strokes.clear();

        // 新注音-style immediate insert + 1~9 / ↑↓←→ selection + Related Phrases!
        const std::wstring& top = _state.candidates[0];
        if (!_lastConfirmedText.empty()) {
            _phrases.LearnAssociation(_lastConfirmedText, top);
        }
        _targetFgHwnd = GetForegroundWindow();
        InputInjector::SendText(top);
        _lastInsertedLen = CountCodePoints(top);
        _lastInsertedWchars = top.size();
        _lastConfirmedText = top;
        AppendContext(top);

        _state.selectionActive = true;
        _state.selectedCandIndex = 0;
        _state.relatedPhrases = QueryContextRelated();
        _state.hintText = L"已送出「" + top + L"」  1~9 / ↑↓←→ 選字 · Enter 確認 · Esc 取消";

        InputInjector::SetOverlayVisible(true, _targetFgHwnd);
        InputInjector::SetSelectionActive(true, static_cast<int>(_state.candidates.size()), _targetFgHwnd);
        RenderFrame();
        RestartIdleTimer();
    }

    void CycleCandidate(int delta) {
        if (!_state.selectionActive || _state.candidates.empty()) return;
        int n = static_cast<int>(_state.candidates.size());
        int nextIdx = (_state.selectedCandIndex + delta + n) % n;
        SelectCandidateAt(nextIdx, false);
    }

    void SelectCandidateAt(int idx, bool confirmAfter = false) {
        if (idx < 0 || idx >= static_cast<int>(_state.candidates.size())) return;
        if (_state.selectionActive && idx == _state.selectedCandIndex && !confirmAfter) {
            RestartIdleTimer();
            return;
        }
        const std::wstring& chosen = _state.candidates[static_cast<size_t>(idx)];

        if (_state.selectionActive && _lastInsertedLen > 0) {
            InputInjector::SendBackspace(_lastInsertedLen);
            PopContextChars(_lastInsertedWchars);
            InputInjector::SendText(chosen);
        } else {
            _targetFgHwnd = GetForegroundWindow();
            InputInjector::SendText(chosen);
            _state.selectionActive = true;
        }

        _lastInsertedLen = CountCodePoints(chosen);
        _lastInsertedWchars = chosen.size();
        _lastConfirmedText = chosen;
        AppendContext(chosen);
        _state.selectedCandIndex = idx;
        _state.relatedPhrases = QueryContextRelated();

        if (confirmAfter) {
            _state.selectionActive = false;
            _lastInsertedLen = 0;
            _lastInsertedWchars = 0;
            _targetFgHwnd = nullptr;
            InputInjector::SetSelectionActive(false, 0, nullptr);
            _state.hintText = L"已選取「" + chosen + L"」（可點選相關字詞或繼續寫下一字）";
        } else {
            InputInjector::SetSelectionActive(true, static_cast<int>(_state.candidates.size()), _targetFgHwnd);
            _state.hintText = L"已選取「" + chosen + L"」  可再按 1~9 / ↑↓←→ 改字 · Enter 確認 · Esc 取消";
        }
        RenderFrame();
        RestartIdleTimer();
    }

    void ConfirmSelection(bool showHint) {
        if (!_state.selectionActive) return;
        _state.selectionActive = false;
        _lastInsertedLen = 0;
        _lastInsertedWchars = 0;
        _targetFgHwnd = nullptr;
        InputInjector::SetSelectionActive(false, 0, nullptr);
        if (showHint && !_lastConfirmedText.empty()) {
            _state.hintText = L"已確認「" + _lastConfirmedText + L"」（可點選相關字詞或繼續寫下一字）";
            RenderFrame();
        }
    }

    void CancelSelection() {
        if (!_state.selectionActive) return;
        if (_lastInsertedLen > 0) {
            InputInjector::SendBackspace(_lastInsertedLen);
            PopContextChars(_lastInsertedWchars);
        }
        _state.selectionActive = false;
        _lastInsertedLen = 0;
        _lastInsertedWchars = 0;
        _targetFgHwnd = nullptr;
        _state.selectedCandIndex = -1;
        _state.candidates.clear();
        _state.relatedPhrases = QueryContextRelated();
        _state.hintText = L"已取消，請重新書寫";
        InputInjector::SetSelectionActive(false, 0, nullptr);
        RenderFrame();
        RestartIdleTimer();
    }

    void CommitRelatedPhrase(const std::wstring& phrase) {
        if (phrase.empty()) return;
        ConfirmSelection(false);
        std::wstring outPhrase = ApplyOutputScript(phrase);
        if (!_lastConfirmedText.empty()) {
            _phrases.LearnAssociation(_lastConfirmedText, outPhrase);
        }
        InputInjector::SendText(outPhrase);
        _lastConfirmedText = outPhrase;
        AppendContext(outPhrase);
        _state.relatedPhrases = QueryContextRelated();
        _state.hintText = L"已接續送出「" + outPhrase + L"」";
        RenderFrame();
        RestartIdleTimer();
    }

    void ClearCanvas() {
        KillTimer(_hwnd, kTimerRecog);
        ++_recogGen;
        _isPenDown = false;
        _isMouseDrawing = false;
        _suppressCurrentStroke = false;
        _state.strokes.clear();
        _state.hintText = L"已清除，請書寫";
        RenderFrame();
        RestartIdleTimer();
    }

    void OnMouseDown(int xPx, int yPx) {
        _mouseInside = true;
        _lastHoverActivityTick = GetTickCount64();
        RestartIdleTimer();
        float dipX = PxToDip(xPx);
        float dipY = PxToDip(yPx);
        HitTarget ht = _overlay.HitTest(dipX, dipY, _state, _presenter);

        switch (ht.kind) {
        case HitKind::HeaderDrag:
            _dragging = true;
            GetCursorPos(&_dragStartCursor);
            {
                RECT wr{};
                GetWindowRect(_hwnd, &wr);
                _dragStartWin = POINT{wr.left, wr.top};
            }
            SetCapture(_hwnd);
            break;
        case HitKind::ScaleDown:
            ApplyScale(_uiScale - 0.15f, true);
            break;
        case HitKind::ScaleUp:
            ApplyScale(_uiScale + 0.15f, true);
            break;
        case HitKind::ResizeGrip:
            _resizing = true;
            GetCursorPos(&_resizeStartCursor);
            _resizeStartScale = _uiScale;
            SetCapture(_hwnd);
            break;
        case HitKind::ToggleCaretGate:
            _caretGateEnabled = !_caretGateEnabled;
            _state.caretGateEnabled = _caretGateEnabled;
            SaveSettings();
            RenderFrame();
            break;
        case HitKind::HideWindow:
            HideWindow();
            break;
        case HitKind::Candidate:
            if (!ht.text.empty()) SelectCandidateAt(ht.index);
            break;
        case HitKind::Phrase:
            if (!ht.text.empty()) CommitRelatedPhrase(ht.text);
            break;
        case HitKind::Canvas:
            _isMouseDrawing = true;
            SetCapture(_hwnd);
            AddStrokePoint(dipX, dipY, true);
            break;
        case HitKind::ActionClear:
            ClearCanvas();
            break;
        case HitKind::ActionBackspace:
            ConfirmSelection(false);
            PopContextChars(1);
            InputInjector::SendBackspace(1);
            RestartIdleTimer();
            break;
        case HitKind::ActionSpace:
            ConfirmSelection(false);
            _contextBuf.clear();
            InputInjector::SendVirtualKey(VK_SPACE);
            RestartIdleTimer();
            break;
        case HitKind::ActionEnter:
            ConfirmSelection(false);
            _contextBuf.clear();
            InputInjector::SendVirtualKey(VK_RETURN);
            RestartIdleTimer();
            break;
        case HitKind::Punctuation:
            ConfirmSelection(false);
            _contextBuf.clear();
            InputInjector::SendText(ht.text);
            _state.hintText = L"已送出「" + ht.text + L"」";
            RenderFrame();
            RestartIdleTimer();
            break;
        default:
            break;
        }
    }

    void OnMouseMove(int xPx, int yPx) {
        _mouseInside = true;
        _lastHoverActivityTick = GetTickCount64();
        if (_dragging) {
            POINT cur{};
            GetCursorPos(&cur);
            int nx = _dragStartWin.x + (cur.x - _dragStartCursor.x);
            int ny = _dragStartWin.y + (cur.y - _dragStartCursor.y);
            SetWindowPos(_hwnd, HWND_TOPMOST, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
            return;
        }
        if (_resizing) {
            POINT cur{};
            GetCursorPos(&cur);
            int dx = cur.x - _resizeStartCursor.x;
            int dy = cur.y - _resizeStartCursor.y;
            float baseW = UiOverlay::kLogicalWidth * _dpi / 96.0f;
            float baseH = UiOverlay::kLogicalHeight * _dpi / 96.0f;
            float deltaScale = 0.5f * (static_cast<float>(dx) / std::max(baseW, 1.0f) +
                                       static_cast<float>(dy) / std::max(baseH, 1.0f));
            ApplyScale(_resizeStartScale + deltaScale, false);
            SetCursor(LoadCursorW(nullptr, IDC_SIZENWSE));
            return;
        }

        float dipX = PxToDip(xPx);
        float dipY = PxToDip(yPx);
        if (_isMouseDrawing) {
            float cx = std::max(UiOverlay::kCanvasLeft + 2.0f, std::min(UiOverlay::kCanvasRight - 2.0f, dipX));
            float cy = std::max(UiOverlay::kCanvasTop + 2.0f, std::min(UiOverlay::kCanvasBottom - 2.0f, dipY));
            AddStrokePoint(cx, cy, false);
            return;
        }

        HitTarget ht = _overlay.HitTest(dipX, dipY, _state, _presenter);
        SetCursor(LoadCursorW(nullptr, (ht.kind == HitKind::ResizeGrip) ? IDC_SIZENWSE : IDC_ARROW));
        TRACKMOUSEEVENT tme{sizeof(TRACKMOUSEEVENT), TME_LEAVE, _hwnd, 0};
        TrackMouseEvent(&tme);
        if (ht.kind != _lastHoverKind || ht.index != _lastHoverIndex) {
            _lastHoverKind = ht.kind;
            _lastHoverIndex = ht.index;
            _overlay.SetHover(ht.kind, ht.index);
            RenderFrame();
        }
    }

    void OnMouseUp(int, int) {
        if (_dragging) {
            _dragging = false;
            ReleaseCapture();
        }
        if (_resizing) {
            _resizing = false;
            ReleaseCapture();
            SaveSettings();
        }
        if (_isMouseDrawing) {
            _isMouseDrawing = false;
            ReleaseCapture();
            EndStroke();
        }
    }

    void InitTrayIcon() {
        _trayHIcon = static_cast<HICON>(LoadImageW(_hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                                   LR_DEFAULTCOLOR));
        if (!_trayHIcon) {
            _trayHIcon = CreatePenTrayIcon();
        }
        _nid.cbSize = sizeof(NOTIFYICONDATAW);
        _nid.hWnd = _hwnd;
        _nid.uID = kTrayIconId;
        _nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        _nid.uCallbackMessage = WM_SHP_TRAY;
        _nid.hIcon = _trayHIcon;
        wcscpy_s(_nid.szTip, L"智慧手寫板 C++ " SHP_VERSION_STR L"（常駐右下角，有輸入游標時自動彈出）");
        Shell_NotifyIconW(NIM_ADD, &_nid);
    }

    void UpdateTrayTooltip() {
        std::wstring tip = _state.tabletConnected
            ? (L"智慧手寫板 C++ " SHP_VERSION_STR L" - 已連線 " + _state.deviceInfo)
            : L"智慧手寫板 C++ " SHP_VERSION_STR L"（等待手寫板，左鍵開啟）";
        wcsncpy_s(_nid.szTip, tip.c_str(), _TRUNCATE);
        _nid.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &_nid);
    }

    void RemoveTrayIcon() {
        if (_nid.hWnd) {
            Shell_NotifyIconW(NIM_DELETE, &_nid);
            _nid.hWnd = nullptr;
        }
    }

    void ShowTrayContextMenu() {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, L"智慧手寫板 C++  " SHP_VERSION_STR);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCmdToggleShow, _visible ? L"隱藏手寫視窗" : L"顯示手寫視窗");
        AppendMenuW(menu, MF_STRING | (_caretGateEnabled ? MF_CHECKED : 0), kCmdToggleCaret, L"僅在可輸入游標時自動觸發");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        HMENU recMenu = CreatePopupMenu();
        std::vector<std::wstring> recs = _recognizer.GetRecognizerNames();
        std::wstring activeRec = _recognizer.ActiveRecognizerName();
        for (size_t i = 0; i < recs.size() && i < 20; ++i) {
            UINT flags = MF_STRING | (recs[i] == activeRec ? MF_CHECKED : 0);
            AppendMenuW(recMenu, flags, kCmdRecBase + static_cast<UINT>(i), recs[i].c_str());
        }
        AppendMenuW(recMenu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(recMenu, MF_STRING, kCmdInstallZhTw,
                    _recognizer.HasTraditionalChinese()
                        ? L"安裝繁體中文手寫辨識器 (已安裝)"
                        : L"安裝繁體中文手寫辨識器 (Windows 官方)...");
        AppendMenuW(recMenu, MF_STRING, kCmdInstallZhCn,
                    _recognizer.HasSimplifiedChinese()
                        ? L"安裝簡體中文手寫辨識器 (已安裝)"
                        : L"安裝簡體中文手寫辨識器 (Windows 官方)...");
        AppendMenuW(recMenu, MF_STRING, kCmdReloadRec, L"重新整理辨識語言清單");
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(recMenu), L"辨識語言");

        HMENU scriptMenu = CreatePopupMenu();
        const wchar_t* scriptLabels[] = {
            L"原樣輸出 (依目前辨識器)",
            L"一律轉為繁體中文 (寫簡出繁)",
            L"一律轉為簡體中文 (寫繁出簡)"
        };
        for (int i = 0; i < 3; ++i) {
            UINT flags = MF_STRING | (_outputScript == i ? MF_CHECKED : 0);
            AppendMenuW(scriptMenu, flags, kCmdScriptBase + static_cast<UINT>(i), scriptLabels[i]);
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(scriptMenu), L"輸出繁簡轉換");

        HMENU scaleMenu = CreatePopupMenu();
        struct ScaleOpt { const wchar_t* label; float s; } scaleOpts[] = {
            {L"小 (85%)", 0.85f},
            {L"標準 (100% 預設)", 1.00f},
            {L"稍大 (125%)", 1.25f},
            {L"大字體 (150% 長輩推薦)", 1.50f},
            {L"超大字體 (175%)", 1.75f},
            {L"特大字體 (200%)", 2.00f}
        };
        for (int i = 0; i < 6; ++i) {
            UINT flags = MF_STRING | (std::fabs(_uiScale - scaleOpts[i].s) < 0.04f ? MF_CHECKED : 0);
            AppendMenuW(scaleMenu, flags, kCmdScaleBase + static_cast<UINT>(i), scaleOpts[i].label);
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(scaleMenu), L"視窗大小 (字體縮放)");

        HMENU delayMenu = CreatePopupMenu();
        struct DelayOpt { const wchar_t* label; int ms; } delayOpts[] = {
            {L"快 (450 毫秒)", 450},
            {L"標準 (650 毫秒 預設)", 650},
            {L"慢 (900 毫秒 長輩推薦)", 900},
            {L"極慢 (1200 毫秒)", 1200}
        };
        for (int i = 0; i < 4; ++i) {
            UINT flags = MF_STRING | (_recogDelayMs == delayOpts[i].ms ? MF_CHECKED : 0);
            AppendMenuW(delayMenu, flags, kCmdDelayBase + static_cast<UINT>(i), delayOpts[i].label);
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(delayMenu), L"辨識等待時間");

        HMENU idleMenu = CreatePopupMenu();
        struct IdleOpt { const wchar_t* label; int ms; } opts[] = {
            {L"5 秒", 5000}, {L"8 秒 (預設)", 8000}, {L"15 秒", 15000}, {L"不自動隱藏", 0}
        };
        for (int i = 0; i < 4; ++i) {
            UINT flags = MF_STRING | (_idleHideMs == opts[i].ms ? MF_CHECKED : 0);
            AppendMenuW(idleMenu, flags, kCmdIdleBase + static_cast<UINT>(i), opts[i].label);
        }
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(idleMenu), L"閒置自動隱藏");

        AppendMenuW(menu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0), kCmdToggleAutoRun, L"開機自動啟動");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        if (_updateBusy || _updatePromptOpen) {
            AppendMenuW(menu, MF_STRING | MF_GRAYED, kCmdCheckUpdate, L"正在檢查／下載更新...");
        } else if (_hasUpdateAvailable) {
            std::wstring updLabel = L"發現新版本 " + _latestTag + L" — 點此立即更新！";
            AppendMenuW(menu, MF_STRING, kCmdCheckUpdate, updLabel.c_str());
        } else {
            AppendMenuW(menu, MF_STRING, kCmdCheckUpdate, L"檢查更新... (目前 " SHP_VERSION_STR L")");
        }
        AppendMenuW(menu, MF_STRING, kCmdDiag, L"硬體與游標診斷...");
        AppendMenuW(menu, MF_STRING, kCmdExit, L"結束");

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(_hwnd);
        TrackPopupMenu(menu, TPM_RIGHTALIGN | TPM_BOTTOMALIGN, pt.x, pt.y, 0, _hwnd, nullptr);
        DestroyMenu(menu);
    }

    void HandleMenuCommand(UINT id) {
        if (id == kCmdToggleShow) {
            if (_visible) HideWindow();
            else ShowNearCaretOrBottomRight();
        } else if (id == kCmdToggleCaret) {
            _caretGateEnabled = !_caretGateEnabled;
            _state.caretGateEnabled = _caretGateEnabled;
            SaveSettings();
            if (_visible) RenderFrame();
        } else if (id == kCmdToggleAutoRun) {
            SetAutoStart(!IsAutoStartEnabled());
        } else if (id == kCmdInstallZhTw) {
            if (_recognizer.HasTraditionalChinese()) {
                MessageBoxW(nullptr, L"系統已安裝「Microsoft 中文(繁體)手寫辨識器」。",
                            L"智慧手寫板 C++", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
            } else {
                StartInstallHandwritingPack(L"zh-TW");
            }
        } else if (id == kCmdInstallZhCn) {
            if (_recognizer.HasSimplifiedChinese()) {
                MessageBoxW(nullptr, L"系統已安裝「Microsoft 中文(簡體)手寫辨識器」。",
                            L"智慧手寫板 C++", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
            } else {
                StartInstallHandwritingPack(L"zh-CN");
            }
        } else if (id == kCmdReloadRec) {
            _recognizer.Reload();
            _state.recognizerShort = ShortenRecognizerName(_recognizer.ActiveRecognizerName());
            if (_visible) RenderFrame();
        } else if (id == kCmdCheckUpdate) {
            if (_updateBusy || _updatePromptOpen) return;
            if (_hasUpdateAvailable && !_latestDownloadUrl.empty()) {
                PromptAndStartUpdate();
            } else {
                _updateBusy = Updater::CheckLatestAsync(_hwnd, SHP_VERSION_STR, SHP_GITHUB_REPO, true);
            }
        } else if (id == kCmdDiag) {
            CaretInfo ci = _caretDetector.Detect(_hwnd);
            wchar_t hkBuf[96]{};
            if (InputInjector::IsHookInstalled()) {
                wcscpy_s(hkBuf, L"已啟用");
            } else {
                swprintf_s(hkBuf, L"失敗 (err=%lu)", static_cast<unsigned long>(InputInjector::LastHookError()));
            }
            std::wstring msg = L"程式版本：" SHP_VERSION_STR L"\r\n" +
                _tablet.GetDiagnostics() +
                L"\r\n鍵盤攔截 Hook：" + hkBuf +
                L"\r\n繁體中文手寫辨識器：" + (_recognizer.HasTraditionalChinese() ? L"已安裝" : L"未安裝") +
                L"\r\n簡體中文手寫辨識器：" + (_recognizer.HasSimplifiedChinese() ? L"已安裝" : L"未安裝") +
                L"\r\n相關字詞庫條目：" + std::to_wstring(_phrases.EntryCount()) +
                L"\r\n目前前景游標測試：" + (ci.canType ? (L"可輸入 (" + ci.source + L")") : L"目前無前景輸入游標") +
                L"\r\n細節：" + ci.debugDetail;
            if (!_recentCaretLogs.empty()) {
                msg += L"\r\n\r\n最近下筆偵測紀錄：";
                size_t start = (_recentCaretLogs.size() > 5) ? (_recentCaretLogs.size() - 5) : 0;
                for (size_t i = start; i < _recentCaretLogs.size(); ++i) {
                    msg += L"\r\n• " + _recentCaretLogs[i];
                }
            }
            MessageBoxW(nullptr, msg.c_str(), L"智慧手寫板 C++ - 診斷", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        } else if (id == kCmdExit) {
            PostQuitMessage(0);
        } else if (id >= kCmdScaleBase && id < kCmdScaleBase + 6) {
            const float scales[] = {0.85f, 1.00f, 1.25f, 1.50f, 1.75f, 2.00f};
            ApplyScale(scales[id - kCmdScaleBase], true);
        } else if (id >= kCmdScriptBase && id < kCmdScriptBase + 3) {
            _outputScript = static_cast<int>(id - kCmdScriptBase);
            SaveSettings();
        } else if (id >= kCmdDelayBase && id < kCmdDelayBase + 4) {
            const int delays[] = {450, 650, 900, 1200};
            _recogDelayMs = delays[id - kCmdDelayBase];
            SaveSettings();
        } else if (id >= kCmdIdleBase && id < kCmdIdleBase + 4) {
            const int vals[] = {5000, 8000, 15000, 0};
            _idleHideMs = vals[id - kCmdIdleBase];
            SaveSettings();
            RestartIdleTimer();
        } else if (id >= kCmdRecBase && id < kCmdRecBase + 20) {
            std::vector<std::wstring> recs = _recognizer.GetRecognizerNames();
            size_t idx = id - kCmdRecBase;
            if (idx < recs.size()) {
                _recognizer.SetRecognizer(recs[idx]);
                _preferredRecognizer = recs[idx];
                _state.recognizerShort = ShortenRecognizerName(recs[idx]);
                SaveSettings();
                if (_visible) RenderFrame();
            }
        }
    }

    void LoadSettings() {
        std::wstring path = GetAppDataDir() + L"\\settings.ini";
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD sz = GetFileSize(h, nullptr);
        if (sz == INVALID_FILE_SIZE || sz == 0 || sz > 65536) {
            CloseHandle(h);
            return;
        }
        std::string utf8(sz, '\0');
        DWORD readBytes = 0;
        ReadFile(h, &utf8[0], sz, &readBytes, nullptr);
        CloseHandle(h);
        utf8.resize(readBytes);

        int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (n <= 0) return;
        std::wstring content(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &content[0], n);

        size_t pos = 0;
        while (pos < content.size()) {
            size_t nl = content.find(L'\n', pos);
            std::wstring line = (nl == std::wstring::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
            pos = (nl == std::wstring::npos) ? content.size() : nl + 1;
            while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.pop_back();
            size_t eq = line.find(L'=');
            if (eq == std::wstring::npos) continue;
            std::wstring k = line.substr(0, eq);
            std::wstring v = line.substr(eq + 1);
            if (k == L"CaretGate") _caretGateEnabled = (v != L"0");
            else if (k == L"IdleHideMs") _idleHideMs = _wtoi(v.c_str());
            else if (k == L"RecogDelayMs") {
                int ms = _wtoi(v.c_str());
                if (ms >= 250 && ms <= 2500) _recogDelayMs = ms;
            }
            else if (k == L"Recognizer") _preferredRecognizer = v;
            else if (k == L"OutputScript") {
                int sc = _wtoi(v.c_str());
                if (sc >= 0 && sc <= 2) _outputScript = sc;
            } else if (k == L"UiScale") {
                int pct = _wtoi(v.c_str());
                if (pct >= 80 && pct <= 220) _uiScale = static_cast<float>(pct) / 100.0f;
            }
        }
    }

    void SaveSettings() const {
        std::wstring path = GetAppDataDir() + L"\\settings.ini";
        int scalePct = static_cast<int>(std::lround(_uiScale * 100.0f));
        std::wstring content = L"CaretGate=" + std::wstring(_caretGateEnabled ? L"1" : L"0") + L"\r\n" +
                               L"IdleHideMs=" + std::to_wstring(_idleHideMs) + L"\r\n" +
                               L"RecogDelayMs=" + std::to_wstring(_recogDelayMs) + L"\r\n" +
                               L"UiScale=" + std::to_wstring(scalePct) + L"\r\n" +
                               L"OutputScript=" + std::to_wstring(_outputScript) + L"\r\n" +
                               L"Recognizer=" + _recognizer.ActiveRecognizerName() + L"\r\n";
        int n = WideCharToMultiByte(CP_UTF8, 0, content.data(), static_cast<int>(content.size()), nullptr, 0, nullptr, nullptr);
        if (n <= 0) return;
        std::string utf8(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, content.data(), static_cast<int>(content.size()), &utf8[0], n, nullptr, nullptr);
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
            CloseHandle(h);
        }
    }
};

int RunSelfTest(const std::wstring& logPath) {
    bool allOk = true;
    std::string log;
    auto append = [&](const std::string& s) {
        log += s + "\r\n";
    };

    // 1. INPUT struct size
    char line[256]{};
    snprintf(line, sizeof(line), "INPUT struct size: actual=%zu expected=40", sizeof(INPUT));
    append(line);
    if (sizeof(INPUT) != 40) allOk = false;

    // 2. HID packet decode tests (Type2, Type3 live 08F2:6370, Type5)
    int x = 0, y = 0;
    bool down = false;
    const uint8_t pkt2Down[] = {0x00, 0x34, 0x01, 0x78, 0x02, 0x01};
    bool ok2 = HidTabletReader::DecodePacket(TabletType::Type2_Cypress, pkt2Down, sizeof(pkt2Down), x, y, down);
    snprintf(line, sizeof(line), "Type2 decode: ok=%d x=%d y=%d down=%d", ok2 ? 1 : 0, x, y, down ? 1 : 0);
    append(line);
    if (!ok2 || x != 0x0134 || y != 0x0278 || !down) allOk = false;

    const uint8_t pkt3Down[] = {0x01, 0xBC, 0x2A, 0xC1, 0x32, 0x20, 0x1A, 0x00};
    const uint8_t pkt3Edge[] = {0x01, 0x1A, 0x28, 0x10, 0x30, 0x20, 0x1A, 0x00};
    const uint8_t pkt3Up[]   = {0x01, 0x1A, 0x28, 0x10, 0x30, 0x28, 0x1A, 0x00};
    bool ok3d = HidTabletReader::DecodePacket(TabletType::Type3_Xor, pkt3Down, sizeof(pkt3Down), x, y, down);
    snprintf(line, sizeof(line), "Type3 live down: ok=%d x=%d y=%d down=%d", ok3d ? 1 : 0, x, y, down ? 1 : 0);
    append(line);
    if (!ok3d || x != 678 || y != 721 || !down) allOk = false;

    bool ok3e = HidTabletReader::DecodePacket(TabletType::Type3_Xor, pkt3Edge, sizeof(pkt3Edge), x, y, down);
    snprintf(line, sizeof(line), "Type3 live edge(0,0) filtered: ok=%d", ok3e ? 1 : 0);
    append(line);
    if (ok3e) allOk = false;

    bool ok3u = HidTabletReader::DecodePacket(TabletType::Type3_Xor, pkt3Up, sizeof(pkt3Up), x, y, down);
    snprintf(line, sizeof(line), "Type3 live lift: ok=%d down=%d", ok3u ? 1 : 0, down ? 1 : 0);
    append(line);
    if (!ok3u || down) allOk = false;

    const uint8_t pkt5Down[] = {0x00, 0x04, 0x56, 0x03, 0x90, 0x01, 0x02};
    bool ok5 = HidTabletReader::DecodePacket(TabletType::Type5_Elan, pkt5Down, sizeof(pkt5Down), x, y, down);
    snprintf(line, sizeof(line), "Type5 decode: ok=%d x=%d y=%d down=%d", ok5 ? 1 : 0, x, y, down ? 1 : 0);
    append(line);
    if (!ok5 || x != 0x0356 || y != 0x0190 || !down) allOk = false;

    // 3. COM msinkaut InkRecognizer test
    InkRecognizer rec;
    bool recInit = rec.Start(nullptr);
    append(std::string("InkRecognizer init: ") + (recInit ? "OK" : "FAIL"));
    if (!recInit) allOk = false;

    auto wideToUtf8 = [](const std::wstring& w) -> std::string {
        if (w.empty()) return "";
        int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
        return s;
    };

    append("Active COM recognizer: " + wideToUtf8(rec.ActiveRecognizerName()));
    append(std::string("HasTraditionalChinese: ") + (rec.HasTraditionalChinese() ? "1" : "0"));

    std::wstring err;
    std::vector<std::vector<InkPoint>> sBig = {
        {{60.0f, 100.0f}, {220.0f, 100.0f}},
        {{140.0f, 40.0f}, {130.0f, 120.0f}, {100.0f, 175.0f}, {60.0f, 220.0f}},
        {{140.0f, 110.0f}, {180.0f, 170.0f}, {225.0f, 220.0f}}
    };
    std::vector<std::wstring> cBig = rec.RecognizeSync(sBig, 9, err);
    std::string joined;
    for (size_t i = 0; i < cBig.size(); ++i) {
        if (i > 0) joined += " | ";
        joined += wideToUtf8(cBig[i]);
    }
    append("Recognize '大' (" + std::to_string(cBig.size()) + " cands): " + joined);
    if (std::find(cBig.begin(), cBig.end(), std::wstring(L"大")) == cBig.end() || cBig.size() < 2) {
        allOk = false;
    }

    // Regression test: 12-stroke '測' (even with wide radical gaps, 1:1 ratio + 1x1 Guide keeps it as #1 single char)
    std::vector<std::vector<InkPoint>> sCe = {
        {{15.0f, 55.0f}, {75.0f, 55.0f}},
        {{15.0f, 98.0f}, {75.0f, 98.0f}},
        {{10.0f, 145.0f}, {80.0f, 140.0f}},
        {{285.0f, 40.0f}, {285.0f, 120.0f}},
        {{285.0f, 40.0f}, {370.0f, 40.0f}, {370.0f, 120.0f}},
        {{285.0f, 68.0f}, {370.0f, 68.0f}},
        {{285.0f, 94.0f}, {370.0f, 94.0f}},
        {{285.0f, 120.0f}, {370.0f, 120.0f}},
        {{315.0f, 128.0f}, {285.0f, 160.0f}},
        {{345.0f, 128.0f}, {375.0f, 160.0f}},
        {{420.0f, 55.0f}, {420.0f, 125.0f}},
        {{468.0f, 35.0f}, {468.0f, 165.0f}, {448.0f, 150.0f}}
    };
    for (auto& st : sCe) {
        for (auto& pt : st) pt.x *= 0.377f;
    }
    std::vector<std::wstring> cCe = rec.RecognizeSync(sCe, 9, err);
    std::string ceJoined;
    for (size_t i = 0; i < cCe.size(); ++i) {
        if (i > 0) ceJoined += " | ";
        ceJoined += wideToUtf8(cCe[i]);
    }
    append("Recognize '測' (1x1 boxed): " + ceJoined);
    if (cCe.empty() || cCe[0] != std::wstring(L"測")) {
        allOk = false;
    }
    rec.Stop();

    // 4. PhraseEngine & LCMapStringEx test
    PhraseEngine phrases;
    ULONGLONG dt0 = GetTickCount64();
    phrases.Load(GetExeDir() + L"\\phrases_zh_tw.txt", L"");
    ULONGLONG loadMs = GetTickCount64() - dt0;
    append("PhraseEngine entries=" + std::to_string(phrases.EntryCount()) + " loadTime=" + std::to_string(loadMs) + "ms");
    if (phrases.EntryCount() < 1000) allOk = false;

    std::vector<std::wstring> rel = phrases.QueryRelated(L"測", 8);
    std::string relJoined;
    for (size_t i = 0; i < rel.size(); ++i) {
        if (i > 0) relJoined += ",";
        relJoined += wideToUtf8(rel[i]);
    }
    append("PhraseEngine '測': " + relJoined);
    if (std::find(rel.begin(), rel.end(), std::wstring(L"試")) == rel.end()) allOk = false;

    std::vector<std::wstring> relTw = phrases.QueryRelated(L"台灣", 8);
    append("PhraseEngine '台灣' count=" + std::to_string(relTw.size()));
    if (relTw.empty()) allOk = false;

    std::vector<std::wstring> relSimp = phrases.QueryRelated(L"电", 8);
    append("PhraseEngine Simplified '电' count=" + std::to_string(relSimp.size()));
    if (relSimp.empty()) allOk = false;

    bool convOk = (PhraseEngine::ConvertChineseScript(L"简体电脑", true) == L"簡體電腦") &&
                  (PhraseEngine::ConvertChineseScript(L"繁體電腦", false) == L"繁体电脑");
    append(std::string("LCMapStringEx Simp<->Trad: ") + (convOk ? "OK" : "FAIL"));
    if (!convOk) allOk = false;

    // 5. CaretDetector smoke test
    CaretDetector caret;
    CaretInfo ci = caret.Detect(nullptr);
    append(std::string("CaretDetector smoke: canType=") + (ci.canType ? "1" : "0") + " src=" + wideToUtf8(ci.source));

    // 5b. InputInjector::ClassifyKey tests (1~9, Numpad, Arrows, Enter, Esc, Modifiers, IME fallthrough guard)
    int idx = -1;
    bool keyOk = true;
    if (InputInjector::ClassifyKey('1', false, 9, idx) != KeyAction::PickCand || idx != 0) keyOk = false;
    if (InputInjector::ClassifyKey('9', false, 9, idx) != KeyAction::PickCand || idx != 8) keyOk = false;
    if (InputInjector::ClassifyKey('8', false, 5, idx) != KeyAction::SwallowNoOp) keyOk = false;
    if (InputInjector::ClassifyKey(VK_NUMPAD2, false, 9, idx) != KeyAction::PickCand || idx != 1) keyOk = false;
    if (InputInjector::ClassifyKey(VK_DOWN, false, 9, idx) != KeyAction::NextCand) keyOk = false;
    if (InputInjector::ClassifyKey(VK_RIGHT, false, 9, idx) != KeyAction::NextCand) keyOk = false;
    if (InputInjector::ClassifyKey(VK_UP, false, 9, idx) != KeyAction::PrevCand) keyOk = false;
    if (InputInjector::ClassifyKey(VK_LEFT, false, 9, idx) != KeyAction::PrevCand) keyOk = false;
    if (InputInjector::ClassifyKey(VK_RETURN, false, 9, idx) != KeyAction::Confirm) keyOk = false;
    if (InputInjector::ClassifyKey(VK_ESCAPE, false, 9, idx) != KeyAction::Cancel) keyOk = false;
    if (InputInjector::ClassifyKey('1', true, 9, idx) != KeyAction::PassAndConfirm) keyOk = false;
    if (InputInjector::ClassifyKey(VK_SHIFT, false, 9, idx) != KeyAction::PassThrough) keyOk = false;
    if (InputInjector::ClassifyKey('A', false, 9, idx) != KeyAction::PassAndConfirm) keyOk = false;
    append(std::string("InputInjector ClassifyKey tests: ") + (keyOk ? "OK" : "FAIL"));
    if (!keyOk) allOk = false;

    // 5c. Updater version compare, JSON parsing & live public GitHub API check
    bool updUnitOk = (Updater::CompareVersions(L"v1.2.0", L"v1.3.0") < 0) &&
                     (Updater::CompareVersions(L"v1.9.0", L"v1.10.0") < 0) &&
                     (Updater::CompareVersions(L"v1.3.0", L"1.3.0") == 0) &&
                     (Updater::CompareVersions(L"v2.0.0", L"v1.9.9") > 0);
    std::string mockJson = "{\"tag_name\":\"v9.9.9\",\"html_url\":\"https:\\/\\/github.com\\/a\\/b\\/releases\\/tag\\/v9.9.9\","
                           "\"assets\":[{\"browser_download_url\":\"https:\\/\\/github.com\\/a\\/b\\/releases\\/download\\/v9.9.9\\/notes.txt\"},"
                           "{\"browser_download_url\":\"https:\\/\\/github.com\\/a\\/b\\/releases\\/download\\/v9.9.9\\/app.zip\"}]}";
    std::wstring pTag, pZip, pHtml;
    bool parseOk = Updater::ParseReleaseJson(mockJson, pTag, pZip, pHtml) &&
                   pTag == L"v9.9.9" &&
                   pZip == L"https://github.com/a/b/releases/download/v9.9.9/app.zip" &&
                   pHtml == L"https://github.com/a/b/releases/tag/v9.9.9";
    append(std::string("Updater unit (CompareVersions+ParseReleaseJson): ") + ((updUnitOk && parseOk) ? "OK" : "FAIL"));
    if (!updUnitOk || !parseOk) allOk = false;

    UpdateCheckResult liveUpd = Updater::CheckLatestSync(L"v1.0.0", SHP_GITHUB_REPO);
    append("Updater live GitHub check: ok=" + std::string(liveUpd.ok ? "1" : "0") +
           " latest=" + wideToUtf8(liveUpd.latestTag) +
           " hasUpdate=" + (liveUpd.hasUpdate ? "1" : "0") +
           (liveUpd.ok ? "" : (" err=" + wideToUtf8(liveUpd.errorMsg))));
    if (!liveUpd.ok || !liveUpd.hasUpdate || liveUpd.downloadUrl.empty()) allOk = false;

    // 6. Presenter (D3D11 + DXGI FLIP_DISCARD + DirectComposition + Direct2D + DirectWrite) smoke test
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ShpTestWnd";
    RegisterClassExW(&wc);
    HWND testWnd = CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                   wc.lpszClassName, L"test", WS_POPUP, 0, 0, 560, 414,
                                   nullptr, nullptr, wc.hInstance, nullptr);
    Presenter pres;
    bool presOk = testWnd && pres.Initialize(testWnd, 560, 414, 96.0f);
    append(std::string("Presenter Init (D3D11+DXGI+DComp+D2D+DWrite): ") + (presOk ? "OK" : "FAIL"));
    if (presOk) {
        UiOverlay ov;
        OverlayViewState st{};
        st.candidates = cBig;
        st.relatedPhrases = rel;
        st.selectedCandIndex = 0;
        st.selectionActive = true;
        st.strokes = sBig;
        bool drawOk = pres.BeginDraw();
        if (drawOk) {
            ov.Render(pres, st);
            drawOk = pres.EndDraw();
        }
        append(std::string("Presenter Render+Present: ") + (drawOk ? "OK" : "FAIL"));
        if (!drawOk) allOk = false;

        bool resizeOk = pres.Resize(840, 621, 144.0f) && pres.BeginDraw();
        if (resizeOk) {
            ov.Render(pres, st);
            resizeOk = pres.EndDraw();
        }
        append(std::string("Presenter VectorScale 1.5x (840x621@144dpi): ") + (resizeOk ? "OK" : "FAIL"));
        if (!resizeOk) allOk = false;

        ULONGLONG t0 = GetTickCount64();
        bool burstOk = true;
        for (int f = 0; f < 30; ++f) {
            if (!pres.BeginDraw()) { burstOk = false; break; }
            ov.Render(pres, st);
            if (!pres.EndDraw()) { burstOk = false; break; }
        }
        ULONGLONG elapsed = GetTickCount64() - t0;
        append("Presenter 30-frame burst: " + std::to_string(elapsed) + "ms (" + (burstOk ? "OK" : "FAIL") + ")");
        if (!burstOk) allOk = false;
        ov.ReleaseResources();
        pres.Shutdown();
    } else {
        allOk = false;
    }
    if (testWnd) DestroyWindow(testWnd);

    append(allOk ? "ALL_TESTS_PASSED" : "TESTS_FAILED");

    if (!logPath.empty()) {
        HANDLE h = CreateFileW(logPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD w = 0;
            WriteFile(h, log.data(), static_cast<DWORD>(log.size()), &w, nullptr);
            CloseHandle(h);
        }
    }
    return allOk ? 0 : 1;
}

} // namespace

} // namespace shp

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);

    bool startMinimized = false;
    bool selfTest = false;
    bool checkZhTw = false;
    bool testUpdate = false;
    std::wstring selfTestLog;
    std::wstring testUpdateDir;

    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--minimized") == 0) {
            startMinimized = true;
        } else if (_wcsicmp(argv[i], L"--selftest") == 0) {
            selfTest = true;
            if (i + 1 < argc) selfTestLog = argv[++i];
        } else if (_wcsicmp(argv[i], L"--check-zhtw") == 0) {
            checkZhTw = true;
        } else if (_wcsicmp(argv[i], L"--test-update") == 0) {
            testUpdate = true;
            if (i + 1 < argc) testUpdateDir = argv[++i];
        }
    }
    if (argv) LocalFree(argv);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    if (testUpdate) {
        int rc = 1;
        shp::UpdateCheckResult chk = shp::Updater::CheckLatestSync(L"v1.0.0", SHP_GITHUB_REPO);
        if (chk.ok && chk.hasUpdate && !chk.downloadUrl.empty()) {
            shp::UpdateDownloadResult dl = shp::Updater::DownloadAndStageSync(chk.downloadUrl);
            if (dl.ok) {
                std::wstring targetExe = testUpdateDir + L"\\SmartHandPadCpp.exe";
                if (shp::Updater::LaunchApplyUpdateAndPrepareExit(dl.stageDir, targetExe, GetCurrentProcessId(), L"--check-zhtw")) {
                    rc = 0;
                }
            }
        }
        CoUninitialize();
        return rc;
    }

    if (checkZhTw) {
        shp::InkRecognizer rec;
        rec.Start(nullptr);
        bool has = rec.HasTraditionalChinese();
        rec.Stop();
        CoUninitialize();
        return has ? 0 : 2;
    }

    if (selfTest) {
        int rc = shp::RunSelfTest(selfTestLog);
        CoUninitialize();
        return rc;
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\SmartHandPadCpp_SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"智慧手寫板 C++ 版已經在右下角系統匣執行中。", L"智慧手寫板 C++", MB_OK | MB_ICONINFORMATION);
        CloseHandle(mutex);
        CoUninitialize();
        return 0;
    }

    shp::HostApp app;
    int rc = 1;
    if (app.Init(hInst, startMinimized)) {
        rc = app.RunMessageLoop();
    }
    app.Shutdown();

    if (mutex) CloseHandle(mutex);
    CoUninitialize();
    return rc;
}
