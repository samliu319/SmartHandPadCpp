#include "presenter.h"

namespace shp {

namespace {
template <typename T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}
} // namespace

Presenter::~Presenter() {
    Shutdown();
}

bool Presenter::Initialize(HWND hwnd, uint32_t widthPx, uint32_t heightPx, float dpi) {
    Shutdown();
    _hwnd = hwnd;
    _widthPx = (widthPx > 0) ? widthPx : 1;
    _heightPx = (heightPx > 0) ? heightPx : 1;
    _dpi = (dpi > 0.0f) ? dpi : 96.0f;

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL flOut{};
    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                   levels, 4, D3D11_SDK_VERSION, &_d3dDevice, &flOut, &_d3dCtx);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                               levels, 4, D3D11_SDK_VERSION, &_d3dDevice, &flOut, &_d3dCtx);
    }
    if (FAILED(hr) || !_d3dDevice) {
        Shutdown();
        return false;
    }

    hr = _d3dDevice->QueryInterface(__uuidof(IDXGIDevice1), reinterpret_cast<void**>(&_dxgiDevice));
    if (FAILED(hr) || !_dxgiDevice) {
        Shutdown();
        return false;
    }
    _dxgiDevice->SetMaximumFrameLatency(1);

    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory2 = nullptr;
    hr = _dxgiDevice->GetAdapter(&adapter);
    if (SUCCEEDED(hr) && adapter) {
        hr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory2));
        adapter->Release();
    }
    if (FAILED(hr) || !factory2) {
        SafeRelease(factory2);
        Shutdown();
        return false;
    }

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = _widthPx;
    scDesc.Height = _heightPx;
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.Scaling = DXGI_SCALING_STRETCH;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    hr = factory2->CreateSwapChainForComposition(_d3dDevice, &scDesc, nullptr, &_swapChain);
    factory2->Release();
    if (FAILED(hr) || !_swapChain) {
        Shutdown();
        return false;
    }

    hr = DCompositionCreateDevice(_dxgiDevice, __uuidof(IDCompositionDevice), reinterpret_cast<void**>(&_dcompDevice));
    if (FAILED(hr) || !_dcompDevice) {
        Shutdown();
        return false;
    }

    hr = _dcompDevice->CreateTargetForHwnd(_hwnd, TRUE, &_dcompTarget);
    if (FAILED(hr) || !_dcompTarget) {
        Shutdown();
        return false;
    }

    hr = _dcompDevice->CreateVisual(&_dcompVisual);
    if (FAILED(hr) || !_dcompVisual) {
        Shutdown();
        return false;
    }

    _dcompVisual->SetContent(_swapChain);
    _dcompTarget->SetRoot(_dcompVisual);
    _dcompDevice->Commit();

    D2D1_FACTORY_OPTIONS d2dOpt{};
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &d2dOpt,
                           reinterpret_cast<void**>(&_d2dFactory));
    if (FAILED(hr) || !_d2dFactory) {
        Shutdown();
        return false;
    }

    hr = _d2dFactory->CreateDevice(_dxgiDevice, &_d2dDevice);
    if (FAILED(hr) || !_d2dDevice) {
        Shutdown();
        return false;
    }

    hr = _d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &_d2dCtx);
    if (FAILED(hr) || !_d2dCtx) {
        Shutdown();
        return false;
    }

    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                             reinterpret_cast<IUnknown**>(&_dwriteFactory));
    if (FAILED(hr) || !_dwriteFactory) {
        Shutdown();
        return false;
    }

    if (!CreateBackbufferTarget()) {
        Shutdown();
        return false;
    }

    return true;
}

bool Presenter::CreateBackbufferTarget() {
    if (!_swapChain || !_d2dCtx) return false;

    IDXGISurface* surface = nullptr;
    HRESULT hr = _swapChain->GetBuffer(0, __uuidof(IDXGISurface), reinterpret_cast<void**>(&surface));
    if (FAILED(hr) || !surface) return false;

    D2D1_BITMAP_PROPERTIES1 props{};
    props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
    props.dpiX = _dpi;
    props.dpiY = _dpi;
    props.bitmapOptions = D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW;

    hr = _d2dCtx->CreateBitmapFromDxgiSurface(surface, &props, &_targetBitmap);
    surface->Release();
    if (FAILED(hr) || !_targetBitmap) return false;

    _d2dCtx->SetTarget(_targetBitmap);
    _d2dCtx->SetDpi(_dpi, _dpi);
    return true;
}

bool Presenter::Resize(uint32_t widthPx, uint32_t heightPx, float dpi) {
    if (!_swapChain || !_d2dCtx) return false;
    uint32_t w = (widthPx > 0) ? widthPx : 1;
    uint32_t h = (heightPx > 0) ? heightPx : 1;
    _dpi = (dpi > 0.0f) ? dpi : 96.0f;

    if (w == _widthPx && h == _heightPx && _targetBitmap) {
        _d2dCtx->SetDpi(_dpi, _dpi);
        return true;
    }

    _widthPx = w;
    _heightPx = h;
    _d2dCtx->SetTarget(nullptr);
    SafeRelease(_targetBitmap);

    HRESULT hr = _swapChain->ResizeBuffers(2, _widthPx, _heightPx, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
    if (FAILED(hr)) return false;

    return CreateBackbufferTarget();
}

bool Presenter::BeginDraw() {
    if (!_d2dCtx || !_targetBitmap) return false;
    _d2dCtx->BeginDraw();
    _d2dCtx->SetTransform(D2D1::Matrix3x2F::Identity());
    _d2dCtx->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    return true;
}

bool Presenter::EndDraw() {
    if (!_d2dCtx || !_swapChain) return false;
    HRESULT hr = _d2dCtx->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        _d2dCtx->SetTarget(nullptr);
        SafeRelease(_targetBitmap);
        CreateBackbufferTarget();
        return false;
    }
    if (FAILED(hr)) return false;
    hr = _swapChain->Present(0, 0);
    if (SUCCEEDED(hr) && _dcompDevice) {
        _dcompDevice->Commit();
    }
    return SUCCEEDED(hr);
}

void Presenter::Shutdown() {
    if (_d2dCtx) _d2dCtx->SetTarget(nullptr);
    SafeRelease(_targetBitmap);
    SafeRelease(_dwriteFactory);
    SafeRelease(_d2dCtx);
    SafeRelease(_d2dDevice);
    SafeRelease(_d2dFactory);
    SafeRelease(_dcompVisual);
    SafeRelease(_dcompTarget);
    SafeRelease(_dcompDevice);
    SafeRelease(_swapChain);
    SafeRelease(_dxgiDevice);
    SafeRelease(_d3dCtx);
    SafeRelease(_d3dDevice);
    _hwnd = nullptr;
}

} // namespace shp
