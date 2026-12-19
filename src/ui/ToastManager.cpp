#include "ui/ToastManager.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "ui/BottomDock.h"
#include "ui/MenuAnimator.h"
#include "ui/Theme.h"

namespace volt {

namespace {

template <typename T>
void SafeRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

// Crisp 15px-diameter (r = 6.5px) 240-deg clockwise spinner arc centered at (0, 0)
ID2D1PathGeometry* BuildSpinnerArcGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }

    constexpr float kR    = 6.5f;
    constexpr float kEndX = -5.6291651f; // -6.5 * sqrt(3)/2
    constexpr float kEndY = 3.25f;       // +6.5 * 0.5

    sink->BeginFigure(D2D1::Point2F(0.0f, -kR), D2D1_FIGURE_BEGIN_HOLLOW);
    D2D1_ARC_SEGMENT arc{};
    arc.point          = D2D1::Point2F(kEndX, kEndY);
    arc.size           = D2D1::SizeF(kR, kR);
    arc.rotationAngle  = 0.0f;
    arc.sweepDirection = D2D1_SWEEP_DIRECTION_CLOCKWISE;
    arc.arcSize        = D2D1_ARC_SIZE_LARGE;
    sink->AddArc(arc);
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Crisp 15x15px checkmark centered at (0, 0)
ID2D1PathGeometry* BuildCheckmarkGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }

    sink->BeginFigure(D2D1::Point2F(-5.4f, 0.3f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(-1.5f, 4.3f));
    sink->AddLine(D2D1::Point2F(5.8f, -3.9f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Crisp 15x15px equilateral warning triangle centered at (0, 0)
ID2D1PathGeometry* BuildWarnTriangleGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }

    sink->BeginFigure(D2D1::Point2F(0.0f, -6.4f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(6.8f, 5.6f));
    sink->AddLine(D2D1::Point2F(-6.8f, 5.6f));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

// Crisp 15x15px error cross centered at (0, 0)
ID2D1PathGeometry* BuildErrorCrossGeometry(ID2D1Factory* factory) noexcept {
    if (!factory) {
        return nullptr;
    }
    ID2D1PathGeometry* geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) {
        return nullptr;
    }
    ID2D1GeometrySink* sink = nullptr;
    if (FAILED(geo->Open(&sink)) || !sink) {
        geo->Release();
        return nullptr;
    }

    sink->BeginFigure(D2D1::Point2F(-4.9f, -4.9f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(4.9f, 4.9f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    sink->BeginFigure(D2D1::Point2F(4.9f, -4.9f), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine(D2D1::Point2F(-4.9f, 4.9f));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);

    const HRESULT hr = sink->Close();
    sink->Release();
    if (FAILED(hr)) {
        geo->Release();
        return nullptr;
    }
    return geo;
}

IDWriteTextFormat* CreateTrimmedFormat(IDWriteFactory* dw,
                                       float fontSize,
                                       DWRITE_FONT_WEIGHT weight,
                                       IDWriteInlineObject** outEllipsis) noexcept {
    if (!dw) {
        return nullptr;
    }
    IDWriteTextFormat* fmt = nullptr;
    HRESULT hr = dw->CreateTextFormat(
        Theme::FONT_FAMILY,
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        fontSize,
        L"vi-VN",
        &fmt
    );
    if (FAILED(hr) || !fmt) {
        hr = dw->CreateTextFormat(
            Theme::FONT_FAMILY_FALLBACK,
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            fontSize,
            L"vi-VN",
            &fmt
        );
    }
    if (FAILED(hr) || !fmt) {
        return nullptr;
    }
    fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);

    if (outEllipsis != nullptr) {
        IDWriteInlineObject* sign = nullptr;
        if (SUCCEEDED(dw->CreateEllipsisTrimmingSign(fmt, &sign)) && sign) {
            const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_WORD, 0u, 0u};
            fmt->SetTrimming(&trim, sign);
            *outEllipsis = sign;
        }
    }
    return fmt;
}

} // namespace

// ============================================================================
// ToastEntry RAII Layout Management
// ============================================================================

ToastManager::ToastEntry::ToastEntry(ToastEntry&& other) noexcept
    : state(other.state)
    , kind(other.kind)
    , reqId(other.reqId)
    , sticky(other.sticky)
    , title(std::move(other.title))
    , subtitle(std::move(other.subtitle))
    , actions(std::move(other.actions))
    , enterElapsed(other.enterElapsed)
    , exitElapsed(other.exitElapsed)
    , spinnerDeg(other.spinnerDeg)
    , holdDurationMs(other.holdDurationMs)
    , holdExpireTick(other.holdExpireTick)
    , currentSlotY(other.currentSlotY)
    , startSlotY(other.startSlotY)
    , targetSlotY(other.targetSlotY)
    , slotAnimElapsed(other.slotAnimElapsed)
    , titleLayout(other.titleLayout)
    , subLayout(other.subLayout)
    , naturalTextW(other.naturalTextW)
    , layoutMaxW(other.layoutMaxW)
    , cachedBoxW(other.cachedBoxW)
    , cachedTitleH(other.cachedTitleH)
    , cachedSubH(other.cachedSubH)
    , cachedActionRowH(other.cachedActionRowH)
    , cachedBoxH(other.cachedBoxH)
    , cachedActionWidths(std::move(other.cachedActionWidths)) {
    other.titleLayout = nullptr;
    other.subLayout   = nullptr;
}

ToastManager::ToastEntry& ToastManager::ToastEntry::operator=(ToastEntry&& other) noexcept {
    if (this != &other) {
        ReleaseLayouts();
        state              = other.state;
        kind               = other.kind;
        reqId              = other.reqId;
        sticky             = other.sticky;
        title              = std::move(other.title);
        subtitle           = std::move(other.subtitle);
        actions            = std::move(other.actions);
        enterElapsed       = other.enterElapsed;
        exitElapsed        = other.exitElapsed;
        spinnerDeg         = other.spinnerDeg;
        holdDurationMs     = other.holdDurationMs;
        holdExpireTick     = other.holdExpireTick;
        currentSlotY       = other.currentSlotY;
        startSlotY         = other.startSlotY;
        targetSlotY        = other.targetSlotY;
        slotAnimElapsed    = other.slotAnimElapsed;
        titleLayout        = other.titleLayout;
        subLayout          = other.subLayout;
        naturalTextW       = other.naturalTextW;
        layoutMaxW         = other.layoutMaxW;
        cachedBoxW         = other.cachedBoxW;
        cachedTitleH       = other.cachedTitleH;
        cachedSubH         = other.cachedSubH;
        cachedActionRowH   = other.cachedActionRowH;
        cachedBoxH         = other.cachedBoxH;
        cachedActionWidths = std::move(other.cachedActionWidths);
        other.titleLayout  = nullptr;
        other.subLayout    = nullptr;
    }
    return *this;
}

void ToastManager::ToastEntry::ReleaseLayouts() const noexcept {
    SafeRelease(titleLayout);
    SafeRelease(subLayout);
    layoutMaxW = -1.0f;
}

void ToastManager::ToastEntry::InvalidateText() noexcept {
    ReleaseLayouts();
    naturalTextW = -1.0f;
    cachedActionWidths.clear();
    cachedTitleH     = 18.0f;
    cachedSubH       = subtitle.empty() ? 0.0f : 15.0f;
    cachedActionRowH = actions.empty() ? 0.0f : (kActionTopGap + kActionBtnH);
    const float baseH = subtitle.empty() ? kHeight1Line : kHeight2Line;
    cachedBoxH = actions.empty()
        ? baseH
        : (10.0f + cachedTitleH + (subtitle.empty() ? 0.0f : (kTitleSubGap + cachedSubH)) + cachedActionRowH + 10.0f);
}

// ============================================================================
// ToastManager Lifecycle & Resources
// ============================================================================

ToastManager::~ToastManager() noexcept {
    toasts_.clear();
    DiscardResources();
}

bool ToastManager::EnsureResources(ID2D1Factory* factory, ID2D1HwndRenderTarget* rt) noexcept {
    if (!factory || !rt) {
        return false;
    }
    if (cachedFactory_ == factory && cachedRt_ == rt &&
        cachedRoundStroke_ && cachedSpinnerArcGeo_ && cachedCheckGeo_ &&
        cachedWarnTriGeo_ && cachedErrorGeo_) {
        return true;
    }

    SafeRelease(cachedErrorGeo_);
    SafeRelease(cachedWarnTriGeo_);
    SafeRelease(cachedCheckGeo_);
    SafeRelease(cachedSpinnerArcGeo_);
    SafeRelease(cachedRoundStroke_);
    cachedFactory_ = nullptr;
    cachedRt_      = nullptr;

    const D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND
    );
    if (FAILED(factory->CreateStrokeStyle(strokeProps, nullptr, 0, &cachedRoundStroke_))) {
        DiscardResources();
        return false;
    }

    cachedSpinnerArcGeo_ = BuildSpinnerArcGeometry(factory);
    cachedCheckGeo_      = BuildCheckmarkGeometry(factory);
    cachedWarnTriGeo_    = BuildWarnTriangleGeometry(factory);
    cachedErrorGeo_      = BuildErrorCrossGeometry(factory);
    if (!cachedSpinnerArcGeo_ || !cachedCheckGeo_ || !cachedWarnTriGeo_ || !cachedErrorGeo_) {
        DiscardResources();
        return false;
    }

    cachedFactory_ = factory;
    cachedRt_      = rt;
    return true;
}

void ToastManager::EnsureTextFormats(IDWriteFactory* dw) noexcept {
    if (!dw || cachedDw_ == dw) {
        return;
    }
    ReleaseTextFormats();
    cachedDw_        = dw;
    cachedTitleFmt_  = CreateTrimmedFormat(dw, 13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &cachedTitleEllipsis_);
    cachedSubFmt_    = CreateTrimmedFormat(dw, 11.0f, DWRITE_FONT_WEIGHT_REGULAR, &cachedSubEllipsis_);
    cachedActionFmt_ = CreateTrimmedFormat(dw, 11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, &cachedActionEllipsis_);
    if (cachedActionFmt_) {
        cachedActionFmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        cachedActionFmt_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        cachedActionFmt_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    for (auto& t : toasts_) {
        t.InvalidateText();
    }
}

void ToastManager::ReleaseTextFormats() noexcept {
    for (auto& t : toasts_) {
        t.ReleaseLayouts();
    }
    SafeRelease(cachedActionEllipsis_);
    SafeRelease(cachedSubEllipsis_);
    SafeRelease(cachedTitleEllipsis_);
    SafeRelease(cachedActionFmt_);
    SafeRelease(cachedSubFmt_);
    SafeRelease(cachedTitleFmt_);
    cachedDw_ = nullptr;
}

void ToastManager::DiscardResources() noexcept {
    SafeRelease(cachedErrorGeo_);
    SafeRelease(cachedWarnTriGeo_);
    SafeRelease(cachedCheckGeo_);
    SafeRelease(cachedSpinnerArcGeo_);
    SafeRelease(cachedRoundStroke_);
    cachedFactory_ = nullptr;
    cachedRt_      = nullptr;
    ReleaseTextFormats();
}

bool ToastManager::EnsureEntryLayouts(const UiResources& ui,
                                      const ToastEntry& entry,
                                      float maxSafeW) const noexcept {
    const float prevBoxH = entry.cachedBoxH;
    if (!ui.dw) {
        entry.cachedBoxW = (std::clamp)(entry.cachedBoxW, 210.0f, maxSafeW);
        const float baseH = entry.subtitle.empty() ? kHeight1Line : kHeight2Line;
        entry.cachedActionRowH = entry.actions.empty() ? 0.0f : (kActionTopGap + kActionBtnH);
        entry.cachedBoxH = entry.actions.empty()
            ? baseH
            : (10.0f + 18.0f + (entry.subtitle.empty() ? 0.0f : (kTitleSubGap + 15.0f)) + entry.cachedActionRowH + 10.0f);
        return std::fabs(entry.cachedBoxH - prevBoxH) > 0.25f;
    }
    IDWriteTextFormat* titleFmt = cachedTitleFmt_ ? cachedTitleFmt_ : (ui.fontBody ? ui.fontBody : ui.fontCardTitle);
    IDWriteTextFormat* subFmt   = cachedSubFmt_   ? cachedSubFmt_   : (ui.fontBadge ? ui.fontBadge : ui.fontSmall);
    if (!titleFmt) {
        return false;
    }

    const bool hasSub = !entry.subtitle.empty();
    const bool hasActions = !entry.actions.empty();

    // 1. Measure real natural single-line width via IDWriteTextLayout::GetMetrics() ONCE per text change!
    if (entry.naturalTextW < 0.0f || !entry.titleLayout || (hasSub && !entry.subLayout) ||
        entry.cachedActionWidths.size() != entry.actions.size()) {
        entry.ReleaseLayouts();
        float maxW = 0.0f;

        if (SUCCEEDED(ui.dw->CreateTextLayout(
                entry.title.data(),
                static_cast<UINT32>(entry.title.size()),
                titleFmt,
                2000.0f,
                kTitleMaxH,
                &entry.titleLayout)) && entry.titleLayout) {
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(entry.titleLayout->GetMetrics(&tm))) {
                maxW = (std::max)(maxW, tm.widthIncludingTrailingWhitespace);
            }
        }

        if (hasSub && subFmt) {
            if (SUCCEEDED(ui.dw->CreateTextLayout(
                    entry.subtitle.data(),
                    static_cast<UINT32>(entry.subtitle.size()),
                    subFmt,
                    2000.0f,
                    kSubMaxH,
                    &entry.subLayout)) && entry.subLayout) {
                DWRITE_TEXT_METRICS sm{};
                if (SUCCEEDED(entry.subLayout->GetMetrics(&sm))) {
                    maxW = (std::max)(maxW, sm.widthIncludingTrailingWhitespace);
                }
            }
        }

        entry.cachedActionWidths.clear();
        if (hasActions) {
            IDWriteTextFormat* actFmt = cachedActionFmt_ ? cachedActionFmt_ : (ui.fontBadge ? ui.fontBadge : subFmt);
            entry.cachedActionWidths.reserve(entry.actions.size());
            float actionsTotalW = 0.0f;
            for (size_t i = 0; i < entry.actions.size(); ++i) {
                float lblW = 48.0f;
                if (actFmt && !entry.actions[i].label.empty()) {
                    IDWriteTextLayout* btnLayout = nullptr;
                    if (SUCCEEDED(ui.dw->CreateTextLayout(
                            entry.actions[i].label.data(),
                            static_cast<UINT32>(entry.actions[i].label.size()),
                            actFmt,
                            600.0f,
                            kActionBtnH,
                            &btnLayout)) && btnLayout) {
                        DWRITE_TEXT_METRICS bm{};
                        if (SUCCEEDED(btnLayout->GetMetrics(&bm))) {
                            lblW = std::ceil(bm.widthIncludingTrailingWhitespace);
                        }
                        btnLayout->Release();
                    }
                }
                const float btnW = (std::max)(kActionBtnMinW, lblW + kActionBtnPadX * 2.0f);
                entry.cachedActionWidths.push_back(btnW);
                actionsTotalW += btnW;
                if (i + 1 < entry.actions.size()) {
                    actionsTotalW += kActionBtnGap;
                }
            }
            maxW = (std::max)(maxW, actionsTotalW);
        }

        entry.naturalTextW = std::ceil(maxW) + 2.0f;
        entry.layoutMaxW   = -1.0f;
    }

    // 2. Auto-fit card width cleanly into [210.0f, maxSafeW] using exact 62px chrome (18+15+11+18).
    //    Keep sticky countdown toast width stable across 60s -> 9s updates to avoid horizontal jitter.
    const float desiredBoxW = entry.naturalTextW + kChromeWidth;
    const float stableW = entry.sticky ? (std::max)(entry.cachedBoxW, desiredBoxW) : desiredBoxW;
    entry.cachedBoxW = (std::clamp)(stableW, 210.0f, maxSafeW);
    const float availTextW = (std::max)(40.0f, entry.cachedBoxW - kChromeWidth);

    // 3. Clamp cached layouts to availTextW & measure wrapped 2-line heights ONLY when width/text changes!
    if (std::fabs(entry.layoutMaxW - availTextW) > 0.25f) {
        float titleH = 18.0f;
        if (entry.titleLayout) {
            entry.titleLayout->SetMaxWidth(availTextW);
            entry.titleLayout->SetMaxHeight(kTitleMaxH);
            DWRITE_TEXT_METRICS tm{};
            if (SUCCEEDED(entry.titleLayout->GetMetrics(&tm))) {
                titleH = (std::clamp)(std::ceil(tm.height), 18.0f, kTitleMaxH);
            }
        }

        float subH = 0.0f;
        if (hasSub && entry.subLayout) {
            entry.subLayout->SetMaxWidth(availTextW);
            entry.subLayout->SetMaxHeight(kSubMaxH);
            DWRITE_TEXT_METRICS sm{};
            if (SUCCEEDED(entry.subLayout->GetMetrics(&sm))) {
                subH = (std::clamp)(std::ceil(sm.height), 15.0f, kSubMaxH);
            }
        }

        entry.cachedTitleH     = titleH;
        entry.cachedSubH       = subH;
        entry.cachedActionRowH = hasActions ? (kActionTopGap + kActionBtnH) : 0.0f;
        if (hasActions) {
            entry.cachedBoxH = 10.0f + titleH + (hasSub ? (kTitleSubGap + subH) : 0.0f) + entry.cachedActionRowH + 10.0f;
        } else {
            entry.cachedBoxH = hasSub
                ? (std::max)(kHeight2Line, 9.0f + titleH + kTitleSubGap + subH + 9.0f)
                : (std::max)(kHeight1Line, 10.0f + titleH + 10.0f);
        }
        entry.layoutMaxW = availTextW;
    }

    return std::fabs(entry.cachedBoxH - prevBoxH) > 0.25f;
}

// ============================================================================
// Stack & One-Shot Hold Timer Scheduling (0.0000% CPU Idle while Holding!)
// ============================================================================

ToastManager::ToastEntry* ToastManager::FindByReqId(uint64_t reqId) noexcept {
    if (reqId == 0) {
        return nullptr;
    }
    for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
        if (it->reqId == reqId) {
            return &(*it);
        }
    }
    return nullptr;
}

void ToastManager::EvictOldestNonStickyIfFull() noexcept {
    while (toasts_.size() >= kMaxStackedToasts) {
        auto it = std::find_if(toasts_.begin(), toasts_.end(), [](const ToastEntry& e) noexcept {
            return !e.sticky;
        });
        if (it != toasts_.end()) {
            toasts_.erase(it);
        } else {
            break;
        }
    }
}

void ToastManager::RecalculateStackTargets() noexcept {
    float accumY = 0.0f;
    // Newest toast (back) sits at slotY = 0; older toast above it sits at newest.Height() + kStackGap.
    for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
        if (std::fabs(it->targetSlotY - accumY) > 0.25f) {
            it->startSlotY      = it->currentSlotY;
            it->targetSlotY     = accumY;
            it->slotAnimElapsed = 0.0f;
        }
        accumY += it->Height() + kStackGap;
    }
}

void ToastManager::ScheduleNextHoldTimer() noexcept {
    const ULONGLONG now = ::GetTickCount64();
    bool foundHolding = false;
    ULONGLONG earliestRemainMs = 0;

    for (const auto& t : toasts_) {
        if (t.state != State::Holding || t.sticky || t.holdExpireTick == 0) {
            continue;
        }
        const ULONGLONG rem = (t.holdExpireTick > now) ? (t.holdExpireTick - now) : 16ULL;
        if (!foundHolding || rem < earliestRemainMs) {
            foundHolding     = true;
            earliestRemainMs = rem;
        }
    }

    if (foundHolding) {
        pendingHoldCancel_ = true;
        pendingHoldStart_  = true;
        pendingHoldMs_     = static_cast<UINT>((std::clamp)(earliestRemainMs, 16ULL, 60000ULL));
    } else {
        pendingHoldStart_  = false;
        pendingHoldCancel_ = true;
    }
}

// ============================================================================
// Public Toast Triggers
// ============================================================================

void ToastManager::ShowLoading(uint64_t reqId, std::wstring title, std::wstring subtitle) {
    if (title.empty()) {
        return;
    }

    if (ToastEntry* existing = FindByReqId(reqId)) {
        if (existing->state == State::Exiting) {
            const float remaining = 1.0f - MenuAnimator::EaseOutCubic(existing->exitElapsed / kExitSec);
            existing->enterElapsed = remaining * kEnterSec;
        }
        existing->state          = State::Loading;
        existing->kind           = ToastKind::Info;
        existing->sticky         = false;
        existing->actions.clear();
        existing->title          = std::move(title);
        existing->subtitle       = std::move(subtitle);
        existing->exitElapsed    = 0.0f;
        existing->holdExpireTick = 0;
        existing->InvalidateText();
        RecalculateStackTargets();
        ScheduleNextHoldTimer();
        return;
    }

    EvictOldestNonStickyIfFull();

    ToastEntry entry{};
    entry.state           = State::Loading;
    entry.kind            = ToastKind::Info;
    entry.reqId           = reqId;
    entry.title           = std::move(title);
    entry.subtitle        = std::move(subtitle);
    entry.enterElapsed    = 0.0f;
    entry.spinnerDeg      = 0.0f;
    entry.slotAnimElapsed = kSlotSlideSec;
    entry.InvalidateText();
    toasts_.push_back(std::move(entry));
    RecalculateStackTargets();
    ScheduleNextHoldTimer();
}

void ToastManager::UpdateLoading(uint64_t reqId, std::wstring title, std::wstring subtitle) {
    ToastEntry* existing = FindByReqId(reqId);
    if (!existing || existing->state != State::Loading) {
        return;
    }
    if (!title.empty()) {
        existing->title = std::move(title);
    }
    existing->subtitle = std::move(subtitle);
    existing->InvalidateText();
    RecalculateStackTargets();
}

void ToastManager::FinishSuccess(
    uint64_t reqId,
    bool isTurnedOnStyle,
    std::wstring title,
    std::wstring subtitle) {
    if (title.empty()) {
        return;
    }
    const ToastKind targetKind = isTurnedOnStyle ? ToastKind::SuccessOn : ToastKind::SuccessOff;
    const ULONGLONG now = ::GetTickCount64();

    if (ToastEntry* existing = FindByReqId(reqId)) {
        if (existing->state == State::Exiting) {
            existing->enterElapsed = 0.0f;
        }
        existing->state          = State::Holding;
        existing->kind           = targetKind;
        existing->sticky         = false;
        existing->actions.clear();
        existing->title          = std::move(title);
        existing->subtitle       = std::move(subtitle);
        existing->exitElapsed    = 0.0f;
        existing->holdDurationMs = kHoldSuccessMs;
        existing->holdExpireTick = (existing->enterElapsed >= kEnterSec)
            ? (now + static_cast<ULONGLONG>(kHoldSuccessMs))
            : 0;
        existing->InvalidateText();
        RecalculateStackTargets();
        ScheduleNextHoldTimer();
        return;
    }

    EvictOldestNonStickyIfFull();

    ToastEntry entry{};
    entry.state           = State::Holding;
    entry.kind            = targetKind;
    entry.reqId           = reqId;
    entry.title           = std::move(title);
    entry.subtitle        = std::move(subtitle);
    entry.enterElapsed    = 0.0f;
    entry.holdDurationMs  = kHoldSuccessMs;
    entry.holdExpireTick  = 0; // Armed when 180ms Enter completes
    entry.slotAnimElapsed = kSlotSlideSec;
    entry.InvalidateText();
    toasts_.push_back(std::move(entry));
    RecalculateStackTargets();
    ScheduleNextHoldTimer();
}

void ToastManager::FinishError(
    uint64_t reqId,
    std::wstring title,
    std::wstring subtitle) {
    if (title.empty()) {
        return;
    }
    const ULONGLONG now = ::GetTickCount64();

    if (ToastEntry* existing = FindByReqId(reqId)) {
        if (existing->state == State::Exiting) {
            existing->enterElapsed = 0.0f;
        }
        existing->state          = State::Holding;
        existing->kind           = ToastKind::Error;
        existing->sticky         = false;
        existing->actions.clear();
        existing->title          = std::move(title);
        existing->subtitle       = std::move(subtitle);
        existing->exitElapsed    = 0.0f;
        existing->holdDurationMs = kHoldErrorMs;
        existing->holdExpireTick = (existing->enterElapsed >= kEnterSec)
            ? (now + static_cast<ULONGLONG>(kHoldErrorMs))
            : 0;
        existing->InvalidateText();
        RecalculateStackTargets();
        ScheduleNextHoldTimer();
        return;
    }

    EvictOldestNonStickyIfFull();

    ToastEntry entry{};
    entry.state           = State::Holding;
    entry.kind            = ToastKind::Error;
    entry.reqId           = reqId;
    entry.title           = std::move(title);
    entry.subtitle        = std::move(subtitle);
    entry.enterElapsed    = 0.0f;
    entry.holdDurationMs  = kHoldErrorMs;
    entry.holdExpireTick  = 0;
    entry.slotAnimElapsed = kSlotSlideSec;
    entry.InvalidateText();
    toasts_.push_back(std::move(entry));
    RecalculateStackTargets();
    ScheduleNextHoldTimer();
}

void ToastManager::ShowNotice(std::wstring title, std::wstring subtitle, ToastKind kind) {
    if (title.empty()) {
        return;
    }

    EvictOldestNonStickyIfFull();

    ToastEntry entry{};
    entry.state           = State::Holding;
    entry.kind            = kind;
    entry.reqId           = 0;
    entry.title           = std::move(title);
    entry.subtitle        = std::move(subtitle);
    entry.enterElapsed    = 0.0f;
    entry.holdDurationMs  = (kind == ToastKind::Error) ? kHoldErrorMs : kHoldSuccessMs;
    entry.holdExpireTick  = 0;
    entry.slotAnimElapsed = kSlotSlideSec;
    entry.InvalidateText();
    toasts_.push_back(std::move(entry));
    RecalculateStackTargets();
    ScheduleNextHoldTimer();
}

void ToastManager::ShowOrUpdateStickyActionToast(
    uint64_t reqId,
    std::wstring title,
    std::wstring subtitle,
    ToastKind kind,
    std::vector<ToastActionButton> actions) {
    if (title.empty()) {
        return;
    }

    if (ToastEntry* existing = FindByReqId(reqId)) {
        bool labelsChanged = (existing->title != title) || (existing->subtitle != subtitle) ||
                             (existing->actions.size() != actions.size());
        if (!labelsChanged) {
            for (size_t i = 0; i < actions.size(); ++i) {
                if (existing->actions[i].label != actions[i].label ||
                    existing->actions[i].isDanger != actions[i].isDanger) {
                    labelsChanged = true;
                    break;
                }
            }
        }
        if (existing->state == State::Exiting) {
            existing->enterElapsed = kEnterSec;
            existing->exitElapsed  = 0.0f;
        }
        existing->state          = State::Holding;
        existing->sticky         = true;
        existing->kind           = kind;
        existing->holdExpireTick = 0;
        existing->title          = std::move(title);
        existing->subtitle       = std::move(subtitle);
        existing->actions        = std::move(actions);
        if (labelsChanged) {
            existing->InvalidateText();
            RecalculateStackTargets();
        }
        ScheduleNextHoldTimer();
        return;
    }

    EvictOldestNonStickyIfFull();

    ToastEntry entry{};
    entry.state           = State::Holding;
    entry.kind            = kind;
    entry.reqId           = reqId;
    entry.sticky          = true;
    entry.title           = std::move(title);
    entry.subtitle        = std::move(subtitle);
    entry.actions         = std::move(actions);
    entry.enterElapsed    = 0.0f;
    entry.holdDurationMs  = 0;
    entry.holdExpireTick  = 0;
    entry.slotAnimElapsed = kSlotSlideSec;
    entry.InvalidateText();
    toasts_.push_back(std::move(entry));
    RecalculateStackTargets();
    ScheduleNextHoldTimer();
}

void ToastManager::DismissByReqId(uint64_t reqId) noexcept {
    if (reqId == 0) {
        return;
    }
    bool changed = false;
    for (auto& t : toasts_) {
        if (t.reqId == reqId && t.state != State::Exiting) {
            t.state          = State::Exiting;
            t.exitElapsed    = 0.0f;
            t.holdExpireTick = 0;
            t.sticky         = false;
            changed          = true;
        }
    }
    if (hoverReqId_ == reqId) {
        hoverReqId_     = 0;
        hoverActionIdx_ = -1;
        hoverAnyToast_  = false;
    }
    if (changed) {
        ScheduleNextHoldTimer();
    }
}

void ToastManager::OnHoldTimerExpired() noexcept {
    const ULONGLONG now = ::GetTickCount64();
    bool anyExpired = false;

    for (auto& t : toasts_) {
        if (t.state == State::Holding && !t.sticky && t.holdExpireTick != 0 && now + 15ULL >= t.holdExpireTick) {
            t.state          = State::Exiting;
            t.exitElapsed    = 0.0f;
            t.holdExpireTick = 0;
            anyExpired       = true;
        }
    }

    // Fallback if timer fired with all non-sticky holding toasts un-stamped
    if (!anyExpired) {
        for (auto& t : toasts_) {
            if (t.state == State::Holding && !t.sticky) {
                t.state          = State::Exiting;
                t.exitElapsed    = 0.0f;
                t.holdExpireTick = 0;
            }
        }
    }

    ScheduleNextHoldTimer();
}

void ToastManager::ResetHidden() noexcept {
    toasts_.clear();
    pendingHoldStart_  = false;
    pendingHoldCancel_ = true;
    hoverReqId_        = 0;
    hoverActionIdx_    = -1;
    hoverAnyToast_     = false;
}

bool ToastManager::ConsumeHoldStart(UINT& outHoldMs) noexcept {
    if (!pendingHoldStart_) {
        return false;
    }
    pendingHoldStart_ = false;
    outHoldMs         = pendingHoldMs_;
    return true;
}

bool ToastManager::ConsumeHoldCancel() noexcept {
    if (!pendingHoldCancel_) {
        return false;
    }
    pendingHoldCancel_ = false;
    return true;
}

// ============================================================================
// Animation State Machine (0.0000% CPU Idle during static Holding & Empty!)
// ============================================================================

bool ToastManager::NeedsAnimation() const noexcept {
    for (const auto& t : toasts_) {
        if (t.state == State::Loading || t.state == State::Exiting) {
            return true;
        }
        if (t.enterElapsed < kEnterSec || t.slotAnimElapsed < kSlotSlideSec) {
            return true;
        }
    }
    return false;
}

bool ToastManager::IsVisible() const noexcept {
    return !toasts_.empty();
}

bool ToastManager::Update(float dtSeconds) noexcept {
    if (toasts_.empty()) {
        return false;
    }
    const float dt = (std::clamp)(dtSeconds, 0.0f, 0.05f);
    const ULONGLONG now = ::GetTickCount64();
    bool removedAny = false;
    bool holdScheduleChanged = false;

    for (auto it = toasts_.begin(); it != toasts_.end();) {
        ToastEntry& t = *it;

        if (t.enterElapsed < kEnterSec) {
            t.enterElapsed = (std::min)(kEnterSec, t.enterElapsed + dt);
            if (t.enterElapsed >= kEnterSec && t.state == State::Holding && !t.sticky && t.holdExpireTick == 0) {
                t.holdExpireTick    = now + static_cast<ULONGLONG>(t.holdDurationMs);
                holdScheduleChanged = true;
            }
        }

        if (t.slotAnimElapsed < kSlotSlideSec) {
            t.slotAnimElapsed = (std::min)(kSlotSlideSec, t.slotAnimElapsed + dt);
            const float k = MenuAnimator::EaseOutCubic(t.slotAnimElapsed / kSlotSlideSec);
            t.currentSlotY = t.startSlotY + (t.targetSlotY - t.startSlotY) * k;
        } else {
            t.currentSlotY = t.targetSlotY;
        }

        if (t.state == State::Loading) {
            t.spinnerDeg = std::fmod(t.spinnerDeg + kSpinnerDegPerSec * dt, 360.0f);
            ++it;
        } else if (t.state == State::Holding) {
            if (!t.sticky && t.holdExpireTick != 0 && now >= t.holdExpireTick) {
                t.state          = State::Exiting;
                t.exitElapsed    = 0.0f;
                t.holdExpireTick = 0;
                holdScheduleChanged = true;
            }
            ++it;
        } else {
            // State::Exiting (160ms fade-out)
            t.exitElapsed += dt;
            if (t.exitElapsed >= kExitSec) {
                it = toasts_.erase(it);
                removedAny = true;
            } else {
                ++it;
            }
        }
    }

    if (removedAny && !toasts_.empty()) {
        RecalculateStackTargets();
    }
    if (holdScheduleChanged || removedAny) {
        ScheduleNextHoldTimer();
    }

    return NeedsAnimation();
}

// ============================================================================
// Geometry, HitTest & Click-to-Dismiss
// ============================================================================

float ToastManager::ComputeMaxSafeWidth(float clientW) noexcept {
    return (std::min)(kMaxToastWidth, (std::max)(210.0f, clientW - 40.0f));
}

bool ToastManager::ShouldLiftAboveDock(float clientW) const noexcept {
    const float maxSafeW  = ComputeMaxSafeWidth(clientW);
    const float right     = clientW - 20.0f;
    const float dockRight = (clientW + BottomDock::kBarWidth) * 0.5f;
    for (const auto& t : toasts_) {
        const float boxW = (std::clamp)(t.cachedBoxW, 210.0f, maxSafeW);
        if ((right - boxW) < (dockRight + 12.0f)) {
            return true;
        }
    }
    return false;
}

D2D1_RECT_F ToastManager::ComputeEntryRect(const ToastEntry& entry,
                                           float clientW,
                                           float clientH) const noexcept {
    const float maxSafeW = ComputeMaxSafeWidth(clientW);
    const float boxW     = (std::clamp)(entry.cachedBoxW, 210.0f, maxSafeW);
    const float boxH     = entry.Height();

    float slideY = 0.0f;
    if (entry.state == State::Exiting) {
        const float exitT = MenuAnimator::EaseOutCubic(entry.exitElapsed / kExitSec);
        slideY = exitT * 4.0f; // subtle 4px settle during 160ms fade-out
    } else if (entry.enterElapsed < kEnterSec) {
        const float enterT = MenuAnimator::EaseOutCubic(entry.enterElapsed / kEnterSec);
        slideY = (1.0f - enterT) * 8.0f; // slide UP 8px -> 0px during 180ms Enter
    }

    const float right      = clientW - 20.0f;
    const float baseBottom = ShouldLiftAboveDock(clientW) ? (clientH - 94.0f) : (clientH - 20.0f);
    const float bottom     = baseBottom - entry.currentSlotY + slideY;
    return D2D1::RectF(right - boxW, bottom - boxH, right, bottom);
}

float ToastManager::ComputeEntryAlpha(const ToastEntry& entry) const noexcept {
    if (entry.state == State::Exiting) {
        return 1.0f - MenuAnimator::EaseOutCubic(entry.exitElapsed / kExitSec);
    }
    return MenuAnimator::EaseOutCubic(entry.enterElapsed / kEnterSec);
}

D2D1_COLOR_F ToastManager::AccentColorFor(const ToastEntry& entry) const noexcept {
    if (entry.state == State::Loading) {
        return Theme::TOAST31_INFO;
    }
    switch (entry.kind) {
        case ToastKind::SuccessOn:
        case ToastKind::SuccessOff:
            return Theme::TOAST31_OK;
        case ToastKind::Warn:
            return Theme::TOAST31_WARN;
        case ToastKind::Error:
            return Theme::TOAST31_ERROR;
        case ToastKind::Info:
        default:
            return Theme::TOAST31_INFO;
    }
}

std::vector<D2D1_RECT_F> ToastManager::ComputeActionButtonRects(const ToastEntry& entry,
                                                                const D2D1_RECT_F& card) const noexcept {
    std::vector<D2D1_RECT_F> rects;
    const size_t n = entry.actions.size();
    if (n == 0) {
        return rects;
    }

    const float startX = card.left + kPadX + kIconSize + kIconTextGap;
    const float maxR   = card.right - kPadX;
    const float availW = (std::max)(40.0f, maxR - startX);
    const float btnBot = card.bottom - 10.0f;
    const float btnTop = btnBot - kActionBtnH;

    std::vector<float> widths(n, kActionBtnMinW);
    float totalW = 0.0f;
    if (entry.cachedActionWidths.size() == n) {
        for (size_t i = 0; i < n; ++i) {
            widths[i] = entry.cachedActionWidths[i];
            totalW += widths[i];
        }
    } else {
        const float evenW = (availW - kActionBtnGap * static_cast<float>(n - 1)) / static_cast<float>(n);
        for (size_t i = 0; i < n; ++i) {
            widths[i] = (std::max)(56.0f, evenW);
            totalW += widths[i];
        }
    }

    const float totalGaps = kActionBtnGap * static_cast<float>(n - 1);
    if (totalW + totalGaps > availW && totalW > 1.0f) {
        const float scale = (std::max)(0.25f, (availW - totalGaps) / totalW);
        for (float& w : widths) {
            w = std::floor(w * scale);
        }
    }

    rects.reserve(n);
    float x = startX;
    for (size_t i = 0; i < n; ++i) {
        const float rightX = (std::min)(maxR, x + widths[i]);
        rects.push_back(D2D1::RectF(x, btnTop, rightX, btnBot));
        x = rightX + kActionBtnGap;
    }
    return rects;
}

bool ToastManager::OnMouseMove(float x, float y, float clientW, float clientH) noexcept {
    uint64_t nextReqId   = 0;
    int      nextActIdx  = -1;
    bool     nextAnyCard = false;

    if (!toasts_.empty() && x >= 0.0f && y >= 0.0f) {
        for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
            if (it->state == State::Exiting) {
                continue;
            }
            const D2D1_RECT_F r = ComputeEntryRect(*it, clientW, clientH);
            if (!draw::PointInRect(x, y, r)) {
                continue;
            }
            if (!it->actions.empty()) {
                const auto btnRects = ComputeActionButtonRects(*it, r);
                for (size_t bi = 0; bi < btnRects.size(); ++bi) {
                    if (draw::PointInRect(x, y, btnRects[bi])) {
                        nextReqId   = it->reqId;
                        nextActIdx  = static_cast<int>(bi);
                        nextAnyCard = true;
                        break;
                    }
                }
            }
            if (nextActIdx < 0 && !it->sticky) {
                nextAnyCard = true;
            }
            break;
        }
    }

    const bool changed = (nextReqId != hoverReqId_) ||
                         (nextActIdx != hoverActionIdx_) ||
                         (nextAnyCard != hoverAnyToast_);
    hoverReqId_     = nextReqId;
    hoverActionIdx_ = nextActIdx;
    hoverAnyToast_  = nextAnyCard;
    return changed;
}

bool ToastManager::WantsHandCursor() const noexcept {
    return hoverActionIdx_ >= 0 || hoverAnyToast_;
}

bool ToastManager::HitTest(float x, float y, float clientW, float clientH) const noexcept {
    if (toasts_.empty() || x < 0.0f || y < 0.0f) {
        return false;
    }
    for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
        if (it->state == State::Exiting) {
            continue;
        }
        const D2D1_RECT_F r = ComputeEntryRect(*it, clientW, clientH);
        if (draw::PointInRect(x, y, r)) {
            return true;
        }
    }
    return false;
}

bool ToastManager::OnMouseDown(float x, float y, float clientW, float clientH) noexcept {
    if (toasts_.empty() || x < 0.0f || y < 0.0f) {
        return false;
    }
    for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
        if (it->state == State::Exiting) {
            continue;
        }
        const D2D1_RECT_F r = ComputeEntryRect(*it, clientW, clientH);
        if (draw::PointInRect(x, y, r)) {
            if (!it->actions.empty()) {
                const auto btnRects = ComputeActionButtonRects(*it, r);
                for (size_t bi = 0; bi < btnRects.size() && bi < it->actions.size(); ++bi) {
                    if (draw::PointInRect(x, y, btnRects[bi])) {
                        // Copy callback before invoking so it may safely mutate ToastManager (e.g. DismissByReqId).
                        std::function<void()> cb = it->actions[bi].onClick;
                        try {
                            if (cb) {
                                cb();
                            }
                        } catch (...) {
                        }
                        return true;
                    }
                }
            }
            if (it->sticky) {
                return true;
            }
            it->state          = State::Exiting;
            it->exitElapsed    = 0.0f;
            it->holdExpireTick = 0;
            ScheduleNextHoldTimer();
            return true;
        }
    }
    return false;
}

// ============================================================================
// Ultra-Minimal Rendering (42px / 18px Padding, ZERO Left Bar / Bottom Progress)
// ============================================================================

void ToastManager::DrawMinimalIcon(
    const UiResources& ui,
    const ToastEntry& entry,
    float cx,
    float cy,
    float alpha) const noexcept {
    if (!ui.rt || !ui.brush || !cachedRoundStroke_) {
        return;
    }

    const D2D1_COLOR_F fg = AccentColorFor(entry);
    const D2D1_COLOR_F effFg = Theme::WithAlpha(fg, fg.a * alpha);
    if (effFg.a <= 0.001f) {
        return;
    }

    D2D1_MATRIX_3X2_F prevXf{};
    ui.rt->GetTransform(&prevXf);

    if (entry.state == State::Loading) {
        // Subtle unfilled track + 15px (r = 6.5px, 2.0px stroke) rotating arc — NO filled circle!
        const D2D1_COLOR_F trackCol = Theme::WithAlpha(Theme::TOAST31_BORDER, 0.50f * alpha);
        ui.brush->SetColor(trackCol);
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 6.5f, 6.5f), ui.brush, 2.0f);

        if (cachedSpinnerArcGeo_) {
            ui.rt->SetTransform(
                D2D1::Matrix3x2F::Rotation(entry.spinnerDeg, D2D1::Point2F(0.0f, 0.0f)) *
                D2D1::Matrix3x2F::Translation(cx, cy) *
                prevXf
            );
            ui.brush->SetColor(effFg);
            ui.rt->DrawGeometry(cachedSpinnerArcGeo_, ui.brush, 2.0f, cachedRoundStroke_);
            ui.rt->SetTransform(prevXf);
        }
        return;
    }

    ui.rt->SetTransform(D2D1::Matrix3x2F::Translation(cx, cy) * prevXf);
    ui.brush->SetColor(effFg);

    if (entry.kind == ToastKind::SuccessOn || entry.kind == ToastKind::SuccessOff) {
        if (cachedCheckGeo_) {
            ui.rt->DrawGeometry(cachedCheckGeo_, ui.brush, 2.1f, cachedRoundStroke_);
        }
    } else if (entry.kind == ToastKind::Error) {
        if (cachedErrorGeo_) {
            ui.rt->DrawGeometry(cachedErrorGeo_, ui.brush, 2.1f, cachedRoundStroke_);
        }
    } else if (entry.kind == ToastKind::Warn) {
        if (cachedWarnTriGeo_) {
            ui.rt->DrawGeometry(cachedWarnTriGeo_, ui.brush, 1.9f, cachedRoundStroke_);
        }
        ui.rt->DrawLine(D2D1::Point2F(0.0f, -2.5f), D2D1::Point2F(0.0f, 1.2f), ui.brush, 1.8f, cachedRoundStroke_);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 3.5f), 1.0f, 1.0f), ui.brush);
    } else {
        // Static Info "i": crisp unfilled thin ring (r = 6.5px) + dot + stem
        ui.rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, 0.0f), 6.5f, 6.5f), ui.brush, 1.6f);
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(0.0f, -2.9f), 1.0f, 1.0f), ui.brush);
        ui.rt->DrawLine(D2D1::Point2F(0.0f, -0.4f), D2D1::Point2F(0.0f, 3.3f), ui.brush, 1.7f, cachedRoundStroke_);
    }

    ui.rt->SetTransform(prevXf);
}

void ToastManager::Render(const UiResources& ui, float clientW, float clientH) {
    if (toasts_.empty() || !ui.rt || !ui.brush || !ui.factory) {
        return;
    }

    if (!EnsureResources(ui.factory, ui.rt)) {
        return;
    }
    EnsureTextFormats(ui.dw);

    const float maxSafeW = ComputeMaxSafeWidth(clientW);

    // Pre-pass: ensure cached layouts & dynamic 2-line heights are measured ONCE per text/width change
    // so both ShouldLiftAboveDock() and stacked slot offsets are exact before painting!
    bool anyHeightChanged = false;
    for (const auto& entry : toasts_) {
        if (EnsureEntryLayouts(ui, entry, maxSafeW)) {
            anyHeightChanged = true;
        }
    }
    if (anyHeightChanged) {
        RecalculateStackTargets();
    }

    const D2D1_ANTIALIAS_MODE prevAa = ui.rt->GetAntialiasMode();
    ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    for (const auto& entry : toasts_) {
        const float alpha = ComputeEntryAlpha(entry);
        if (alpha <= 0.005f) {
            continue;
        }

        const D2D1_RECT_F card = ComputeEntryRect(entry, clientW, clientH);
        const float boxH = card.bottom - card.top;

        UiResources toastUi = ui;
        toastUi.contentAlpha = alpha;

        // 1. 2-layer subtle elevation shadow (ZERO PushLayer!)
        const D2D1_RECT_F s2Rect = D2D1::RectF(card.left, card.top + 4.0f, card.right, card.bottom + 4.0f);
        draw::FillRoundRect(toastUi, s2Rect, kCardRadius, Theme::TOAST31_SHADOW_2);

        const D2D1_RECT_F s1Rect = D2D1::RectF(card.left, card.top + 2.0f, card.right, card.bottom + 2.0f);
        draw::FillRoundRect(toastUi, s1Rect, kCardRadius, Theme::TOAST31_SHADOW_1);

        // 2. Clean Ice-White card surface (#FFFFFF @ 0.98) + 1px border
        //    ZERO left accent bar, ZERO bottom progress line!
        const D2D1_COLOR_F cardBorder = (entry.sticky && entry.kind == ToastKind::Warn)
            ? Theme::SD33_WARN_BORDER
            : Theme::TOAST31_BORDER;
        draw::FillRoundRect(toastUi, card, kCardRadius, Theme::TOAST31_BG);
        draw::DrawRoundRect(toastUi, card, kCardRadius, cardBorder, 1.0f);

        // 3. Crisp 15x15px icon aligned cleanly with text block
        const bool hasSub     = !entry.subtitle.empty();
        const bool hasActions = !entry.actions.empty();
        const float titleH    = (entry.cachedTitleH > 0.0f) ? entry.cachedTitleH : 18.0f;
        const float subH      = hasSub ? ((entry.cachedSubH > 0.0f) ? entry.cachedSubH : 15.0f) : 0.0f;
        const float contentH  = hasSub ? (titleH + kTitleSubGap + subH) : titleH;
        const float titleY    = hasActions
            ? std::floor(card.top + 10.0f)
            : std::floor(card.top + (boxH - contentH) * 0.5f);
        const float subY      = titleY + titleH + kTitleSubGap;

        const float cy = hasActions
            ? (titleY + contentH * 0.5f)
            : ((card.top + card.bottom) * 0.5f);
        const float iconCx = card.left + kPadX + (kIconSize * 0.5f);
        DrawMinimalIcon(ui, entry, iconCx, cy, alpha);

        // 4. Crisp cached 1-2 line typography
        const float textL = card.left + kPadX + kIconSize + kIconTextGap;

        const D2D1_COLOR_F effTitle = Theme::WithAlpha(Theme::TOAST31_TITLE, Theme::TOAST31_TITLE.a * alpha);
        if (entry.titleLayout && effTitle.a > 0.001f) {
            ui.brush->SetColor(effTitle);
            ui.rt->DrawTextLayout(
                D2D1::Point2F(textL, titleY),
                entry.titleLayout,
                ui.brush,
                D2D1_DRAW_TEXT_OPTIONS_CLIP
            );
        } else {
            IDWriteTextFormat* fallbackTitle = cachedTitleFmt_ ? cachedTitleFmt_ : ui.fontBody;
            draw::DrawTextClipped(
                toastUi,
                entry.title,
                fallbackTitle,
                D2D1::RectF(textL, titleY, card.right - kPadX, titleY + titleH + 2.0f),
                Theme::TOAST31_TITLE,
                DWRITE_TEXT_ALIGNMENT_LEADING,
                DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                true
            );
        }

        if (hasSub) {
            const D2D1_COLOR_F effSub = Theme::WithAlpha(Theme::TOAST31_SUBTITLE, Theme::TOAST31_SUBTITLE.a * alpha);
            if (entry.subLayout && effSub.a > 0.001f) {
                ui.brush->SetColor(effSub);
                ui.rt->DrawTextLayout(
                    D2D1::Point2F(textL, subY),
                    entry.subLayout,
                    ui.brush,
                    D2D1_DRAW_TEXT_OPTIONS_CLIP
                );
            } else {
                IDWriteTextFormat* fallbackSub = cachedSubFmt_ ? cachedSubFmt_ : ui.fontSmall;
                draw::DrawTextClipped(
                    toastUi,
                    entry.subtitle,
                    fallbackSub,
                    D2D1::RectF(textL, subY, card.right - kPadX, subY + subH + 2.0f),
                    Theme::TOAST31_SUBTITLE,
                    DWRITE_TEXT_ALIGNMENT_LEADING,
                    DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
                    true
                );
            }
        }

        // 5. Interactive Action Buttons (e.g., 60s Pre-Shutdown "Hoãn +10 phút" / "Hủy hẹn giờ")
        if (hasActions) {
            const auto btnRects = ComputeActionButtonRects(entry, card);
            IDWriteTextFormat* btnFmt = cachedActionFmt_ ? cachedActionFmt_ : ui.fontBadge;
            for (size_t bi = 0; bi < btnRects.size() && bi < entry.actions.size(); ++bi) {
                const ToastActionButton& act = entry.actions[bi];
                const D2D1_RECT_F& br = btnRects[bi];
                const bool isHov = (entry.reqId != 0 &&
                                    entry.reqId == hoverReqId_ &&
                                    static_cast<int>(bi) == hoverActionIdx_);

                D2D1_COLOR_F bg = Theme::HEADER_PILL_BG;
                D2D1_COLOR_F bd = Theme::HEADER_PILL_BORDER;
                D2D1_COLOR_F fg = Theme::HEADER_PILL_TEXT;
                if (act.isDanger) {
                    bg = isHov ? Theme::DANGER_BTN_BG : Theme::SD33_DANGER_SOFT_BG;
                    bd = isHov ? Theme::DANGER_BTN_BORDER : Theme::SD33_DANGER_SOFT_BORDER;
                    fg = isHov ? Theme::DANGER_BTN_TEXT : Theme::SD33_DANGER_SOFT_TEXT;
                } else if (isHov) {
                    bg = Theme::ACCENT_PRIMARY;
                    bd = Theme::ACCENT_PRIMARY;
                    fg = Theme::TEXT_ON_ACCENT;
                }

                draw::FillRoundRect(toastUi, br, 7.0f, bg);
                draw::DrawRoundRect(toastUi, br, 7.0f, bd, 1.0f);
                draw::DrawTextClipped(
                    toastUi,
                    act.label,
                    btnFmt,
                    D2D1::RectF(br.left + 6.0f, br.top, br.right - 6.0f, br.bottom),
                    fg,
                    DWRITE_TEXT_ALIGNMENT_CENTER,
                    DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
                    false
                );
            }
        }
    }

    ui.rt->SetAntialiasMode(prevAa);
}

} // namespace volt
