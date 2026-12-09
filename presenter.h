#pragma once
#include <windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <cstdint>

namespace shp {

class Presenter {
public:
    Presenter() = default;
    ~Presenter();

    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;

    bool Initialize(HWND hwnd, uint32_t widthPx, uint32_t heightPx, float dpi);
    void Shutdown();

    bool Resize(uint32_t widthPx, uint32_t heightPx, float dpi);
    bool BeginDraw();
    bool EndDraw();

    ID2D1DeviceContext* D2D() const { return _d2dCtx; }
    ID2D1Factory1* D2DFactory() const { return _d2dFactory; }
    IDWriteFactory* DWrite() const { return _dwriteFactory; }
    float Dpi() const { return _dpi; }

private:
    HWND _hwnd = nullptr;
    uint32_t _widthPx = 0;
    uint32_t _heightPx = 0;
    float _dpi = 96.0f;

    ID3D11Device* _d3dDevice = nullptr;
    ID3D11DeviceContext* _d3dCtx = nullptr;
    IDXGIDevice1* _dxgiDevice = nullptr;
    IDXGISwapChain1* _swapChain = nullptr;

    IDCompositionDevice* _dcompDevice = nullptr;
    IDCompositionTarget* _dcompTarget = nullptr;
    IDCompositionVisual* _dcompVisual = nullptr;

    ID2D1Factory1* _d2dFactory = nullptr;
    ID2D1Device* _d2dDevice = nullptr;
    ID2D1DeviceContext* _d2dCtx = nullptr;
    ID2D1Bitmap1* _targetBitmap = nullptr;
    IDWriteFactory* _dwriteFactory = nullptr;

    bool CreateBackbufferTarget();
};

} // namespace shp
