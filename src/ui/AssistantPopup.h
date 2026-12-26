#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <array>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ui/SmoothScrollController.h"
#include "views/ViewBase.h"

namespace volt {

struct AssistantPopupCallbacks {
    std::function<void(const std::wstring& msg)> onInfoToast;
    std::function<void()> onOpenDiscord;
    std::function<void(bool ok, const std::wstring& msg)> onFeedbackSentAsync; // called from worker thread
};

// Compact bottom-left Bot button next to AccountWidget + mini popup (~320x370px)
// featuring offline Sora Bot chat (0.0% CPU idle) and 1-5 star feedback saved atomically to config\feedback.json.
// ZERO PushLayer, ZERO lightning icons.
class AssistantPopup {
public:
    AssistantPopup();
    ~AssistantPopup() noexcept;

    void SetCallbacks(AssistantPopupCallbacks cb);
    void SetDisplayName(std::wstring name);
    void OnFeedbackSendCompleted(bool ok, const std::wstring& message);

    D2D1_RECT_F GetButtonRect(const D2D1_RECT_F& accountCardRect) const noexcept;
    D2D1_RECT_F GetPopupRect(const D2D1_RECT_F& btnRect, float clientW, float clientH) const noexcept;

    bool IsOpen() const noexcept { return open_ || openProgress_ > 0.001f; }
    bool IsLogicallyOpen() const noexcept { return open_; }
    bool HasFocusedInput() const noexcept { return open_ && (chatFocused_ || feedbackFocused_); }
    bool NeedsAnimation() const noexcept;
    bool WantsHandCursor() const noexcept;
    UiCursor GetDesiredCursor() const noexcept;

    void Toggle() noexcept;
    void Close() noexcept;
    bool UpdateAnimation(float dtSeconds) noexcept;

    void RenderButton(const UiResources& ui, const D2D1_RECT_F& accountCardRect);
    void RenderPopup(const UiResources& ui, const D2D1_RECT_F& accountCardRect, float clientW, float clientH);

    bool OnMouseMove(float x, float y, const D2D1_RECT_F& accountCardRect, float clientW, float clientH);
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& accountCardRect, float clientW, float clientH);
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& accountCardRect, float clientW, float clientH);
    bool OnMouseWheel(float delta, const D2D1_RECT_F& accountCardRect, float clientW, float clientH);
    bool OnChar(wchar_t ch);
    bool OnKeyDown(WPARAM vk);

    void DiscardDeviceResources() noexcept;

private:
    enum class HitKind {
        None = 0,
        BotButton,
        CloseBtn,
        TabChat,
        TabFeedback,
        Chip,
        ChatInput,
        SendBtn,
        Star,
        FeedbackInput,
        AttachImageBtn,
        RemoveImageBtn,
        SubmitFeedback,
        DiscordBtn
    };

    struct HitResult {
        HitKind kind = HitKind::None;
        int index = -1;
        bool operator==(const HitResult& r) const noexcept { return kind == r.kind && index == r.index; }
        bool operator!=(const HitResult& r) const noexcept { return !(*this == r); }
    };

    struct ChatMsg {
        bool fromBot = true;
        std::wstring text;
    };

    struct Layout {
        D2D1_RECT_F popup{};
        D2D1_RECT_F header{};
        D2D1_RECT_F closeBtn{};
        D2D1_RECT_F segWrap{};
        D2D1_RECT_F tabChat{};
        D2D1_RECT_F tabFeedback{};
        // Chat tab
        D2D1_RECT_F chatViewport{};
        D2D1_RECT_F chatInput{};
        D2D1_RECT_F sendBtn{};
        // Feedback tab
        std::array<D2D1_RECT_F, 5> stars{};
        D2D1_RECT_F ratingLabel{};
        D2D1_RECT_F fbInput{};
        D2D1_RECT_F attachBtn{};
        D2D1_RECT_F thumbRect{};
        D2D1_RECT_F removeImgBtn{};
        D2D1_RECT_F submitBtn{};
        D2D1_RECT_F discordBtn{};
        D2D1_RECT_F thanksBanner{};
    };

    Layout ComputeLayout(const D2D1_RECT_F& popupRect) const noexcept;
    HitResult HitTestPopup(float x, float y, const Layout& lo) const noexcept;
    void EnsureResources(const UiResources& ui) noexcept;
    void AskBot(const std::wstring& question);
    std::wstring BuildBotReply(const std::wstring& question) const;
    bool SaveFeedbackAtomic(int stars, const std::wstring& comment, const std::wstring& imagePath) const;
    void PickFeedbackImage();
    void ClearFeedbackImage() noexcept;
    void EnsureThumbBitmap(ID2D1RenderTarget* rt) noexcept;
    void SubmitFeedbackAsync(int stars, std::wstring comment, std::wstring imagePath);
    std::wstring ResolveFeedbackWebhookUrl() const;
    void DrawBotIcon(const UiResources& ui, float cx, float cy, float size, const D2D1_COLOR_F& col) const noexcept;
    void DrawStarVector(const UiResources& ui, float cx, float cy, float outerR, bool filled, const D2D1_COLOR_F& col) const noexcept;

    AssistantPopupCallbacks cb_{};
    bool open_ = false;
    int activeTab_ = 0; // 0 = Chat, 1 = Feedback
    float openProgress_ = 0.0f;
    float tabAnimPos_ = 0.0f;
    bool tabAnimating_ = false;
    float tabAnimStart_ = 0.0f;
    float tabAnimTarget_ = 0.0f;
    float tabAnimElapsed_ = 0.0f;

    HitResult hover_{};
    int hoverStar_ = 0;
    bool hoverBtn_ = false;

    std::vector<ChatMsg> messages_;
    std::wstring chatInput_;
    bool chatFocused_ = false;
    SmoothScrollController chatScroll_;

    int selectedStars_ = 0;
    std::wstring displayName_;
    std::wstring feedbackInput_;
    std::wstring feedbackImagePath_;
    std::wstring feedbackResultMsg_;
    bool thumbDirty_ = false;
    ID2D1Bitmap* thumbBitmap_ = nullptr;
    bool feedbackFocused_ = false;
    bool feedbackSubmitted_ = false;
    std::atomic<bool> feedbackSending_{false};
    ULONGLONG lastFeedbackTickMs_ = 0;
    std::thread sendWorker_;
    std::mutex sendMutex_;

    IDWriteTextFormat* fontTitle_ = nullptr;
    IDWriteTextFormat* fontBody_ = nullptr;
    IDWriteTextFormat* fontSmall_ = nullptr;
    IDWriteTextFormat* fontBadge_ = nullptr;
    ID2D1PathGeometry* starUnitGeo_ = nullptr;
};

} // namespace volt
