#include "ink_recognizer.h"
#include <oleauto.h>
#include <algorithm>
#include <cmath>

namespace shp {

namespace {

// CLSID_InkRecognizers = {9FD4E808-F6E6-4e65-98D3-AA39054C1255}
const CLSID kClsidInkRecognizers = {0x9FD4E808, 0xF6E6, 0x4E65, {0x98, 0xD3, 0xAA, 0x39, 0x05, 0x4C, 0x12, 0x55}};
// CLSID_InkDisp = {937C1A34-151D-4610-9CA6-A8CC9BDB5D83}
const CLSID kClsidInkDisp = {0x937C1A34, 0x151D, 0x4610, {0x9C, 0xA6, 0xA8, 0xCC, 0x9B, 0xDB, 0x5D, 0x83}};

HRESULT DispInvokeHelper(IDispatch* disp, LPCOLESTR name, WORD flags, VARIANT* args, UINT argCount, VARIANT* result) {
    if (!disp) return E_POINTER;
    DISPID dispid = DISPID_UNKNOWN;
    LPOLESTR nm = const_cast<LPOLESTR>(name);
    HRESULT hr = disp->GetIDsOfNames(IID_NULL, &nm, 1, LOCALE_USER_DEFAULT, &dispid);
    if (FAILED(hr)) return hr;

    DISPPARAMS dp{};
    dp.rgvarg = args;
    dp.cArgs = argCount;
    DISPID namedPropPut = DISPID_PROPERTYPUT;
    if (flags & (DISPATCH_PROPERTYPUT | DISPATCH_PROPERTYPUTREF)) {
        dp.cNamedArgs = 1;
        dp.rgdispidNamedArgs = &namedPropPut;
    }

    EXCEPINFO ex{};
    if (result) VariantInit(result);
    return disp->Invoke(dispid, IID_NULL, LOCALE_USER_DEFAULT, flags, &dp, result, &ex, nullptr);
}

HRESULT DispGetProp(IDispatch* disp, LPCOLESTR name, VARIANT* outVal) {
    return DispInvokeHelper(disp, name, DISPATCH_PROPERTYGET, nullptr, 0, outVal);
}

std::wstring BstrToWide(BSTR b) {
    if (!b) return L"";
    return std::wstring(b, SysStringLen(b));
}

void AddUnique(std::vector<std::wstring>& dst, const std::wstring& val, int maxCount) {
    if (val.empty() || static_cast<int>(dst.size()) >= maxCount) return;
    for (const auto& item : dst) {
        if (item == val) return;
    }
    dst.push_back(val);
}

} // namespace

InkRecognizer::~InkRecognizer() {
    Stop();
}

bool InkRecognizer::Start(HWND notifyHwnd) {
    if (_worker.joinable()) return _initOk;
    _notifyHwnd = notifyHwnd;
    _stop.store(false, std::memory_order_release);
    _ready = false;
    _initOk = false;
    _worker = std::thread(&InkRecognizer::WorkerLoop, this);

    std::unique_lock<std::mutex> lk(_mtx);
    _cv.wait(lk, [this]() { return _ready; });
    return _initOk;
}

void InkRecognizer::Stop() {
    _stop.store(true, std::memory_order_release);
    _cv.notify_all();
    if (_worker.joinable()) {
        _worker.join();
    }
    _notifyHwnd = nullptr;
}

std::vector<std::wstring> InkRecognizer::GetRecognizerNames() const {
    std::lock_guard<std::mutex> lk(_mtx);
    return _recognizerNames;
}

std::wstring InkRecognizer::ActiveRecognizerName() const {
    std::lock_guard<std::mutex> lk(_mtx);
    return _activeName;
}

bool InkRecognizer::HasTraditionalChinese() const {
    std::lock_guard<std::mutex> lk(_mtx);
    for (const auto& n : _recognizerNames) {
        if (n.find(L"繁體") != std::wstring::npos ||
            n.find(L"Traditional") != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

bool InkRecognizer::HasSimplifiedChinese() const {
    std::lock_guard<std::mutex> lk(_mtx);
    for (const auto& n : _recognizerNames) {
        if (n.find(L"簡體") != std::wstring::npos ||
            n.find(L"简体") != std::wstring::npos ||
            n.find(L"Simplified") != std::wstring::npos ||
            n.find(L"zh-CN") != std::wstring::npos) {
            return true;
        }
    }
    return false;
}

bool InkRecognizer::Reload() {
    HWND h = _notifyHwnd;
    Stop();
    {
        std::lock_guard<std::mutex> lk(_mtx);
        _recognizerNames.clear();
        _activeName.clear();
        _requestedName.clear();
        _switchRequested = false;
        _pending = PendingJob{};
    }
    return Start(h);
}

bool InkRecognizer::SetRecognizer(const std::wstring& name) {
    std::lock_guard<std::mutex> lk(_mtx);
    for (const auto& n : _recognizerNames) {
        if (n == name) {
            _requestedName = name;
            _switchRequested = true;
            _activeName = name;
            _cv.notify_all();
            return true;
        }
    }
    return false;
}

void InkRecognizer::RequestRecognize(int generation, const std::vector<std::vector<InkPoint>>& strokes) {
    {
        std::lock_guard<std::mutex> lk(_mtx);
        _pending.generation = generation;
        _pending.strokes = strokes;
        _pending.hasWork = true;
    }
    _cv.notify_all();
}

std::vector<std::wstring> InkRecognizer::RecognizeSync(const std::vector<std::vector<InkPoint>>& strokes, int maxCandidates, std::wstring& outError) {
    outError.clear();
    if (!_initOk) {
        outError = L"COM Ink 辨識器未初始化";
        return {};
    }

    bool done = false;
    std::vector<std::wstring> res;
    std::mutex syncMtx;
    std::condition_variable syncCv;

    // Run temporarily on dedicated STA call or push job; simplest & safest: run inline on current STA thread if COM initialized, or spin temporary STA thread
    std::thread tmp([&]() {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        IDispatch* recs = nullptr;
        if (SUCCEEDED(CoCreateInstance(kClsidInkRecognizers, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch, reinterpret_cast<void**>(&recs))) && recs) {
            std::wstring active = ActiveRecognizerName();
            IDispatch* chosen = nullptr;
            VARIANT cntVar{};
            if (SUCCEEDED(DispGetProp(recs, L"Count", &cntVar)) && cntVar.vt == VT_I4) {
                for (long i = 0; i < cntVar.lVal; ++i) {
                    VARIANT idxArg{};
                    idxArg.vt = VT_I4;
                    idxArg.lVal = i;
                    VARIANT itemVar{};
                    if (SUCCEEDED(DispInvokeHelper(recs, L"Item", DISPATCH_METHOD, &idxArg, 1, &itemVar)) && itemVar.vt == VT_DISPATCH && itemVar.pdispVal) {
                        VARIANT nameVar{};
                        if (SUCCEEDED(DispGetProp(itemVar.pdispVal, L"Name", &nameVar)) && nameVar.vt == VT_BSTR) {
                            std::wstring nm = BstrToWide(nameVar.bstrVal);
                            if (nm == active || (!chosen && nm.find(L"繁體") != std::wstring::npos)) {
                                if (chosen) chosen->Release();
                                chosen = itemVar.pdispVal;
                                chosen->AddRef();
                            }
                        }
                        VariantClear(&nameVar);
                    }
                    VariantClear(&itemVar);
                }
            }
            VariantClear(&cntVar);

            if (chosen) {
                void* savedRec = _activeRecDisp;
                // Use local helper with chosen
                IDispatch* inkDisp = nullptr;
                if (SUCCEEDED(CoCreateInstance(kClsidInkDisp, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch, reinterpret_cast<void**>(&inkDisp))) && inkDisp) {
                    int added = 0;
                    for (const auto& stroke : strokes) {
                        if (stroke.empty()) continue;
                        size_t ptCnt = stroke.size();
                        bool dup = (ptCnt == 1);
                        LONG totalInts = static_cast<LONG>((dup ? 2 : ptCnt) * 2);
                        SAFEARRAY* sa = SafeArrayCreateVector(VT_I4, 0, static_cast<ULONG>(totalInts));
                        LONG* raw = nullptr;
                        if (sa && SUCCEEDED(SafeArrayAccessData(sa, reinterpret_cast<void**>(&raw)))) {
                            for (size_t p = 0; p < ptCnt; ++p) {
                                raw[p * 2] = static_cast<LONG>(std::lround(stroke[p].x * 26.458f));
                                raw[p * 2 + 1] = static_cast<LONG>(std::lround(stroke[p].y * 26.458f));
                            }
                            if (dup) {
                                raw[2] = raw[0] + 30;
                                raw[3] = raw[1] + 30;
                            }
                            SafeArrayUnaccessData(sa);
                            // CreateStroke(PacketData, PacketDescription) — IDispatch args in reverse order!
                            VARIANT args[2]{};
                            args[1].vt = VT_ARRAY | VT_I4;
                            args[1].parray = sa;
                            args[0].vt = VT_NULL;
                            VARIANT stVar{};
                            if (SUCCEEDED(DispInvokeHelper(inkDisp, L"CreateStroke", DISPATCH_METHOD, args, 2, &stVar))) {
                                ++added;
                            }
                            VariantClear(&stVar);
                        }
                        if (sa) SafeArrayDestroy(sa);
                    }

                    if (added > 0) {
                        VARIANT ctxVar{};
                        if (SUCCEEDED(DispInvokeHelper(chosen, L"CreateRecognizerContext", DISPATCH_METHOD, nullptr, 0, &ctxVar)) &&
                            ctxVar.vt == VT_DISPATCH && ctxVar.pdispVal) {
                            IDispatch* ctx = ctxVar.pdispVal;
                            VARIANT strokesVar{};
                            if (SUCCEEDED(DispGetProp(inkDisp, L"Strokes", &strokesVar)) && strokesVar.vt == VT_DISPATCH) {
                                DispInvokeHelper(ctx, L"Strokes", DISPATCH_PROPERTYPUTREF, &strokesVar, 1, nullptr);
                            }
                            VariantClear(&strokesVar);
                            DispInvokeHelper(ctx, L"EndInkInput", DISPATCH_METHOD, nullptr, 0, nullptr);

                            long statusVal = 0;
                            VARIANT statusArg{};
                            statusArg.vt = VT_BYREF | VT_I4;
                            statusArg.plVal = &statusVal;
                            VARIANT resVar{};
                            if (SUCCEEDED(DispInvokeHelper(ctx, L"Recognize", DISPATCH_METHOD, &statusArg, 1, &resVar)) &&
                                resVar.vt == VT_DISPATCH && resVar.pdispVal) {
                                IDispatch* recRes = resVar.pdispVal;
                                VARIANT topVar{};
                                if (SUCCEEDED(DispGetProp(recRes, L"TopString", &topVar)) && topVar.vt == VT_BSTR) {
                                    AddUnique(res, BstrToWide(topVar.bstrVal), maxCandidates);
                                }
                                VariantClear(&topVar);

                                // AlternatesFromSelection(selectionStart=0, selectionLength=-1, maximumAlternates=maxCandidates) in reverse order
                                VARIANT altArgs[3]{};
                                altArgs[2].vt = VT_I4; altArgs[2].lVal = 0;
                                altArgs[1].vt = VT_I4; altArgs[1].lVal = -1;
                                altArgs[0].vt = VT_I4; altArgs[0].lVal = maxCandidates;
                                VARIANT altsVar{};
                                if (SUCCEEDED(DispInvokeHelper(recRes, L"AlternatesFromSelection", DISPATCH_METHOD, altArgs, 3, &altsVar)) &&
                                    altsVar.vt == VT_DISPATCH && altsVar.pdispVal) {
                                    IDispatch* alts = altsVar.pdispVal;
                                    VARIANT acVar{};
                                    if (SUCCEEDED(DispGetProp(alts, L"Count", &acVar)) && acVar.vt == VT_I4) {
                                        for (long a = 0; a < acVar.lVal && static_cast<int>(res.size()) < maxCandidates; ++a) {
                                            VARIANT idx{};
                                            idx.vt = VT_I4; idx.lVal = a;
                                            VARIANT altItem{};
                                            if (SUCCEEDED(DispInvokeHelper(alts, L"Item", DISPATCH_METHOD, &idx, 1, &altItem)) &&
                                                altItem.vt == VT_DISPATCH && altItem.pdispVal) {
                                                VARIANT strVar{};
                                                if (SUCCEEDED(DispGetProp(altItem.pdispVal, L"String", &strVar)) && strVar.vt == VT_BSTR) {
                                                    AddUnique(res, BstrToWide(strVar.bstrVal), maxCandidates);
                                                }
                                                VariantClear(&strVar);
                                            }
                                            VariantClear(&altItem);
                                        }
                                    }
                                    VariantClear(&acVar);
                                }
                                VariantClear(&altsVar);
                            } else {
                                outError = L"Recognize 失敗";
                            }
                            VariantClear(&resVar);
                        }
                        VariantClear(&ctxVar);
                    }
                    inkDisp->Release();
                }
                (void)savedRec;
                chosen->Release();
            }
            recs->Release();
        }
        CoUninitialize();
        std::lock_guard<std::mutex> lk(syncMtx);
        done = true;
        syncCv.notify_all();
    });
    tmp.join();
    return res;
}

bool InkRecognizer::InitComOnWorker() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return false;

    IDispatch* recs = nullptr;
    HRESULT hr = CoCreateInstance(kClsidInkRecognizers, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch, reinterpret_cast<void**>(&recs));
    if (FAILED(hr) || !recs) return false;
    _recsDisp = recs;

    std::vector<std::wstring> names;
    VARIANT cntVar{};
    if (SUCCEEDED(DispGetProp(recs, L"Count", &cntVar)) && cntVar.vt == VT_I4) {
        for (long i = 0; i < cntVar.lVal; ++i) {
            VARIANT idx{};
            idx.vt = VT_I4;
            idx.lVal = i;
            VARIANT item{};
            if (SUCCEEDED(DispInvokeHelper(recs, L"Item", DISPATCH_METHOD, &idx, 1, &item)) &&
                item.vt == VT_DISPATCH && item.pdispVal) {
                VARIANT nm{};
                if (SUCCEEDED(DispGetProp(item.pdispVal, L"Name", &nm)) && nm.vt == VT_BSTR) {
                    names.push_back(BstrToWide(nm.bstrVal));
                }
                VariantClear(&nm);
            }
            VariantClear(&item);
        }
    }
    VariantClear(&cntVar);

    {
        std::lock_guard<std::mutex> lk(_mtx);
        _recognizerNames = names;
    }

    const wchar_t* priorities[] = {L"繁體", L"zh-TW", L"中文", L"Chinese", L"English"};
    std::wstring chosenName;
    for (const wchar_t* pri : priorities) {
        for (const auto& n : names) {
            if (n.find(pri) != std::wstring::npos) {
                chosenName = n;
                break;
            }
        }
        if (!chosenName.empty()) break;
    }
    if (chosenName.empty() && !names.empty()) chosenName = names[0];

    return !chosenName.empty() && SelectRecognizerByNameOnWorker(chosenName);
}

void InkRecognizer::ShutdownComOnWorker() {
    if (_activeRecDisp) {
        static_cast<IDispatch*>(_activeRecDisp)->Release();
        _activeRecDisp = nullptr;
    }
    if (_recsDisp) {
        static_cast<IDispatch*>(_recsDisp)->Release();
        _recsDisp = nullptr;
    }
    CoUninitialize();
}

bool InkRecognizer::SelectRecognizerByNameOnWorker(const std::wstring& targetName) {
    auto* recs = static_cast<IDispatch*>(_recsDisp);
    if (!recs) return false;

    VARIANT cntVar{};
    if (FAILED(DispGetProp(recs, L"Count", &cntVar)) || cntVar.vt != VT_I4) {
        VariantClear(&cntVar);
        return false;
    }

    IDispatch* found = nullptr;
    for (long i = 0; i < cntVar.lVal; ++i) {
        VARIANT idx{};
        idx.vt = VT_I4;
        idx.lVal = i;
        VARIANT item{};
        if (SUCCEEDED(DispInvokeHelper(recs, L"Item", DISPATCH_METHOD, &idx, 1, &item)) &&
            item.vt == VT_DISPATCH && item.pdispVal) {
            VARIANT nm{};
            if (SUCCEEDED(DispGetProp(item.pdispVal, L"Name", &nm)) && nm.vt == VT_BSTR) {
                if (BstrToWide(nm.bstrVal) == targetName) {
                    found = item.pdispVal;
                    found->AddRef();
                }
            }
            VariantClear(&nm);
        }
        VariantClear(&item);
        if (found) break;
    }
    VariantClear(&cntVar);

    if (!found) return false;
    if (_activeRecDisp) static_cast<IDispatch*>(_activeRecDisp)->Release();
    _activeRecDisp = found;
    {
        std::lock_guard<std::mutex> lk(_mtx);
        _activeName = targetName;
    }
    return true;
}

std::vector<std::wstring> InkRecognizer::DoRecognizeOnWorker(const std::vector<std::vector<InkPoint>>& strokes, int maxCandidates, std::wstring& outError) {
    std::vector<std::wstring> res;
    outError.clear();
    auto* rec = static_cast<IDispatch*>(_activeRecDisp);
    if (!rec) {
        outError = L"尚未載入手寫辨識器";
        return res;
    }

    IDispatch* inkDisp = nullptr;
    if (FAILED(CoCreateInstance(kClsidInkDisp, nullptr, CLSCTX_INPROC_SERVER, IID_IDispatch, reinterpret_cast<void**>(&inkDisp))) || !inkDisp) {
        outError = L"無法建立 InkDisp COM 物件";
        return res;
    }

    int added = 0;
    for (const auto& stroke : strokes) {
        if (stroke.empty()) continue;
        size_t ptCnt = stroke.size();
        bool dup = (ptCnt == 1);
        LONG totalInts = static_cast<LONG>((dup ? 2 : ptCnt) * 2);
        SAFEARRAY* sa = SafeArrayCreateVector(VT_I4, 0, static_cast<ULONG>(totalInts));
        LONG* raw = nullptr;
        if (sa && SUCCEEDED(SafeArrayAccessData(sa, reinterpret_cast<void**>(&raw)))) {
            for (size_t p = 0; p < ptCnt; ++p) {
                raw[p * 2] = static_cast<LONG>(std::lround(stroke[p].x * 26.458f));
                raw[p * 2 + 1] = static_cast<LONG>(std::lround(stroke[p].y * 26.458f));
            }
            if (dup) {
                raw[2] = raw[0] + 30;
                raw[3] = raw[1] + 30;
            }
            SafeArrayUnaccessData(sa);

            VARIANT args[2]{};
            args[1].vt = VT_ARRAY | VT_I4;
            args[1].parray = sa;
            args[0].vt = VT_NULL;
            VARIANT stVar{};
            if (SUCCEEDED(DispInvokeHelper(inkDisp, L"CreateStroke", DISPATCH_METHOD, args, 2, &stVar))) {
                ++added;
            }
            VariantClear(&stVar);
        }
        if (sa) SafeArrayDestroy(sa);
    }

    if (added == 0) {
        inkDisp->Release();
        return res;
    }

    VARIANT ctxVar{};
    if (SUCCEEDED(DispInvokeHelper(rec, L"CreateRecognizerContext", DISPATCH_METHOD, nullptr, 0, &ctxVar)) &&
        ctxVar.vt == VT_DISPATCH && ctxVar.pdispVal) {
        IDispatch* ctx = ctxVar.pdispVal;
        VARIANT strokesVar{};
        if (SUCCEEDED(DispGetProp(inkDisp, L"Strokes", &strokesVar)) && strokesVar.vt == VT_DISPATCH) {
            DispInvokeHelper(ctx, L"Strokes", DISPATCH_PROPERTYPUTREF, &strokesVar, 1, nullptr);
        }
        VariantClear(&strokesVar);
        DispInvokeHelper(ctx, L"EndInkInput", DISPATCH_METHOD, nullptr, 0, nullptr);

        long statusVal = 0;
        VARIANT statusArg{};
        statusArg.vt = VT_BYREF | VT_I4;
        statusArg.plVal = &statusVal;
        VARIANT resVar{};
        if (SUCCEEDED(DispInvokeHelper(ctx, L"Recognize", DISPATCH_METHOD, &statusArg, 1, &resVar)) &&
            resVar.vt == VT_DISPATCH && resVar.pdispVal) {
            IDispatch* recRes = resVar.pdispVal;

            VARIANT topVar{};
            if (SUCCEEDED(DispGetProp(recRes, L"TopString", &topVar)) && topVar.vt == VT_BSTR) {
                AddUnique(res, BstrToWide(topVar.bstrVal), maxCandidates);
            }
            VariantClear(&topVar);

            VARIANT altArgs[3]{};
            altArgs[2].vt = VT_I4; altArgs[2].lVal = 0;
            altArgs[1].vt = VT_I4; altArgs[1].lVal = -1;
            altArgs[0].vt = VT_I4; altArgs[0].lVal = maxCandidates;
            VARIANT altsVar{};
            if (SUCCEEDED(DispInvokeHelper(recRes, L"AlternatesFromSelection", DISPATCH_METHOD, altArgs, 3, &altsVar)) &&
                altsVar.vt == VT_DISPATCH && altsVar.pdispVal) {
                IDispatch* alts = altsVar.pdispVal;
                VARIANT acVar{};
                if (SUCCEEDED(DispGetProp(alts, L"Count", &acVar)) && acVar.vt == VT_I4) {
                    for (long a = 0; a < acVar.lVal && static_cast<int>(res.size()) < maxCandidates; ++a) {
                        VARIANT idx{};
                        idx.vt = VT_I4; idx.lVal = a;
                        VARIANT altItem{};
                        if (SUCCEEDED(DispInvokeHelper(alts, L"Item", DISPATCH_METHOD, &idx, 1, &altItem)) &&
                            altItem.vt == VT_DISPATCH && altItem.pdispVal) {
                            VARIANT strVar{};
                            if (SUCCEEDED(DispGetProp(altItem.pdispVal, L"String", &strVar)) && strVar.vt == VT_BSTR) {
                                AddUnique(res, BstrToWide(strVar.bstrVal), maxCandidates);
                            }
                            VariantClear(&strVar);
                        }
                        VariantClear(&altItem);
                    }
                }
                VariantClear(&acVar);
            }
            VariantClear(&altsVar);
        } else {
            outError = L"辨識引擎呼叫失敗";
        }
        VariantClear(&resVar);
    }
    VariantClear(&ctxVar);
    inkDisp->Release();
    return res;
}

void InkRecognizer::WorkerLoop() {
    _initOk = InitComOnWorker();
    {
        std::lock_guard<std::mutex> lk(_mtx);
        _ready = true;
    }
    _cv.notify_all();

    while (!_stop.load(std::memory_order_acquire)) {
        PendingJob job;
        bool doSwitch = false;
        std::wstring swName;
        {
            std::unique_lock<std::mutex> lk(_mtx);
            _cv.wait(lk, [this]() {
                return _stop.load(std::memory_order_acquire) || _pending.hasWork || _switchRequested;
            });
            if (_stop.load(std::memory_order_acquire)) break;
            if (_switchRequested) {
                doSwitch = true;
                swName = _requestedName;
                _switchRequested = false;
            }
            if (_pending.hasWork) {
                job = std::move(_pending);
                _pending.hasWork = false;
            }
        }

        if (doSwitch) {
            SelectRecognizerByNameOnWorker(swName);
        }

        if (job.hasWork && _notifyHwnd) {
            std::wstring err;
            std::vector<std::wstring> cands = DoRecognizeOnWorker(job.strokes, 9, err);
            auto* payload = new RecogResultPayload{};
            payload->generation = job.generation;
            payload->candidates = std::move(cands);
            payload->errorMsg = std::move(err);
            if (!PostMessageW(_notifyHwnd, WM_SHP_RECOG_DONE, 0, reinterpret_cast<LPARAM>(payload))) {
                delete payload;
            }
        }
    }

    ShutdownComOnWorker();
}

} // namespace shp
