#include "hid_tablet.h"

extern "C" {
#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
}

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace shp {

namespace {

std::string FormatBytesHexA(const uint8_t* buf, size_t len) {
    std::string out;
    char tmp[4]{};
    for (size_t i = 0; i < len; ++i) {
        if (i > 0) out += '-';
        snprintf(tmp, sizeof(tmp), "%02X", buf[i]);
        out += tmp;
    }
    return out;
}

bool DecodeGenericDigitizer(PHIDP_PREPARSED_DATA ppData, uint8_t* buf, ULONG len, int& x, int& y, bool& penDown) {
    x = 0;
    y = 0;
    penDown = false;
    ULONG ux = 0, uy = 0;
    if (HidP_GetUsageValue(HidP_Input, 0x01, 0, 0x30, &ux, ppData, reinterpret_cast<PCHAR>(buf), len) != HIDP_STATUS_SUCCESS) {
        return false;
    }
    if (HidP_GetUsageValue(HidP_Input, 0x01, 0, 0x31, &uy, ppData, reinterpret_cast<PCHAR>(buf), len) != HIDP_STATUS_SUCCESS) {
        return false;
    }
    x = static_cast<int>(ux);
    y = static_cast<int>(uy);

    USAGE usages[16]{};
    ULONG usageCount = 16;
    if (HidP_GetUsages(HidP_Input, 0x0D, 0, usages, &usageCount, ppData, reinterpret_cast<PCHAR>(buf), len) == HIDP_STATUS_SUCCESS) {
        for (ULONG i = 0; i < usageCount; ++i) {
            if (usages[i] == 0x42) {
                penDown = true;
                break;
            }
        }
    }
    return true;
}

} // namespace

HidTabletReader::~HidTabletReader() {
    Stop();
}

void HidTabletReader::Start(HWND notifyHwnd) {
    if (_worker.joinable()) return;
    _notifyHwnd = notifyHwnd;
    _stopRequested.store(false, std::memory_order_release);
    _worker = std::thread(&HidTabletReader::WorkerLoop, this);
}

void HidTabletReader::Stop() {
    _stopRequested.store(true, std::memory_order_release);
    HANDLE h = _activeHandle.load(std::memory_order_acquire);
    if (h != INVALID_HANDLE_VALUE) {
        CancelIoEx(h, nullptr);
    }
    if (_worker.joinable()) {
        _worker.join();
    }
    {
        std::lock_guard<std::mutex> qlk(_queueMutex);
        _packetQueue.clear();
    }
    _notifyHwnd = nullptr;
}

std::vector<PenPacket> HidTabletReader::DrainPackets() {
    std::lock_guard<std::mutex> lk(_queueMutex);
    std::vector<PenPacket> out;
    out.swap(_packetQueue);
    return out;
}

TabletType HidTabletReader::ClassifyVidPid(uint16_t vid, uint16_t pid, uint16_t usagePage) {
    if (vid == 0x04B4 && pid == 0xFEF3) return TabletType::Type2_Cypress;
    if (vid == 0x08F2 && (pid == 0x6370 || pid == 0x9C8F)) return TabletType::Type3_Xor;
    if (vid == 0x1267 && pid == 0x0701) return TabletType::Type5_Elan;
    if (usagePage == 0x0D) return TabletType::GenericDigitizer;
    return TabletType::None;
}

bool HidTabletReader::DecodePacket(TabletType type, const uint8_t* buf, size_t len, int& x, int& y, bool& penDown) {
    x = 0;
    y = 0;
    penDown = false;
    if (!buf) return false;

    if (type == TabletType::Type2_Cypress) {
        if (len < 6) return false;
        x = buf[1] | (buf[2] << 8);
        y = buf[3] | (buf[4] << 8);
        bool touch = (buf[5] == 0x08 || buf[5] == 0x01);
        if (touch && x == 0 && y == 0) return false;
        penDown = touch;
        return true;
    }
    if (type == TabletType::Type3_Xor) {
        if (len < 7) return false;
        uint8_t b1 = buf[1] ^ 0x1A;
        uint8_t b2 = buf[2] ^ 0x28;
        uint8_t b3 = buf[3] ^ 0x10;
        uint8_t b4 = buf[4] ^ 0x30;
        uint8_t b5 = buf[5] ^ 0x28;
        x = b1 | (b2 << 8);
        y = b3 | (b4 << 8);
        bool touch = (b5 == 0x08 || b5 == 0x09 || b5 == 0x01);
        if (touch && x == 0 && y == 0) return false;
        penDown = touch;
        return true;
    }
    if (type == TabletType::Type5_Elan) {
        if (len < 7) return false;
        x = buf[2] | (buf[3] << 8);
        y = buf[4] | (buf[5] << 8);
        bool touch = (buf[1] == 0x80 || buf[1] == 0x04);
        if (touch && x == 0 && y == 0) return false;
        penDown = touch;
        return true;
    }
    return false;
}

bool HidTabletReader::ProbeHidDevice(const std::wstring& devPath, EnumeratedHid& out) {
    HANDLE h = CreateFileW(devPath.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    HIDD_ATTRIBUTES attrs{};
    attrs.Size = sizeof(HIDD_ATTRIBUTES);
    if (!HidD_GetAttributes(h, &attrs)) {
        CloseHandle(h);
        return false;
    }

    uint16_t usagePage = 0, usage = 0, inputLen = 0;
    PHIDP_PREPARSED_DATA ppData = nullptr;
    if (HidD_GetPreparsedData(h, &ppData)) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(ppData, &caps) == HIDP_STATUS_SUCCESS) {
            usagePage = caps.UsagePage;
            usage = caps.Usage;
            inputLen = caps.InputReportByteLength;
        }
        HidD_FreePreparsedData(ppData);
    }

    wchar_t prodBuf[128]{};
    std::wstring prod;
    if (HidD_GetProductString(h, prodBuf, sizeof(prodBuf))) {
        prod = prodBuf;
        while (!prod.empty() && prod.back() == L' ') prod.pop_back();
    }

    CloseHandle(h);

    out.path = devPath;
    out.vid = attrs.VendorID;
    out.pid = attrs.ProductID;
    out.usagePage = usagePage;
    out.usage = usage;
    out.inputReportLen = inputLen;
    out.productName = prod;
    out.type = ClassifyVidPid(attrs.VendorID, attrs.ProductID, usagePage);
    return true;
}

std::vector<HidTabletReader::EnumeratedHid> HidTabletReader::EnumerateHidDevices() {
    std::vector<EnumeratedHid> list;
    GUID hidGuid{};
    HidD_GetHidGuid(&hidGuid);

    HDEVINFO infoSet = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (infoSet == INVALID_HANDLE_VALUE) return list;

    DWORD index = 0;
    while (true) {
        SP_DEVICE_INTERFACE_DATA ifData{};
        ifData.cbSize = sizeof(SP_DEVICE_INTERFACE_DATA);
        if (!SetupDiEnumDeviceInterfaces(infoSet, nullptr, &hidGuid, index, &ifData)) {
            break;
        }
        ++index;

        DWORD reqSize = 0;
        SetupDiGetDeviceInterfaceDetailW(infoSet, &ifData, nullptr, 0, &reqSize, nullptr);
        if (reqSize == 0) continue;

        std::vector<uint8_t> detailBuf(reqSize);
        auto* detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(detailBuf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(infoSet, &ifData, detail, reqSize, &reqSize, nullptr)) {
            continue;
        }

        EnumeratedHid item;
        if (ProbeHidDevice(detail->DevicePath, item)) {
            list.push_back(std::move(item));
        }
    }

    SetupDiDestroyDeviceInfoList(infoSet);
    return list;
}

void HidTabletReader::InitPid6370(HANDLE h, int featLen) {
    int len = (featLen >= 8) ? featLen : 8;
    std::vector<uint8_t> set1(static_cast<size_t>(len), 0);
    set1[0] = 0x02; set1[1] = 0x24; set1[4] = 0x65; set1[6] = 0x08;
    std::vector<uint8_t> getBuf(static_cast<size_t>(len), 0);
    for (int i = 0; i < 4; ++i) {
        HidD_SetFeature(h, set1.data(), len);
        std::fill(getBuf.begin(), getBuf.end(), 0);
        getBuf[0] = 0x02;
        HidD_GetFeature(h, getBuf.data(), len);
    }
    std::vector<uint8_t> set2(static_cast<size_t>(len), 0);
    set2[0] = 0x02; set2[1] = 0x19; set2[6] = 0x08;
    HidD_SetFeature(h, set2.data(), len);
    std::fill(getBuf.begin(), getBuf.end(), 0);
    getBuf[0] = 0x02;
    HidD_GetFeature(h, getBuf.data(), len);
}

void HidTabletReader::WorkerLoop() {
    while (!_stopRequested.load(std::memory_order_acquire)) {
        std::vector<EnumeratedHid> all = EnumerateHidDevices();
        const EnumeratedHid* target = nullptr;

        for (const auto& d : all) {
            if (d.type != TabletType::None && d.type != TabletType::GenericDigitizer && d.inputReportLen >= 6) {
                target = &d;
                break;
            }
        }
        if (!target) {
            for (const auto& d : all) {
                if (d.type == TabletType::GenericDigitizer && d.inputReportLen >= 4) {
                    target = &d;
                    break;
                }
            }
        }

        if (!target) {
            if (_isConnected.exchange(false, std::memory_order_acq_rel)) {
                NotifyConnection(false, L"手寫板已中斷連線");
            }
            Sleep(1500);
            continue;
        }

        RunDeviceSession(*target);
        if (!_stopRequested.load(std::memory_order_acquire)) {
            Sleep(1000);
        }
    }
}

void HidTabletReader::RunDeviceSession(const EnumeratedHid& dev) {
    DWORD access = (dev.vid == 0x08F2 && dev.pid == 0x6370) ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ;
    HANDLE h = CreateFileW(dev.path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE && access != GENERIC_READ) {
        h = CreateFileW(dev.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    }
    if (h == INVALID_HANDLE_VALUE) return;

    _activeHandle.store(h, std::memory_order_release);
    PHIDP_PREPARSED_DATA ppData = nullptr;
    HANDLE hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    int localMaxX = 1400;
    int localMaxY = 1400;
    int featLen = 8;
    if (HidD_GetPreparsedData(h, &ppData)) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(ppData, &caps) == HIDP_STATUS_SUCCESS) {
            if (caps.FeatureReportByteLength > 0) featLen = caps.FeatureReportByteLength;
            if (caps.NumberInputValueCaps > 0) {
                USHORT vcLen = caps.NumberInputValueCaps;
                std::vector<HIDP_VALUE_CAPS> vcaps(vcLen);
                if (HidP_GetValueCaps(HidP_Input, vcaps.data(), &vcLen, ppData) == HIDP_STATUS_SUCCESS) {
                    for (USHORT i = 0; i < vcLen; ++i) {
                        if (vcaps[i].UsagePage == 0x01 && !vcaps[i].IsRange && vcaps[i].LogicalMax > 100) {
                            if (vcaps[i].NotRange.Usage == 0x30) localMaxX = vcaps[i].LogicalMax;
                            else if (vcaps[i].NotRange.Usage == 0x31) localMaxY = vcaps[i].LogicalMax;
                        }
                    }
                }
            }
        }
    }

    if (dev.vid == 0x08F2 && dev.pid == 0x6370) {
        InitPid6370(h, featLen);
        uint8_t idxBuf[1000]{};
        HidD_GetIndexedString(h, 0xFF, idxBuf, sizeof(idxBuf));
    }

    {
        std::lock_guard<std::mutex> lk(_infoMutex);
        _maxX = localMaxX;
        _maxY = localMaxY;
        _packetCount = 0;
        _lastRawLen = 0;
        _lastX = 0;
        _lastY = 0;
        _lastDown = false;
    }

    wchar_t infoBuf[256]{};
    if (dev.productName.empty()) {
        swprintf_s(infoBuf, L"%04X:%04X", dev.vid, dev.pid);
    } else {
        swprintf_s(infoBuf, L"%04X:%04X (%ls)", dev.vid, dev.pid, dev.productName.c_str());
    }
    _isConnected.store(true, std::memory_order_release);
    NotifyConnection(true, infoBuf);

    size_t reportLen = std::max<size_t>(dev.inputReportLen, 8);
    void* rawReadBuf = VirtualAlloc(nullptr, reportLen, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);

    while (!_stopRequested.load(std::memory_order_acquire) && rawReadBuf && hEvent) {
        OVERLAPPED ov{};
        ov.hEvent = hEvent;
        ResetEvent(hEvent);

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(h, rawReadBuf, static_cast<DWORD>(reportLen), nullptr, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) break;

            while (!_stopRequested.load(std::memory_order_acquire)) {
                DWORD wait = WaitForSingleObject(hEvent, 250);
                if (wait == WAIT_OBJECT_0) {
                    if (!GetOverlappedResult(h, &ov, &bytesRead, FALSE)) {
                        bytesRead = 0;
                    }
                    break;
                }
                if (wait != WAIT_TIMEOUT) {
                    bytesRead = 0;
                    break;
                }
            }
            if (_stopRequested.load(std::memory_order_acquire)) {
                CancelIo(h);
                break;
            }
        } else {
            if (!GetOverlappedResult(h, &ov, &bytesRead, FALSE) || bytesRead == 0) {
                bytesRead = static_cast<DWORD>(reportLen);
            }
        }

        if (bytesRead == 0) break;
        size_t copyLen = std::min<size_t>(bytesRead, reportLen);
        auto* bytes = static_cast<uint8_t*>(rawReadBuf);

        int x = 0, y = 0;
        bool penDown = false;
        bool decoded = false;
        if (dev.type == TabletType::GenericDigitizer && ppData) {
            decoded = DecodeGenericDigitizer(ppData, bytes, static_cast<ULONG>(copyLen), x, y, penDown);
        } else {
            decoded = DecodePacket(dev.type, bytes, copyLen, x, y, penDown);
        }

        if (decoded) {
            int curMaxX = 1400;
            int curMaxY = 1400;
            {
                std::lock_guard<std::mutex> lk(_infoMutex);
                ++_packetCount;
                _lastRawLen = std::min<size_t>(copyLen, sizeof(_lastRawBytes));
                std::memcpy(_lastRawBytes, bytes, _lastRawLen);
                _lastX = x;
                _lastY = y;
                _lastDown = penDown;
                if (x > _maxX && x < 32768) _maxX = x;
                if (y > _maxY && y < 32768) _maxY = y;
                curMaxX = _maxX;
                curMaxY = _maxY;
            }

            if (_notifyHwnd) {
                bool shouldNotify = false;
                {
                    std::lock_guard<std::mutex> qlk(_queueMutex);
                    if (_packetQueue.size() >= 512) {
                        _packetQueue.clear();
                    }
                    shouldNotify = _packetQueue.empty();
                    _packetQueue.push_back(PenPacket{x, y, curMaxX, curMaxY, penDown});
                }
                if (shouldNotify) {
                    PostMessageW(_notifyHwnd, WM_SHP_HID_PACKET, 0, 0);
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> qlk(_queueMutex);
        _packetQueue.clear();
    }
    if (rawReadBuf) VirtualFree(rawReadBuf, 0, MEM_RELEASE);
    _activeHandle.store(INVALID_HANDLE_VALUE, std::memory_order_release);
    if (hEvent) CloseHandle(hEvent);
    if (ppData) HidD_FreePreparsedData(ppData);
    CloseHandle(h);

    if (_isConnected.exchange(false, std::memory_order_acq_rel)) {
        NotifyConnection(false, L"手寫板已中斷連線");
    }
}

void HidTabletReader::NotifyConnection(bool connected, const std::wstring& info) {
    {
        std::lock_guard<std::mutex> lk(_infoMutex);
        _connectedDeviceInfo = connected ? info : L"";
    }
    if (_notifyHwnd) {
        PostMessageW(_notifyHwnd, WM_SHP_HID_CONN, connected ? 1 : 0, 0);
    }
}

std::wstring HidTabletReader::ConnectedDeviceInfo() const {
    std::lock_guard<std::mutex> lk(_infoMutex);
    return _connectedDeviceInfo.empty() ? L"未偵測到支援的手寫板" : _connectedDeviceInfo;
}

std::wstring HidTabletReader::GetDiagnostics() const {
    std::wstring info;
    long long pktCount = 0;
    int mx = 1400, my = 1400;
    uint8_t rawBuf[16]{};
    size_t rawLen = 0;
    int lx = 0, ly = 0;
    bool ldown = false;
    {
        std::lock_guard<std::mutex> lk(_infoMutex);
        info = _connectedDeviceInfo;
        pktCount = _packetCount;
        mx = _maxX;
        my = _maxY;
        rawLen = _lastRawLen;
        if (rawLen > 0) std::memcpy(rawBuf, _lastRawBytes, rawLen);
        lx = _lastX;
        ly = _lastY;
        ldown = _lastDown;
    }

    std::wstring out;
    wchar_t buf[512]{};
    swprintf_s(buf, L"連線狀態：%ls\r\n已接收座標封包數：%lld\r\n目前座標範圍：X = 0..%d，Y = 0..%d\r\n",
               _isConnected.load() ? (L"已連線 - " + info).c_str() : L"未連線（滑鼠測試模式仍可使用）",
               pktCount, mx, my);
    out += buf;

    if (rawLen > 0) {
        std::string rawHex = FormatBytesHexA(rawBuf, rawLen);
        std::wstring wRaw(rawHex.begin(), rawHex.end());
        wchar_t decW[96]{};
        swprintf_s(decW, L"X=%d Y=%d Down=%ls", lx, ly, ldown ? L"True" : L"False");
        out += L"最近封包 HEX：" + wRaw + L" (" + decW + L")\r\n";
    }

    out += L"\r\n偵測到的 USB HID 裝置清單：\r\n";
    std::vector<EnumeratedHid> all = EnumerateHidDevices();
    if (all.empty()) {
        out += L"  （無）\r\n";
    } else {
        for (const auto& d : all) {
            swprintf_s(buf, L"  [%ls] VID=%04X PID=%04X UsagePage=0x%02X Len=%u %ls\r\n",
                       (d.type == TabletType::None) ? L"一般" : L"支援",
                       d.vid, d.pid, d.usagePage, d.inputReportLen, d.productName.c_str());
            out += buf;
        }
    }
    return out;
}

} // namespace shp
