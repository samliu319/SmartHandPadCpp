#include "ui_overlay.h"
#include <algorithm>

namespace shp {

namespace {
template <typename T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

bool PointInRect(float x, float y, const D2D1_RECT_F& r) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

const wchar_t* const kPuncts[] = {L"，", L"。", L"、", L"！", L"？", L"：", L"；"};
} // namespace

UiOverlay::~UiOverlay() {
    ReleaseResources();
}

void UiOverlay::ReleaseResources() {
    SafeRelease(_brush);
    SafeRelease(_dashedStroke);
    SafeRelease(_roundStroke);
    SafeRelease(_fmtHeader);
    SafeRelease(_fmtSmall);
    SafeRelease(_fmtCand);
    SafeRelease(_fmtBadge);
    SafeRelease(_fmtPhrase);
    SafeRelease(_fmtAction);
    SafeRelease(_fmtWatermark);
}

void UiOverlay::SetHover(HitKind kind, int index) {
    _hoverKind = kind;
    _hoverIndex = index;
}

bool UiOverlay::EnsureResources(Presenter& presenter) {
    ID2D1DeviceContext* ctx = presenter.D2D();
    ID2D1Factory1* fac = presenter.D2DFactory();
    IDWriteFactory* dw = presenter.DWrite();
    if (!ctx || !fac || !dw) return false;

    if (!_brush) {
        if (FAILED(ctx->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &_brush))) return false;
    }
    if (!_dashedStroke) {
        D2D1_STROKE_STYLE_PROPERTIES props{};
        props.dashStyle = D2D1_DASH_STYLE_DASH;
        props.startCap = D2D1_CAP_STYLE_FLAT;
        props.endCap = D2D1_CAP_STYLE_FLAT;
        const float dashes[] = {4.0f, 4.0f};
        fac->CreateStrokeStyle(&props, dashes, 2, &_dashedStroke);
    }
    if (!_roundStroke) {
        D2D1_STROKE_STYLE_PROPERTIES props{};
        props.startCap = D2D1_CAP_STYLE_ROUND;
        props.endCap = D2D1_CAP_STYLE_ROUND;
        props.lineJoin = D2D1_LINE_JOIN_ROUND;
        fac->CreateStrokeStyle(&props, nullptr, 0, &_roundStroke);
    }

    auto makeFmt = [&](float size, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align, IDWriteTextFormat** out) {
        if (*out) return;
        dw->CreateTextFormat(L"Microsoft JhengHei UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                             DWRITE_FONT_STRETCH_NORMAL, size, L"zh-TW", out);
        if (*out) {
            (*out)->SetTextAlignment(align);
            (*out)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            (*out)->SetTrimming(&trim, nullptr);
        }
    };

    makeFmt(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, &_fmtHeader);
    makeFmt(11.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, &_fmtSmall);
    makeFmt(20.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, &_fmtCand);
    makeFmt(9.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, &_fmtBadge);
    makeFmt(13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, &_fmtPhrase);
    makeFmt(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, &_fmtAction);
    makeFmt(17.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, &_fmtWatermark);

    return _brush && _fmtHeader && _fmtCand && _fmtPhrase && _fmtAction;
}

float UiOverlay::MeasureTextWidth(IDWriteFactory* dw, const std::wstring& txt, IDWriteTextFormat* fmt) const {
    if (!dw || !fmt || txt.empty()) return 16.0f;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(dw->CreateTextLayout(txt.c_str(), static_cast<UINT32>(txt.size()), fmt, 400.0f, 40.0f, &layout)) || !layout) {
        return static_cast<float>(txt.size()) * 14.0f;
    }
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    layout->Release();
    return m.widthIncludingTrailingWhitespace;
}

void UiOverlay::BuildLayoutTargets(const OverlayViewState& state, Presenter& presenter, std::vector<HitTarget>& outTargets) const {
    outTargets.clear();

    // Header buttons
    outTargets.push_back(HitTarget{HitKind::ScaleDown, 0, L"", D2D1::RectF(342.0f, 6.0f, 370.0f, 32.0f)});
    outTargets.push_back(HitTarget{HitKind::ScaleUp, 0, L"", D2D1::RectF(374.0f, 6.0f, 402.0f, 32.0f)});
    outTargets.push_back(HitTarget{HitKind::HideWindow, 0, L"", D2D1::RectF(520.0f, 6.0f, 550.0f, 32.0f)});
    outTargets.push_back(HitTarget{HitKind::ToggleCaretGate, 0, L"", D2D1::RectF(406.0f, 6.0f, 514.0f, 32.0f)});
    outTargets.push_back(HitTarget{HitKind::HeaderDrag, 0, L"", D2D1::RectF(0.0f, 0.0f, kLogicalWidth, 38.0f)});

    // 9 Candidate cells
    float candStartX = 12.0f;
    float candGap = 4.0f;
    float candW = (kLogicalWidth - 24.0f - candGap * 8.0f) / 9.0f;
    for (int i = 0; i < 9; ++i) {
        float l = candStartX + i * (candW + candGap);
        std::wstring txt = (i < static_cast<int>(state.candidates.size())) ? state.candidates[static_cast<size_t>(i)] : L"";
        outTargets.push_back(HitTarget{HitKind::Candidate, i, txt, D2D1::RectF(l, 42.0f, l + candW, 90.0f)});
    }

    // Related Phrases chips
    float px = 78.0f;
    float maxRight = kLogicalWidth - 12.0f;
    IDWriteFactory* dw = presenter.DWrite();
    for (int i = 0; i < static_cast<int>(state.relatedPhrases.size()) && i < 8; ++i) {
        const std::wstring& w = state.relatedPhrases[static_cast<size_t>(i)];
        float tw = MeasureTextWidth(dw, w, _fmtPhrase);
        float chipW = std::max(34.0f, tw + 18.0f);
        if (px + chipW > maxRight) break;
        outTargets.push_back(HitTarget{HitKind::Phrase, i, w, D2D1::RectF(px, 117.0f, px + chipW, 147.0f)});
        px += chipW + 5.0f;
    }

    // Writing Canvas
    outTargets.push_back(HitTarget{HitKind::Canvas, 0, L"", D2D1::RectF(kCanvasLeft, kCanvasTop, kCanvasRight, kCanvasBottom)});

    // Bottom Actions + Punctuation (11 slots)
    float bx = 12.0f;
    float actW = 58.0f;
    float gap = 4.0f;
    HitKind actKinds[4] = {HitKind::ActionClear, HitKind::ActionBackspace, HitKind::ActionSpace, HitKind::ActionEnter};
    for (int a = 0; a < 4; ++a) {
        outTargets.push_back(HitTarget{actKinds[a], a, L"", D2D1::RectF(bx, 366.0f, bx + actW, 402.0f)});
        bx += actW + gap;
    }

    float remW = (kLogicalWidth - 20.0f - bx - gap * 6.0f) / 7.0f;
    for (int p = 0; p < 7; ++p) {
        outTargets.push_back(HitTarget{HitKind::Punctuation, p, kPuncts[p], D2D1::RectF(bx, 366.0f, bx + remW, 402.0f)});
        bx += remW + gap;
    }

    // Bottom-right resize grip
    outTargets.push_back(HitTarget{HitKind::ResizeGrip, 0, L"", D2D1::RectF(542.0f, 396.0f, 560.0f, 414.0f)});
}

HitTarget UiOverlay::HitTest(float dipX, float dipY, const OverlayViewState& state, Presenter& presenter) const {
    std::vector<HitTarget> targets;
    BuildLayoutTargets(state, presenter, targets);
    // Check specific buttons before HeaderDrag
    for (const auto& t : targets) {
        if (t.kind != HitKind::HeaderDrag && PointInRect(dipX, dipY, t.rect)) {
            return t;
        }
    }
    for (const auto& t : targets) {
        if (t.kind == HitKind::HeaderDrag && PointInRect(dipX, dipY, t.rect)) {
            return t;
        }
    }
    return HitTarget{};
}

void UiOverlay::DrawRoundedRect(ID2D1DeviceContext* ctx, ID2D1SolidColorBrush* br,
                                const D2D1_RECT_F& r, float radius,
                                const D2D1_COLOR_F& fill, const D2D1_COLOR_F& border, float borderW) {
    D2D1_ROUNDED_RECT rr{r, radius, radius};
    br->SetColor(fill);
    ctx->FillRoundedRectangle(rr, br);
    if (borderW > 0.0f && border.a > 0.0f) {
        br->SetColor(border);
        ctx->DrawRoundedRectangle(rr, br, borderW);
    }
}

void UiOverlay::DrawTextCenter(ID2D1DeviceContext* ctx, const std::wstring& txt, IDWriteTextFormat* fmt,
                               const D2D1_RECT_F& r, const D2D1_COLOR_F& color) {
    if (txt.empty() || !fmt) return;
    _brush->SetColor(color);
    ctx->DrawTextW(txt.c_str(), static_cast<UINT32>(txt.size()), fmt, r, _brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void UiOverlay::Render(Presenter& presenter, const OverlayViewState& state) {
    if (!EnsureResources(presenter)) return;
    ID2D1DeviceContext* ctx = presenter.D2D();
    ID2D1Factory1* fac = presenter.D2DFactory();

    std::vector<HitTarget> targets;
    BuildLayoutTargets(state, presenter, targets);

    // 1. Outer rounded card
    DrawRoundedRect(ctx, _brush,
                    D2D1::RectF(1.0f, 1.0f, kLogicalWidth - 1.0f, kLogicalHeight - 1.0f),
                    12.0f,
                    D2D1::ColorF(0.086f, 0.106f, 0.133f, 0.96f),
                    D2D1::ColorF(0.220f, 0.545f, 0.992f, 0.85f),
                    1.25f);

    // 2. Header bar background
    DrawRoundedRect(ctx, _brush,
                    D2D1::RectF(2.0f, 2.0f, kLogicalWidth - 2.0f, 38.0f),
                    10.0f,
                    D2D1::ColorF(0.122f, 0.149f, 0.188f, 0.98f),
                    D2D1::ColorF(0, 0, 0, 0),
                    0.0f);

    // Status dot & label
    D2D1_COLOR_F dotCol = state.tabletConnected
        ? D2D1::ColorF(0.35f, 0.88f, 0.45f, 1.0f)
        : D2D1::ColorF(0.55f, 0.62f, 0.70f, 1.0f);
    _brush->SetColor(dotCol);
    ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(18.0f, 20.0f), 4.5f, 4.5f), _brush);

    std::wstring hdrText = state.tabletConnected
        ? (L"已連線 " + state.deviceInfo)
        : L"等待手寫板 (支援滑鼠)";
    if (!state.recognizerShort.empty()) {
        hdrText += L"  [" + state.recognizerShort + L"]";
    }
    _brush->SetColor(state.tabletConnected ? D2D1::ColorF(0.55f, 0.93f, 0.60f, 1.0f) : D2D1::ColorF(0.84f, 0.88f, 0.93f, 1.0f));
    ctx->DrawTextW(hdrText.c_str(), static_cast<UINT32>(hdrText.size()), _fmtHeader,
                   D2D1::RectF(28.0f, 4.0f, 336.0f, 36.0f), _brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);

    // Header buttons
    for (const auto& t : targets) {
        if (t.kind == HitKind::ScaleDown || t.kind == HitKind::ScaleUp) {
            bool hov = (_hoverKind == t.kind);
            DrawRoundedRect(ctx, _brush, t.rect, 6.0f,
                            hov ? D2D1::ColorF(0.28f, 0.34f, 0.42f, 1.0f) : D2D1::ColorF(0.17f, 0.20f, 0.25f, 1.0f),
                            D2D1::ColorF(0.30f, 0.37f, 0.47f, 1.0f), 1.0f);
            DrawTextCenter(ctx, (t.kind == HitKind::ScaleDown) ? L"A-" : L"A+",
                           _fmtAction, t.rect, D2D1::ColorF(0.88f, 0.93f, 1.0f, 1.0f));
        } else if (t.kind == HitKind::ToggleCaretGate) {
            bool hov = (_hoverKind == HitKind::ToggleCaretGate);
            D2D1_COLOR_F bg = state.caretGateEnabled
                ? (hov ? D2D1::ColorF(0.16f, 0.30f, 0.48f, 1.0f) : D2D1::ColorF(0.12f, 0.22f, 0.36f, 1.0f))
                : (hov ? D2D1::ColorF(0.24f, 0.27f, 0.32f, 1.0f) : D2D1::ColorF(0.18f, 0.20f, 0.24f, 1.0f));
            D2D1_COLOR_F bd = state.caretGateEnabled
                ? D2D1::ColorF(0.30f, 0.58f, 0.95f, 0.85f)
                : D2D1::ColorF(0.32f, 0.36f, 0.42f, 0.8f);
            DrawRoundedRect(ctx, _brush, t.rect, 6.0f, bg, bd, 1.0f);
            DrawTextCenter(ctx, state.caretGateEnabled ? L"游標偵測: 開" : L"游標偵測: 關",
                           _fmtAction, t.rect, D2D1::ColorF(0.82f, 0.91f, 1.0f, 1.0f));
        } else if (t.kind == HitKind::HideWindow) {
            bool hov = (_hoverKind == HitKind::HideWindow);
            DrawRoundedRect(ctx, _brush, t.rect, 6.0f,
                            hov ? D2D1::ColorF(0.30f, 0.34f, 0.40f, 1.0f) : D2D1::ColorF(0.19f, 0.22f, 0.27f, 1.0f),
                            D2D1::ColorF(0.30f, 0.36f, 0.44f, 1.0f), 1.0f);
            DrawTextCenter(ctx, L"—", _fmtAction, t.rect, D2D1::ColorF(0.88f, 0.92f, 0.96f, 1.0f));
        }
    }

    // 3. Candidate row (1..9)
    for (const auto& t : targets) {
        if (t.kind != HitKind::Candidate) continue;
        bool hasText = !t.text.empty();
        bool isSelected = hasText && (t.index == state.selectedCandIndex);
        bool isHovered = hasText && (_hoverKind == HitKind::Candidate && _hoverIndex == t.index);

        D2D1_COLOR_F bg = D2D1::ColorF(0.11f, 0.13f, 0.17f, 1.0f);
        D2D1_COLOR_F bd = D2D1::ColorF(0.20f, 0.24f, 0.30f, 1.0f);
        if (isSelected) {
            bg = D2D1::ColorF(0.122f, 0.435f, 0.922f, 1.0f);
            bd = D2D1::ColorF(0.45f, 0.72f, 1.0f, 1.0f);
        } else if (isHovered) {
            bg = D2D1::ColorF(0.20f, 0.25f, 0.32f, 1.0f);
            bd = D2D1::ColorF(0.38f, 0.56f, 0.80f, 1.0f);
        } else if (hasText) {
            bg = D2D1::ColorF(0.14f, 0.17f, 0.22f, 1.0f);
            bd = D2D1::ColorF(0.26f, 0.31f, 0.39f, 1.0f);
        }

        DrawRoundedRect(ctx, _brush, t.rect, 7.0f, bg, bd, isSelected ? 1.5f : 1.0f);
        if (hasText) {
            DrawTextCenter(ctx, t.text, _fmtCand, t.rect, D2D1::ColorF(0.95f, 0.97f, 1.0f, 1.0f));
            wchar_t numBuf[4]{};
            swprintf_s(numBuf, L"%d", t.index + 1);
            _brush->SetColor(isSelected ? D2D1::ColorF(0.85f, 0.94f, 1.0f, 0.95f) : D2D1::ColorF(0.55f, 0.62f, 0.72f, 0.85f));
            ctx->DrawTextW(numBuf, 1, _fmtBadge,
                           D2D1::RectF(t.rect.left + 2.0f, t.rect.top + 2.0f, t.rect.left + 15.0f, t.rect.top + 15.0f),
                           _brush);
        }
    }

    // 4. Hint text line
    std::wstring hint = state.hintText.empty() ? L"在手寫板書寫，或直接使用滑鼠測試" : state.hintText;
    _brush->SetColor(state.selectionActive ? D2D1::ColorF(0.50f, 0.82f, 1.0f, 1.0f) : D2D1::ColorF(0.56f, 0.61f, 0.68f, 1.0f));
    ctx->DrawTextW(hint.c_str(), static_cast<UINT32>(hint.size()), _fmtSmall,
                   D2D1::RectF(14.0f, 92.0f, kLogicalWidth - 14.0f, 113.0f), _brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);

    // 5. Related Phrases row
    DrawRoundedRect(ctx, _brush, D2D1::RectF(12.0f, 117.0f, 72.0f, 147.0f), 6.0f,
                    D2D1::ColorF(0.11f, 0.18f, 0.20f, 1.0f), D2D1::ColorF(0.18f, 0.36f, 0.38f, 0.8f), 1.0f);
    DrawTextCenter(ctx, L"相關字詞", _fmtAction, D2D1::RectF(12.0f, 117.0f, 72.0f, 147.0f),
                   D2D1::ColorF(0.45f, 0.86f, 0.82f, 1.0f));

    bool hasAnyPhrase = false;
    for (const auto& t : targets) {
        if (t.kind != HitKind::Phrase) continue;
        hasAnyPhrase = true;
        bool hov = (_hoverKind == HitKind::Phrase && _hoverIndex == t.index);
        DrawRoundedRect(ctx, _brush, t.rect, 7.0f,
                        hov ? D2D1::ColorF(0.14f, 0.34f, 0.36f, 1.0f) : D2D1::ColorF(0.10f, 0.22f, 0.25f, 1.0f),
                        hov ? D2D1::ColorF(0.35f, 0.85f, 0.80f, 1.0f) : D2D1::ColorF(0.20f, 0.50f, 0.52f, 0.9f),
                        1.0f);
        DrawTextCenter(ctx, t.text, _fmtPhrase, t.rect, D2D1::ColorF(0.84f, 0.98f, 0.96f, 1.0f));
    }
    if (!hasAnyPhrase) {
        _brush->SetColor(D2D1::ColorF(0.36f, 0.41f, 0.48f, 1.0f));
        ctx->DrawTextW(L"辨識後將在此顯示相關聯想字詞", 14, _fmtSmall,
                       D2D1::RectF(80.0f, 117.0f, kLogicalWidth - 14.0f, 147.0f), _brush);
    }

    // 6. Writing canvas
    D2D1_RECT_F canvasRect = D2D1::RectF(kCanvasLeft, kCanvasTop, kCanvasRight, kCanvasBottom);
    DrawRoundedRect(ctx, _brush, canvasRect, 8.0f,
                    D2D1::ColorF(0.051f, 0.067f, 0.090f, 1.0f),
                    D2D1::ColorF(0.20f, 0.25f, 0.32f, 1.0f), 1.0f);

    float cx = (kCanvasLeft + kCanvasRight) * 0.5f;
    float cy = (kCanvasTop + kCanvasBottom) * 0.5f;
    D2D1_RECT_F boxRect = D2D1::RectF(cx - 112.0f, kCanvasTop + 4.0f, cx + 112.0f, kCanvasBottom - 4.0f);
    DrawRoundedRect(ctx, _brush, boxRect, 6.0f,
                    D2D1::ColorF(0.063f, 0.082f, 0.114f, 0.85f),
                    D2D1::ColorF(0.18f, 0.25f, 0.35f, 0.85f), 1.0f);
    _brush->SetColor(D2D1::ColorF(0.18f, 0.23f, 0.30f, 0.85f));
    ctx->DrawLine(D2D1::Point2F(cx, boxRect.top + 4.0f), D2D1::Point2F(cx, boxRect.bottom - 4.0f), _brush, 1.0f, _dashedStroke);
    ctx->DrawLine(D2D1::Point2F(boxRect.left + 4.0f, cy), D2D1::Point2F(boxRect.right - 4.0f, cy), _brush, 1.0f, _dashedStroke);

    if (state.strokes.empty()) {
        DrawTextCenter(ctx, L"請直接在此書寫文字", _fmtWatermark, canvasRect,
                       D2D1::ColorF(0.24f, 0.29f, 0.36f, 1.0f));
    } else if (fac) {
        _brush->SetColor(D2D1::ColorF(0.475f, 0.753f, 1.0f, 1.0f));
        for (const auto& pts : state.strokes) {
            if (pts.empty()) continue;
            if (pts.size() == 1) {
                ctx->FillEllipse(D2D1::Ellipse(D2D1::Point2F(pts[0].x, pts[0].y), 2.2f, 2.2f), _brush);
                continue;
            }
            ID2D1PathGeometry* path = nullptr;
            if (SUCCEEDED(fac->CreatePathGeometry(&path)) && path) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(path->Open(&sink)) && sink) {
                    sink->BeginFigure(D2D1::Point2F(pts[0].x, pts[0].y), D2D1_FIGURE_BEGIN_HOLLOW);
                    for (size_t k = 1; k + 1 < pts.size(); ++k) {
                        D2D1_POINT_2F mid = D2D1::Point2F(
                            (pts[k].x + pts[k + 1].x) * 0.5f,
                            (pts[k].y + pts[k + 1].y) * 0.5f);
                        sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(pts[k].x, pts[k].y), mid));
                    }
                    const auto& last = pts.back();
                    sink->AddLine(D2D1::Point2F(last.x, last.y));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    sink->Release();
                    ctx->DrawGeometry(path, _brush, 4.2f, _roundStroke);
                }
                path->Release();
            }
        }
    }

    // 7. Bottom actions & punctuation
    for (const auto& t : targets) {
        if (t.kind == HitKind::ActionClear || t.kind == HitKind::ActionBackspace ||
            t.kind == HitKind::ActionSpace || t.kind == HitKind::ActionEnter ||
            t.kind == HitKind::Punctuation) {
            bool hov = (_hoverKind == t.kind && _hoverIndex == t.index);
            D2D1_COLOR_F bg = hov ? D2D1::ColorF(0.22f, 0.27f, 0.34f, 1.0f) : D2D1::ColorF(0.14f, 0.17f, 0.22f, 1.0f);
            D2D1_COLOR_F fg = D2D1::ColorF(0.90f, 0.93f, 0.97f, 1.0f);
            std::wstring label = t.text;

            if (t.kind == HitKind::ActionClear) {
                bg = hov ? D2D1::ColorF(0.36f, 0.20f, 0.22f, 1.0f) : D2D1::ColorF(0.25f, 0.15f, 0.17f, 1.0f);
                fg = D2D1::ColorF(1.0f, 0.76f, 0.76f, 1.0f);
                label = L"清除";
            } else if (t.kind == HitKind::ActionBackspace) {
                label = L"退格";
            } else if (t.kind == HitKind::ActionSpace) {
                label = L"空白";
            } else if (t.kind == HitKind::ActionEnter) {
                label = L"換行";
            } else if (t.kind == HitKind::Punctuation) {
                fg = D2D1::ColorF(0.67f, 0.83f, 1.0f, 1.0f);
            }

            DrawRoundedRect(ctx, _brush, t.rect, 6.0f, bg, D2D1::ColorF(0.24f, 0.29f, 0.37f, 1.0f), 1.0f);
            DrawTextCenter(ctx, label, _fmtAction, t.rect, fg);
        }
    }

    // 8. Bottom-right resize grip indicator
    {
        bool hovGrip = (_hoverKind == HitKind::ResizeGrip);
        _brush->SetColor(hovGrip ? D2D1::ColorF(0.55f, 0.78f, 1.0f, 0.95f) : D2D1::ColorF(0.42f, 0.49f, 0.58f, 0.80f));
        ctx->DrawLine(D2D1::Point2F(546.0f, 409.0f), D2D1::Point2F(555.0f, 400.0f), _brush, 1.4f);
        ctx->DrawLine(D2D1::Point2F(550.0f, 409.0f), D2D1::Point2F(555.0f, 404.0f), _brush, 1.4f);
    }
}

} // namespace shp
