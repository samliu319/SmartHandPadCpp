#pragma once
#include <windows.h>
#include <string>

namespace shp {

struct CaretInfo {
    bool canType = false;
    bool hasExactRect = false;
    RECT rect{};
    std::wstring source;
    std::wstring debugDetail;
};

class CaretDetector {
public:
    CaretDetector() = default;
    ~CaretDetector();

    CaretDetector(const CaretDetector&) = delete;
    CaretDetector& operator=(const CaretDetector&) = delete;

    CaretInfo Detect(HWND ownHwnd);

private:
    void* _uia = nullptr;
    void EnsureUia();
};

} // namespace shp
