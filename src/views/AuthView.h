#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <array>
#include <functional>
#include <string>

#include "engine/AuthManager.h"
#include "ui/LegalModal.h"
#include "views/ViewBase.h"

namespace volt {

struct AuthViewCallbacks {
    std::function<void(const std::wstring& userOrEmail, const std::wstring& password, bool rememberMe)> onLoginLocal;
    std::function<void(const std::wstring& displayName, const std::wstring& userOrEmail, const std::wstring& password, bool rememberMe)> onRegisterLocal;
    std::function<void(const std::wstring& userOrEmail, const std::wstring& newPassword)> onResetLocalPassword;
    std::function<void(AuthProvider provider)> onOAuthLogin; // Discord or Google
    std::function<void()> onCancelOAuth;
    std::function<void()> onContinueGuest;
    std::function<void(LegalTab tab, bool fromRegisterFlow)> onOpenLegal;
    std::function<void()> onOpenOAuthConfigFile;
};

class AuthView final : public ViewBase {
public:
    AuthView();
    ~AuthView() override;

    void SetCallbacks(AuthViewCallbacks cb);
    void SetToolsReadyCounts(int ready, int total) noexcept;
    void SetBusy(bool busy, const std::wstring& busyLabel = L"", bool oauthWaiting = false);
    void SetError(const std::wstring& errorText);
    void ShowOAuthUnconfiguredModal(AuthProvider provider);
    void AcceptLegalFromModal() noexcept; // Auto-checks register legal checkbox
    void ResetFormForLogin() noexcept;    // Full clean reset to Login mode (rememberMe=true, scrubs passwords)
    void ResetForm() noexcept { ResetFormForLogin(); }
    void ResetForLogout() noexcept { ResetFormForLogin(); }
    bool IsModalOpen() const noexcept;
    bool HasFocusedInput() const noexcept;
    void ToggleCaretBlink() noexcept;
    void ResetCaretVisible(bool visible = true) noexcept;
    bool IsPointOverFormCard(float x, float y, const D2D1_RECT_F& bounds) const noexcept;

    // ViewBase overrides
    void Render(const UiResources& ui, const D2D1_RECT_F& bounds) override;
    bool OnMouseMove(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseDown(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnMouseUp(float x, float y, const D2D1_RECT_F& bounds) override;
    bool OnChar(wchar_t ch) override;
    bool OnKeyDown(WPARAM vk) override;
    void OnDeactivate() override;
    void OnDiscardDeviceResources() noexcept override;
    bool WantsHandCursor() const noexcept override;
    UiCursor GetDesiredCursor() const noexcept override;
    bool UpdateAnimation(float dtSeconds) override;
    bool NeedsAnimation() const noexcept override;

private:
    enum class AuthTab : int {
        Login    = 0,
        Register = 1
    };

    enum class InnerModal : int {
        None              = 0,
        OAuthUnconfigured = 1,
        ForgotPassword    = 2
    };

    enum class InputFieldId : int {
        None = 0,
        LoginUser,
        LoginPass,
        RegDisplay,
        RegUser,
        RegPass,
        RegConfirm,
        ResetUser,
        ResetNewPass,
        ResetConfirmPass
    };

    enum class HitKind : int {
        None = 0,
        TabLogin,
        TabRegister,
        BtnDiscord,
        BtnGoogle,
        InputLoginUser,
        InputLoginPass,
        BtnLoginEye,
        CheckRemember,
        LinkForgotPass,
        InputRegDisplay,
        InputRegUser,
        InputRegPass,
        BtnRegEye,
        InputRegConfirm,
        CheckRegLegal,
        LinkRegTerms,
        LinkRegPrivacy,
        BtnPrimarySubmit,
        BtnCancelOAuth,
        LinkGuest,
        LinkFooterTerms,
        LinkFooterPrivacy,
        // Inner modal hits
        ModalScrim,
        ModalClose,
        ModalBtnSecondary,
        ModalBtnPrimary,
        InputResetUser,
        InputResetNewPass,
        BtnResetEye,
        InputResetConfirm
    };

    struct LayoutMetrics {
        D2D1_RECT_F fullRect{};
        D2D1_RECT_F leftColRect{};
        D2D1_RECT_F rightColRect{};

        // Left column elements
        D2D1_RECT_F leftLogoRect{};
        D2D1_RECT_F leftBrandTextRect{};
        D2D1_RECT_F leftVerPillRect{};
        D2D1_RECT_F leftHeadline1Rect{};
        D2D1_RECT_F leftHeadline2Rect{};
        D2D1_RECT_F leftSubRect{};
        std::array<D2D1_RECT_F, 3> featureCardRects{};
        D2D1_RECT_F leftFooterRect{};

        // Right column form card
        D2D1_RECT_F formCardRect{};
        D2D1_RECT_F welcomeTitleRect{};
        D2D1_RECT_F welcomeSubRect{};
        D2D1_RECT_F segWrapRect{};
        D2D1_RECT_F tabLoginRect{};
        D2D1_RECT_F tabRegisterRect{};
        D2D1_RECT_F btnDiscordRect{};
        D2D1_RECT_F btnGoogleRect{};
        D2D1_RECT_F dividerRect{};

        // Login mode fields
        D2D1_RECT_F loginUserRect{};
        D2D1_RECT_F loginPassRect{};
        D2D1_RECT_F loginEyeRect{};
        D2D1_RECT_F rememberCheckRect{};
        D2D1_RECT_F rememberRowHitRect{};
        D2D1_RECT_F forgotLinkRect{};

        // Register mode fields
        D2D1_RECT_F regDisplayRect{};
        D2D1_RECT_F regUserRect{};
        D2D1_RECT_F regPassRect{};
        D2D1_RECT_F regEyeRect{};
        D2D1_RECT_F strengthRowRect{};
        D2D1_RECT_F regConfirmRect{};
        D2D1_RECT_F regLegalCheckRect{};
        D2D1_RECT_F regLegalCheckHitRect{};
        D2D1_RECT_F regLegalTermsRect{};
        D2D1_RECT_F regLegalPrivacyRect{};

        // Shared form footer
        D2D1_RECT_F errorRect{};
        D2D1_RECT_F primaryBtnRect{};
        D2D1_RECT_F btnCancelOAuthRect{};
        D2D1_RECT_F guestLinkRect{};
        D2D1_RECT_F footerTermsRect{};
        D2D1_RECT_F footerPrivacyRect{};

        // Inner modal layout
        D2D1_RECT_F modalCardRect{};
        D2D1_RECT_F modalCloseRect{};
        D2D1_RECT_F modalSecBtnRect{};
        D2D1_RECT_F modalPriBtnRect{};
        D2D1_RECT_F resetUserRect{};
        D2D1_RECT_F resetNewPassRect{};
        D2D1_RECT_F resetEyeRect{};
        D2D1_RECT_F resetConfirmRect{};
        D2D1_RECT_F resetErrorRect{};
    };

    void EnsureCachedResources(const UiResources& ui) const noexcept;
    void ReleaseCachedResources() noexcept;

    LayoutMetrics ComputeLayout(const D2D1_RECT_F& bounds) const noexcept;
    HitKind HitTest(float x, float y, const LayoutMetrics& m) const noexcept;

    std::wstring* GetFieldStorage(InputFieldId field) noexcept;
    const std::wstring* GetFieldStorage(InputFieldId field) const noexcept;
    bool IsFieldMasked(InputFieldId field) const noexcept;
    size_t GetFieldMaxLen(InputFieldId field) const noexcept;
    void FocusField(InputFieldId field) noexcept;
    void CycleFocus(bool reverse) noexcept;
    void PasteClipboardIntoActiveField();
    void CopyActiveFieldToClipboard() const;

    void SwitchTab(AuthTab tab) noexcept;
    void OpenForgotPasswordModal();
    void CloseInnerModal() noexcept;
    void SubmitCurrentForm();
    void SubmitForgotPasswordModal();

    void RenderLeftColumn(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderRightColumn(const UiResources& ui, const LayoutMetrics& m) const;
    void RenderTextInput(const UiResources& ui,
                         const D2D1_RECT_F& rect,
                         const std::wstring& label,
                         const std::wstring& value,
                         const std::wstring& placeholder,
                         InputFieldId fieldId,
                         bool masked,
                         const D2D1_RECT_F* eyeRect,
                         bool eyeVisible,
                         HitKind inputHit,
                         HitKind eyeHit,
                         const std::wstring& rightHint = L"",
                         const D2D1_COLOR_F* rightHintColor = nullptr) const;
    void RenderInnerModal(const UiResources& ui, const LayoutMetrics& m) const;

    AuthViewCallbacks cb_{};
    AuthTab activeTab_ = AuthTab::Login;
    InnerModal innerModal_ = InnerModal::None;
    AuthProvider unconfiguredProvider_ = AuthProvider::Discord;

    int toolsReady_ = 0;
    int toolsTotal_ = 4;

    bool busy_ = false;
    bool oauthWaiting_ = false;
    std::wstring busyLabel_;
    std::wstring errorText_;
    float spinnerAngleRad_ = 0.0f;

    // Login inputs
    std::wstring loginUser_;
    std::wstring loginPass_;
    bool showLoginPass_ = false;
    bool rememberMe_ = true;

    // Register inputs
    std::wstring regDisplay_;
    std::wstring regUser_;
    std::wstring regPass_;
    std::wstring regConfirm_;
    bool showRegPass_ = false;
    bool regLegalAccepted_ = false;

    // Forgot-password modal inputs
    std::wstring resetUser_;
    std::wstring resetNewPass_;
    std::wstring resetConfirm_;
    bool showResetPass_ = false;
    std::wstring resetError_;

    InputFieldId focusedField_ = InputFieldId::LoginUser;
    bool fieldSelectAll_ = false;
    bool caretVisible_ = true;

    HitKind hover_ = HitKind::None;
    HitKind pressed_ = HitKind::None;

    // Cached D2D / DWrite resources (ZERO per-frame allocations!)
    mutable ID2D1RenderTarget* cachedRt_ = nullptr;
    mutable ID2D1Factory* cachedFactory_ = nullptr;
    mutable ID2D1StrokeStyle* roundStrokeStyle_ = nullptr;
    mutable ID2D1PathGeometry* discordClydeGeo_ = nullptr;

    mutable IDWriteTextFormat* fontBrand18Bold_ = nullptr;
    mutable IDWriteTextFormat* fontWelcome18Bold_ = nullptr;
    mutable IDWriteTextFormat* fontHero30Bold_ = nullptr;
    mutable IDWriteTextFormat* fontCardTitle135Semi_ = nullptr;
    mutable IDWriteTextFormat* fontBtn13Semi_ = nullptr;
    mutable IDWriteTextFormat* fontInput13_ = nullptr;
    mutable IDWriteTextFormat* fontLabel115Semi_ = nullptr;
    mutable IDWriteTextFormat* fontMicro11_ = nullptr;

    mutable ID2D1LinearGradientBrush* brLeftBg_ = nullptr;
    mutable ID2D1RadialGradientBrush* brLeftHalo_ = nullptr;
    mutable ID2D1RadialGradientBrush* brLeftGlowTop_ = nullptr;
    mutable ID2D1RadialGradientBrush* brLeftGlowBot_ = nullptr;
    mutable ID2D1LinearGradientBrush* brHeroGrad_ = nullptr;
    mutable ID2D1LinearGradientBrush* brRightBg_ = nullptr;
    mutable ID2D1RadialGradientBrush* brRightGlow1_ = nullptr;
    mutable ID2D1RadialGradientBrush* brRightGlow2_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtn_ = nullptr;
    mutable ID2D1LinearGradientBrush* brPrimaryBtnHover_ = nullptr;
};

} // namespace volt
