#include "caret_detector.h"
#include <oleacc.h>
#include <uiautomation.h>
#include <cstdio>

namespace shp {

namespace {

bool IsValidCaretPoint(LONG x, LONG y) {
    return MonitorFromPoint(POINT{x, y}, MONITOR_DEFAULTTONULL) != nullptr;
}

std::wstring GetWindowClassNameStr(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return L"";
    wchar_t buf[128]{};
    int len = GetClassNameW(hwnd, buf, 128);
    return (len > 0) ? std::wstring(buf, static_cast<size_t>(len)) : L"";
}

bool IsWin32ReadOnlyEdit(HWND hwnd, const std::wstring& cls) {
    if (!hwnd || cls.empty()) return false;
    bool isEdit = (_wcsicmp(cls.c_str(), L"Edit") == 0) ||
                  (_wcsnicmp(cls.c_str(), L"RichEdit", 8) == 0);
    if (!isEdit) return false;
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    return (style & ES_READONLY) != 0;
}

std::wstring FormatRectStr(const RECT& r) {
    wchar_t buf[96]{};
    swprintf_s(buf, L"[%ld,%ld,%ld,%ld]", r.left, r.top, r.right, r.bottom);
    return std::wstring(buf);
}

std::wstring FormatUiaDebug(const std::wstring& fgCls, CONTROLTYPEID ctrlType, BOOL isEnabled,
                            BOOL hasFocus, BOOL isOffscreen, bool hasVal, bool valRo,
                            bool textEdit, BOOL tp2Active, const std::wstring& src, const RECT& r) {
    wchar_t buf[256]{};
    swprintf_s(buf, L"fg=%ls ctrl=%d en=%d foc=%d off=%d vp=%d ro=%d te=%d tp2Act=%d src=%ls rc=%ls",
               fgCls.empty() ? L"-" : fgCls.c_str(),
               static_cast<int>(ctrlType),
               isEnabled ? 1 : 0,
               hasFocus ? 1 : 0,
               isOffscreen ? 1 : 0,
               hasVal ? 1 : 0,
               valRo ? 1 : 0,
               textEdit ? 1 : 0,
               tp2Active ? 1 : 0,
               src.empty() ? L"none" : src.c_str(),
               FormatRectStr(r).c_str());
    return std::wstring(buf);
}

} // namespace

CaretDetector::~CaretDetector() {
    if (_uia) {
        static_cast<IUIAutomation*>(_uia)->Release();
        _uia = nullptr;
    }
}

void CaretDetector::EnsureUia() {
    if (_uia) return;
    IUIAutomation* uia = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_IUIAutomation, reinterpret_cast<void**>(&uia)))) {
        _uia = uia;
    }
}

CaretInfo CaretDetector::Detect(HWND ownHwnd) {
    CaretInfo info{};
    HWND fg = GetForegroundWindow();
    if (!fg) {
        info.debugDetail = L"no_fg";
        return info;
    }
    if (ownHwnd && (fg == ownHwnd || IsChild(ownHwnd, fg))) {
        info.debugDetail = L"own_fg";
        return info;
    }

    DWORD fgPid = 0;
    DWORD tid = GetWindowThreadProcessId(fg, &fgPid);
    if (fgPid == GetCurrentProcessId()) {
        info.debugDetail = L"own_pid";
        return info;
    }

    std::wstring fgCls = GetWindowClassNameStr(fg);

    // Tier 1: Classic Win32 GUIThreadInfo caret
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(GUITHREADINFO);
    if (GetGUIThreadInfo(tid, &gti)) {
        if (gti.hwndCaret && IsWindow(gti.hwndCaret) && IsWindowVisible(gti.hwndCaret)) {
            std::wstring caretCls = GetWindowClassNameStr(gti.hwndCaret);
            if (IsWin32ReadOnlyEdit(gti.hwndCaret, caretCls)) {
                info.debugDetail = L"Win32_ReadOnlyEdit fg=" + fgCls + L" cls=" + caretCls;
                return info;
            }
            RECT r = gti.rcCaret;
            bool blinking = (gti.flags & GUI_CARETBLINKING) != 0;
            bool validSize = (r.bottom > r.top) && (r.right >= r.left) && ((r.bottom - r.top) <= 200);
            if (blinking || validSize) {
                POINT tl{r.left, r.top};
                POINT br{r.right, r.bottom};
                ClientToScreen(gti.hwndCaret, &tl);
                ClientToScreen(gti.hwndCaret, &br);
                if (br.y <= tl.y) br.y = tl.y + 20;
                if (IsValidCaretPoint(tl.x, tl.y)) {
                    info.canType = true;
                    info.hasExactRect = true;
                    info.rect = RECT{tl.x, tl.y, br.x, br.y};
                    info.source = L"GUIThreadInfo";
                    info.debugDetail = L"fg=" + fgCls + L" cls=" + caretCls + L" src=GUIThreadInfo rc=" + FormatRectStr(info.rect);
                    return info;
                }
            }
        }
    }

    HWND focusHwnd = (gti.hwndFocus && IsWindow(gti.hwndFocus)) ? gti.hwndFocus : fg;
    std::wstring focusCls = GetWindowClassNameStr(focusHwnd);

    // Tier 2: MSAA OBJID_CARET
    if (!IsWin32ReadOnlyEdit(focusHwnd, focusCls)) {
        IAccessible* acc = nullptr;
        if (SUCCEEDED(AccessibleObjectFromWindow(focusHwnd, OBJID_CARET, IID_IAccessible, reinterpret_cast<void**>(&acc))) && acc) {
            VARIANT varSelf{};
            varSelf.vt = VT_I4;
            varSelf.lVal = CHILDID_SELF;

            bool stateOk = true;
            VARIANT varState{};
            VariantInit(&varState);
            if (SUCCEEDED(acc->get_accState(varSelf, &varState)) && varState.vt == VT_I4) {
                if ((varState.lVal & (STATE_SYSTEM_INVISIBLE | STATE_SYSTEM_OFFSCREEN | STATE_SYSTEM_UNAVAILABLE)) != 0) {
                    stateOk = false;
                }
            }
            VariantClear(&varState);

            long left = 0, top = 0, width = 0, height = 0;
            HRESULT hr = stateOk ? acc->accLocation(&left, &top, &width, &height, varSelf) : E_FAIL;
            acc->Release();

            if (stateOk && SUCCEEDED(hr) &&
                height >= 4 && height <= 200 &&
                width >= 0 && width <= 60 &&
                !(left == 0 && top == 0) &&
                IsValidCaretPoint(left, top)) {
                info.canType = true;
                info.hasExactRect = true;
                info.rect = RECT{left, top, left + (width > 0 ? width : 2), top + height};
                info.source = L"MSAA_Caret";
                info.debugDetail = L"fg=" + fgCls + L" cls=" + focusCls + L" src=MSAA_Caret rc=" + FormatRectStr(info.rect);
                return info;
            }
        }
    } else {
        info.debugDetail = L"Win32_ReadOnlyFocus fg=" + fgCls + L" cls=" + focusCls;
        return info;
    }

    // Tier 3: UI Automation (UWP, Edge/Chrome, Electron, Modern Notepad, Office)
    EnsureUia();
    auto* uia = static_cast<IUIAutomation*>(_uia);
    if (!uia) {
        info.debugDetail = L"fg=" + fgCls + L" no_uia";
        return info;
    }

    IUIAutomationElement* elem = nullptr;
    if (FAILED(uia->GetFocusedElement(&elem)) || !elem) {
        info.debugDetail = L"fg=" + fgCls + L" no_focus_elem";
        return info;
    }

    CONTROLTYPEID ctrlType = 0;
    elem->get_CurrentControlType(&ctrlType);
    BOOL isEnabled = TRUE;
    elem->get_CurrentIsEnabled(&isEnabled);
    BOOL hasFocus = FALSE;
    elem->get_CurrentHasKeyboardFocus(&hasFocus);
    BOOL isOffscreen = FALSE;
    elem->get_CurrentIsOffscreen(&isOffscreen);

    RECT elemRect{};
    elem->get_CurrentBoundingRectangle(&elemRect);

    // Reject bare desktop shell unless focused element is explicitly an Edit box (e.g. desktop rename)
    if ((_wcsicmp(fgCls.c_str(), L"Progman") == 0 || _wcsicmp(fgCls.c_str(), L"WorkerW") == 0) &&
        ctrlType != UIA_EditControlTypeId) {
        info.debugDetail = FormatUiaDebug(fgCls, ctrlType, isEnabled, hasFocus, isOffscreen,
                                          false, false, false, FALSE, L"desktop_reject", elemRect);
        elem->Release();
        return info;
    }

    if (!isEnabled || !hasFocus || isOffscreen) {
        info.debugDetail = FormatUiaDebug(fgCls, ctrlType, isEnabled, hasFocus, isOffscreen,
                                          false, false, false, FALSE, L"state_reject", elemRect);
        elem->Release();
        return info;
    }

    // Check ValuePattern FIRST so read-only controls never trigger
    bool hasValuePattern = false;
    bool valueReadOnly = false;
    {
        IUIAutomationValuePattern* vp = nullptr;
        if (SUCCEEDED(elem->GetCurrentPatternAs(UIA_ValuePatternId, IID_IUIAutomationValuePattern, reinterpret_cast<void**>(&vp))) && vp) {
            hasValuePattern = true;
            BOOL readOnly = FALSE;
            if (SUCCEEDED(vp->get_CurrentIsReadOnly(&readOnly)) && readOnly) {
                valueReadOnly = true;
            }
            vp->Release();
        }
    }
    if (valueReadOnly) {
        info.debugDetail = FormatUiaDebug(fgCls, ctrlType, isEnabled, hasFocus, isOffscreen,
                                          hasValuePattern, valueReadOnly, false, FALSE, L"vp_readonly", elemRect);
        elem->Release();
        return info;
    }

    // Check TextEditPattern (explicit editable text pattern)
    bool hasTextEditPattern = false;
    {
        IUIAutomationTextEditPattern* tep = nullptr;
        if (SUCCEEDED(elem->GetCurrentPatternAs(UIA_TextEditPatternId, IID_IUIAutomationTextEditPattern, reinterpret_cast<void**>(&tep))) && tep) {
            hasTextEditPattern = true;
            tep->Release();
        }
    }

    // Check TextPattern2 -> GetCaretRange (require isActive != FALSE and writable range)
    BOOL tp2Active = FALSE;
    {
        IUIAutomationTextPattern2* tp2 = nullptr;
        if (SUCCEEDED(elem->GetCurrentPatternAs(UIA_TextPattern2Id, IID_IUIAutomationTextPattern2, reinterpret_cast<void**>(&tp2))) && tp2) {
            IUIAutomationTextRange* range = nullptr;
            if (SUCCEEDED(tp2->GetCaretRange(&tp2Active, &range)) && range) {
                if (tp2Active != FALSE) {
                    VARIANT roAttr{};
                    VariantInit(&roAttr);
                    bool rangeReadOnly = false;
                    bool rangeExplicitlyWritable = false;
                    if (SUCCEEDED(range->GetAttributeValue(UIA_IsReadOnlyAttributeId, &roAttr))) {
                        if (roAttr.vt == VT_BOOL) {
                            if (roAttr.boolVal == VARIANT_TRUE) rangeReadOnly = true;
                            else rangeExplicitlyWritable = true;
                        }
                    }
                    VariantClear(&roAttr);

                    bool docAllowed = (ctrlType != UIA_DocumentControlTypeId) ||
                                      hasTextEditPattern || hasValuePattern || rangeExplicitlyWritable;
                    if (!rangeReadOnly && docAllowed) {
                        SAFEARRAY* rects = nullptr;
                        if (SUCCEEDED(range->GetBoundingRectangles(&rects)) && rects) {
                            LONG lb = 0, ub = -1;
                            SafeArrayGetLBound(rects, 1, &lb);
                            SafeArrayGetUBound(rects, 1, &ub);
                            if (ub - lb + 1 >= 4) {
                                double* d = nullptr;
                                if (SUCCEEDED(SafeArrayAccessData(rects, reinterpret_cast<void**>(&d)))) {
                                    bool rectOk = (d[3] > 0.0 && d[3] <= 240.0) &&
                                                  !(d[0] == 0.0 && d[1] == 0.0 && d[2] == 0.0) &&
                                                  IsValidCaretPoint(static_cast<LONG>(d[0]), static_cast<LONG>(d[1]));
                                    if (rectOk) {
                                        info.canType = true;
                                        info.hasExactRect = true;
                                        info.rect = RECT{
                                            static_cast<LONG>(d[0]),
                                            static_cast<LONG>(d[1]),
                                            static_cast<LONG>(d[0] + (d[2] > 1.0 ? d[2] : 2.0)),
                                            static_cast<LONG>(d[1] + (d[3] > 4.0 ? d[3] : 22.0))
                                        };
                                        info.source = L"UIA_TextPattern2";
                                    }
                                    SafeArrayUnaccessData(rects);
                                }
                            }
                            SafeArrayDestroy(rects);
                        }
                        if (!info.canType &&
                            elemRect.right > elemRect.left && elemRect.bottom > elemRect.top &&
                            IsValidCaretPoint(elemRect.left, elemRect.top)) {
                            info.canType = true;
                            info.hasExactRect = false;
                            info.rect = elemRect;
                            info.source = L"UIA_TextPattern2_ElemRect";
                        }
                    }
                }
                range->Release();
            }
            tp2->Release();
            if (info.canType) {
                info.debugDetail = FormatUiaDebug(fgCls, ctrlType, isEnabled, hasFocus, isOffscreen,
                                                  hasValuePattern, valueReadOnly, hasTextEditPattern, tp2Active,
                                                  info.source, info.rect);
                elem->Release();
                return info;
            }
        }
    }

    // Strict fallback for UIA Edit controls or explicitly editable Documents only
    bool allowFallback = (ctrlType == UIA_EditControlTypeId && !valueReadOnly) ||
                         (ctrlType == UIA_DocumentControlTypeId && (hasTextEditPattern || (hasValuePattern && !valueReadOnly)));
    if (allowFallback) {
        IUIAutomationTextPattern* tp = nullptr;
        if (SUCCEEDED(elem->GetCurrentPatternAs(UIA_TextPatternId, IID_IUIAutomationTextPattern, reinterpret_cast<void**>(&tp))) && tp) {
            IUIAutomationTextRangeArray* selArr = nullptr;
            if (SUCCEEDED(tp->GetSelection(&selArr)) && selArr) {
                int len = 0;
                selArr->get_Length(&len);
                if (len > 0) {
                    IUIAutomationTextRange* r0 = nullptr;
                    if (SUCCEEDED(selArr->GetElement(0, &r0)) && r0) {
                        SAFEARRAY* rects = nullptr;
                        if (SUCCEEDED(r0->GetBoundingRectangles(&rects)) && rects) {
                            LONG lb = 0, ub = -1;
                            SafeArrayGetLBound(rects, 1, &lb);
                            SafeArrayGetUBound(rects, 1, &ub);
                            if (ub - lb + 1 >= 4) {
                                double* d = nullptr;
                                if (SUCCEEDED(SafeArrayAccessData(rects, reinterpret_cast<void**>(&d)))) {
                                    bool rectOk = (d[3] > 0.0 && d[3] <= 240.0) &&
                                                  !(d[0] == 0.0 && d[1] == 0.0 && d[2] == 0.0) &&
                                                  IsValidCaretPoint(static_cast<LONG>(d[0]), static_cast<LONG>(d[1]));
                                    if (rectOk) {
                                        info.hasExactRect = true;
                                        info.rect = RECT{
                                            static_cast<LONG>(d[0]),
                                            static_cast<LONG>(d[1]),
                                            static_cast<LONG>(d[0] + (d[2] > 1.0 ? d[2] : 2.0)),
                                            static_cast<LONG>(d[1] + (d[3] > 4.0 ? d[3] : 22.0))
                                        };
                                    }
                                    SafeArrayUnaccessData(rects);
                                }
                            }
                            SafeArrayDestroy(rects);
                        }
                        r0->Release();
                    }
                }
                selArr->Release();
            }
            tp->Release();
        }

        if (!info.hasExactRect) {
            if (elemRect.right > elemRect.left && elemRect.bottom > elemRect.top &&
                IsValidCaretPoint(elemRect.left, elemRect.top)) {
                info.rect = elemRect;
                info.canType = true;
            }
        } else {
            info.canType = true;
        }

        if (info.canType) {
            info.source = (ctrlType == UIA_EditControlTypeId) ? L"UIA_Edit" : L"UIA_EditableDoc";
        }
    }

    info.debugDetail = FormatUiaDebug(fgCls, ctrlType, isEnabled, hasFocus, isOffscreen,
                                      hasValuePattern, valueReadOnly, hasTextEditPattern, tp2Active,
                                      info.canType ? info.source : L"reject",
                                      info.canType ? info.rect : elemRect);
    elem->Release();
    return info;
}

} // namespace shp
