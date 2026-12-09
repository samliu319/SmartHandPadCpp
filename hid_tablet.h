#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace shp {

constexpr UINT WM_SHP_HID_PACKET = WM_APP + 10;
constexpr UINT WM_SHP_HID_CONN   = WM_APP + 11;

enum class TabletType {
    None = 0,
    Type2_Cypress = 2,
    Type3_Xor = 3,
    Type5_Elan = 5,
    GenericDigitizer = 99
};

struct PenPacket {
    int rawX = 0;
    int rawY = 0;
    int maxX = 1400;
    int maxY = 1400;
    bool penDown = false;
};

class HidTabletReader {
public:
    HidTabletReader() = default;
    ~HidTabletReader();

    HidTabletReader(const HidTabletReader&) = delete;
    HidTabletReader& operator=(const HidTabletReader&) = delete;

    void Start(HWND notifyHwnd);
    void Stop();

    bool IsConnected() const { return _isConnected.load(std::memory_order_acquire); }
    std::vector<PenPacket> DrainPackets();
    std::wstring ConnectedDeviceInfo() const;
    std::wstring GetDiagnostics() const;

    static TabletType ClassifyVidPid(uint16_t vid, uint16_t pid, uint16_t usagePage);
    static bool DecodePacket(TabletType type, const uint8_t* buf, size_t len, int& x, int& y, bool& penDown);

private:
    struct EnumeratedHid {
        std::wstring path;
        uint16_t vid = 0;
        uint16_t pid = 0;
        uint16_t usagePage = 0;
        uint16_t usage = 0;
        uint16_t inputReportLen = 0;
        std::wstring productName;
        TabletType type = TabletType::None;
    };

    HWND _notifyHwnd = nullptr;
    std::thread _worker;
    std::atomic<bool> _stopRequested{false};
    std::atomic<bool> _isConnected{false};
    std::atomic<HANDLE> _activeHandle{INVALID_HANDLE_VALUE};

    mutable std::mutex _infoMutex;
    std::wstring _connectedDeviceInfo;
    uint8_t _lastRawBytes[16]{};
    size_t _lastRawLen = 0;
    int _lastX = 0;
    int _lastY = 0;
    bool _lastDown = false;
    long long _packetCount = 0;
    int _maxX = 1400;
    int _maxY = 1400;

    std::mutex _queueMutex;
    std::vector<PenPacket> _packetQueue;

    void WorkerLoop();
    void RunDeviceSession(const EnumeratedHid& dev);
    static std::vector<EnumeratedHid> EnumerateHidDevices();
    static bool ProbeHidDevice(const std::wstring& devPath, EnumeratedHid& out);
    static void InitPid6370(HANDLE h, int featLen);
    void NotifyConnection(bool connected, const std::wstring& info);
};

} // namespace shp
