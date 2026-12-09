#pragma once
#include "ink_recognizer.h"
#include "presenter.h"
#include <d2d1_1.h>
#include <dwrite.h>
#include <string>
#include <vector>

namespace shp {

enum class HitKind {
    None = 0,
    HeaderDrag,
    ScaleDown,
    ScaleUp,
    ToggleCaretGate,
    HideWindow,
    Candidate,
    Phrase,
    Canvas,
    ActionClear,
    ActionBackspace,
    ActionSpace,
    ActionEnter,
    Punctuation,
    ResizeGrip
};

struct HitTarget {
    HitKind kind = HitKind::None;
    int index = -1;
    std::wstring text;
    D2D1_RECT_F rect{};
};

struct OverlayViewState {
    bool tabletConnected = false;
    std::wstring deviceInfo;
    std::wstring recognizerShort;
    bool caretGateEnabled = true;
    bool selectionActive = false;
    int selectedCandIndex = -1;
    std::wstring hintText;

    std::vector<std::wstring> candidates;
    std::vector<std::wstring> relatedPhrases;
    std::vector<std::vector<InkPoint>> strokes;
};

class UiOverlay {
public:
    static constexpr float kLogicalWidth = 560.0f;
    static constexpr float kLogicalHeight = 414.0f;
    static constexpr float kCanvasLeft = 12.0f;
    static constexpr float kCanvasTop = 156.0f;
    static constexpr float kCanvasRight = 548.0f;
    static constexpr float kCanvasBottom = 358.0f;

    UiOverlay() = default;
    ~UiOverlay();

    UiOverlay(const UiOverlay&) = delete;
    UiOverlay& operator=(const UiOverlay&) = delete;

    void ReleaseResources();
    void SetHover(HitKind kind, int index);

    void Render(Presenter& presenter, const OverlayViewState& state);
    HitTarget HitTest(float dipX, float dipY, const OverlayViewState& state, Presenter& presenter) const;

private:
    ID2D1SolidColorBrush* _brush = nullptr;
    ID2D1StrokeStyle* _dashedStroke = nullptr;
    ID2D1StrokeStyle* _roundStroke = nullptr;

    IDWriteTextFormat* _fmtHeader = nullptr;
    IDWriteTextFormat* _fmtSmall = nullptr;
    IDWriteTextFormat* _fmtCand = nullptr;
    IDWriteTextFormat* _fmtBadge = nullptr;
    IDWriteTextFormat* _fmtPhrase = nullptr;
    IDWriteTextFormat* _fmtAction = nullptr;
    IDWriteTextFormat* _fmtWatermark = nullptr;

    HitKind _hoverKind = HitKind::None;
    int _hoverIndex = -1;

    bool EnsureResources(Presenter& presenter);
    void BuildLayoutTargets(const OverlayViewState& state, Presenter& presenter, std::vector<HitTarget>& outTargets) const;
    static void DrawRoundedRect(ID2D1DeviceContext* ctx, ID2D1SolidColorBrush* br,
                                const D2D1_RECT_F& r, float radius,
                                const D2D1_COLOR_F& fill, const D2D1_COLOR_F& border, float borderW = 1.0f);
    void DrawTextCenter(ID2D1DeviceContext* ctx, const std::wstring& txt, IDWriteTextFormat* fmt,
                        const D2D1_RECT_F& r, const D2D1_COLOR_F& color);
    float MeasureTextWidth(IDWriteFactory* dw, const std::wstring& txt, IDWriteTextFormat* fmt) const;
};

} // namespace shp
