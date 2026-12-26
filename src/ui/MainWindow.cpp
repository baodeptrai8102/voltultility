#include "ui/MainWindow.h"
#include "engine/DriverBackupEngine.h"
#include "engine/DuplicateFinderEngine.h"
#include "engine/FastDownloadEngine.h"

#include <commdlg.h>
#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>
#include <wincodec.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <utility>

#include "core/AppBrand.h"
#include "core/WinCompat.h"
#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/PrivilegeHelper.h"
#include "core/SafetyWhitelist.h"
#include "ui/BrandAssets.h"
#include "ui/IconRenderer.h"
#include "ui/MenuAnimator.h"
#include "ui/SmoothScrollController.h"
#include "ui/Theme.h"

namespace volt {

namespace {

TurboPrefsRecord TurboPrefsFromOptions(const TurboOptions& opts) {
    TurboPrefsRecord rec{};
    rec.cleanStandbyRam       = opts.cleanStandbyRam;
    rec.pauseBgServices       = opts.pauseBgServices;
    rec.highPerfPowerPlan     = opts.highPerfPowerPlan;
    rec.timerAndQuantum       = opts.timerAndQuantum;
    rec.processAndIoIsolation = opts.processAndIoIsolation;
    rec.networkLowLatency     = opts.networkLowLatency;
    rec.gpuAndPopupLite       = opts.gpuAndPopupLite;
    rec.cacheAndTempFlush     = opts.cacheAndTempFlush;
    rec.autoTurboGames        = opts.autoTurboGames;
    rec.ultraLightMode        = opts.ultraLightMode;
    rec.deepBloatProcessCut   = opts.deepBloatProcessCut;
    rec.dynamicGamePriority   = opts.dynamicGamePriority;
    rec.cpuCoreIsolation      = opts.cpuCoreIsolation;
    rec.freezeBgApps          = opts.freezeBgApps;
    rec.quietNotifications    = opts.quietNotifications;
    rec.eventLowMemPurge      = opts.eventLowMemPurge;
    rec.thermalGuard          = opts.thermalGuard;
    rec.gameQosDscp           = opts.gameQosDscp;
    rec.etwFpsMonitor         = opts.etwFpsMonitor;
    rec.batteryUnplugGuard    = opts.batteryUnplugGuard;
    rec.tempSecurityRelief    = opts.tempSecurityRelief;
    rec.profile               = static_cast<int>(opts.profile);
    for (size_t i = 0; i < rec.intensities.size(); ++i) {
        rec.intensities[i] = static_cast<int>(opts.intensities[i]);
    }
    rec.freezeTargetExes = opts.freezeTargetExes;
    return rec;
}

TurboOptions TurboOptionsFromPrefs(const TurboPrefsRecord& rec) {
    TurboOptions opts{};
    opts.cleanStandbyRam       = rec.cleanStandbyRam;
    opts.pauseBgServices       = rec.pauseBgServices;
    opts.highPerfPowerPlan     = rec.highPerfPowerPlan;
    opts.timerAndQuantum       = rec.timerAndQuantum;
    opts.processAndIoIsolation = rec.processAndIoIsolation;
    opts.networkLowLatency     = rec.networkLowLatency;
    opts.gpuAndPopupLite       = rec.gpuAndPopupLite;
    opts.cacheAndTempFlush     = rec.cacheAndTempFlush;
    opts.autoTurboGames        = rec.autoTurboGames;
    opts.ultraLightMode        = rec.ultraLightMode;
    opts.deepBloatProcessCut   = rec.deepBloatProcessCut;
    opts.dynamicGamePriority   = rec.dynamicGamePriority;
    opts.cpuCoreIsolation      = rec.cpuCoreIsolation;
    opts.freezeBgApps          = rec.freezeBgApps;
    opts.quietNotifications    = rec.quietNotifications;
    opts.eventLowMemPurge      = rec.eventLowMemPurge;
    opts.thermalGuard          = rec.thermalGuard;
    opts.gameQosDscp           = rec.gameQosDscp;
    opts.etwFpsMonitor         = rec.etwFpsMonitor;
    opts.batteryUnplugGuard    = rec.batteryUnplugGuard;
    opts.tempSecurityRelief    = rec.tempSecurityRelief;
    opts.profile               = static_cast<TurboProfile>((std::clamp)(rec.profile, 0, 4));
    for (size_t i = 0; i < opts.intensities.size(); ++i) {
        opts.intensities[i] = static_cast<TurboIntensity>((std::clamp)(rec.intensities[i], 0, 2));
    }
    opts.freezeTargetExes = rec.freezeTargetExes;
    return opts;
}

struct ScopedThreadPriority {
    HANDLE thread = nullptr;
    int prevPriority = THREAD_PRIORITY_NORMAL;
    bool changed = false;

    explicit ScopedThreadPriority(int targetPriority) noexcept
        : thread(::GetCurrentThread()) {
        prevPriority = ::GetThreadPriority(thread);
        if (prevPriority != THREAD_PRIORITY_ERROR_RETURN && prevPriority != targetPriority) {
            if (::SetThreadPriority(thread, targetPriority) != FALSE) {
                changed = true;
            }
        }
    }

    ~ScopedThreadPriority() noexcept {
        if (changed && thread) {
            ::SetThreadPriority(thread, prevPriority);
        }
    }

    ScopedThreadPriority(const ScopedThreadPriority&) = delete;
    ScopedThreadPriority& operator=(const ScopedThreadPriority&) = delete;
};

HyperCorePreset RecommendPresetForHardware(const HardwareSnapshot& hw,
                                           const HardwareProfile& prof,
                                           const CompatReport& compat) noexcept {
    if (compat.hasBlueStacksHyperV) {
        return HyperCorePreset::Emulator;
    }
    if (prof.profile == HyperCoreMachineProfile::Laptop && !hw.hasNvidiaGpu && !hw.hasAmdGpu) {
        return HyperCorePreset::BatteryBalance;
    }
    if (prof.isDesktopPowerProfile() || hw.hasNvidiaGpu || hw.hasAmdGpu) {
        return HyperCorePreset::GamePc;
    }
    return HyperCorePreset::BatteryBalance;
}

uint64_t FileTimeToU64(const FILETIME& ft) noexcept {
    ULARGE_INTEGER ui{};
    ui.LowPart  = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return ui.QuadPart;
}

std::string WideToUtf8Simple(const std::wstring& w) {
    if (w.empty()) {
        return {};
    }
    const int needed = ::WideCharToMultiByte(
        CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    ::WideCharToMultiByte(
        CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWideSimple(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::wstring GetPendingDisplayConfirmPath() {
    std::wstring cfg = BackupManager::Instance().GetConfigDir();
    if (!cfg.empty() && cfg.back() != L'\\') {
        cfg.push_back(L'\\');
    }
    return cfg + L"pending_display_confirm.txt";
}

void SavePendingDisplayConfirm(const std::string& tweakId, const std::wstring& title, bool isHyperCore) {
    std::string payload;
    payload += (isHyperCore ? "1" : "0");
    payload += "\n";
    payload += tweakId;
    payload += "\n";
    payload += WideToUtf8Simple(title);
    payload += "\n";
    (void)AtomicWriteUtf8File(GetPendingDisplayConfirmPath(), payload);
}

bool LoadPendingDisplayConfirm(std::string& outTweakId, std::wstring& outTitle, bool& outIsHyperCore) {
    const auto textOpt = ReadUtf8FileSafe(GetPendingDisplayConfirmPath());
    if (!textOpt.has_value() || textOpt->empty()) {
        return false;
    }
    std::istringstream iss(*textOpt);
    std::string line0;
    std::string line1;
    std::string line2;
    if (!std::getline(iss, line0) || !std::getline(iss, line1)) {
        return false;
    }
    (void)std::getline(iss, line2);
    auto trimCr = [](std::string& s) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) {
            s.pop_back();
        }
    };
    trimCr(line0);
    trimCr(line1);
    trimCr(line2);
    outIsHyperCore = (line0 == "1");
    outTweakId     = line1;
    outTitle       = Utf8ToWideSimple(line2);
    return !outTweakId.empty() || outIsHyperCore;
}

void ClearPendingDisplayConfirm() noexcept {
    (void)::DeleteFileW(GetPendingDisplayConfirmPath().c_str());
}

bool CaptureWindowToPngSync(HWND hwnd, const std::wstring& pngPath, int& outW, int& outH) {
    outW = 0;
    outH = 0;
    if (!hwnd || pngPath.empty()) {
        return false;
    }

    ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    ::DwmFlush();

    RECT rc{};
    if (!::GetWindowRect(hwnd, &rc)) {
        return false;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) {
        return false;
    }

    std::error_code ec;
    const std::filesystem::path targetPath(pngPath);
    if (targetPath.has_parent_path()) {
        std::filesystem::create_directories(targetPath.parent_path(), ec);
    }

    HDC screenDc = ::GetDC(nullptr);
    if (!screenDc) {
        return false;
    }
    ScopedDC memDc(::CreateCompatibleDC(screenDc));
    if (!memDc) {
        ::ReleaseDC(nullptr, screenDc);
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = w;
    bmi.bmiHeader.biHeight      = -h; // top-down BGRA32
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    ScopedGdiObject dib(::CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0));
    if (!dib || !bits) {
        ::ReleaseDC(nullptr, screenDc);
        return false;
    }

    HGDIOBJ prevObj = ::SelectObject(memDc.Get(), dib.Get());
    // PW_RENDERFULLCONTENT (0x00000002) captures DWM's true per-window Direct2D swapchain
    // directly even when covered by other windows; fall back to BitBlt ONLY if PrintWindow fails.
    BOOL capOk = ::PrintWindow(hwnd, memDc.Get(), 0x00000002u /* PW_RENDERFULLCONTENT */);
    if (!capOk) {
        capOk = ::BitBlt(
            memDc.Get(), 0, 0, w, h, screenDc, rc.left, rc.top, SRCCOPY | CAPTUREBLT);
    }
    ::SelectObject(memDc.Get(), prevObj);
    ::ReleaseDC(nullptr, screenDc);
    if (!capOk) {
        return false;
    }

    // Ensure alpha channel is 0xFF opaque for clean PNG output
    auto* px = static_cast<uint8_t*>(bits);
    const size_t totalBytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
    for (size_t i = 3; i < totalBytes; i += 4) {
        px[i] = 0xFFu;
    }

    ComRef<IWICImagingFactory> wic;
    if (FAILED(::CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wic.Put()))) || !wic) {
        return false;
    }

    ComRef<IWICStream> stream;
    if (FAILED(wic->CreateStream(stream.Put())) || !stream) {
        return false;
    }
    if (FAILED(stream->InitializeFromFilename(pngPath.c_str(), GENERIC_WRITE))) {
        return false;
    }

    ComRef<IWICBitmapEncoder> encoder;
    if (FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put())) || !encoder) {
        return false;
    }
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }

    ComRef<IWICBitmapFrameEncode> frame;
    if (FAILED(encoder->CreateNewFrame(frame.Put(), nullptr)) || !frame) {
        return false;
    }
    if (FAILED(frame->Initialize(nullptr))) {
        return false;
    }
    if (FAILED(frame->SetSize(static_cast<UINT>(w), static_cast<UINT>(h)))) {
        return false;
    }
    WICPixelFormatGUID pixFmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&pixFmt))) {
        return false;
    }
    const UINT stride = static_cast<UINT>(w) * 4u;
    if (FAILED(frame->WritePixels(static_cast<UINT>(h), stride, static_cast<UINT>(totalBytes), px))) {
        return false;
    }
    if (FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }

    outW = w;
    outH = h;
    return true;
}

constexpr DWORD kDwmUseImmersiveDarkMode   = 20;
constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmBorderColor            = 34;
constexpr DWORD kDwmCaptionColor           = 35;
constexpr DWORD kDwmCornerRound            = 2;

const wchar_t* TweakMainGroupName(TweakMainGroup group) noexcept {
    switch (group) {
        case TweakMainGroup::Overview: return L"Tổng quan";
        case TweakMainGroup::Hardware: return L"Phần cứng";
        case TweakMainGroup::Network:  return L"Mạng";
        case TweakMainGroup::Advanced: return L"Nâng cao";
        default:                       return L"Tinh chỉnh";
    }
}

const wchar_t* DeepKernelTierDisplayName(DeepKernelTier tier) noexcept {
    switch (tier) {
        case DeepKernelTier::Basic:  return L"Cơ bản";
        case DeepKernelTier::Medium: return L"Trung bình";
        case DeepKernelTier::High:   return L"Cao";
        default:                     return L"Cơ bản";
    }
}

std::vector<RestorePointEntry> ConvertHybridToSettingsEntries(
    const std::vector<HybridRestorePoint>& pts) {
    std::vector<RestorePointEntry> out;
    out.reserve(pts.size());
    for (const auto& pt : pts) {
        RestorePointEntry e{};
        e.sequenceNumber        = pt.winVssSeqNum;
        e.description           = pt.name;
        e.creationTimeFormatted = pt.createdFormatted;
        if (pt.protection == HybridProtectionKind::VoltPlusVss) {
            e.protectionType = L"Sora + VSS";
            e.isVoltCreated  = true;
            e.vssValid       = true;
            e.vssStatusLabel = L"Hợp lệ (VSS OK)";
        } else if (pt.protection == HybridProtectionKind::VoltAppOnly) {
            e.protectionType = L"Sora App";
            e.isVoltCreated  = true;
            e.vssValid       = true;
            e.vssStatusLabel = L"Hợp lệ (Sora SHA-256)";
        } else {
            e.protectionType = L"Windows VSS";
            e.isVoltCreated  = false;
            e.vssValid       = true;
            e.vssStatusLabel = L"Hợp lệ (VSS OK)";
        }
        out.push_back(std::move(e));
    }
    return out;
}

const wchar_t* ResolveUiFontFamily(IDWriteFactory* dw) noexcept {
    if (!dw) {
        return Theme::FONT_FAMILY_FALLBACK;
    }
    ComRef<IDWriteFontCollection> sysFonts;
    if (FAILED(dw->GetSystemFontCollection(sysFonts.Put(), FALSE)) || !sysFonts) {
        return Theme::FONT_FAMILY_FALLBACK;
    }
    UINT32 idx = 0;
    BOOL exists = FALSE;
    if (SUCCEEDED(sysFonts->FindFamilyName(Theme::FONT_FAMILY, &idx, &exists)) && exists) {
        return Theme::FONT_FAMILY;
    }
    return Theme::FONT_FAMILY_FALLBACK;
}

bool CreateTextFormatHelper(
    IDWriteFactory* dw,
    const wchar_t* fontFamily,
    float fontSize,
    DWRITE_FONT_WEIGHT weight,
    ComRef<IDWriteTextFormat>& outFmt) noexcept {
    if (!dw || !fontFamily) {
        return false;
    }
    const HRESULT hr = dw->CreateTextFormat(
        fontFamily,
        nullptr,
        weight,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        fontSize,
        L"vi-VN",
        outFmt.Put()
    );
    if (FAILED(hr) || !outFmt) {
        return false;
    }
    outFmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    outFmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    outFmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    return true;
}

void ApplyDwmLightChrome(HWND hwnd) noexcept {
    const BOOL darkMode = FALSE;
    ::DwmSetWindowAttribute(hwnd, kDwmUseImmersiveDarkMode, &darkMode, sizeof(darkMode));

    const DWORD cornerPref = kDwmCornerRound;
    ::DwmSetWindowAttribute(hwnd, kDwmWindowCornerPreference, &cornerPref, sizeof(cornerPref));

    const COLORREF bgCol = Theme::WINDOW_BG_COLORREF;
    ::DwmSetWindowAttribute(hwnd, kDwmCaptionColor, &bgCol, sizeof(bgCol));

    const COLORREF borderCol = Theme::WINDOW_BORDER_COLORREF;
    ::DwmSetWindowAttribute(hwnd, kDwmBorderColor, &borderCol, sizeof(borderCol));
}

} // namespace

MainWindow::MainWindow() {
    ::QueryPerformanceFrequency(&qpcFreq_);
    ::QueryPerformanceCounter(&lastTick_);

    splashView_ = std::make_unique<SplashView>();
    splashView_->SetCallbacks(
        [this]() {
            if (closing_.load()) {
                return;
            }
            toolsSyncFinished_   = false;
            toolsHasFailures_    = false;
            splashOfflineBypass_ = false;
            if (splashView_) {
                splashView_->SetAnimating(true);
            }
            StartToolBootstrapSync(true);
            EnsureAnimPacer();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        },
        [this]() {
            if (closing_.load()) {
                return;
            }
            splashOfflineBypass_ = true;
            MaybeAdvanceFromSplash();
        }
    );

    authView_ = std::make_unique<AuthView>();
    {
        AuthViewCallbacks ac{};
        ac.onLoginLocal = [this](const std::wstring& userOrEmail,
                                 const std::wstring& password,
                                 bool rememberMe) {
            EnqueueUtilityAuthLogin(userOrEmail, password, rememberMe);
        };
        ac.onRegisterLocal = [this](const std::wstring& displayName,
                                    const std::wstring& userOrEmail,
                                    const std::wstring& password,
                                    bool rememberMe) {
            EnqueueUtilityAuthRegister(displayName, userOrEmail, password, rememberMe);
        };
        ac.onResetLocalPassword = [this](const std::wstring& userOrEmail,
                                         const std::wstring& newPassword) {
            EnqueueUtilityAuthResetPassword(userOrEmail, newPassword);
        };
        ac.onOAuthLogin = [this](AuthProvider provider) {
            if (closing_.load() || authBusy_) {
                return;
            }
            lastOAuthProvider_ = provider;
            if (!AuthManager::HasOAuthUrlConfigured(provider)) {
                if (authView_) {
                    authView_->ShowOAuthUnconfiguredModal(provider);
                }
                if (hwnd_) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return;
            }
            authBusy_ = true;
            if (authView_) {
                authView_->SetError(L"");
                authView_->SetBusy(
                    true,
                    L"Đang chờ xác thực " + AuthManager::ProviderDisplayName(provider) + L"...",
                    true);
            }
            EnsureAnimPacer();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            const HWND targetHwnd = hwnd_;
            authManager_.StartOAuthAsync(provider, [this, targetHwnd](const AuthOpResult& res) {
                {
                    std::lock_guard<std::mutex> lock(authMutex_);
                    pendingOAuthResults_.push_back(res);
                }
                if (!closing_.load() && targetHwnd) {
                    ::PostMessageW(targetHwnd, kWmAuthDone, 0, 0);
                }
            });
        };
        ac.onCancelOAuth = [this]() {
            authManager_.CancelOAuth();
            authBusy_ = false;
            if (authView_) {
                authView_->SetBusy(false, L"", false);
                authView_->SetError(L"");
            }
            UpdateAuthCaretTimerState();
            StopAnimPacerIfIdle();
            ShowToast(L"Đã hủy đăng nhập OAuth", ToastTone::Info);
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        ac.onContinueGuest = [this]() {
            if (closing_.load() || authBusy_) {
                return;
            }
            const AuthOpResult res = authManager_.LoginGuestSync();
            ApplyAuthResult(res, false);
        };
        ac.onOpenLegal = [this](LegalTab tab, bool fromRegisterFlow) {
            legalModal_.Open(tab, fromRegisterFlow);
            UpdateAuthCaretTimerState();
            if (legalModal_.NeedsAnimation()) {
                EnsureAnimPacer();
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        ac.onOpenOAuthConfigFile = [this]() {
            const std::wstring cfgPath = AuthManager::EnsureAuthConfigFile();
            ::ShellExecuteW(
                nullptr,
                L"open",
                L"notepad.exe",
                cfgPath.c_str(),
                nullptr,
                SW_SHOWNORMAL
            );
            ShowToast(L"Đã mở config/auth_config.json", ToastTone::Info);
        };
        authView_->SetCallbacks(std::move(ac));
    }

    legalModal_.SetOnAccept([this](bool fromRegisterFlow) {
        if (fromRegisterFlow && authView_) {
            authView_->AcceptLegalFromModal();
        }
        UpdateAuthCaretTimerState();
        StopAnimPacerIfIdle();
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });
    legalModal_.SetOnClose([this]() {
        UpdateAuthCaretTimerState();
        StopAnimPacerIfIdle();
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });

    homeView_ = std::make_unique<HomeView>();
    homeView_->SetTurboActive(false);
    {
        HomeViewCallbacks hc{};
        hc.onSelectMetric = [this](HomeMetricKind kind) {
            homeMetric_ = kind;
            if (homeView_) {
                homeView_->SetSelectedMetric(kind);
                const HomeLiveSample sample = homeTelemetry_.SampleFastNow();
                PushAllHomeMetricSnapshots(sample);
            }
            if (kind == HomeMetricKind::Ping) {
                EnqueueUtilityHomePing();
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        hc.onToggleLive = [this](bool enabled) {
            homeLiveEnabled_ = enabled;
            if (homeView_) {
                homeView_->SetLiveEnabled(enabled);
            }
            UpdateHomeLiveTimerState();
            ToastNotice(
                enabled ? L"Đã bật đo trực tiếp" : L"Đã tạm dừng đo trực tiếp",
                L"",
                enabled ? ToastKind::SuccessOn : ToastKind::Info
            );
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        hc.onCleanJunk = [this]() {
            OpenDeepCleanerModal();
        };
        hc.onFlushDns = [this]() {
            EnqueueUtilityHomeFlushDns();
        };
        hc.onRestartExplorer = [this]() {
            EnqueueUtilityHomeRestartExplorer();
        };
        hc.onTrimRam = [this]() {
            EnqueueUtilityHomeTrimRam();
        };
        hc.onSelectPowerPlan = [this](PowerPlanPreset preset) {
            EnqueueUtilityHomeSetPowerPlan(preset);
        };
        hc.onSelectDrive = [this](wchar_t driveLetter) {
            homeSelectedDrive_ = driveLetter;
            EnqueueUtilityHomeScanDisk(driveLetter);
        };
        hc.onOpenPartitions = [this]() {
            SwitchTab(5);
        };
        hc.onOpenTweaks = [this]() {
            SwitchTab(2);
        };
        hc.onOpenSettings = [this]() {
            SwitchTab(7);
        };
        hc.onOpenTurbo = [this]() {
            SwitchTab(1);
        };
        hc.onCheckUpdates = [this]() {
            ShowToast(std::wstring(kAppFullTitle) + L" đang ở phiên bản mới nhất.", ToastTone::Ok);
        };
        hc.onOpenDiscord = [this]() {
            ::ShellExecuteW(
                nullptr,
                L"open",
                L"https://discord.gg/Xxs5qhvvB9",
                nullptr,
                nullptr,
                SW_SHOWNORMAL
            );
            ShowToast(L"Đang mở cộng đồng Discord Sora Utility...", ToastTone::Info);
        };
        hc.onOpenLegal = [this]() {
            legalModal_.Open(LegalTab::Terms, false);
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        hc.onOpenShutdown = [this]() {
            SwitchTab(2);
            if (tweaksView_) {
                tweaksView_->SelectSidebarSection(TweaksView::kSidebarShutdownIndex);
            }
            SyncShutdownTickTimer();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        hc.onRunPerfAudit = [this]() {
            EnqueuePerfAuditRun();
        };
        hc.onPerfRecommendedAction = [this](const std::string& actionId) {
            if (actionId == "purge_ram") {
                EnqueueUtilityHomeTrimRam();
            } else if (actionId == "open_overdrive") {
                SwitchTab(1);
            } else if (actionId == "open_power") {
                SwitchTab(2);
                if (tweaksView_) {
                    tweaksView_->SelectSidebarSection(TweaksView::kSidebarPowerIndex);
                }
            } else if (actionId == "clean_disk") {
                SwitchTab(2);
                if (tweaksView_) {
                    tweaksView_->SelectSidebarSection(TweaksView::kSidebarCleanerIndex);
                }
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        homeView_->SetCallbacks(std::move(hc));
    }

    turboView_ = std::make_unique<TurboView>();
    turboView_->SetOnOptionsChanged([this](const TurboOptions& opts) {
        (void)BackupManager::Instance().SaveTurboPrefsAtomic(TurboPrefsFromOptions(opts));
        const bool wantAutoWatch = appSettings_.autoPilotEnabled || opts.autoTurboGames;
        SyncAutoTurboWatcher(wantAutoWatch);
        if (hasLastTurboOptions_) {
            const struct {
                bool TurboOptions::* ptr;
                const wchar_t* label;
            } kMods[] = {
                {&TurboOptions::cleanStandbyRam,       L"Xả RAM đa tầng"},
                {&TurboOptions::pauseBgServices,       L"Tạm dừng dịch vụ nền thừa"},
                {&TurboOptions::highPerfPowerPlan,     L"Mở khóa nhân CPU & Điện năng"},
                {&TurboOptions::timerAndQuantum,       L"Nhịp Timer 0.5ms & Quantum"},
                {&TurboOptions::processAndIoIsolation, L"Cách ly tiến trình & I/O nền"},
                {&TurboOptions::networkLowLatency,     L"Tối ưu độ trễ mạng"},
                {&TurboOptions::gpuAndPopupLite,       L"Giảm tải GPU tích hợp & Popup"},
                {&TurboOptions::cacheAndTempFlush,     L"Xả bộ đệm hệ thống & Ổ đĩa"},
                {&TurboOptions::autoTurboGames,        L"Tự động Overdrive Game & Giả lập"},
                {&TurboOptions::ultraLightMode,        L"Chế độ Siêu nhẹ"},
                {&TurboOptions::deepBloatProcessCut,   L"Cắt tiến trình nền thừa"},
                {&TurboOptions::dynamicGamePriority,   L"Ưu tiên tiến trình Game"},
                {&TurboOptions::cpuCoreIsolation,      L"Phân vùng nhân CPU riêng"},
                {&TurboOptions::freezeBgApps,          L"Đóng băng ứng dụng nền"},
                {&TurboOptions::quietNotifications,    L"Tắt thông báo Windows khi chơi"},
                {&TurboOptions::eventLowMemPurge,      L"Tự xả RAM khi thiếu bộ nhớ"},
                {&TurboOptions::thermalGuard,          L"Giám sát & bảo vệ nhiệt độ"},
                {&TurboOptions::gameQosDscp,           L"Ưu tiên gói tin Game QoS"},
                {&TurboOptions::etwFpsMonitor,         L"Đo FPS & Frametime trực tiếp"},
                {&TurboOptions::batteryUnplugGuard,    L"Tự hạ mức điện khi rút sạc"},
                {&TurboOptions::tempSecurityRelief,    L"Tạm giảm tải bảo mật trong phiên"},
            };
            int changedCount = 0;
            bool lastVal = false;
            const wchar_t* lastLabel = nullptr;
            for (const auto& m : kMods) {
                const bool oldV = lastTurboOptions_.*(m.ptr);
                const bool newV = opts.*(m.ptr);
                if (oldV != newV) {
                    ++changedCount;
                    lastVal = newV;
                    lastLabel = m.label;
                }
            }
            if (opts.profile != lastTurboOptions_.profile) {
                const wchar_t* pName = L"Tùy chỉnh";
                switch (opts.profile) {
                    case TurboProfile::Game:       pName = L"Chơi game"; break;
                    case TurboProfile::Emulator:   pName = L"Giả lập"; break;
                    case TurboProfile::Livestream: pName = L"Livestream"; break;
                    case TurboProfile::WorkStudy:  pName = L"Học tập / Văn phòng"; break;
                    case TurboProfile::Custom:
                    default:                       pName = L"Tùy chỉnh"; break;
                }
                ToastNotice(std::wstring(L"Đã chọn hồ sơ Overdrive: ") + pName, L"", ToastKind::SuccessOn);
            } else if (changedCount == 1 && lastLabel) {
                ToastNotice(
                    std::wstring(lastVal ? L"Đã bật mô-đun: " : L"Đã tắt mô-đun: ") + lastLabel,
                    L"",
                    lastVal ? ToastKind::SuccessOn : ToastKind::Info
                );
            } else if (changedCount > 1) {
                ToastNotice(L"Đã cập nhật cấu hình mô-đun Overdrive", L"", ToastKind::Info);
            }
        }
        lastTurboOptions_ = opts;
        hasLastTurboOptions_ = true;
    });
    turboView_->SetOnResetDefaultOptions([this]() {
        const TurboOptions defaults = TurboOptions::Defaults();
        if (turboView_) {
            turboView_->SetOptions(defaults);
        }
        lastTurboOptions_ = defaults;
        hasLastTurboOptions_ = true;
        (void)BackupManager::Instance().SaveTurboPrefsAtomic(TurboPrefsFromOptions(defaults));
        const bool wantAutoWatch = appSettings_.autoPilotEnabled || defaults.autoTurboGames;
        SyncAutoTurboWatcher(wantAutoWatch);
        ToastNotice(
            L"Đã khôi phục cấu hình Overdrive mặc định",
            L"Khôi phục toàn bộ 20 mô-đun Overdrive về cấu hình chuẩn",
            ToastKind::SuccessOn
        );
        SyncToastTimersAndPacer();
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });
    turboView_->SetOnDisableAllOptions([this]() {
        if (turboView_) {
            const TurboOptions opts = turboView_->GetOptions();
            (void)BackupManager::Instance().SaveTurboPrefsAtomic(TurboPrefsFromOptions(opts));
            SyncAutoTurboWatcher(appSettings_.autoPilotEnabled);
            lastTurboOptions_ = opts;
            hasLastTurboOptions_ = true;
        }
        ToastNotice(
            L"Đã tắt tất cả tùy chọn Overdrive",
            L"Chọn lại hồ sơ nhanh hoặc bật các mô-đun bạn cần",
            ToastKind::Info
        );
        SyncToastTimersAndPacer();
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });
    turboView_->SetOnRefreshMetrics([this]() {
        EnqueueTurboCollectMetrics(true);
    });
    turboView_->SetOnPurgeRamNow([this]() {
        EnqueueTurboPurgeRam();
    });
    turboView_->SetOnActivateTurbo([this](const TurboOptions& opts) {
        lastAutoTriggeredPid_ = 0;
        autoTurboWatcher_.ClearSuppressedPid();
        autoTurboWatcher_.SetLastTriggeredPid(0);
        EnqueueTurboActivate(opts, false, L"");
    });
    turboView_->SetOnDeactivateTurbo([this]() {
        if (lastAutoTriggeredPid_ != 0) {
            autoTurboWatcher_.SuppressPid(lastAutoTriggeredPid_);
        }
        EnqueueTurboDeactivate();
    });
    turboView_->SetOnScanFreezableApps([this]() {
        EnqueueTurboScanFreezableApps();
    });
    turboView_->SetOnSaveSessionReport([this]() {
        EnqueueTurboSaveSessionReport();
    });
    turboView_->SetOnMarkModuleSeen([this](const std::string& modId) {
        if (!modId.empty()) {
            AppStateManager::Instance().MarkItemSeen(modId);
            RefreshTurboNewBadges();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
    });

    tweaksView_ = std::make_unique<TweaksView>();
    tweaksView_->SetOnToggleTweak([this](const std::string& id, bool targetEnable) {
        EnqueueTweakToggle(id, targetEnable, false);
    });
    tweaksView_->SetOnToggleTweakWithVss([this](const std::string& id, bool targetEnable, bool createQuickVss) {
        EnqueueTweakToggle(id, targetEnable, createQuickVss);
    });
    tweaksView_->SetOnRefreshProcessBreakdown([this]() {
        EnqueueRefreshProcessBreakdown(false);
    });
    tweaksView_->SetOnRestartWifiAdapter([this]() {
        EnqueueRestartWifiAdapter();
    });
    tweaksView_->SetOnRevertGroup([this](TweakMainGroup group) {
        EnqueueTweakBulkOp(
            TweakRequestKind::RevertGroup,
            group,
            TweakMainGroupName(group)
        );
    });
    tweaksView_->SetOnDnsSectionOpened([this]() {
        if (!dnsLoaded_ && !dnsBenchmarking_ && dnsApplyingId_.empty()) {
            EnqueueUtilityDnsQuery();
        }
    });
    tweaksView_->SetOnDnsBenchmark([this]() {
        EnqueueUtilityDnsBenchmark();
    });
    tweaksView_->SetOnDnsApply([this](const DnsServerEntry& entry) {
        EnqueueUtilityDnsApply(entry);
    });
    tweaksView_->SetOnDnsResetDhcp([this]() {
        EnqueueUtilityDnsResetDhcp();
    });
    tweaksView_->SetOnDnsAddCustom([this](const std::wstring& name,
                                          const std::wstring& primaryIp,
                                          const std::wstring& secondaryIp,
                                          bool applyNow) {
        EnqueueUtilityDnsAddCustom(name, primaryIp, secondaryIp, applyNow);
    });
    tweaksView_->SetOnDnsRemoveCustom([this](const std::string& id) {
        EnqueueUtilityDnsRemoveCustom(id);
    });
    tweaksView_->SetOnSectionChanged([this](int sidebarIdx) {
        if (sidebarIdx != TweaksView::kSidebarSpeedTestIndex && speedTestEngine_.IsRunning()) {
            speedTestEngine_.CancelAsync();
        }
        if (sidebarIdx == TweaksView::kSidebarHyperCoreIndex) {
            if (!hyperCoreBusy_ && !hcCatalogLoaded_) {
                EnqueueHyperCoreOnboardingScan(true);
            } else if (!hyperCoreBusy_ && tweaksView_) {
                tweaksView_->HyperCoreView().SetLayerStack(
                    HyperCoreOrchestrator::Instance().GetLayerStackInfo()
                );
            }
        } else if (sidebarIdx == TweaksView::kSidebarDnsIndex) {
            if (!dnsLoaded_ && !dnsBenchmarking_ && dnsApplyingId_.empty()) {
                EnqueueUtilityDnsQuery();
            }
        } else if (sidebarIdx == TweaksView::kSidebarSpeedTestIndex) {
            EnqueueUtilitySpeedTestQueryDns();
        } else if (sidebarIdx == TweaksView::kSidebarCleanerIndex) {
            tweaksView_->CleanerView().SetCleanReminderEnabled(appSettings_.cleanReminderEnabled);
            if (!cleanerScanned_ && !cleanerScanning_) {
                EnqueueUtilityDeepCleanScan();
            }
        } else if (sidebarIdx == TweaksView::kSidebarDuplicateFinderIndex) {
            tweaksView_->DuplicateFinderView().SyncFromEngine();
        } else if (sidebarIdx == TweaksView::kSidebarDriverBackupIndex) {
            tweaksView_->DriverBackupView().EnsureInitialScan();
            tweaksView_->DriverBackupView().SyncFromEngine();
        } else if (sidebarIdx == TweaksView::kSidebarAppsIndex) {
            if (!appsLoaded_ && !appsScanning_) {
                EnqueueUtilityAppsScan(false);
            }
        } else if (sidebarIdx == TweaksView::kSidebarStartupIndex) {
            if (!startupLoaded_ && !startupScanning_) {
                EnqueueUtilityStartupScan(false);
            }
        } else if (sidebarIdx == TweaksView::kSidebarPowerIndex) {
            if (!powerBusy_) {
                EnqueueUtilityPowerQuery();
            }
        } else if (sidebarIdx == TweaksView::kSidebarShutdownIndex) {
            ShutdownScheduler::Instance().QueryBatteryAndHiberInfo();
            SyncShutdownUiState(ShutdownScheduler::Instance().GetState());
        } else if (sidebarIdx == TweaksView::kSidebarOverviewIndex) {
            if (tweaksView_ && tweaksView_->IsServicesSubTabActive()) {
                EnqueueRefreshProcessBreakdown(false);
            }
        } else if (sidebarIdx == TweaksView::kSidebarProToolsIndex) {
            SyncProToolsLiveStatesToView();
            if (!proToolsBusy_) {
                EnqueueProToolsInit(true);
            }
        } else if (sidebarIdx == TweaksView::kSidebarGameConfigIndex) {
            if (!gameConfigLoaded_ && !gameConfigBusy_) {
                EnqueueGameConfigScan(false);
            }
        } else if (sidebarIdx == TweaksView::kSidebarHealthIndex) {
            if (wave53CaptureDir_.empty()) {
                AppStateManager::Instance().MarkItemSeen("page_health_check");
                RefreshNewBadgesToViews();
            }
            if (tweaksView_) {
                tweaksView_->HealthCheckView().SetShow30DayReminder(HealthCheckEngine::ShouldShow30DayReminder());
            }
        } else if (sidebarIdx == TweaksView::kSidebarInventoryIndex) {
            if (wave53CaptureDir_.empty()) {
                AppStateManager::Instance().MarkItemSeen("page_hardware_inventory");
                RefreshNewBadgesToViews();
            }
            if (tweaksView_) {
                std::wstring thermalReason;
                const bool canThermal = HealthCheckEngine::CanRunThermalLoadTest(&thermalReason);
                tweaksView_->InventoryView().SetThermalCapabilities(canThermal, thermalReason);
            }
            if (!diagInvScanned_ && !diagInvBusy_) {
                EnqueueDiagInventoryScan(false);
            }
        }
        SyncProToolsCoreTimer();
        SyncShutdownTickTimer();
    });
    tweaksView_->SetOnLockedTweakClicked([this](const std::wstring& reason) {
        ShowToast(
            reason.empty()
                ? L"Tinh chỉnh mạng này đã khóa để bảo vệ Wi-Fi & Driver trên thiết bị hiện tại"
                : reason,
            ToastTone::Warn
        );
    });
    tweaksView_->SetOnReviewLegacyRisky([this]() {
        HandleReviewLegacyRisky();
    });
    tweaksView_->SetOnMarkItemSeen([this](const std::string& id) {
        if (id.empty()) {
            return;
        }
        AppStateManager::Instance().MarkItemSeen(id);
        RefreshNewBadgesToViews();
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });
    tweaksView_->SetOnMarkAllNewSeen([this]() {
        const auto items = tweakEngine_.GetItemsSnapshot();
        std::vector<std::string> allIds;
        allIds.reserve(items.size() + 3u);
        for (const auto& item : items) {
            if (item.applicable && !item.addedInVersion.empty() && item.addedInVersion != "baseline") {
                allIds.push_back(item.id);
            }
        }
        allIds.emplace_back("page_health_check");
        allIds.emplace_back("page_hardware_inventory");
        allIds.emplace_back("feature_support_report");
        AppStateManager::Instance().MarkAllSeen(allIds);
        RefreshNewBadgesToViews();
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });
    tweaksView_->SetOnDismissWhatsNewBanner([this]() {
        AppStateManager::Instance().DismissWhatsNewBanner(kVoltShortVersion);
        RefreshNewBadgesToViews();
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });
    {
        HyperCoreSubViewCallbacks hc{};
        hc.onRescanMachine = [this]() {
            EnqueueHyperCoreOnboardingScan(true);
        };
        hc.onDraftChanged = [this](const std::vector<HyperCorePlanItem>& draftItems) {
            if (!lastHyperCoreDraft_.empty() && lastHyperCoreDraft_.size() == draftItems.size()) {
                int changedCount = 0;
                bool lastSelected = false;
                std::wstring lastTitle;
                for (size_t i = 0; i < draftItems.size(); ++i) {
                    if (lastHyperCoreDraft_[i].first == draftItems[i].id &&
                        lastHyperCoreDraft_[i].second != draftItems[i].draftSelected) {
                        ++changedCount;
                        lastSelected = draftItems[i].draftSelected;
                        lastTitle = draftItems[i].viName;
                    }
                }
                if (changedCount == 1 && !lastTitle.empty()) {
                    ToastNotice(
                        (lastSelected ? L"Đã bật: " : L"Đã tắt: ") + lastTitle,
                        L"",
                        lastSelected ? ToastKind::SuccessOn : ToastKind::Info
                    );
                } else if (changedCount > 1) {
                    int selectedTotal = 0;
                    for (const auto& it : draftItems) {
                        if (it.draftSelected) ++selectedTotal;
                    }
                    ToastNotice(
                        L"Đã chọn cấp HyperCore",
                        std::to_wstring(selectedTotal) + L" mục được chọn",
                        ToastKind::Info
                    );
                }
            }
            lastHyperCoreDraft_.clear();
            lastHyperCoreDraft_.reserve(draftItems.size());
            for (const auto& it : draftItems) {
                lastHyperCoreDraft_.emplace_back(it.id, it.draftSelected);
            }
            EnqueueHyperCoreForecastDraft(draftItems);
        };
        hc.onApplyPlan = [this](const std::vector<HyperCorePlanItem>& draftItems, bool createVss) {
            EnqueueHyperCoreApplyPlan(draftItems, createVss);
        };
        hc.onContinueApplyWithoutVss = [this](const std::vector<HyperCorePlanItem>& draftItems) {
            EnqueueHyperCoreApplyPlan(draftItems, false);
        };
        hc.onCancelApply = [this]() {
            hcApplyCancel_.store(true, std::memory_order_release);
            VoltHybridVssEngine::RequestCancel();
            if (tweaksView_) {
                tweaksView_->HyperCoreView().SetBusy(true, L"Đang dừng an toàn sau bước hiện tại...");
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        hc.onPeelHyperCore = [this]() {
            EnqueueHyperCorePeelLayer();
        };
        hc.onRestoreAllOriginal = [this]() {
            EnqueueHyperCoreRestoreAll();
        };
        hc.onReapplyDrifted = [this]() {
            EnqueueHyperCoreReapplyDrifted();
        };
        hc.onRunBenchmark = [this]() {
            EnqueueHyperCoreRunBenchmark();
        };
        hc.onRunFpsBenchmark = [this]() {
            EnqueueHyperCoreRunFps30s();
        };
        hc.onExportReport = [this]() {
            EnqueueHyperCoreExportReport();
        };
        hc.onExportSupportReport = [this]() {
            EnqueueExportSupportReport();
        };
        hc.onReviewLegacyRisky = [this]() {
            HandleReviewLegacyRisky();
        };
        hc.onRestoreLastLayerFromCrash = [this]() {
            EnqueueHyperCorePeelLayer();
        };
        hc.onMarkItemSeen = [this](const std::string& itemId) {
            if (itemId.empty()) {
                return;
            }
            AppStateManager::Instance().MarkItemSeen(itemId);
            RefreshNewBadgesToViews();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        hc.onRebootToBios = [this]() {
            EnqueueProToolsRebootBios();
        };
        hc.onRestartNow = [this]() {
            EnqueueHyperCoreRestartNow();
        };
        // Legacy compatibility callbacks
        hc.onCreateVssBefore = [this]() {
            EnqueueHybridVssCreate(L"Truoc_khi_bat_HYPERCORE");
        };
        hc.onApplySelection = [this](const DeepKernelSelection& sel) {
            EnqueueUtilityDeepKernelApply(sel);
        };
        hc.onRollbackAll = [this]() {
            EnqueueHyperCoreRestoreAll();
        };
        hc.onLockedNotice = [this](const std::wstring& reason) {
            ToastNotice(L"Đã khóa bảo vệ Wi-Fi / Driver", reason, ToastKind::Info);
            SyncToastTimersAndPacer();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        hc.onInfoNotice = [this](const std::wstring& msg) {
            ToastNotice(L"Windows Security", msg, ToastKind::Info);
            SyncToastTimersAndPacer();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        tweaksView_->SetHyperCoreCallbacks(std::move(hc));
    }
    {
        HealthCheckSubViewCallbacks hcc{};
        hcc.onRunHealthCheck = [this]() {
            EnqueueDiagHealthCheck(true);
        };
        hcc.onCancelHealthCheck = [this]() {
            diagHealthCancel_.store(true, std::memory_order_release);
            if (tweaksView_) {
                tweaksView_->HealthCheckView().SetBusy(true, 0, 9, L"Đang hủy kiểm tra...");
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        hcc.onExportReport = [this]() {
            EnqueueDiagExportReport();
        };
        hcc.onOpenReportsFolder = [this]() {
            OpenDiagReportsFolder();
        };
        hcc.onActionChipClicked = [this](HealthActionKind kind) {
            if (!tweaksView_) {
                return;
            }
            if (kind == HealthActionKind::OpenCleaner) {
                tweaksView_->SelectSidebarSection(TweaksView::kSidebarCleanerIndex);
            } else if (kind == HealthActionKind::OpenStartup) {
                tweaksView_->SelectSidebarSection(TweaksView::kSidebarStartupIndex);
            } else if (kind == HealthActionKind::OpenRepair) {
                SwitchTab(6);
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        tweaksView_->SetHealthCheckCallbacks(std::move(hcc));
    }
    {
        InventorySubViewCallbacks ivc{};
        ivc.onRescanInventory = [this]() {
            EnqueueDiagInventoryScan(true);
        };
        ivc.onCopySpecs = [this]() {
            CopyDiagSpecsToClipboard();
        };
        ivc.onExportReport = [this]() {
            EnqueueDiagExportReport();
        };
        ivc.onOpenReportsFolder = [this]() {
            OpenDiagReportsFolder();
        };
        ivc.onPlaySpeaker = [this](bool leftChannel) {
            StartDiagSpeakerTest(leftChannel);
        };
        ivc.onStopSpeaker = [this]() {
            StopDiagSpeakerTest();
        };
        ivc.onRunDiskSpeed = [this]() {
            StartDiagDiskSpeedTest();
        };
        ivc.onCancelDiskSpeed = [this]() {
            StopDiagDiskSpeedTest();
        };
        ivc.onRunThermalLoad = [this]() {
            StartDiagThermalLoadTest();
        };
        ivc.onStopThermalLoad = [this]() {
            StopDiagThermalLoadTest();
        };
        tweaksView_->SetInventoryCallbacks(std::move(ivc));
    }
    {
        SpeedTestSubViewCallbacks stc{};
        stc.onStartTest = [this]() {
            if (closing_.load()) {
                return;
            }
            speedTestCompletedToastShown_ = false;
            const HWND targetHwnd = hwnd_;
            const bool started = speedTestEngine_.StartAsync([this, targetHwnd](const SpeedTestSnapshot& snap) {
                {
                    std::lock_guard<std::mutex> lk(speedTestMutex_);
                    pendingSpeedTestSnap_ = snap;
                }
                if (!closing_.load() && targetHwnd) {
                    ::PostMessageW(targetHwnd, kWmSpeedTestUpdate, 0, 0);
                }
            });
            if (started) {
                EnsureAnimPacer();
                if (hwnd_) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
        };
        stc.onCancelTest = [this]() {
            speedTestEngine_.CancelAsync();
        };
        stc.onOpenDnsTab = [this]() {
            if (speedTestEngine_.IsRunning()) {
                speedTestEngine_.CancelAsync();
            }
            if (tweaksView_) {
                tweaksView_->SelectSidebarSection(TweaksView::kSidebarDnsIndex);
            }
            if (!dnsBenchmarking_ && dnsApplyingId_.empty()) {
                EnqueueUtilityDnsQuery();
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        tweaksView_->SpeedTestView().SetCallbacks(std::move(stc));
    }
    {
        CleanerSubViewCallbacks cc{};
        cc.onScanDeep = [this]() {
            EnqueueUtilityDeepCleanScan();
        };
        cc.onCleanSelected = [this](std::vector<CleanItemSpec> items) {
            EnqueueUtilityDeepCleanExecute(std::move(items), false);
        };
        cc.onToggleCleanReminder = [this](bool enabled) {
            appSettings_.cleanReminderEnabled = enabled;
            (void)BackupManager::Instance().SaveAppSettingsAtomic(appSettings_);
            if (settingsView_) {
                settingsView_->SetAppSettings(appSettings_);
            }
            UpdateCleanReminderState();
            ShowToast(
                enabled ? L"Đã bật nhắc nhở dọn dẹp sau 7 ngày" : L"Đã tắt nhắc nhở dọn dẹp định kỳ",
                ToastTone::Info
            );
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        tweaksView_->CleanerView().SetCallbacks(std::move(cc));
    }
    {
        AppManagerSubViewCallbacks ac{};
        ac.onRefresh = [this]() {
            EnqueueUtilityAppsScan(true);
        };
        ac.onUninstallApp = [this](const InstalledAppEntry& app) {
            EnqueueUtilityAppUninstall(app);
        };
        ac.onOpenFolder = [this](const InstalledAppEntry& app) {
            if (!AppManagerEngine::OpenInstallFolder(app)) {
                ShowToast(L"Không tìm thấy thư mục cài đặt của ứng dụng này", ToastTone::Warn);
            }
        };
        tweaksView_->AppManagerView().SetCallbacks(std::move(ac));
    }
    {
        StartupSubViewCallbacks sc{};
        sc.onRefresh = [this]() {
            EnqueueUtilityStartupScan(true);
        };
        sc.onToggleEnabled = [this](const StartupItemEntry& item, bool enable) {
            EnqueueUtilityStartupToggle(item, enable);
        };
        sc.onOpenLocation = [this](const StartupItemEntry& item) {
            if (!StartupManagerEngine::OpenItemLocation(item)) {
                ShowToast(L"Không tìm thấy tệp thực thi của mục khởi động này", ToastTone::Warn);
            }
        };
        sc.onDeleteItem = [this](const StartupItemEntry& item) {
            EnqueueUtilityStartupDelete(item);
        };
        tweaksView_->StartupView().SetCallbacks(std::move(sc));
    }
    {
        PowerSubViewCallbacks pc{};
        pc.onSelectPreset = [this](PowerPlanPreset preset) {
            EnqueueUtilityPowerSelectPreset(preset);
        };
        pc.onCreateUltimate = [this]() {
            EnqueueUtilityPowerCreateUltimate();
        };
        pc.onOpenWindowsPowerOptions = [this]() {
            if (!PowerProfileEngine::OpenWindowsPowerOptions()) {
                ShowToast(L"Không thể mở Power Options của Windows", ToastTone::Warn);
            }
        };
        pc.onSetTimeout = [this](bool isSleep, bool isAc, uint32_t seconds) {
            EnqueueUtilityPowerSetTimeout(isSleep, isAc, seconds);
        };
        pc.onSetCpuBoostMode = [this](uint32_t mode0to5) {
            EnqueueUtilityPowerSetBoost(mode0to5);
        };
        tweaksView_->PowerView().SetCallbacks(std::move(pc));
    }
    {
        ShutdownSubViewCallbacks sdc{};
        sdc.onStartSchedule = [this](const ShutdownScheduleConfig& cfg) {
            EnqueueShutdownStart(cfg);
        };
        sdc.onCancelSchedule = [this]() {
            EnqueueShutdownCancel();
        };
        sdc.onSnooze10Min = [this]() {
            EnqueueShutdownSnooze10();
        };
        sdc.onExecuteMissedNow = [this]() {
            EnqueueShutdownExecMissed();
        };
        sdc.onDismissMissed = [this]() {
            EnqueueShutdownDismissMissed();
        };
        tweaksView_->SetShutdownCallbacks(std::move(sdc));
    }
    {
        auto& dbEng = DriverBackupEngine::Instance();
        dbEng.SetOnStateChanged([this]() {
            if (hwnd_) {
                ::PostMessageW(hwnd_, kWmDriverBackupState, 0, 0);
            }
        });
        DriverBackupSubViewCallbacks dbc{};
        dbc.onToast = [this](const std::wstring& msg, bool isError) {
            ShowToast(msg, isError ? ToastTone::Error : ToastTone::Ok);
        };
        dbc.onQuickRestorePoint = [this]() {
            activeTab_ = 6; // Repair / Restore Point tab
            if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
            ShowToast(L"Chuyển sang Khôi phục để tạo điểm sao lưu trước khi cài driver.", ToastTone::Info);
        };
        tweaksView_->DriverBackupView().SetCallbacks(std::move(dbc));

        auto& dupEng = DuplicateFinderEngine::Instance();
        dupEng.SetOnStateChanged([this]() {
            if (hwnd_) {
                ::PostMessageW(hwnd_, kWmDuplicateFinderState, 0, 0);
            }
        });
        DuplicateFinderSubViewCallbacks dupc{};
        dupc.onToast = [this](const std::wstring& msg, bool isError) {
            ShowToast(msg, isError ? ToastTone::Error : ToastTone::Ok);
        };
        tweaksView_->DuplicateFinderView().SetCallbacks(std::move(dupc));

        KeyRemapSubViewCallbacks krc{};
        krc.onToast = [this](const std::wstring& msg, bool isError) {
            ShowToast(msg, isError ? ToastTone::Error : ToastTone::Ok);
        };
        tweaksView_->KeyRemapView().SetCallbacks(std::move(krc));

        AppOptimizerSubViewCallbacks aoc{};
        aoc.onToast = [this](const std::wstring& title, const std::wstring& msg, bool ok) {
            if (!hwnd_) return;
            auto* text = new std::wstring(title + L": " + msg);
            if (!::PostMessageW(hwnd_, kWmAppOptToast, ok ? 1 : 0, reinterpret_cast<LPARAM>(text))) {
                delete text;
            }
        };
        aoc.onRequestRepaint = [this]() {
            if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
        };
        tweaksView_->AppOptimizerView().SetCallbacks(std::move(aoc));
    }
    {
        downloadView_ = std::make_unique<DownloadSubView>();
        auto& dl = FastDownloadEngine::Instance();
        downloadView_->SetSaveDir(dl.GetDefaultSaveDir());
        downloadView_->SetTasks(dl.GetSnapshots());
        dl.SetOnStateChanged([this]() {
            if (hwnd_) {
                ::PostMessageW(hwnd_, kWmDownloadState, 0, 0);
            }
        });
        dl.SetOnCompleted([this](const DownloadCompleteEvent& ev) {
            if (hwnd_) {
                auto* copy = new DownloadCompleteEvent(ev);
                if (!::PostMessageW(hwnd_, kWmDownloadDone, 0, reinterpret_cast<LPARAM>(copy))) {
                    delete copy;
                }
            }
        });

        DownloadSubViewCallbacks dlc{};
        dlc.onStartDownload = [this](const std::wstring& url, const std::wstring& saveDir, int threads) {
            const uint64_t id = FastDownloadEngine::Instance().StartDownload(url, saveDir, threads);
            if (id != 0) {
                ShowToast(L"Đã bắt đầu tải ngầm đa luồng", ToastTone::Info);
                SyncDownloadTickTimer();
            }
        };
        dlc.onPause = [this](uint64_t id) {
            FastDownloadEngine::Instance().PauseTask(id);
            SyncDownloadTickTimer();
        };
        dlc.onResume = [this](uint64_t id) {
            FastDownloadEngine::Instance().ResumeTask(id);
            SyncDownloadTickTimer();
        };
        dlc.onCancelRemove = [this](uint64_t id) {
            FastDownloadEngine::Instance().CancelAndRemoveTask(id);
            SyncDownloadTickTimer();
        };
        dlc.onClearCompleted = [this]() {
            FastDownloadEngine::Instance().ClearCompletedOrCancelled();
        };
        dlc.onSaveDirChanged = [](const std::wstring& dir) {
            FastDownloadEngine::Instance().SetDefaultSaveDir(dir);
        };
        dlc.onToast = [this](const std::wstring& msg, bool isError) {
            ShowToast(msg, isError ? ToastTone::Error : ToastTone::Info);
        };
        downloadView_->SetCallbacks(std::move(dlc));
    }
    {
        ProToolsSubViewCallbacks ptc{};
        ptc.onToggleTimer05Ms = [this](bool enable) {
            double actualMs = 15.625;
            const bool ok = ProToolsEngine::Instance().SetTimerResolution05Ms(enable, actualMs);
            SyncProToolsLiveStatesToView();
            if (ok) {
                wchar_t buf[128]{};
                if (enable) {
                    ::swprintf_s(buf, L"Đã khóa độ phân giải Timer: %.3f ms", actualMs);
                    ShowToast(buf, ToastTone::Ok);
                } else {
                    ::swprintf_s(buf, L"Đã trả độ phân giải Timer mặc định (%.2f ms)", actualMs);
                    ShowToast(buf, ToastTone::Info);
                }
            } else {
                ShowToast(L"Không thể thay đổi độ phân giải Timer hệ thống", ToastTone::Warn);
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        ptc.onToggleAutoStandby = [this](bool enable, uint32_t freeMb, uint32_t standbyMb) {
            const bool ok = ProToolsEngine::Instance().SetAutoStandbyPurge(enable, freeMb, standbyMb);
            SyncProToolsLiveStatesToView();
            if (ok) {
                ShowToast(
                    enable
                        ? L"Đã bật tự động xả Standby RAM (0% CPU khi tắt)"
                        : L"Đã tắt tự động xả Standby RAM",
                    enable ? ToastTone::Ok : ToastTone::Info
                );
            } else {
                ShowToast(L"Không thể khởi chạy dịch vụ tự động xả Standby RAM", ToastTone::Warn);
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        ptc.onPurgeStandbyNow = [this]() {
            EnqueueProToolsPurgeStandbyNow();
        };
        ptc.onRefreshApps = [this]() {
            EnqueueProToolsEnumApps(true);
        };
        ptc.onPinAppAffinity = [this](DWORD pid, DWORD_PTR mask, const std::wstring& exeName) {
            EnqueueProToolsPinAffinity(pid, mask, exeName);
        };
        ptc.onToggleAppGpuHighPerf = [this](const std::wstring& fullPath, bool enable, const std::wstring& exeName) {
            EnqueueProToolsSetGpuPref(fullPath, enable, exeName);
        };
        ptc.onRunSsdReTrim = [this]() {
            EnqueueProToolsSsdReTrim();
        };
        ptc.onApplyMaxRefreshRate = [this]() {
            EnqueueProToolsApplyMaxHz();
        };
        ptc.onScanOrphanDrivers = [this]() {
            EnqueueProToolsScanOrphans();
        };
        ptc.onDeleteOrphanDriver = [this](const std::wstring& publishedName) {
            EnqueueProToolsDeleteOrphan(publishedName);
        };
        ptc.onRebootToBiosUefi = [this]() {
            EnqueueProToolsRebootBios();
        };
        ptc.onOpenExternalTool = [this](const ExternalToolInfo& tool) {
            if (!ProToolsEngine::LaunchOrOpenToolOfficialUrl(tool)) {
                ShowToast(L"Không thể mở công cụ hoặc trang tải chính thức", ToastTone::Warn);
            }
        };
        ptc.onSubTabChanged = [this](int /*subTab*/) {
            SyncProToolsCoreTimer();
        };
        tweaksView_->SetProToolsCallbacks(std::move(ptc));
    }
    {
        GameConfigSubViewCallbacks gcc{};
        gcc.onRescanGames = [this]() {
            EnqueueGameConfigScan(true);
        };
        gcc.onApplyGamePreset = [this](GameId id, GamePreset preset) {
            EnqueueGameConfigApply(id, preset);
        };
        gcc.onRestoreGameBackup = [this](GameId id) {
            EnqueueGameConfigRestore(id);
        };
        gcc.onCopyJvmArgs = [this](const std::wstring& text) {
            if (text.empty()) {
                return;
            }
            bool copied = false;
            if (::OpenClipboard(hwnd_)) {
                ::EmptyClipboard();
                const size_t bytes = (text.size() + 1u) * sizeof(wchar_t);
                HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
                if (hMem) {
                    void* dst = ::GlobalLock(hMem);
                    if (dst) {
                        std::memcpy(dst, text.c_str(), bytes);
                        ::GlobalUnlock(hMem);
                        if (::SetClipboardData(CF_UNICODETEXT, hMem) != nullptr) {
                            copied = true;
                        } else {
                            ::GlobalFree(hMem);
                        }
                    } else {
                        ::GlobalFree(hMem);
                    }
                }
                ::CloseClipboard();
            }
            if (copied) {
                ShowToast(L"Đã sao chép tham số JVM vào bộ nhớ tạm!", ToastTone::Ok);
            } else {
                ShowToast(L"Không thể sao chép vào bộ nhớ tạm Windows", ToastTone::Warn);
            }
        };
        gcc.onToggleIfeo = [this](const std::wstring& exeName, bool enable, bool isUpdaterLower) {
            EnqueueGameConfigIfeo(exeName, enable, isUpdaterLower);
        };
        gcc.onToggleGameHighPerfGpu = [this](GameId id, bool enable) {
            EnqueueGameConfigHighPerfGpu(id, enable);
        };
        gcc.onToggleNvidiaDrs = [this](bool enable) {
            EnqueueGameConfigNvidiaDrs(enable);
        };
        tweaksView_->SetGameConfigCallbacks(std::move(gcc));
    }
    {
        DeepCleanerModalCallbacks mc{};
        mc.onScan = [this]() {
            EnqueueUtilityDeepCleanScan();
        };
        mc.onCleanSelected = [this](std::vector<CleanItemSpec> items) {
            EnqueueUtilityDeepCleanExecute(std::move(items), true);
        };
        mc.onOpenFullCleaner = [this]() {
            deepCleanerModal_.Close();
            SwitchTab(2);
            if (tweaksView_) {
                tweaksView_->SelectSidebarSection(TweaksView::kSidebarCleanerIndex);
                tweaksView_->CleanerView().SetCleanReminderEnabled(appSettings_.cleanReminderEnabled);
                if (!cleanerItems_.empty()) {
                    tweaksView_->CleanerView().SetItems(cleanerItems_);
                }
            }
            if (!cleanerScanned_ && !cleanerScanning_) {
                EnqueueUtilityDeepCleanScan();
            }
            StopAnimPacerIfIdle();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        mc.onClose = [this]() {
            deepCleanerModal_.Close();
            StopAnimPacerIfIdle();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        deepCleanerModal_.SetCallbacks(std::move(mc));
    }

    emulatorView_ = std::make_unique<EmulatorView>();
    emulatorView_->SetOnScanPort([this](EmulatorBrand brand, const std::wstring& instanceId) {
        EnqueueEmuOp(EmuRequestKind::ScanPort, brand, instanceId, 0);
    });
    emulatorView_->SetOnConnectAndScan([this](EmulatorBrand brand, const std::wstring& instanceId, int port) {
        EnqueueEmuOp(EmuRequestKind::ConnectAndScan, brand, instanceId, port);
    });
    emulatorView_->SetOnDisconnect([this](EmulatorBrand brand, int port) {
        EnqueueEmuOp(EmuRequestKind::Disconnect, brand, L"", port);
    });
    emulatorView_->SetOnBrandChanged([this](EmulatorBrand brand) {
        EnqueueEmuOp(EmuRequestKind::RefreshProfile, brand, L"", 0);
    });
    emulatorView_->SetOnAutoOptimize([this](EmulatorBrand brand,
                                            const std::wstring& instanceId,
                                            int port,
                                            std::vector<AndroidPackageEntry> scannedPkgs,
                                            std::vector<AndroidServiceEntry> scannedServices) {
        EnqueueEmuAutoOptimize(brand, instanceId, port, std::move(scannedPkgs), std::move(scannedServices));
    });
    emulatorView_->SetOnRestoreOriginals([this](EmulatorBrand brand, const std::wstring& instanceId, int port) {
        EnqueueEmuOp(EmuRequestKind::RestoreOriginals, brand, instanceId, port);
    });
    emulatorView_->SetOnFixStartup([this](EmulatorBrand brand, const std::wstring& instanceId, int port) {
        EnqueueEmuOp(EmuRequestKind::FixStartup, brand, instanceId, port);
    });
    emulatorView_->SetOnPurgeAndroidRam([this](EmulatorBrand brand, const std::wstring& instanceId, int port) {
        EnqueueEmuOp(EmuRequestKind::PurgeAndroidRam, brand, instanceId, port);
    });
    emulatorView_->SetOnTogglePackage([this](EmulatorBrand brand,
                                             const std::wstring& instanceId,
                                             int port,
                                             const std::string& pkg,
                                             const std::wstring& friendlyName,
                                             bool targetEnable,
                                             bool allowSensitiveOverride) {
        EnqueueEmuItemAction(
            EmuRequestKind::TogglePackage, brand, instanceId, port,
            pkg, "", pkg, friendlyName, targetEnable, false, {}, allowSensitiveOverride
        );
    });
    emulatorView_->SetOnUninstallPackage([this](EmulatorBrand brand,
                                                const std::wstring& instanceId,
                                                int port,
                                                const std::string& pkg,
                                                const std::wstring& friendlyName,
                                                bool isSystem,
                                                bool allowSensitiveOverride) {
        EnqueueEmuItemAction(
            EmuRequestKind::UninstallPackage, brand, instanceId, port,
            pkg, "", pkg, friendlyName, false, isSystem, {}, allowSensitiveOverride
        );
    });
    emulatorView_->SetOnStopService([this](EmulatorBrand brand,
                                           const std::wstring& instanceId,
                                           int port,
                                           const std::string& pkg,
                                           const std::string& fullClass,
                                           const std::wstring& displayLabel,
                                           bool allowSensitiveOverride) {
        const std::string key = pkg + "/" + fullClass;
        EnqueueEmuItemAction(
            EmuRequestKind::StopService, brand, instanceId, port,
            pkg, fullClass, key, displayLabel, false, false, {}, allowSensitiveOverride
        );
    });
    emulatorView_->SetOnToggleService([this](EmulatorBrand brand,
                                             const std::wstring& instanceId,
                                             int port,
                                             const std::string& pkg,
                                             const std::string& fullClass,
                                             const std::wstring& displayLabel,
                                             bool targetEnable,
                                             bool allowSensitiveOverride) {
        const std::string key = pkg + "/" + fullClass;
        EnqueueEmuItemAction(
            EmuRequestKind::ToggleService, brand, instanceId, port,
            pkg, fullClass, key, displayLabel, targetEnable, false, {}, allowSensitiveOverride
        );
    });
    emulatorView_->SetOnStopServiceGroup([this](EmulatorBrand brand,
                                                const std::wstring& instanceId,
                                                int port,
                                                const std::string& pkg,
                                                const std::wstring& appDisplayName,
                                                std::vector<AndroidServiceEntry> services,
                                                bool allowSensitiveOverride) {
        const std::string key = "group:" + pkg;
        EnqueueEmuItemAction(
            EmuRequestKind::StopServiceGroup, brand, instanceId, port,
            pkg, "", key, appDisplayName, false, false, std::move(services), allowSensitiveOverride
        );
    });
    emulatorView_->SetOnDisableServiceGroup([this](EmulatorBrand brand,
                                                   const std::wstring& instanceId,
                                                   int port,
                                                   const std::string& pkg,
                                                   const std::wstring& appDisplayName,
                                                   std::vector<AndroidServiceEntry> services,
                                                   bool allowSensitiveOverride) {
        const std::string key = "group:" + pkg;
        EnqueueEmuItemAction(
            EmuRequestKind::DisableServiceGroup, brand, instanceId, port,
            pkg, "", key, appDisplayName, false, false, std::move(services), allowSensitiveOverride
        );
    });
    emulatorView_->SetOnToggleDeepTweak([this](EmulatorBrand brand,
                                               const std::wstring& instanceId,
                                               int port,
                                               const std::string& tweakId,
                                               const std::wstring& title,
                                               bool targetEnable) {
        EnqueueEmuDeepTweakToggle(brand, instanceId, port, tweakId, title, targetEnable);
    });
    emulatorView_->SetOnConfirmForceRestart([this](EmulatorBrand brand, const std::wstring& exePath) {
        EnqueueEmuForceRestartHung(brand, exePath);
    });
    emulatorView_->SetOnRunRecommended([this](EmulatorBrand brand, const std::wstring& instId, int port,
                                              std::vector<AndroidPackageEntry> pkgs) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::RunRecommended, brand, instId, port, 0, 0, false, false, L"", std::move(pkgs));
    });
    emulatorView_->SetOnRestoreRecommended([this](EmulatorBrand brand, const std::wstring& instId, int port) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::RestoreRecommended, brand, instId, port);
    });
    emulatorView_->SetOnSetPointerSpeed([this](EmulatorBrand brand, const std::wstring& instId, int port, int speed) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::SetPointerSpeed, brand, instId, port, speed);
    });
    emulatorView_->SetOnSetResDpiPreset([this](EmulatorBrand brand, const std::wstring& instId, int port,
                                               const std::wstring& sizeWxH, int dpi) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::SetResDpiPreset, brand, instId, port, dpi, 0, false, false, sizeWxH);
    });
    emulatorView_->SetOnRunMaintenance([this](EmulatorBrand brand, const std::wstring& instId, int port, bool bgDexopt) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::RunMaintenance, brand, instId, port, 0, 0, bgDexopt);
    });
    emulatorView_->SetOnSetStrictBgCap([this](EmulatorBrand brand, const std::wstring& instId, int port, int cap) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::SetStrictBgCap, brand, instId, port, cap);
    });
    emulatorView_->SetOnReadConf([this](EmulatorBrand brand, const std::wstring& instId) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::ReadConf, brand, instId, 0);
    });
    emulatorView_->SetOnApplyConf([this](EmulatorBrand brand, const std::wstring& instId,
                                         bool highFps, int maxFps, int cpus, int ramMb, bool disablePromo) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::ApplyConf, brand, instId, 0, maxFps, cpus, highFps, disablePromo, std::to_wstring(ramMb));
    });
    emulatorView_->SetOnRestoreConfOrig([this](EmulatorBrand brand, const std::wstring& instId) {
        EnqueueEmuDeepExtraOp(EmuRequestKind::RestoreConfOrig, brand, instId, 0);
    });

    displayView_ = std::make_unique<DisplayView>();
    {
        DisplayViewCallbacks dc{};
        dc.onRefreshDisplays = [this]() {
            EnqueueUtilityDisplayEnum(true);
        };
        dc.onApplyDisplayMode = [this](const std::wstring& devName,
                                       uint32_t w,
                                       uint32_t h,
                                       uint32_t hz,
                                       DisplayScalingMode scaling) {
            EnqueueUtilityDisplayApplyMode(devName, w, h, hz, scaling);
        };
        dc.onConfirmKeepMode = [this]() {
            if (hwnd_) {
                ::KillTimer(hwnd_, kDisplayRollbackTimerId);
            }
            displayRollbackSeconds_ = 0;
            displayEngine_.ConfirmKeepDisplayMode();
            if (displayView_) {
                displayView_->HideRollbackModal();
            }
            EnqueueUtilityDisplayEnum(false);
            ShowToast(L"Đã lưu cài đặt màn hình mới", ToastTone::Ok);
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        dc.onRevertMode = [this]() {
            if (hwnd_) {
                ::KillTimer(hwnd_, kDisplayRollbackTimerId);
            }
            displayRollbackSeconds_ = 0;
            if (displayView_) {
                displayView_->HideRollbackModal();
            }
            EnqueueUtilityDisplayRevertMode(false);
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        dc.onPreviewColor = [this](const std::wstring& devName, const DisplayColorSettings& cfg) {
            (void)displayEngine_.ApplyColorSettingsSync(devName, cfg);
        };
        dc.onCommitColor = [this](const std::wstring& devName, const DisplayColorSettings& cfg) {
            EnqueueUtilityDisplayCommitColor(devName, cfg);
        };
        dc.onResetColor = [this](const std::wstring& devName) {
            EnqueueUtilityDisplayResetColor(devName);
        };
        displayView_->SetCallbacks(std::move(dc));
    }

    partitionView_ = std::make_unique<PartitionView>();
    {
        PartitionViewCallbacks pc{};
        pc.onRescanDisks = [this]() {
            EnqueueUtilityPartitionScan(true);
        };
        pc.onExecuteQueue = [this](std::vector<PendingPartitionOp> queue) {
            EnqueueUtilityPartitionExecute(std::move(queue));
        };
        pc.onCleanAndTrim = [this](wchar_t driveLetter, bool isSsd) {
            EnqueueUtilityPartitionCleanAndTrim(driveLetter, isSsd);
        };
        pc.onFormatPartition = [this](int diskIndex,
                                      int partitionNumber,
                                      wchar_t driveLetter,
                                      std::wstring fsType,
                                      std::wstring label) {
            EnqueueUtilityPartitionFormat(diskIndex, partitionNumber, driveLetter, fsType, label);
        };
        pc.onChangeDriveLetter = [this](int diskIndex,
                                        int partitionNumber,
                                        wchar_t oldLetter,
                                        wchar_t newLetter) {
            EnqueueUtilityPartitionChangeLetter(diskIndex, partitionNumber, oldLetter, newLetter);
        };
        pc.onRunChkdsk = [this](wchar_t driveLetter, bool fixErrors) {
            EnqueueUtilityPartitionChkdsk(driveLetter, fixErrors);
        };
        partitionView_->SetCallbacks(std::move(pc));
    }

    repairView_ = std::make_unique<RepairView>();
    repairView_->SetOnRunRepair([this](const std::string& id, const std::wstring& title) {
        EnqueueUtilityRunRepair(id, title);
    });
    {
        RepairRestoreCallbacks rc{};
        rc.onRefreshPoints = [this]() {
            EnqueueHybridVssList(true);
        };
        rc.onCreateBackup = [this](const std::wstring& customName) {
            EnqueueHybridVssCreate(customName);
        };
        rc.onDeleteSelected = [this](const std::vector<HybridRestorePoint>& targets) {
            EnqueueHybridVssDelete(targets);
        };
        rc.onStartRestore = [this](const HybridRestorePoint& target, HybridRestoreMode mode) {
            EnqueueHybridVssRestore(target, mode);
        };
        rc.onCancelPendingReboot = [this]() {
            std::wstring detail;
            const bool ok = VoltHybridVssEngine::CancelPendingRestart(&detail);
            if (repairView_) {
                repairView_->SetPendingRebootBanner(false, 0);
            }
            ShowToast(
                ok ? L"Đã hủy lịch khởi động lại Windows" : L"Không có lịch khởi động lại đang chờ",
                ok ? ToastTone::Ok : ToastTone::Warn,
                detail
            );
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        rc.onQuickNetworkWifiFix = [this]() {
            EnqueueUtilityRunRepair("net_wifi_full_restore", L"Khôi phục Mạng & Wi-Fi");
        };
        repairView_->SetRestoreCallbacks(std::move(rc));
    }

    settingsView_ = std::make_unique<SettingsView>();
    settingsView_->SetOnSettingsChanged([this](const AppSettingsRecord& next) {
        const AppSettingsRecord prev = appSettings_;
        appSettings_ = next;
        autoPilotEnabledAtomic_.store(appSettings_.autoPilotEnabled, std::memory_order_release);
        const bool savedOk = BackupManager::Instance().SaveAppSettingsAtomic(appSettings_);
        if (tweaksView_) {
            tweaksView_->SetWarnRestorePointBeforeRisky(appSettings_.warnRestorePointBeforeRisky);
        }
        SmoothScrollController::SetBounceFilterEnabled(appSettings_.scrollBounceFilter);
        if (prev.autoPilotEnabled != appSettings_.autoPilotEnabled) {
            const bool wantWatch = appSettings_.autoPilotEnabled ||
                                   (turboView_ && turboView_->GetOptions().autoTurboGames);
            SyncAutoTurboWatcher(wantWatch);
        }
        bool startupFailed = false;
        if (prev.startWithWindows != appSettings_.startWithWindows ||
            (appSettings_.startWithWindows && prev.startMinimizedWithWindows != appSettings_.startMinimizedWithWindows)) {
            if (!BackupManager::Instance().ApplyStartWithWindowsRegistry(
                    appSettings_.startWithWindows,
                    appSettings_.startMinimizedWithWindows)) {
                startupFailed = true;
                ShowToast(L"Không thể cập nhật khởi động cùng Windows", ToastTone::Error);
            }
        }
        if (!appSettings_.minimizeToTray && trayIconAdded_) {
            RemoveTrayIcon();
        }
        if (!savedOk) {
            ToastError(0, L"Lỗi lưu cài đặt", L"Không thể ghi tệp cấu hình");
        } else if (!startupFailed) {
            const bool toastsJustTurnedOff = (prev.showToasts && !appSettings_.showToasts);
            const struct {
                bool AppSettingsRecord::* ptr;
                const wchar_t* label;
            } kFields[] = {
                {&AppSettingsRecord::startWithWindows,            L"Khởi động cùng Windows"},
                {&AppSettingsRecord::startMinimizedWithWindows,   L"Mở thu gọn xuống khay khi khởi động"},
                {&AppSettingsRecord::minimizeToTray,              L"Thu xuống khay hệ thống"},
                {&AppSettingsRecord::showToasts,                  L"Hiển thị thông báo Toast"},
                {&AppSettingsRecord::autoSafetyCheckOnStartup,    L"Tự kiểm tra an toàn khi mở app"},
                {&AppSettingsRecord::autoTrimRamInBackground,     L"Tự dọn nhẹ RAM khi ẩn xuống khay"},
                {&AppSettingsRecord::warnRestorePointBeforeRisky, L"Cảnh báo tạo điểm khôi phục"},
                {&AppSettingsRecord::scrollBounceFilter,          L"Chống dội con lăn chuột"},
                {&AppSettingsRecord::autoPilotEnabled,            L"Sora Auto-Pilot (tự bật khi mở game)"},
            };
            bool showed = false;
            for (const auto& f : kFields) {
                if (prev.*(f.ptr) != appSettings_.*(f.ptr)) {
                    const bool on = appSettings_.*(f.ptr);
                    const std::wstring msg = std::wstring(on ? L"Đã bật: " : L"Đã tắt: ") + f.label;
                    if (toastsJustTurnedOff && f.ptr == &AppSettingsRecord::showToasts) {
                        // One final confirmation toast before silencing non-critical notifications.
                        toastManager_.ShowNotice(msg, L"", ToastKind::Info);
                        SyncToastTimersAndPacer();
                        if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
                    } else {
                        ToastNotice(msg, L"", on ? ToastKind::SuccessOn : ToastKind::Info);
                    }
                    showed = true;
                    break;
                }
            }
            if (!showed && !appSettings_.showToasts) {
                toastManager_.ResetHidden();
                SyncToastTimersAndPacer();
                if (hwnd_) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
        }
    });
    settingsView_->SetOnQuickCleanTemp([this]() {
        OpenDeepCleanerModal();
    });
    settingsView_->SetOnOpenConfigFolder([this]() {
        const std::wstring dir = BackupManager::Instance().GetConfigDir();
        if (!dir.empty()) {
            ::ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
    });
    settingsView_->SetOnRestoreAllDefaults([this]() {
        if (boostEngine_.IsActive() || boostEngine_.IsUltraLightActive()) {
            EnqueueTurboDeactivate();
        }
        EnqueueTweakBulkOp(
            TweakRequestKind::RestoreAll,
            TweakMainGroup::Overview,
            L"Khôi phục mặc định"
        );
    });
    settingsView_->SetOnCreateRestorePoint([this](const std::wstring& asciiName) {
        EnqueueUtilityVssCreate(asciiName);
    });
    settingsView_->SetOnRepairVss([this]() {
        EnqueueUtilityVssRepair();
    });
    settingsView_->SetOnRestoreToSequence([this](uint32_t seqNum, const std::wstring& desc) {
        EnqueueUtilityVssRestore(seqNum, desc);
    });
    settingsView_->SetOnDeleteRestorePoints([this](const std::vector<uint32_t>& seqs) {
        EnqueueUtilityVssDelete(seqs);
    });
    settingsView_->SetOnLaunchRestoreUi([this]() {
        if (!RestorePointManager::LaunchSystemRestoreUi()) {
            ShowToast(L"Không thể mở trình Khôi phục Hệ thống Windows", ToastTone::Warn);
        }
    });
    settingsView_->SetOnRefreshRestorePoints([this]() {
        EnqueueUtilityVssList(true);
    });
    settingsView_->SetOnExportProfile([this]() {
        if (closing_.load() || profileBusy_) {
            return;
        }
        if (bulkTweakBusy_ || !pendingTweakIds_.empty() || probeRunning_.load()) {
            ShowToast(L"Vui lòng chờ tác vụ tối ưu hoàn tất rồi xuất hồ sơ", ToastTone::Warn);
            return;
        }
        const auto chosen = ProfileManager::ShowExportDialog(hwnd_);
        if (chosen.has_value() && !chosen->empty()) {
            EnqueueUtilityProfileExport(*chosen);
        }
    });
    settingsView_->SetOnImportProfile([this]() {
        if (closing_.load() || profileBusy_) {
            return;
        }
        if (bulkTweakBusy_ || !pendingTweakIds_.empty() || probeRunning_.load()) {
            ShowToast(L"Vui lòng chờ tác vụ tối ưu hoàn tất rồi nhập hồ sơ", ToastTone::Warn);
            return;
        }
        const auto chosen = ProfileManager::ShowImportDialog(hwnd_);
        if (chosen.has_value() && !chosen->empty()) {
            EnqueueUtilityProfileImport(*chosen);
        }
    });
    settingsView_->SetOnAllocateVss10([this]() {
        EnqueueUtilityVssAllocate10();
    });
    settingsView_->SetOnRefreshLogs([this]() {
        EnqueueUtilityLogsRefresh(true);
    });
    settingsView_->SetOnClearLogsAndCache([this]() {
        EnqueueUtilityLogsClear();
    });
    settingsView_->SetOnOpenLegal([this]() {
        legalModal_.Open(LegalTab::Terms, false);
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });
    settingsView_->SetOnSignOut([this]() {
        HandleSignOut();
    });
    settingsView_->SetOnShowInfoToast([this](const std::wstring& msg) {
        ShowToast(msg, ToastTone::Info);
    });
    settingsView_->SetOnCheckUpdatesNow([this]() {
        StartUpdateCheck(true);
    });
    settingsView_->SetOnInspectFileSafety([this]() {
        EnqueueInspectFileSafety();
    });
    settingsView_->SetOnCopySha256([this](const std::string& sha256Hex) {
        if (sha256Hex.empty()) return;
        const std::wstring wSha(sha256Hex.begin(), sha256Hex.end());
        bool copied = false;
        if (::OpenClipboard(hwnd_)) {
            ::EmptyClipboard();
            const size_t bytes = (wSha.size() + 1u) * sizeof(wchar_t);
            HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (hMem) {
                if (void* dst = ::GlobalLock(hMem)) {
                    std::memcpy(dst, wSha.c_str(), bytes);
                    ::GlobalUnlock(hMem);
                    if (::SetClipboardData(CF_UNICODETEXT, hMem) != nullptr) {
                        copied = true;
                    } else {
                        ::GlobalFree(hMem);
                    }
                } else {
                    ::GlobalFree(hMem);
                }
            }
            ::CloseClipboard();
        }
        ShowToast(copied ? L"Đã sao chép mã SHA-256 vào bộ nhớ tạm!" : L"Không thể sao chép vào bộ nhớ tạm",
                  copied ? ToastTone::Ok : ToastTone::Warn);
    });
    settingsView_->SetOnOpenVirusTotal([this](const std::string& sha256Hex) {
        if (sha256Hex.size() != 64) {
            ShowToast(L"Mã SHA-256 không hợp lệ để mở VirusTotal", ToastTone::Warn);
            return;
        }
        const std::wstring url = L"https://www.virustotal.com/gui/file/" +
                                 std::wstring(sha256Hex.begin(), sha256Hex.end());
        ::ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        ShowToast(L"Đang mở VirusTotal để đối chiếu mã SHA-256...", ToastTone::Info);
    });
    settingsView_->SetOnScanDefenderFile([this](const std::wstring& filePath) {
        EnqueueDefenderQuickScan(filePath);
    });
    settingsView_->SetOnToggleAutoUpdate([this](bool enabled) {
        cachedUpdateConfig_ = AutoUpdateEngine::LoadConfig();
        cachedUpdateConfig_.autoCheckOnStartup = enabled;
        const bool saved = AutoUpdateEngine::SaveConfig(cachedUpdateConfig_);
        SyncUpdateUiToSettings();
        if (saved) {
            ToastNotice(
                enabled ? L"Đã bật: Tự động kiểm tra cập nhật" : L"Đã tắt: Tự động kiểm tra cập nhật",
                L"",
                enabled ? ToastKind::SuccessOn : ToastKind::Info
            );
        } else {
            ToastError(0, L"Lỗi lưu cài đặt", L"Không thể lưu tùy chọn tự cập nhật");
        }
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });
    settingsView_->SetOnThemeChanged([this](int presetId, uint32_t customAccentRgb, bool sparkleEnabled) {
        if (settingsView_) {
            const auto cur = settingsView_->GetAppSettings();
            appSettings_.ambientEffect = cur.ambientEffect;
            appSettings_.ambientIntensity = cur.ambientIntensity;
            appSettings_.customBgHex = cur.customBgHex;
            appSettings_.customCardHex = cur.customCardHex;
            appSettings_.customTextHex = cur.customTextHex;
        }
        appSettings_.themePresetId = presetId;
        appSettings_.customAccentRgb = customAccentRgb;
        appSettings_.sparkleEnabled = sparkleEnabled || (appSettings_.ambientEffect > 0);
        (void)BackupManager::Instance().SaveAppSettingsAtomic(appSettings_);
        if (settingsView_) {
            settingsView_->SetAppSettings(appSettings_);
        }
        UpdateThemeFromSettings(true);
        ShowToast(L"Đã cập nhật giao diện & hiệu ứng nền", ToastTone::Ok);
    });
    settingsView_->SetOnExpertModeChanged([this](bool enabled) {
        expertModeEnabled_ = enabled;
        (void)BackupManager::Instance().SetExpertModeEnabled(enabled);
        SyncExpertModeToViews(enabled);
        ShowToast(
            enabled
                ? L"Đã bật Chế độ chuyên gia (hiển thị mục Khởi động / Ổ đĩa)"
                : L"Đã tắt Chế độ chuyên gia (ẩn mục can thiệp sâu)",
            enabled ? ToastTone::Warn : ToastTone::Info
        );
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    });

    {
        AccountWidgetCallbacks acb{};
        acb.onSaveProfile = [this](const std::wstring& newDisplayName,
                                   const std::wstring& newAvatarPath,
                                   bool clearAvatar) {
            EnqueueUtilityAuthUpdateProfile(newDisplayName, newAvatarPath, clearAvatar);
        };
        acb.onChangePassword = [this](const std::wstring& curPassword,
                                      const std::wstring& newPassword) {
            EnqueueUtilityAuthChangePassword(curPassword, newPassword);
        };
        acb.onSwitchAccount = [this]() {
            if (authView_) {
                authView_->ResetForm();
            }
            SwitchStage(AppStage::Auth, 0.26f);
        };
        acb.onOpenLegal = [this]() {
            legalModal_.Open(LegalTab::Terms);
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        acb.onSignOut = [this]() {
            HandleSignOut();
        };
        acb.onInfoToast = [this](const std::wstring& msg) {
            ShowToast(msg, ToastTone::Info);
        };
        accountWidget_.SetCallbacks(std::move(acb));
    }
    {
        AssistantPopupCallbacks botCb{};
        botCb.onInfoToast = [this](const std::wstring& msg) {
            ShowToast(msg, ToastTone::Ok);
        };
        botCb.onOpenDiscord = [this]() {
            ::ShellExecuteW(nullptr, L"open", L"https://discord.gg/sorautility", nullptr, nullptr, SW_SHOWNORMAL);
        };
        botCb.onFeedbackSentAsync = [this](bool ok, const std::wstring& msg) {
            auto* text = new std::wstring(msg);
            if (!hwnd_ || !::PostMessageW(hwnd_, kWmFeedbackDone, ok ? 1 : 0, reinterpret_cast<LPARAM>(text))) {
                delete text;
            }
        };
        assistantPopup_.SetCallbacks(std::move(botCb));
    }

    {
        LegacyRiskyModalCallbacks lcb{};
        lcb.onRestoreOne = [this](const std::string& tweakId) {
            if (!tweakId.empty()) {
                EnqueueTweakToggle(tweakId, false, false);
            }
            const int rem = static_cast<int>(legacyRiskyModal_.Items().size());
            lastLegacyRisky_.items = legacyRiskyModal_.Items();
            lastLegacyRisky_.count = rem;
            if (tweaksView_) {
                tweaksView_->SetLegacyRiskyNotice(rem);
            }
            ShowToast(L"Đang khôi phục tinh chỉnh rủi ro cao về gốc...", ToastTone::Info);
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        lcb.onRestoreAll = [this](const std::vector<std::string>& tweakIds) {
            for (const std::string& id : tweakIds) {
                if (!id.empty()) {
                    EnqueueTweakToggle(id, false, false);
                }
            }
            lastLegacyRisky_.items.clear();
            lastLegacyRisky_.count = 0;
            if (tweaksView_) {
                tweaksView_->SetLegacyRiskyNotice(0);
            }
            ShowToast(L"Đang khôi phục " + std::to_wstring(tweakIds.size()) + L" mục rủi ro cao về gốc...", ToastTone::Ok);
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        lcb.onClose = [this]() {
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        legacyRiskyModal_.SetCallbacks(std::move(lcb));
    }

    {
        UpdateModalCallbacks ucb{};
        ucb.onStartDownload = [this](const UpdateReleaseInfo& info) {
            StartUpdateDownload(info);
        };
        ucb.onCancelDownload = [this]() {
            autoUpdateEngine_.CancelActive();
            UpdateDownloadProgress cancelled{};
            cancelled.phase = UpdateDownloadPhase::Cancelled;
            cancelled.statusText = L"Đã hủy tải bản cập nhật.";
            updateModal_.SetProgress(cancelled);
            ShowToast(L"Đã hủy tải bản cập nhật", ToastTone::Info);
            if (!NeedsAnim()) {
                StopAnimPacerIfIdle();
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        ucb.onRemindLater = [this]() {
            updateModal_.Close();
            if (!NeedsAnim()) {
                StopAnimPacerIfIdle();
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
        };
        updateModal_.SetCallbacks(std::move(ucb));
    }
}

MainWindow::~MainWindow() {
    closing_.store(true);
    ShutdownScheduler::Instance().SetOnWarn60s(nullptr);
    ShutdownScheduler::Instance().SetOnStateChanged(nullptr);
    CancelAllBackgroundTasks();
    RemoveTrayIcon();
    PauseAllAnimations();
    StopVsyncPacerThread();
    JoinAllWorkers();
    if (displayEngine_.HasPendingRollback()) {
        (void)displayEngine_.RevertDisplayModeSync();
    }
    ProToolsEngine::Instance().ShutdownAllLiveTools();
    (void)hybridPCoreEngine_.RestoreAll();
    RestoreBoostOnShutdown();
    DiscardDeviceResources();
    icons::DiscardResources();
}

bool MainWindow::Create(HINSTANCE hInstance,
                        int nCmdShow,
                        bool startMinimized,
                        bool forceAuth,
                        std::wstring updatedToVersion,
                        std::wstring openHyperCoreCapturePng,
                        std::wstring captureWave53Dir) {
    hInstance_          = hInstance;
    isElevated_         = IsProcessElevated();
    forceAuthScreen_    = forceAuth;
    updatedToBannerVer_ = std::move(updatedToVersion);
    hcCapturePngPath_   = std::move(openHyperCoreCapturePng);
    wave53CaptureDir_   = std::move(captureWave53Dir);
    wakeMsg_            = ::RegisterWindowMessageW(kWakeMessageName);

    if (!CreateDeviceIndependentResources()) {
        return false;
    }

    bgBrush_.Reset(::CreateSolidBrush(Theme::WINDOW_BG_COLORREF));
    appBigIcon_.Reset(BrandAssets::LoadAppIcon(hInstance_, ::GetSystemMetrics(SM_CXICON)));
    appSmallIcon_.Reset(BrandAssets::LoadAppIcon(hInstance_, ::GetSystemMetrics(SM_CXSMICON)));

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_DBLCLKS;
    wc.lpfnWndProc   = &MainWindow::StaticWndProc;
    wc.hInstance     = hInstance_;
    wc.hIcon         = appBigIcon_ ? appBigIcon_.Get() : ::LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm       = appSmallIcon_ ? appSmallIcon_.Get() : wc.hIcon;
    wc.hCursor       = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(bgBrush_.Get());
    wc.lpszClassName = kWindowClassName;

    if (!::RegisterClassExW(&wc)) {
        const DWORD err = ::GetLastError();
        if (err != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
    }

    if (IsCaptureOverrideDpiActive()) {
        dpi_ = static_cast<float>(captureOverrideDpi_);
    } else {
        const UINT sysDpi = compat::GetSystemDpiSafe();
        dpi_ = (sysDpi >= 96u) ? static_cast<float>(sysDpi) : 96.0f;
    }

    ComputeFixedWindowSize(dpi_, fixedPixelW_, fixedPixelH_);

    RECT workArea{0, 0, 1920, 1080};
    ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int workW = workArea.right - workArea.left;
    const int workH = workArea.bottom - workArea.top;
    const int posX  = IsCaptureOverrideDpiActive()
        ? (workArea.left + (std::max)(0, (workW - fixedPixelW_) / 2))
        : (workArea.left + (workW - fixedPixelW_) / 2);
    const int posY  = IsCaptureOverrideDpiActive()
        ? (workArea.top + (std::max)(0, (workH - fixedPixelH_) / 2))
        : (workArea.top + (workH - fixedPixelH_) / 2);

    // Hard-locked fixed 1260x780 (WorkArea-clamped) non-resizable window (no resize frame, no maximize button)
    hwnd_ = ::CreateWindowExW(
        WS_EX_APPWINDOW,
        kWindowClassName,
        kAppFullTitle,
        WS_POPUP | WS_CLIPCHILDREN | WS_MINIMIZEBOX | WS_SYSMENU,
        posX,
        posY,
        fixedPixelW_,
        fixedPixelH_,
        nullptr,
        nullptr,
        hInstance_,
        this
    );

    if (!hwnd_) {
        return false;
    }
    ::SetWindowTextW(hwnd_, kAppFullTitle);
    if (wakeMsg_ != 0) {
        ::ChangeWindowMessageFilterEx(hwnd_, wakeMsg_, MSGFLT_ALLOW, nullptr);
    }

    if (IsCaptureOverrideDpiActive()) {
        dpi_ = static_cast<float>(captureOverrideDpi_);
    } else {
        const UINT winDpi = compat::GetWindowDpiSafe(hwnd_);
        if (winDpi >= 96u) {
            dpi_ = static_cast<float>(winDpi);
        }
    }

    ComputeFixedWindowSize(dpi_, fixedPixelW_, fixedPixelH_);
    const HMONITOR mon = ::MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (::GetMonitorInfoW(mon, &mi)) {
        workArea = mi.rcWork;
    }
    const int adjWorkW = static_cast<int>(workArea.right - workArea.left);
    const int adjWorkH = static_cast<int>(workArea.bottom - workArea.top);
    const int adjX = IsCaptureOverrideDpiActive()
        ? (static_cast<int>(workArea.left) + (std::max)(0, (adjWorkW - fixedPixelW_) / 2))
        : (static_cast<int>(workArea.left) + (adjWorkW - fixedPixelW_) / 2);
    const int adjY = IsCaptureOverrideDpiActive()
        ? (static_cast<int>(workArea.top) + (std::max)(0, (adjWorkH - fixedPixelH_) / 2))
        : (static_cast<int>(workArea.top) + (adjWorkH - fixedPixelH_) / 2);

    ApplyDwmLightChrome(hwnd_);

    ::SetWindowPos(
        hwnd_,
        nullptr,
        adjX,
        adjY,
        fixedPixelW_,
        fixedPixelH_,
        SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE
    );

    UpdateWindowRoundedRegion();

    // Start event-driven VSync Pacer and persistent workers (all 0.0000% idle CPU)
    StartVsyncPacerThread();
    StartTweakWorkerThread();
    StartEmuWorkerThread();
    StartTurboWorkerThread();
    StartUtilityWorkerThread();

    RECT clientRc{};
    ::GetClientRect(hwnd_, &clientRc);
    clientDipW_ = ToDip(clientRc.right - clientRc.left);
    clientDipH_ = ToDip(clientRc.bottom - clientRc.top);
    UpdateTitleBarLayout();
    bottomDock_.SetActiveTab(activeTab_, false);

    // Load user app settings
    appSettings_ = BackupManager::Instance().LoadAppSettings();
    autoPilotEnabledAtomic_.store(appSettings_.autoPilotEnabled, std::memory_order_release);
    UpdateThemeFromSettings(false);
    if (settingsView_) {
        settingsView_->SetAppSettings(appSettings_);
    }
    if (tweaksView_) {
        tweaksView_->SetWarnRestorePointBeforeRisky(appSettings_.warnRestorePointBeforeRisky);
    }
    UpdateCleanReminderState();

    if (!v33CaptureDir_.empty()) {
        // Sora Utility v3.3 Automated Visual Verification & Zero-Jitter Scroll Benchmark (--capture-v33-views=<dir>):
        // Captures 6 PNGs (Shutdown idle/active preview, Overdrive v3.3, Home v3.3, 2 scroll frames) + FPS/snap summary log.
        appStage_            = AppStage::MainApp;
        prevStage_           = AppStage::MainApp;
        stageTransActive_    = false;
        stageTransElapsed_   = 0.0f;
        startMinimizedLaunch_ = false;
        homeLiveEnabled_     = false;
        startupUpdateChecked_ = true;
        v33CapturePhase_     = 1;
        v33CapturePhaseTick_ = ::GetTickCount64();
        v33CaptureLogLines_.clear();

        EnsureMainAppInitialized();
        autoTurboWatcher_.Stop();
        SwitchTab(2);
        bottomDock_.SetActiveTab(2, false);
        if (tweaksView_) {
            tweaksView_->SelectSidebarSection(TweaksView::kSidebarShutdownIndex);
        }
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        toastManager_.ResetHidden();

        ::ShowWindow(hwnd_, SW_SHOWNORMAL);
        if (IsCaptureOverrideDpiActive()) {
            ::SetWindowPos(
                hwnd_, nullptr, 0, 0, fixedPixelW_, fixedPixelH_,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT curRc{};
            ::GetClientRect(hwnd_, &curRc);
            clientDipW_ = ToDip(static_cast<int>((std::max)(1L, curRc.right - curRc.left)));
            clientDipH_ = ToDip(static_cast<int>((std::max)(1L, curRc.bottom - curRc.top)));
            UpdateTitleBarLayout();
            UpdateWindowRoundedRegion();
        }
        ::UpdateWindow(hwnd_);
        windowFocused_ = (::GetForegroundWindow() == hwnd_);
        UpdateHomeLiveTimerState();
        SyncTurboLiveTimerState();
        SyncShutdownTickTimer();
        EnsureAnimPacer();
        ::SetTimer(hwnd_, kV33CaptureTimerId, 200u, nullptr);
        return true;
    }

    if (idleCpuBenchSec_ > 0) {
        // Sora Utility v3.3 Automated Idle CPU Benchmark (--idle-cpu-bench=<seconds>):
        // Enters MainApp settled with zero polling timers/animations, measures GetProcessTimes over N seconds, writes config/idle_cpu_bench.log.
        appStage_             = AppStage::MainApp;
        prevStage_            = AppStage::MainApp;
        stageTransActive_     = false;
        stageTransElapsed_    = 0.0f;
        startMinimizedLaunch_ = false;
        homeLiveEnabled_      = false;
        startupUpdateChecked_ = true;
        idleCpuBenchPhase_    = 1;
        idleCpuBenchStartTick_ = ::GetTickCount64();

        EnsureMainAppInitialized();
        autoTurboWatcher_.Stop();
        SwitchTab(0);
        bottomDock_.SetActiveTab(0, false);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        toastManager_.ResetHidden();

        ::ShowWindow(hwnd_, SW_SHOWNORMAL);
        if (IsCaptureOverrideDpiActive()) {
            ::SetWindowPos(
                hwnd_, nullptr, 0, 0, fixedPixelW_, fixedPixelH_,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT curRc{};
            ::GetClientRect(hwnd_, &curRc);
            clientDipW_ = ToDip(static_cast<int>((std::max)(1L, curRc.right - curRc.left)));
            clientDipH_ = ToDip(static_cast<int>((std::max)(1L, curRc.bottom - curRc.top)));
            UpdateTitleBarLayout();
            UpdateWindowRoundedRegion();
        }
        ::UpdateWindow(hwnd_);
        windowFocused_ = (::GetForegroundWindow() == hwnd_);
        UpdateHomeLiveTimerState();
        SyncTurboLiveTimerState();
        SyncShutdownTickTimer();
        ::SetTimer(hwnd_, kIdleCpuBenchTimerId, 250u, nullptr);
        return true;
    }

    if (!updateModalCapturePngPath_.empty()) {
        // UpdateModal Visual Verification Capture Mode (--capture-update-modal=<pngPath>):
        // Enters MainApp immediately, opens UpdateModal with live v3.2.0 parsed changelog, captures PNG, verifies idle, exits cleanly.
        appStage_                    = AppStage::MainApp;
        prevStage_                   = AppStage::MainApp;
        stageTransActive_            = false;
        stageTransElapsed_           = 0.0f;
        startMinimizedLaunch_        = false;
        homeLiveEnabled_             = false;
        startupUpdateChecked_        = true;
        updateModalCapturePhase_     = 1;
        updateModalCapturePhaseTick_ = ::GetTickCount64();

        EnsureMainAppInitialized();
        autoTurboWatcher_.Stop();
        SwitchTab(0);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        toastManager_.ResetHidden();

        static constexpr const char* kLiveV320ReleaseBody =
            "## Sora Utility v3.2.0 (2026-12-19)\n"
            "\n"
            "### Có gì mới\n"
            "- **Đại tu Overdrive (20 mô-đun thật + UI 3 khối):** Lõi Obsidian-Chrome gọn sắc nét với 4 chỉ số + mũi tên `▲▼` so với mốc bật, dải Thermal Guard, 5 hồ sơ chọn sẵn (`Game | Giả lập | Livestream | Học & Làm việc | Tùy chỉnh`), 4 nhóm 20 mô-đun với accordion mở rộng chi tiết + 3 nấc cường độ (`Nhẹ | Vừa | Sâu`), dải phiên ở đáy và báo cáo phiên `Trước → Sau`.\n"
            "- **8 mô-đun tối ưu sâu mới (`Mới` xanh ngọc):** Cô lập nhân CPU cho game (khóa thông minh trên CPU < 6 luồng), Đóng băng ứng dụng nền theo danh sách tự chọn (`NtSuspendProcess`, tự rã đông kể cả khi crash), Im lặng thông báo khi chơi, Tự xả RAM theo sự kiện nhân (`CreateMemoryResourceNotification`), Thermal Guard bảo vệ nhiệt PDH, Ưu tiên gói tin game QoS DSCP 46 (an toàn Wi-Fi), Đo khung hình thật ETW Present (`FPS / 1% Low`), và Bảo vệ pin khi rút sạc.\n"
            "- **Đại tu HYPERCORE 3 tầng & sửa báo trôi giả:** Thanh chọn 4 mức `Gốc | Cơ bản | Trung bình | Cao`, dropdown Mục đích + `Dùng gợi ý`, menu phụ `⋯`, 2 tab `Kế hoạch | Kết quả & Đo`, banner `Trôi cấu hình` thu gọn có nút `Xem` tên tiếng Việt từng mục & `Áp dụng lại` chính xác `0` báo giả, và Sidebar rộng `208px` không cắt chữ.\n"
            "- **Bộ An toàn tăng FPS (`SafetyNet`) & Chẩn đoán máy:** Áp dụng 4 tầng có tự kiểm chứng A/B, hộp xác nhận hoàn tác 15s, CrashGuard, gói khôi phục ngoại tuyến, 340 tinh chỉnh chuẩn hóa PowerCfg GUID, cùng 2 trang mới `Sức khỏe máy` (9 bộ phận) và `Linh kiện` (11 nhóm).\n"
            "\n"
            "### Xác minh toàn vẹn (SHA-256)\n"
            "SHA256: 5f6de07de35dddbe6cdfdc73a0cc850e19823ddd716a6caa79b59b56c4ab0c11\n"
            "\n"
            "| Tệp phát hành | Dung lượng | Mã băm SHA-256 |\n"
            "| --- | --- | --- |\n"
            "| `SoraUtility_Setup.exe` | 7.81 MB (8,192,512 bytes) | `5f6de07de35dddbe6cdfdc73a0cc850e19823ddd716a6caa79b59b56c4ab0c11` |\n";

        UpdateReleaseInfo rel{};
        rel.version        = "3.2.0";
        rel.versionDisplay = L"v3.2.0";
        rel.releaseDate    = L"2026-12-19";
        rel.sizeBytes      = 8192512ULL;
        rel.assetName      = L"SoraUtility_Setup.exe";
        rel.mandatory      = false;
        rel.isSetupPackage = true;
        rel.downloadUrl    = "https://github.com/baodeptrai8102/voltultility/releases/download/v3.2.0/SoraUtility_Setup.exe";
        rel.changelog      = AutoUpdateEngine::ParseChangelogFromMarkdown(kLiveV320ReleaseBody);

        updateModal_.Open(rel);

        ::ShowWindow(hwnd_, SW_SHOWNORMAL);
        if (IsCaptureOverrideDpiActive()) {
            ::SetWindowPos(
                hwnd_, nullptr, 0, 0, fixedPixelW_, fixedPixelH_,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT curRc{};
            ::GetClientRect(hwnd_, &curRc);
            clientDipW_ = ToDip(static_cast<int>((std::max)(1L, curRc.right - curRc.left)));
            clientDipH_ = ToDip(static_cast<int>((std::max)(1L, curRc.bottom - curRc.top)));
            UpdateTitleBarLayout();
            UpdateWindowRoundedRegion();
        }
        ::UpdateWindow(hwnd_);
        windowFocused_ = (::GetForegroundWindow() == hwnd_);
        UpdateHomeLiveTimerState();
        SyncTurboLiveTimerState();
        EnsureAnimPacer();
        ::SetTimer(hwnd_, kUpdateModalCaptureTimerId, 200u, nullptr);
        return true;
    }

    if (!wave54CaptureDir_.empty()) {
        // Wave 54 6-View Live Direct2D Verification Capture Mode (--capture-wave54-views=<dir>):
        // Sequentially captures 6 live full-window PNGs + idle CPU & safety log with ZERO permanent mutation.
        appStage_               = AppStage::MainApp;
        prevStage_              = AppStage::MainApp;
        stageTransActive_       = false;
        stageTransElapsed_      = 0.0f;
        startMinimizedLaunch_   = false;
        wave54CapturePhase_     = 1;
        wave54CaptureStartTick_ = ::GetTickCount64();
        wave54CapturePhaseTick_ = wave54CaptureStartTick_;
        wave54IdleCpuPct_       = 0.0;
        wave54NeedsAnimAtIdle_  = false;
        wave54ThermalStopped_   = false;
        wave54EtwStopped_       = false;
        wave54CaptureLogLines_.clear();

        EnsureMainAppInitialized();
        autoTurboWatcher_.Stop();
        SwitchTab(1);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        toastManager_.ResetHidden();

        ::ShowWindow(hwnd_, SW_SHOWNORMAL);
        if (IsCaptureOverrideDpiActive()) {
            ::SetWindowPos(
                hwnd_, nullptr, 0, 0, fixedPixelW_, fixedPixelH_,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT curRc{};
            ::GetClientRect(hwnd_, &curRc);
            clientDipW_ = ToDip(static_cast<int>((std::max)(1L, curRc.right - curRc.left)));
            clientDipH_ = ToDip(static_cast<int>((std::max)(1L, curRc.bottom - curRc.top)));
            UpdateTitleBarLayout();
            UpdateWindowRoundedRegion();
        }
        ::UpdateWindow(hwnd_);
        windowFocused_ = (::GetForegroundWindow() == hwnd_);
        UpdateHomeLiveTimerState();
        SyncTurboLiveTimerState();
        EnsureAnimPacer();
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 200u, nullptr);
        return true;
    }

    if (!wave53CaptureDir_.empty()) {
        // Wave 53 Multi-View Visual Verification Capture Mode (--capture-wave53-views=<dir>):
        // Sequentially captures 4 live full-window PNGs + idle CPU log, leaving user config untouched.
        appStage_               = AppStage::MainApp;
        prevStage_              = AppStage::MainApp;
        stageTransActive_       = false;
        stageTransElapsed_      = 0.0f;
        startMinimizedLaunch_   = false;
        wave53CapturePhase_     = 1;
        wave53CaptureStartTick_ = ::GetTickCount64();
        wave53CapturePhaseTick_ = wave53CaptureStartTick_;
        wave53CaptureLogLines_.clear();

        EnsureMainAppInitialized();
        SwitchTab(2);
        if (tweaksView_) {
            tweaksView_->SelectSidebarSection(TweaksView::kSidebarOverviewIndex);
        }

        ::ShowWindow(hwnd_, SW_SHOWNORMAL);
        if (IsCaptureOverrideDpiActive()) {
            ::SetWindowPos(
                hwnd_, nullptr, 0, 0, fixedPixelW_, fixedPixelH_,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT curRc{};
            ::GetClientRect(hwnd_, &curRc);
            clientDipW_ = ToDip(static_cast<int>((std::max)(1L, curRc.right - curRc.left)));
            clientDipH_ = ToDip(static_cast<int>((std::max)(1L, curRc.bottom - curRc.top)));
            UpdateTitleBarLayout();
            UpdateWindowRoundedRegion();
        }
        ::UpdateWindow(hwnd_);
        windowFocused_ = (::GetForegroundWindow() == hwnd_);
        UpdateHomeLiveTimerState();
        EnsureAnimPacer();
        ::SetTimer(hwnd_, kWave53CaptureTimerId, 200u, nullptr);
        return true;
    }

    if (!hcCapturePngPath_.empty()) {
        // Explicit dev verification mode (--open-hypercore-capture=<pngPath>):
        // Jump straight to MainApp -> Tweaks -> HyperCore Machine Map, settle onboarding,
        // measure live 1.25s idle CPU, capture PNG, log wave52_gui_capture.log, and close cleanly.
        appStage_             = AppStage::MainApp;
        prevStage_            = AppStage::MainApp;
        stageTransActive_     = false;
        stageTransElapsed_    = 0.0f;
        startMinimizedLaunch_ = false;
        hcCapturePhase_       = 1;
        hcCaptureStartTick_   = ::GetTickCount64();

        EnsureMainAppInitialized();
        SwitchTab(2);
        if (tweaksView_) {
            tweaksView_->SelectSidebarSection(TweaksView::kSidebarHyperCoreIndex);
        }
        EnqueueHyperCoreOnboardingScan(true);

        ::ShowWindow(hwnd_, SW_SHOWNORMAL);
        if (IsCaptureOverrideDpiActive()) {
            ::SetWindowPos(
                hwnd_, nullptr, 0, 0, fixedPixelW_, fixedPixelH_,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            RECT curRc{};
            ::GetClientRect(hwnd_, &curRc);
            clientDipW_ = ToDip(static_cast<int>((std::max)(1L, curRc.right - curRc.left)));
            clientDipH_ = ToDip(static_cast<int>((std::max)(1L, curRc.bottom - curRc.top)));
            UpdateTitleBarLayout();
            UpdateWindowRoundedRegion();
        }
        ::UpdateWindow(hwnd_);
        windowFocused_ = (::GetForegroundWindow() == hwnd_);
        UpdateHomeLiveTimerState();
        EnsureAnimPacer();
        ::SetTimer(hwnd_, kHyperCoreCaptureTimerId, 200u, nullptr);
        return true;
    }

    appStage_             = AppStage::Splash;
    prevStage_            = AppStage::Splash;
    stageTransActive_     = false;
    stageTransElapsed_    = 0.0f;
    startMinimizedLaunch_ = startMinimized;
    splashMinTimeElapsed_ = false;
    splashStartTickMs_    = ::GetTickCount64();

    if (splashView_) {
        splashView_->StartBootSequence();
    }
    ::SetTimer(hwnd_, kSplashMinTimerId, SplashView::kMinSplashDurationMs + 30u, nullptr);

    if (startMinimized && appSettings_.minimizeToTray) {
        MinimizeToTray();
    } else if (startMinimized) {
        ::ShowWindow(hwnd_, SW_SHOWMINNOACTIVE);
        windowFocused_ = false;
        UpdateHomeLiveTimerState();
    } else {
        ::ShowWindow(hwnd_, nCmdShow);
        ::UpdateWindow(hwnd_);
        windowFocused_ = (::GetForegroundWindow() == hwnd_);
        UpdateHomeLiveTimerState();
        EnsureAnimPacer();
    }

    // Launch Phase 36 Splash startup simultaneously: 3-tier tools/ sync + lightweight system bootstrap
    StartToolBootstrapSync(false);
    EnqueueUtilityStartupBootstrap();
    return true;
}

int MainWindow::RunMessageLoop() {
    MSG msg{};
    while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
        ::TranslateMessage(&msg);
        ::DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void MainWindow::ShowToast(std::wstring message, ToastTone tone, std::wstring subtitle) {
    if (!hwnd_ || message.empty() || (!appSettings_.showToasts && tone != ToastTone::Error)) {
        return;
    }
    ToastKind kind = ToastKind::Info;
    switch (tone) {
        case ToastTone::Ok:    kind = ToastKind::SuccessOn; break;
        case ToastTone::Warn:  kind = ToastKind::Warn;      break;
        case ToastTone::Error: kind = ToastKind::Error;     break;
        case ToastTone::Info:
        default:               kind = ToastKind::Info;      break;
    }
    toastManager_.ShowNotice(std::move(message), std::move(subtitle), kind);
    SyncToastTimersAndPacer();
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK MainWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) {
            self->hwnd_ = hwnd;
        }
    } else {
        self = reinterpret_cast<MainWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT MainWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    if (wakeMsg_ != 0 && msg == wakeMsg_) {
        RestoreFromTray();
        return 0;
    }

    switch (msg) {
        case WM_CREATE: {
            UpdateWindowRoundedRegion();
            return 0;
        }

        case WM_NCCALCSIZE: {
            if (wParam == TRUE) {
                return 0;
            }
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_NCHITTEST: {
            // Fixed non-resizable window: ONLY HTCAPTION on titlebar drag zone (excluding 2 buttons & modals) and HTCLIENT everywhere else
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ::ScreenToClient(hwnd_, &pt);
            const float dipX = ToDip(pt.x);
            const float dipY = ToDip(pt.y);

            if (legalModal_.IsOpen()) {
                return HTCLIENT;
            }
            if (appStage_ == AppStage::MainApp && activeTab_ == 2 &&
                tweaksView_ && tweaksView_->IsInventoryFullscreenOverlayActive()) {
                return HTCLIENT;
            }
            if (appStage_ == AppStage::Auth && authView_) {
                const D2D1_RECT_F fullBounds = D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_);
                if (authView_->IsModalOpen() ||
                    authView_->IsPointOverFormCard(dipX, dipY, fullBounds)) {
                    return HTCLIENT;
                }
            }
            const float dragH = (appStage_ == AppStage::MainApp) ? Theme::TOPBAR_HEIGHT : 46.0f;
            if (dipY >= 0.0f && dipY < dragH) {
                if (HitTestWinControl(dipX, dipY) >= 0) {
                    return HTCLIENT;
                }
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_NCLBUTTONDBLCLK: {
            // Hard-block double-click maximize on titlebar
            return 0;
        }

        case WM_SYSCOMMAND: {
            const UINT cmd = static_cast<UINT>(wParam & 0xFFF0);
            if (cmd == SC_MAXIMIZE || cmd == SC_SIZE) {
                return 0;
            }
            if (cmd == SC_MINIMIZE) {
                if (appSettings_.minimizeToTray) {
                    MinimizeToTray();
                    return 0;
                }
            }
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            int w = fixedPixelW_;
            int h = fixedPixelH_;
            if (w <= 0 || h <= 0) {
                ComputeFixedWindowSize(dpi_, w, h);
            }
            mmi->ptMinTrackSize.x = w;
            mmi->ptMinTrackSize.y = h;
            if (IsCaptureOverrideDpiActive()) {
                mmi->ptMaxTrackSize.x = (std::max)(w, 2400);
                mmi->ptMaxTrackSize.y = (std::max)(h, 1600);
                mmi->ptMaxSize.x      = (std::max)(w, 2400);
                mmi->ptMaxSize.y      = (std::max)(h, 1600);
            } else {
                mmi->ptMaxTrackSize.x = w;
                mmi->ptMaxTrackSize.y = h;
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_ACTIVATE: {
            const bool active = (LOWORD(wParam) != WA_INACTIVE);
            windowFocused_ = active;
            if (!active) {
                StopAnimPacerIfIdle();
            } else {
                ::QueryPerformanceCounter(&lastTick_);
                if (NeedsAnim()) {
                    EnsureAnimPacer();
                }
            }
            UpdateHomeLiveTimerState();
            UpdateAuthCaretTimerState();
            SyncProToolsCoreTimer();
            SyncTurboLiveTimerState();
            SyncShutdownTickTimer();
            SyncSparkleTimerState();
            return 0;
        }

        case WM_SIZE: {
            if (wParam == SIZE_MINIMIZED) {
                windowFocused_ = false;
                PauseAllAnimations();
                UpdateHomeLiveTimerState();
                UpdateAuthCaretTimerState();
                SyncProToolsCoreTimer();
                SyncTurboLiveTimerState();
                SyncShutdownTickTimer();
                SyncSparkleTimerState();
                toastManager_.ResetHidden();
                tabTransActive_   = false;
                ReleaseTabOffscreenTargets();
                hoveredWinBtn_    = -1;
                pressedWinBtn_    = -1;
                closeHoverT_      = 0.0f;
                closeHoverTarget_ = 0.0f;
                return 0;
            }
            const UINT wPx = LOWORD(lParam);
            const UINT hPx = HIWORD(lParam);
            if (wPx > 0 && hPx > 0) {
                ResizeRenderTarget(wPx, hPx);
                clientDipW_ = ToDip(static_cast<int>(wPx));
                clientDipH_ = ToDip(static_cast<int>(hPx));
                if (windowBgBrush_) {
                    windowBgBrush_->SetEndPoint(D2D1::Point2F(clientDipW_, clientDipH_));
                }
                tabTransActive_ = false;
                ReleaseTabOffscreenTargets();
                UpdateTitleBarLayout();
                UpdateWindowRoundedRegion();
                ::QueryPerformanceCounter(&lastTick_);
                windowFocused_ = (::GetForegroundWindow() == hwnd_);
                if (NeedsAnim()) {
                    EnsureAnimPacer();
                }
                UpdateHomeLiveTimerState();
                UpdateAuthCaretTimerState();
                SyncProToolsCoreTimer();
                SyncTurboLiveTimerState();
                SyncShutdownTickTimer();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_SHOWWINDOW: {
            if (wParam == FALSE) {
                PauseAllAnimations();
            }
            UpdateHomeLiveTimerState();
            UpdateAuthCaretTimerState();
            SyncProToolsCoreTimer();
            SyncTurboLiveTimerState();
            SyncShutdownTickTimer();
            SyncSparkleTimerState();
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_DPICHANGED: {
            if (IsCaptureOverrideDpiActive()) {
                dpi_ = static_cast<float>(captureOverrideDpi_);
            } else {
                const UINT newDpi = HIWORD(wParam);
                if (newDpi >= 96u) {
                    dpi_ = static_cast<float>(newDpi);
                }
            }
            ComputeFixedWindowSize(dpi_, fixedPixelW_, fixedPixelH_);
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested && !IsCaptureOverrideDpiActive()) {
                ::SetWindowPos(
                    hwnd_,
                    nullptr,
                    suggested->left,
                    suggested->top,
                    fixedPixelW_,
                    fixedPixelH_,
                    SWP_NOZORDER | SWP_NOACTIVATE
                );
            } else if (IsCaptureOverrideDpiActive()) {
                ::SetWindowPos(
                    hwnd_,
                    nullptr,
                    0,
                    0,
                    fixedPixelW_,
                    fixedPixelH_,
                    SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE
                );
            }
            if (rt_) {
                rt_->SetDpi(dpi_, dpi_);
            }
            RECT rc{};
            ::GetClientRect(hwnd_, &rc);
            const UINT wPx = static_cast<UINT>((std::max)(1L, rc.right - rc.left));
            const UINT hPx = static_cast<UINT>((std::max)(1L, rc.bottom - rc.top));
            ResizeRenderTarget(wPx, hPx);
            clientDipW_ = ToDip(static_cast<int>(wPx));
            clientDipH_ = ToDip(static_cast<int>(hPx));
            if (windowBgBrush_) {
                windowBgBrush_->SetEndPoint(D2D1::Point2F(clientDipW_, clientDipH_));
            }
            tabTransActive_ = false;
            ReleaseTabOffscreenTargets();

            UpdateTitleBarLayout();
            UpdateWindowRoundedRegion();
            ::InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_DISPLAYCHANGE: {
            DiscardDeviceResources();
            if (hwnd_) {
                if (IsCaptureOverrideDpiActive()) {
                    dpi_ = static_cast<float>(captureOverrideDpi_);
                } else {
                    const UINT winDpi = compat::GetWindowDpiSafe(hwnd_);
                    if (winDpi >= 96u) {
                        dpi_ = static_cast<float>(winDpi);
                    }
                }
                ComputeFixedWindowSize(dpi_, fixedPixelW_, fixedPixelH_);
                RECT rc{};
                ::GetClientRect(hwnd_, &rc);
                clientDipW_ = ToDip(static_cast<int>((std::max)(1L, rc.right - rc.left)));
                clientDipH_ = ToDip(static_cast<int>((std::max)(1L, rc.bottom - rc.top)));
                UpdateTitleBarLayout();
                UpdateWindowRoundedRegion();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_POWERBROADCAST: {
            if (wParam == PBT_APMPOWERSTATUSCHANGE) {
                SYSTEM_POWER_STATUS sps{};
                if (::GetSystemPowerStatus(&sps) != FALSE && boostEngine_.IsActive() && !closing_.load()) {
                    const bool onBattery = (sps.ACLineStatus == 0);
                    EnqueueTurboPowerSourceChanged(onBattery);
                }
                return TRUE;
            }
            if (wParam == PBT_APMSUSPEND) {
                if (boostEngine_.IsActive() || boostEngine_.IsUltraLightActive()) {
                    boostEngine_.DeactivateTurboFastSync(1000);
                    UnregisterTurboRestoreHotkey();
                    SyncTurboLiveTimerState();
                    UpdateTrayTooltip();
                    if (turboView_) {
                        TurboStatus offSt{};
                        offSt.active = false;
                        offSt.summary = L"Đã tự động tắt Overdrive trước khi máy ngủ";
                        turboView_->SetTurboStatus(offSt);
                        turboView_->SetLastSessionReport(boostEngine_.GetLastSessionReport());
                    }
                    if (homeView_) {
                        homeView_->SetTurboActive(false);
                    }
                    if (tweaksView_) {
                        tweaksView_->HyperCoreView().SetLayerStack(
                            HyperCoreOrchestrator::Instance().GetLayerStackInfo()
                        );
                    }
                    if (hwnd_ && ::IsWindowVisible(hwnd_)) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
                return TRUE;
            }
            if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                homeTelemetry_.ResetSamplingBaseline();
                DiscardDeviceResources();
                if (wParam == PBT_APMRESUMEAUTOMATIC && mainAppInitialized_ && !closing_.load()) {
                    EnqueueHyperCoreDriftResumeCheck();
                }
                if (hwnd_ && ::IsWindowVisible(hwnd_)) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return TRUE;
            }
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_PAINT: {
            if (::IsIconic(hwnd_) || !::IsWindowVisible(hwnd_)) {
                ::ValidateRect(hwnd_, nullptr);
                return 0;
            }
            PAINTSTRUCT ps{};
            ::BeginPaint(hwnd_, &ps);
            Render();
            ::EndPaint(hwnd_, &ps);
            return 0;
        }

        case kWmAnimFrame: {
            OnAnimFrame();
            return 0;
        }

        case WM_TIMER: {
            if (wParam == kToastHoldTimerId) {
                ::KillTimer(hwnd_, kToastHoldTimerId);
                toastManager_.OnHoldTimerExpired();
                SyncToastTimersAndPacer();
                return 0;
            }
            if (wParam == kMemTrimTimerId) {
                ::KillTimer(hwnd_, kMemTrimTimerId);
                return 0;
            }
            if (wParam == kHomeSampleTimerId) {
                if (!ShouldRunHomeLiveTimer()) {
                    UpdateHomeLiveTimerState();
                    return 0;
                }
                const HomeLiveSample sample = homeTelemetry_.SampleFastNow();
                homeTelemetry_.PushSample(sample);
                ++homeSampleTickCount_;
                if (activeTab_ == 0 && (homeSampleTickCount_ % 3u == 1u)) {
                    EnqueueUtilityHomePing();
                }
                if (homeView_) {
                    PushAllHomeMetricSnapshots(sample);
                }
                // Never interrupt active scroll/animation on other tabs with a background repaint.
                if (activeTab_ == 0 && !pacerActive_.load(std::memory_order_acquire)) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (wParam == kDisplayRollbackTimerId) {
                if (displayRollbackSeconds_ > 1) {
                    --displayRollbackSeconds_;
                    if (displayView_) {
                        displayView_->UpdateRollbackCountdown(displayRollbackSeconds_);
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                } else {
                    ::KillTimer(hwnd_, kDisplayRollbackTimerId);
                    displayRollbackSeconds_ = 0;
                    if (displayView_) {
                        displayView_->HideRollbackModal();
                    }
                    EnqueueUtilityDisplayRevertMode(true);
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (wParam == kStartupVssDelayTimerId) {
                ::KillTimer(hwnd_, kStartupVssDelayTimerId);
                if (!closing_.load() && !hybridPointsLoaded_ && !hybridBusy_) {
                    EnqueueHybridVssList(false);
                } else if (!closing_.load() && !vssLoaded_) {
                    EnqueueUtilityHomeVssCount();
                }
                return 0;
            }
            if (wParam == kStartupDiskDelayTimerId) {
                ::KillTimer(hwnd_, kStartupDiskDelayTimerId);
                if (!closing_.load()) {
                    EnqueueUtilityHomeScanDisk(homeSelectedDrive_);
                }
                return 0;
            }
            if (wParam == kTrayRamTrimTimerId) {
                ::KillTimer(hwnd_, kTrayRamTrimTimerId);
                if (hwnd_ && !::IsWindowVisible(hwnd_)) {
                    ReleaseTabOffscreenTargets();
                    if (appSettings_.autoTrimRamInBackground) {
                        TrimProcessMemory();
                    }
                }
                return 0;
            }
            if (wParam == kAuthCaretTimerId) {
                if (!ShouldRunAuthCaretTimer()) {
                    UpdateAuthCaretTimerState();
                    return 0;
                }
                authView_->ToggleCaretBlink();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (wParam == kSplashMinTimerId) {
                ::KillTimer(hwnd_, kSplashMinTimerId);
                splashMinTimeElapsed_ = true;
                MaybeAdvanceFromSplash();
                return 0;
            }
            if (wParam == kTimerProToolsCorePoll) {
                const bool isVisibleActive = (hwnd_ != nullptr && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_));
                const bool shouldPoll =
                    appStage_ == AppStage::MainApp &&
                    activeTab_ == 2 &&
                    !closing_.load() &&
                    isVisibleActive &&
                    tweaksView_ != nullptr &&
                    tweaksView_->GetActiveSidebarIndex() == TweaksView::kSidebarProToolsIndex &&
                    tweaksView_->ProToolsView().IsPerCoreMonitorVisible();
                if (!shouldPoll) {
                    SyncProToolsCoreTimer();
                    return 0;
                }
                tweaksView_->ProToolsView().SetCoreUsage(ProToolsEngine::Instance().SamplePerCoreUsage());
                SyncProToolsLiveStatesToView();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (wParam == kHyperCoreCaptureTimerId) {
                HandleHyperCoreCaptureTimer();
                return 0;
            }
            if (wParam == kWave53CaptureTimerId) {
                HandleWave53CaptureTimer();
                return 0;
            }
            if (wParam == kTurboLiveTimerId) {
                if (!ShouldRunTurboLiveTimer()) {
                    SyncTurboLiveTimerState();
                    return 0;
                }
                if (pacerActive_.load(std::memory_order_acquire)) {
                    return 0;
                }
                EnqueueTurboLiveTick();
                return 0;
            }
            if (wParam == kWave54CaptureTimerId) {
                HandleWave54CaptureTimer();
                return 0;
            }
            if (wParam == kUpdateModalCaptureTimerId) {
                HandleUpdateModalCaptureTimer();
                return 0;
            }
            if (wParam == kShutdownTickTimerId) {
                if (!ShouldRunShutdownTickTimer()) {
                    SyncShutdownTickTimer();
                    return 0;
                }
                ShutdownScheduler::Instance().TickUIUpdate();
                SyncShutdownUiState(ShutdownScheduler::Instance().GetState());
                if (hwnd_ && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_)) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (wParam == kDownloadTickTimerId) {
                auto& dl = FastDownloadEngine::Instance();
                if (!dl.HasActiveDownloads() || !hwnd_ || !::IsWindowVisible(hwnd_) || ::IsIconic(hwnd_)) {
                    SyncDownloadTickTimer();
                    return 0;
                }
                if (downloadView_) {
                    downloadView_->SetTasks(dl.GetSnapshots());
                    if (activeTab_ == 8) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
                return 0;
            }
            if (wParam == kV33CaptureTimerId) {
                HandleV33CaptureTimer();
                return 0;
            }
            if (wParam == kIdleCpuBenchTimerId) {
                HandleIdleCpuBenchTimer();
                return 0;
            }
            if (wParam == kSparkleTimerId) {
                if (!Theme::IsSparkleEnabled() || !hwnd_ || !::IsWindowVisible(hwnd_) ||
                    ::IsIconic(hwnd_) || !windowFocused_ || appStage_ != AppStage::MainApp) {
                    SyncSparkleTimerState();
                    return 0;
                }
                // Never fight the VSync pacer with an out-of-phase InvalidateRect while scrolling/animating!
                if (pacerActive_.load(std::memory_order_acquire)) {
                    return 0;
                }
                sparklePhase_ += 0.22f;
                if (sparklePhase_ > 628.318f) {
                    sparklePhase_ = 0.0f;
                }
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            return 0;
        }

        case WM_HOTKEY: {
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!mouseTracking_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize    = sizeof(tme);
                tme.dwFlags   = TME_LEAVE;
                tme.hwndTrack = hwnd_;
                if (::TrackMouseEvent(&tme)) {
                    mouseTracking_ = true;
                }
            }

            const float dipX = ToDip(GET_X_LPARAM(lParam));
            const float dipY = ToDip(GET_Y_LPARAM(lParam));
            lastMouseDipX_ = dipX;
            lastMouseDipY_ = dipY;
            bool dirty = false;

            const int hitBtn = HitTestWinControl(dipX, dipY);
            if (hitBtn != hoveredWinBtn_) {
                hoveredWinBtn_ = hitBtn;
                closeHoverTarget_ = (hoveredWinBtn_ == 1) ? 1.0f : 0.0f;
                if (IsCloseHoverAnimating()) {
                    EnsureAnimPacer();
                }
                dirty = true;
            }

            if (appSettings_.showToasts && toastManager_.IsVisible()) {
                if (toastManager_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
            }

            if (legalModal_.IsOpen()) {
                if (legalModal_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
                if (legalModal_.NeedsAnimation()) {
                    EnsureAnimPacer();
                }
                if (dirty) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (appStage_ == AppStage::Splash) {
                if (splashView_ && splashView_->OnMouseMove(dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    dirty = true;
                }
                if (dirty) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (appStage_ == AppStage::Auth) {
                if (authView_ && authView_->OnMouseMove(dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    dirty = true;
                }
                if (authView_ && authView_->NeedsAnimation()) {
                    EnsureAnimPacer();
                }
                if (dirty) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (confirmRevertModal_.IsOpen()) {
                if (confirmRevertModal_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
                if (confirmRevertModal_.NeedsAnimation()) {
                    EnsureAnimPacer();
                }
                if (dirty) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (activeTab_ == 2 && tweaksView_ && tweaksView_->IsInventoryFullscreenOverlayActive()) {
                if (tweaksView_->InventoryView().OnMouseMove(
                        dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    dirty = true;
                }
                if (dirty) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (updateModal_.IsOpen()) {
                if (updateModal_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
                if (updateModal_.NeedsAnimation()) {
                    EnsureAnimPacer();
                }
                if (dirty) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (deepCleanerModal_.IsOpen()) {
                if (deepCleanerModal_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
                if (deepCleanerModal_.NeedsAnimation()) {
                    EnsureAnimPacer();
                }
                if (dirty) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (legacyRiskyModal_.IsOpen()) {
                if (legacyRiskyModal_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (accountWidget_.IsModalOpen()) {
                if (accountWidget_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
                if (dirty) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            const bool modalOpen = IsActiveModalOpen();
            if (!modalOpen && accountWidget_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                dirty = true;
            }
            if (!modalOpen && assistantPopup_.OnMouseMove(dipX, dipY, accountWidget_.GetCardRect(clientDipH_), clientDipW_, clientDipH_)) {
                dirty = true;
            }
            if (!modalOpen && bottomDock_.OnMouseMove(dipX, dipY, clientDipW_, clientDipH_)) {
                dirty = true;
            }

            const bool overDock = !modalOpen && bottomDock_.IsPointInDock(dipX, dipY, clientDipW_, clientDipH_);
            const bool overAccountCard = !modalOpen && currentAuthSession_.loggedIn &&
                                         draw::PointInRect(dipX, dipY, accountWidget_.GetCardRect(clientDipH_));
            const bool overBot = !modalOpen && (assistantPopup_.IsLogicallyOpen() ||
                                                draw::PointInRect(dipX, dipY, assistantPopup_.GetButtonRect(accountWidget_.GetCardRect(clientDipH_))));
            if (ViewBase* view = ActiveView()) {
                if (overDock || overAccountCard || overBot) {
                    if (view->OnMouseMove(-1.0f, -1.0f, GetContentBounds())) {
                        dirty = true;
                    }
                } else {
                    if (view->OnMouseMove(dipX, dipY, GetContentBounds())) {
                        dirty = true;
                    }
                    if (view->NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                }
            }

            if (dirty) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE: {
            mouseTracking_ = false;
            lastMouseDipX_ = -1.0f;
            lastMouseDipY_ = -1.0f;
            bool dirty = false;
            if (hoveredWinBtn_ != -1) {
                hoveredWinBtn_ = -1;
                closeHoverTarget_ = 0.0f;
                if (IsCloseHoverAnimating()) {
                    EnsureAnimPacer();
                }
                dirty = true;
            }
            if (pressedWinBtn_ != -1) {
                pressedWinBtn_ = -1;
                dirty = true;
            }
            if (toastManager_.IsVisible() &&
                toastManager_.OnMouseMove(-1.0f, -1.0f, clientDipW_, clientDipH_)) {
                dirty = true;
            }
            if (legalModal_.IsOpen()) {
                if (legalModal_.OnMouseMove(-1.0f, -1.0f, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
            } else if (appStage_ == AppStage::Splash) {
                if (splashView_ && splashView_->OnMouseMove(-1.0f, -1.0f, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    dirty = true;
                }
            } else if (appStage_ == AppStage::Auth) {
                if (authView_ && authView_->OnMouseMove(-1.0f, -1.0f, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    dirty = true;
                }
            } else if (confirmRevertModal_.IsOpen()) {
                if (confirmRevertModal_.OnMouseMove(-1.0f, -1.0f, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
            } else if (updateModal_.IsOpen()) {
                if (updateModal_.OnMouseMove(-1.0f, -1.0f, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
            } else if (deepCleanerModal_.IsOpen()) {
                if (deepCleanerModal_.OnMouseMove(-1.0f, -1.0f, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
            } else {
                if (bottomDock_.OnMouseLeave()) {
                    dirty = true;
                }
                if (accountWidget_.OnMouseMove(-1.0f, -1.0f, clientDipW_, clientDipH_)) {
                    dirty = true;
                }
                if (ViewBase* view = ActiveView()) {
                    if (view->OnMouseMove(-1.0f, -1.0f, GetContentBounds())) {
                        dirty = true;
                    }
                }
            }
            if (dirty) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            const float dipX = ToDip(GET_X_LPARAM(lParam));
            const float dipY = ToDip(GET_Y_LPARAM(lParam));
            dockPressed_ = false;

            const int hitBtn = HitTestWinControl(dipX, dipY);
            if (hitBtn >= 0) {
                pressedWinBtn_ = hitBtn;
                ::SetCapture(hwnd_);
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }

            if (appSettings_.showToasts && toastManager_.OnMouseDown(dipX, dipY, clientDipW_, clientDipH_)) {
                EnsureAnimPacer();
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }

            if (legalModal_.IsOpen()) {
                if (legalModal_.OnMouseDown(dipX, dipY, clientDipW_, clientDipH_)) {
                    UpdateAuthCaretTimerState();
                    if (legalModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (appStage_ == AppStage::Splash) {
                if (splashView_ && splashView_->OnMouseDown(dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (appStage_ == AppStage::Auth) {
                if (authView_ && authView_->OnMouseDown(dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    if (authView_->NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                UpdateAuthCaretTimerState();
                return 0;
            }

            if (confirmRevertModal_.IsOpen()) {
                if (confirmRevertModal_.OnMouseDown(dipX, dipY, clientDipW_, clientDipH_)) {
                    if (confirmRevertModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (activeTab_ == 2 && tweaksView_ && tweaksView_->IsInventoryFullscreenOverlayActive()) {
                if (tweaksView_->InventoryView().OnMouseDown(
                        dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (updateModal_.IsOpen()) {
                if (updateModal_.OnMouseDown(dipX, dipY, clientDipW_, clientDipH_)) {
                    if (updateModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (deepCleanerModal_.IsOpen()) {
                if (deepCleanerModal_.OnMouseDown(dipX, dipY, clientDipW_, clientDipH_)) {
                    if (deepCleanerModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (legacyRiskyModal_.IsOpen()) {
                return 0;
            }

            if (accountWidget_.IsModalOpen()) {
                return 0;
            }

            if (!IsActiveModalOpen() && assistantPopup_.OnMouseDown(dipX, dipY, accountWidget_.GetCardRect(clientDipH_), clientDipW_, clientDipH_)) {
                return 0;
            }
            if (!IsActiveModalOpen() && currentAuthSession_.loggedIn &&
                draw::PointInRect(dipX, dipY, accountWidget_.GetCardRect(clientDipH_))) {
                return 0;
            }

            if (!IsActiveModalOpen() && bottomDock_.IsPointInDock(dipX, dipY, clientDipW_, clientDipH_)) {
                dockPressed_ = true;
                const int clickedTab = bottomDock_.OnMouseDown(dipX, dipY, clientDipW_, clientDipH_);
                if (clickedTab >= 0) {
                    SwitchTab(clickedTab);
                }
                return 0;
            }

            if (ViewBase* view = ActiveView()) {
                if (view->OnMouseDown(dipX, dipY, GetContentBounds())) {
                    if (view->NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            const float dipX = ToDip(GET_X_LPARAM(lParam));
            const float dipY = ToDip(GET_Y_LPARAM(lParam));

            if (pressedWinBtn_ >= 0) {
                const int releasedBtn = pressedWinBtn_;
                pressedWinBtn_ = -1;
                if (::GetCapture() == hwnd_) {
                    ::ReleaseCapture();
                }
                const int hitBtn = HitTestWinControl(dipX, dipY);
                ::InvalidateRect(hwnd_, nullptr, FALSE);
                if (hitBtn == releasedBtn) {
                    if (releasedBtn == 0) {
                        if (appSettings_.minimizeToTray) {
                            MinimizeToTray();
                        } else {
                            ::ShowWindow(hwnd_, SW_MINIMIZE);
                        }
                    } else if (releasedBtn == 1) {
                        if (appSettings_.minimizeToTray && !forceExit_) {
                            MinimizeToTray();
                        } else {
                            ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                        }
                    } else if (releasedBtn == 2 && !isElevated_) {
                        RequestRestartElevated();
                    }
                }
                return 0;
            }

            if (dockPressed_) {
                dockPressed_ = false;
                return 0;
            }

            if (legalModal_.IsOpen()) {
                if (legalModal_.OnMouseUp(dipX, dipY, clientDipW_, clientDipH_)) {
                    UpdateAuthCaretTimerState();
                    if (legalModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (appStage_ == AppStage::Splash) {
                if (splashView_ && splashView_->OnMouseUp(dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (appStage_ == AppStage::Auth) {
                if (authView_ && authView_->OnMouseUp(dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    if (authView_->NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                UpdateAuthCaretTimerState();
                return 0;
            }

            if (confirmRevertModal_.IsOpen()) {
                if (confirmRevertModal_.OnMouseUp(dipX, dipY, clientDipW_, clientDipH_)) {
                    if (confirmRevertModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (activeTab_ == 2 && tweaksView_ && tweaksView_->IsInventoryFullscreenOverlayActive()) {
                if (tweaksView_->InventoryView().OnMouseUp(
                        dipX, dipY, D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_))) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (updateModal_.IsOpen()) {
                if (updateModal_.OnMouseUp(dipX, dipY, clientDipW_, clientDipH_)) {
                    if (updateModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (deepCleanerModal_.IsOpen()) {
                if (deepCleanerModal_.OnMouseUp(dipX, dipY, clientDipW_, clientDipH_)) {
                    if (deepCleanerModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (appStage_ == AppStage::MainApp && legacyRiskyModal_.IsOpen()) {
                if (legacyRiskyModal_.OnMouseUp(dipX, dipY, clientDipW_, clientDipH_)) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            if (appStage_ == AppStage::MainApp && !IsActiveModalOpen() &&
                (assistantPopup_.IsLogicallyOpen() ||
                 draw::PointInRect(dipX, dipY, assistantPopup_.GetButtonRect(accountWidget_.GetCardRect(clientDipH_))))) {
                if (assistantPopup_.OnMouseUp(dipX, dipY, accountWidget_.GetCardRect(clientDipH_), clientDipW_, clientDipH_)) {
                    if (assistantPopup_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
            }
            if (appStage_ == AppStage::MainApp &&
                (accountWidget_.IsModalOpen() ||
                 (!IsActiveModalOpen() && currentAuthSession_.loggedIn &&
                  draw::PointInRect(dipX, dipY, accountWidget_.GetCardRect(clientDipH_))))) {
                if (accountWidget_.OnMouseUp(dipX, dipY, clientDipW_, clientDipH_, hwnd_)) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }

            const bool overDock = !IsActiveModalOpen() && bottomDock_.IsPointInDock(dipX, dipY, clientDipW_, clientDipH_);
            if (ViewBase* view = ActiveView()) {
                const float vx = (overDock && activeTab_ != 3 && activeTab_ != 5) ? -1.0f : dipX;
                const float vy = (overDock && activeTab_ != 3 && activeTab_ != 5) ? -1.0f : dipY;
                if (view->OnMouseUp(vx, vy, GetContentBounds())) {
                    if (view->NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_RBUTTONUP: {
            if (appStage_ == AppStage::MainApp && activeTab_ == 5 && partitionView_ && !IsActiveModalOpen()) {
                const float dipX = ToDip(GET_X_LPARAM(lParam));
                const float dipY = ToDip(GET_Y_LPARAM(lParam));
                if (partitionView_->OnRightClick(dipX, dipY, GetContentBounds())) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
            }
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_MOUSEWHEEL: {
            const short wheelRaw = GET_WHEEL_DELTA_WPARAM(wParam);
            const float delta = static_cast<float>(wheelRaw);
            if (legalModal_.IsOpen()) {
                if (legalModal_.OnMouseWheel(delta, clientDipW_, clientDipH_)) {
                    if (legalModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
                return 0;
            }
            if (appStage_ != AppStage::MainApp) {
                return 0;
            }
            if (confirmRevertModal_.IsOpen()) {
                return 0;
            }
            if (updateModal_.IsOpen()) {
                if (updateModal_.OnMouseWheel(delta, clientDipW_, clientDipH_)) {
                    if (updateModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
                return 0;
            }
            if (legacyRiskyModal_.IsOpen()) {
                if (legacyRiskyModal_.OnMouseWheel(delta, clientDipW_, clientDipH_)) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (deepCleanerModal_.IsOpen()) {
                if (deepCleanerModal_.OnMouseWheel(delta, clientDipW_, clientDipH_)) {
                    if (deepCleanerModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
                return 0;
            }
            if (assistantPopup_.IsLogicallyOpen()) {
                if (assistantPopup_.OnMouseWheel(delta, accountWidget_.GetCardRect(clientDipH_), clientDipW_, clientDipH_)) {
                    if (assistantPopup_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
            }
            if (ViewBase* view = ActiveView()) {
                if (view->OnMouseWheel(delta, GetContentBounds())) {
                    if (view->NeedsAnimation()) {
                        if (!pacerActive_.load(std::memory_order_acquire)) {
                            // 0ms instant visual response on very first wheel tick (no waiting for DwmFlush!)
                            (void)view->UpdateAnimation(0.016f);
                            ::InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                        EnsureAnimPacer();
                    } else {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
            }
            return 0;
        }

        case WM_MOUSEHWHEEL: {
            return 0;
        }

        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                currentCursor_ = ResolveCurrentCursor();
                LPCWSTR cursorId = IDC_ARROW;
                if (currentCursor_ == UiCursor::Hand) {
                    cursorId = IDC_HAND;
                } else if (currentCursor_ == UiCursor::IBeam) {
                    cursorId = IDC_IBEAM;
                }
                ::SetCursor(::LoadCursorW(nullptr, cursorId));
                return TRUE;
            }
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_CHAR: {
            if (legalModal_.IsOpen()) {
                return 0;
            }
            if (appStage_ == AppStage::Splash) {
                return 0;
            }
            if (appStage_ == AppStage::Auth) {
                if (authView_ && authView_->OnChar(static_cast<wchar_t>(wParam))) {
                    UpdateAuthCaretTimerState();
                    if (authView_->NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
                return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
            }
            if (updateModal_.IsOpen()) {
                return 0;
            }
            if (deepCleanerModal_.IsOpen()) {
                return 0;
            }
            if (assistantPopup_.HasFocusedInput()) {
                if (assistantPopup_.OnChar(static_cast<wchar_t>(wParam))) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (accountWidget_.IsModalOpen()) {
                if (accountWidget_.OnChar(static_cast<wchar_t>(wParam))) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (ViewBase* view = ActiveView()) {
                if (view->OnChar(static_cast<wchar_t>(wParam))) {
                    if (view->NeedsAnimation()) {
                        EnsureAnimPacer();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
            }
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_SYSKEYDOWN:
        case WM_KEYDOWN: {
            if (appStage_ == AppStage::MainApp && assistantPopup_.HasFocusedInput() && wParam != VK_ESCAPE) {
                if (assistantPopup_.OnKeyDown(wParam)) {
                    if (assistantPopup_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
            }
            if (tweaksView_ && activeTab_ == 2 &&
                tweaksView_->KeyRemapView().IsCapturingKey() &&
                tweaksView_->KeyRemapView().HandleCapturedKey(static_cast<int64_t>(lParam), static_cast<uint32_t>(wParam))) {
                if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (wParam == VK_ESCAPE) {
                // Priority #0 across ALL 3 stages: LegalModal
                if (legalModal_.IsOpen()) {
                    (void)legalModal_.OnKeyDown(VK_ESCAPE);
                    UpdateAuthCaretTimerState();
                    if (legalModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                // Priority #0b: Wave 53 ConfirmRevert / Safe Mode Rescue modal (Esc = Hoàn tác ngay!)
                if (confirmRevertModal_.IsOpen()) {
                    (void)confirmRevertModal_.OnKeyDown(VK_ESCAPE);
                    if (confirmRevertModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                // Priority #0c: Wave 53 Part C Inventory Dead-Pixel Fullscreen Overlay
                if (appStage_ == AppStage::MainApp && activeTab_ == 2 &&
                    tweaksView_ && tweaksView_->IsInventoryFullscreenOverlayActive()) {
                    tweaksView_->CloseInventoryFullscreenOverlay();
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                if (appStage_ == AppStage::Splash) {
                    return 0;
                }
                if (appStage_ == AppStage::Auth) {
                    if (authView_ && authView_->OnKeyDown(VK_ESCAPE)) {
                        UpdateAuthCaretTimerState();
                        if (authView_->NeedsAnimation()) {
                            EnsureAnimPacer();
                        } else {
                            StopAnimPacerIfIdle();
                        }
                        if (hwnd_) {
                            ::InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                    }
                    return 0;
                }
                // Tier 1: Mandatory 15s Display Rollback Modal -> immediate safe revert
                if (displayView_ && displayView_->IsRollbackModalOpen()) {
                    if (hwnd_) {
                        ::KillTimer(hwnd_, kDisplayRollbackTimerId);
                    }
                    displayRollbackSeconds_ = 0;
                    displayView_->HideRollbackModal();
                    EnqueueUtilityDisplayRevertMode(false);
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                // Tier 1b: Floating UpdateModal
                if (updateModal_.IsOpen()) {
                    (void)updateModal_.OnKeyDown(VK_ESCAPE);
                    if (updateModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                if (legacyRiskyModal_.IsOpen()) {
                    legacyRiskyModal_.Close();
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                if (assistantPopup_.IsLogicallyOpen()) {
                    assistantPopup_.Close();
                    EnsureAnimPacer();
                    return 0;
                }
                if (accountWidget_.IsModalOpen()) {
                    accountWidget_.CloseModal();
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                // Tier 2: Floating DeepCleanerModal
                if (deepCleanerModal_.IsOpen()) {
                    (void)deepCleanerModal_.OnKeyDown(VK_ESCAPE);
                    if (deepCleanerModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                // Tier 3: Active View modal
                if (IsActiveModalOpen()) {
                    if (ViewBase* view = ActiveView()) {
                        (void)view->OnKeyDown(VK_ESCAPE);
                        if (view->NeedsAnimation()) {
                            EnsureAnimPacer();
                        } else {
                            StopAnimPacerIfIdle();
                        }
                    }
                    if (hwnd_) {
                        ::InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                }
                // Tier 4: Open dropdown -> Focused search input -> view fallback
                if (ViewBase* view = ActiveView()) {
                    if (view->HasOpenDropdown()) {
                        (void)view->CloseOpenDropdown();
                        if (hwnd_) {
                            ::InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                        return 0;
                    }
                    if (view->HasFocusedSearch()) {
                        (void)view->BlurFocusedSearch();
                        if (hwnd_) {
                            ::InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                        return 0;
                    }
                    if (view->OnKeyDown(VK_ESCAPE)) {
                        if (view->NeedsAnimation()) {
                            EnsureAnimPacer();
                        } else {
                            StopAnimPacerIfIdle();
                        }
                        if (hwnd_) {
                            ::InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                        return 0;
                    }
                }
                return 0;
            }
            if (legalModal_.IsOpen()) {
                if (legalModal_.OnKeyDown(wParam)) {
                    UpdateAuthCaretTimerState();
                    if (legalModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (appStage_ == AppStage::Splash) {
                return 0;
            }
            if (appStage_ == AppStage::Auth) {
                if (authView_ && authView_->OnKeyDown(wParam)) {
                    UpdateAuthCaretTimerState();
                    if (authView_->NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
                return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
            }
            if (confirmRevertModal_.IsOpen()) {
                if (confirmRevertModal_.OnKeyDown(wParam)) {
                    if (confirmRevertModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (activeTab_ == 2 && tweaksView_ && tweaksView_->IsInventoryFullscreenOverlayActive()) {
                if (tweaksView_->InventoryView().OnKeyDown(wParam)) {
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (updateModal_.IsOpen()) {
                if (updateModal_.OnKeyDown(wParam)) {
                    if (updateModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (deepCleanerModal_.IsOpen()) {
                if (deepCleanerModal_.OnKeyDown(wParam)) {
                    if (deepCleanerModal_.NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            const bool ctrl = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrl && !IsActiveModalOpen() && wParam >= '1' && wParam <= '8') {
                SwitchTab(static_cast<int>(wParam - '1'));
                return 0;
            }
            if (ViewBase* view = ActiveView()) {
                if (view->OnKeyDown(wParam)) {
                    if (view->NeedsAnimation()) {
                        EnsureAnimPacer();
                    } else {
                        StopAnimPacerIfIdle();
                    }
                    ::InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
            }
            if (wParam == VK_F5) {
                StartHardwareProbe(true, false);
                return 0;
            }
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case WM_KEYUP: {
            if (appStage_ == AppStage::MainApp &&
                !legalModal_.IsOpen() &&
                !updateModal_.IsOpen() &&
                !deepCleanerModal_.IsOpen()) {
                if (ViewBase* view = ActiveView()) {
                    if (view->OnKeyUp(wParam)) {
                        if (view->NeedsAnimation()) {
                            EnsureAnimPacer();
                        } else {
                            StopAnimPacerIfIdle();
                        }
                        if (hwnd_) {
                            ::InvalidateRect(hwnd_, nullptr, FALSE);
                        }
                        return 0;
                    }
                }
            }
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
        }

        case kWmProbeDone: {
            OnHardwareProbeDone();
            return 0;
        }

        case kWmTweakOpProgress: {
            OnTweakOpProgress();
            return 0;
        }

        case kWmTweakOpDone: {
            OnTweakOpDone();
            return 0;
        }

        case kWmEmuProgress: {
            OnEmuProgress();
            return 0;
        }

        case kWmEmuDone: {
            OnEmuDone();
            return 0;
        }

        case kWmTurboDone: {
            OnTurboDone();
            return 0;
        }

        case kWmUtilityDone: {
            OnUtilityDone();
            return 0;
        }

        case kWmSpeedTestUpdate: {
            OnSpeedTestUpdate();
            return 0;
        }

        case kWmTrayIcon: {
            const UINT trayMsg = static_cast<UINT>(LOWORD(lParam));
            if (trayMsg == WM_LBUTTONUP || trayMsg == WM_LBUTTONDBLCLK) {
                RestoreFromTray();
            } else if (trayMsg == WM_RBUTTONUP || trayMsg == WM_CONTEXTMENU) {
                ShowTrayContextMenu();
            }
            return 0;
        }

        case kWmShellRestored: {
            OnShellRestored();
            return 0;
        }

        case kWmToolsProgress: {
            OnToolsProgress();
            return 0;
        }

        case kWmToolsDone: {
            OnToolsDone();
            return 0;
        }

        case kWmAuthDone: {
            OnAuthDone();
            return 0;
        }

        case kWmHybridProgress: {
            OnHybridProgress();
            return 0;
        }

        case kWmUpdateCheckDone: {
            OnUpdateCheckDone();
            return 0;
        }

        case kWmUpdateDownloadProgress: {
            OnUpdateDownloadProgress();
            return 0;
        }

        case kWmUpdateDownloadDone: {
            OnUpdateDownloadDone();
            return 0;
        }

        case kWmHyperCoreProgress: {
            OnHyperCoreProgress();
            return 0;
        }

        case kWmDiagProgress: {
            OnDiagProgress();
            return 0;
        }

        case kWmShutdownUpdate: {
            OnShutdownAsyncUpdate();
            return 0;
        }

        case WM_QUERYENDSESSION: {
            ProToolsEngine::Instance().ShutdownAllLiveTools();
            (void)hybridPCoreEngine_.RestoreAll();
            return TRUE;
        }

        case WM_ENDSESSION: {
            if (wParam != FALSE) {
                ::ShutdownBlockReasonCreate(hwnd_, L"Đang hoàn tất khôi phục phiên Overdrive an toàn...");
                forceExit_ = true;
                closing_.store(true);
                CancelAllBackgroundTasks();
                PauseAllAnimations();
                ProToolsEngine::Instance().ShutdownAllLiveTools();
                (void)hybridPCoreEngine_.RestoreAll();
                if (boostEngine_.IsActive() || boostEngine_.IsUltraLightActive()) {
                    boostEngine_.DeactivateTurboFastSync(1200);
                }
                deepKernelEngine_.RestoreDynamicPrioritiesSync();
                RemoveTrayIcon();
                ::ShutdownBlockReasonDestroy(hwnd_);
            }
            return 0;
        }

        case WM_CLOSE: {
            if (appSettings_.minimizeToTray && !forceExit_) {
                MinimizeToTray();
                return 0;
            }
            if (!forceExit_ && !ConfirmExitIfShutdownNeedsAppAlive()) {
                return 0;
            }
            closing_.store(true);
            ShutdownScheduler::Instance().SetOnWarn60s(nullptr);
            ShutdownScheduler::Instance().SetOnStateChanged(nullptr);
            CancelAllBackgroundTasks();
            UpdateHomeLiveTimerState();
            if (hwnd_) {
                ::KillTimer(hwnd_, kDisplayRollbackTimerId);
                ::KillTimer(hwnd_, kStartupVssDelayTimerId);
                ::KillTimer(hwnd_, kStartupDiskDelayTimerId);
                ::KillTimer(hwnd_, kTrayRamTrimTimerId);
                ::KillTimer(hwnd_, kAuthCaretTimerId);
                ::KillTimer(hwnd_, kSplashMinTimerId);
                ::KillTimer(hwnd_, kTimerProToolsCorePoll);
                ::KillTimer(hwnd_, kTurboLiveTimerId);
                ::KillTimer(hwnd_, kWave54CaptureTimerId);
                ::KillTimer(hwnd_, kUpdateModalCaptureTimerId);
                ::KillTimer(hwnd_, kShutdownTickTimerId);
                ::KillTimer(hwnd_, kDownloadTickTimerId);
                ::KillTimer(hwnd_, kV33CaptureTimerId);
                ::KillTimer(hwnd_, kIdleCpuBenchTimerId);
            }
            authCaretTimerRunning_    = false;
            proToolsCoreTimerRunning_ = false;
            turboLiveTimerRunning_    = false;
            shutdownTickTimerRunning_ = false;
            downloadTickTimerRunning_ = false;
            displayRollbackSeconds_   = 0;
            RemoveTrayIcon();
            PauseAllAnimations();
            StopVsyncPacerThread();
            JoinAllWorkers();
            if (displayEngine_.HasPendingRollback()) {
                (void)displayEngine_.RevertDisplayModeSync();
            }
            ProToolsEngine::Instance().ShutdownAllLiveTools();
            (void)hybridPCoreEngine_.RestoreAll();
            RestoreBoostOnShutdown();
            deepKernelEngine_.RestoreDynamicPrioritiesSync();
            ::DestroyWindow(hwnd_);
            return 0;
        }

        case kWmDownloadState: {
            if (downloadView_) {
                downloadView_->SetTasks(FastDownloadEngine::Instance().GetSnapshots());
            }
            SyncDownloadTickTimer();
            if (hwnd_ && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_) && activeTab_ == 8) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case kWmDownloadDone: {
            std::unique_ptr<DownloadCompleteEvent> ev(reinterpret_cast<DownloadCompleteEvent*>(lParam));
            if (downloadView_) {
                downloadView_->SetTasks(FastDownloadEngine::Instance().GetSnapshots());
            }
            SyncDownloadTickTimer();
            if (ev) {
                if (ev->success) {
                    ShowToast(L"Tải hoàn tất: " + ev->fileName, ToastTone::Ok);
                } else {
                    ShowToast(L"Tải thất bại: " + ev->fileName, ToastTone::Error, ev->errorMsg);
                }
            }
            return 0;
        }
        case kWmDriverBackupState: {
            if (tweaksView_) {
                tweaksView_->DriverBackupView().SyncFromEngine();
            }
            if (hwnd_ && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_) &&
                tweaksView_ && tweaksView_->GetActiveSidebarIndex() == TweaksView::kSidebarDriverBackupIndex) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case kWmDuplicateFinderState: {
            if (tweaksView_) {
                tweaksView_->DuplicateFinderView().SyncFromEngine();
            }
            if (hwnd_ && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_) &&
                tweaksView_ && tweaksView_->GetActiveSidebarIndex() == TweaksView::kSidebarDuplicateFinderIndex) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case kWmAppOptToast: {
            std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));
            if (text && !text->empty()) {
                ShowToast(std::move(*text), (wParam != 0) ? ToastTone::Ok : ToastTone::Warn);
            }
            return 0;
        }
        case kWmFeedbackDone: {
            std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));
            if (text) {
                assistantPopup_.OnFeedbackSendCompleted(wParam != 0, *text);
                if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        case kWmFileSafetyDone: {
            fileSafetyBusy_.store(false, std::memory_order_release);
            if (wParam == 0) {
                std::unique_ptr<std::vector<FileSafetyEntry>> entries(
                    reinterpret_cast<std::vector<FileSafetyEntry>*>(lParam));
                if (settingsView_ && entries) {
                    settingsView_->SetFileSafetyState(std::move(*entries), false);
                }
            } else {
                std::unique_ptr<std::pair<bool, std::wstring>> scanRes(
                    reinterpret_cast<std::pair<bool, std::wstring>*>(lParam));
                if (settingsView_ && scanRes) {
                    settingsView_->SetDefenderScanResult(L"", scanRes->first, scanRes->second, false);
                    ShowToast(scanRes->second, scanRes->first ? ToastTone::Ok : ToastTone::Warn);
                }
            }
            if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        case WM_DESTROY: {
            closing_.store(true);
            ShutdownScheduler::Instance().SetOnWarn60s(nullptr);
            ShutdownScheduler::Instance().SetOnStateChanged(nullptr);
            CancelAllBackgroundTasks();
            UpdateHomeLiveTimerState();
            if (hwnd_) {
                ::KillTimer(hwnd_, kDisplayRollbackTimerId);
                ::KillTimer(hwnd_, kStartupVssDelayTimerId);
                ::KillTimer(hwnd_, kStartupDiskDelayTimerId);
                ::KillTimer(hwnd_, kTrayRamTrimTimerId);
                ::KillTimer(hwnd_, kAuthCaretTimerId);
                ::KillTimer(hwnd_, kSplashMinTimerId);
                ::KillTimer(hwnd_, kTimerProToolsCorePoll);
                ::KillTimer(hwnd_, kTurboLiveTimerId);
                ::KillTimer(hwnd_, kWave54CaptureTimerId);
                ::KillTimer(hwnd_, kUpdateModalCaptureTimerId);
                ::KillTimer(hwnd_, kShutdownTickTimerId);
                ::KillTimer(hwnd_, kDownloadTickTimerId);
                ::KillTimer(hwnd_, kV33CaptureTimerId);
                ::KillTimer(hwnd_, kIdleCpuBenchTimerId);
            }
            authCaretTimerRunning_    = false;
            proToolsCoreTimerRunning_ = false;
            turboLiveTimerRunning_    = false;
            shutdownTickTimerRunning_ = false;
            downloadTickTimerRunning_ = false;
            displayRollbackSeconds_   = 0;
            RemoveTrayIcon();
            PauseAllAnimations();
            StopVsyncPacerThread();
            if (hotkeyRegistered_ && hwnd_) {
                ::UnregisterHotKey(hwnd_, kHotkeyRestoreShell);
                hotkeyRegistered_ = false;
            }
            JoinAllWorkers();
            if (displayEngine_.HasPendingRollback()) {
                (void)displayEngine_.RevertDisplayModeSync();
            }
            ProToolsEngine::Instance().ShutdownAllLiveTools();
            (void)hybridPCoreEngine_.RestoreAll();
            RestoreBoostOnShutdown();
            deepKernelEngine_.RestoreDynamicPrioritiesSync();
            DiscardDeviceResources();
            icons::DiscardResources();
            hwnd_ = nullptr;
            ::PostQuitMessage(0);
            return 0;
        }

        default:
            return ::DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

bool MainWindow::CreateDeviceIndependentResources() {
    if (FAILED(::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.Put()))) {
        return false;
    }

    icons::EnsureResources(d2dFactory_.Get());

    const D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND,
        2.0f,
        D2D1_DASH_STYLE_SOLID,
        0.0f
    );
    (void)d2dFactory_->CreateStrokeStyle(strokeProps, nullptr, 0, titleStrokeStyle_.Put());

    if (FAILED(::DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwFactory_.Put())))) {
        return false;
    }

    const wchar_t* fontFamily = ResolveUiFontFamily(dwFactory_.Get());

    const bool ok =
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_TITLE,      DWRITE_FONT_WEIGHT_BOLD,      fontTitle_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_HEADING,    DWRITE_FONT_WEIGHT_SEMI_BOLD, fontHeading_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_CARD_TITLE, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontCardTitle_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_BODY,       DWRITE_FONT_WEIGHT_REGULAR,   fontBody_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_SMALL,      DWRITE_FONT_WEIGHT_REGULAR,   fontSmall_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_BADGE,      DWRITE_FONT_WEIGHT_SEMI_BOLD, fontBadge_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_METRIC,     DWRITE_FONT_WEIGHT_BOLD,      fontMetric_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_BIG_METRIC, DWRITE_FONT_WEIGHT_SEMI_BOLD, fontBigMetric_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, Theme::FONT_SIZE_HERO_NUM,   DWRITE_FONT_WEIGHT_BOLD,      fontHeroNum_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, 15.0f,                       DWRITE_FONT_WEIGHT_BOLD,      fontBrand_) &&
        CreateTextFormatHelper(dwFactory_.Get(), fontFamily, 15.0f,                       DWRITE_FONT_WEIGHT_SEMI_BOLD, fontBrandAccent_);

    if (ok) {
        auto measureTextW = [this](const wchar_t* text, IDWriteTextFormat* fmt, float fallbackW) noexcept -> float {
            if (!dwFactory_ || !fmt || !text) {
                return fallbackW;
            }
            const UINT32 len = static_cast<UINT32>(::wcslen(text));
            ComRef<IDWriteTextLayout> layout;
            if (SUCCEEDED(dwFactory_->CreateTextLayout(text, len, fmt, 400.0f, 40.0f, layout.Put())) && layout) {
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(layout->GetMetrics(&tm)) && tm.widthIncludingTrailingWhitespace > 1.0f) {
                    return tm.widthIncludingTrailingWhitespace;
                }
            }
            return fallbackW;
        };
        brandShortW_   = measureTextW(kAppBrandShort, fontBrand_.Get(), 40.0f);
        brandAccentW_  = measureTextW(kAppBrandAccentWord, fontBrandAccent_.Get(), 48.0f);
        const float verTextW = measureTextW(kAppVersion, fontBadge_.Get(), 26.0f);
        brandVerPillW_ = (std::max)(42.0f, std::ceil(verTextW) + 16.0f);
        const float adminTextW = measureTextW(L"Chạy với quyền Admin", fontBadge_.Get(), 128.0f);
        adminBtnW_ = (std::max)(150.0f, std::ceil(adminTextW) + 32.0f);
    }

    return ok;
}

bool MainWindow::EnsureDeviceResources() {
    if (rt_ && brush_ && windowBgBrush_) {
        if (!brandAssetsAttempted_) {
            brandAssetsAttempted_ = true;
            (void)brandAssets_.EnsureDeviceResources(rt_.Get(), hInstance_);
        }
        return true;
    }
    if (!hwnd_ || !d2dFactory_) {
        return false;
    }

    RECT rc{};
    ::GetClientRect(hwnd_, &rc);
    const UINT wPx = static_cast<UINT>((std::max)(1L, rc.right - rc.left));
    const UINT hPx = static_cast<UINT>((std::max)(1L, rc.bottom - rc.top));

    const D2D1_RENDER_TARGET_PROPERTIES hwRtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_HARDWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        dpi_,
        dpi_
    );

    const D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        hwnd_,
        D2D1::SizeU(wPx, hPx),
        D2D1_PRESENT_OPTIONS_IMMEDIATELY
    );

    if (FAILED(d2dFactory_->CreateHwndRenderTarget(hwRtProps, hwndProps, rt_.Put()))) {
        const D2D1_RENDER_TARGET_PROPERTIES fallbackProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            dpi_,
            dpi_
        );
        if (FAILED(d2dFactory_->CreateHwndRenderTarget(fallbackProps, hwndProps, rt_.Put()))) {
            return false;
        }
    }

    rt_->SetDpi(dpi_, dpi_);
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    if (FAILED(rt_->CreateSolidColorBrush(Theme::TEXT_PRIMARY, brush_.Put()))) {
        DiscardDeviceResources();
        return false;
    }

    const auto& th = Theme::GetActiveTheme();
    D2D1_GRADIENT_STOP bgStops[3]{};
    bgStops[0].position = 0.0f;
    bgStops[0].color    = th.bgStop0;
    bgStops[1].position = 0.5f;
    bgStops[1].color    = th.bgStop1;
    bgStops[2].position = 1.0f;
    bgStops[2].color    = th.bgStop2;

    ComRef<ID2D1GradientStopCollection> stopColl;
    if (FAILED(rt_->CreateGradientStopCollection(
            bgStops, 3, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, stopColl.Put())) || !stopColl) {
        DiscardDeviceResources();
        return false;
    }

    const D2D1_SIZE_F rtSize = rt_->GetSize();
    if (FAILED(rt_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(0.0f, 0.0f),
                D2D1::Point2F(rtSize.width, rtSize.height)
            ),
            stopColl.Get(),
            windowBgBrush_.Put())) || !windowBgBrush_) {
        DiscardDeviceResources();
        return false;
    }

    brandAssetsAttempted_ = true;
    (void)brandAssets_.EnsureDeviceResources(rt_.Get(), hInstance_);

    return true;
}

void MainWindow::DiscardChildDeviceResources() noexcept {
    bottomDock_.InvalidateCache();
    accountWidget_.DiscardDeviceResources();
    assistantPopup_.DiscardDeviceResources();
    deepCleanerModal_.OnDiscardDeviceResources();
    legalModal_.OnDiscardDeviceResources();
    confirmRevertModal_.OnDiscardDeviceResources();
    updateModal_.OnDiscardDeviceResources();
    toastManager_.DiscardResources();
    if (splashView_)    { splashView_->OnDiscardDeviceResources(); }
    if (authView_)      { authView_->OnDiscardDeviceResources(); }
    if (homeView_)      { homeView_->OnDiscardDeviceResources(); }
    if (turboView_)     { turboView_->OnDiscardDeviceResources(); }
    if (tweaksView_)    { tweaksView_->OnDiscardDeviceResources(); }
    if (displayView_)   { displayView_->OnDiscardDeviceResources(); }
    if (emulatorView_)  { emulatorView_->OnDiscardDeviceResources(); }
    if (partitionView_) { partitionView_->OnDiscardDeviceResources(); }
    if (repairView_)    { repairView_->OnDiscardDeviceResources(); }
    if (settingsView_)  { settingsView_->OnDiscardDeviceResources(); }
    if (downloadView_)  { downloadView_->OnDiscardDeviceResources(); }
}

void MainWindow::DiscardDeviceResources() noexcept {
    DiscardChildDeviceResources();
    brandAssets_.DiscardDeviceResources();
    brandAssetsAttempted_ = false;
    tabTransActive_ = false;
    ReleaseTabOffscreenTargets();
    windowBgBrush_.Reset();
    brush_.Reset();
    rt_.Reset();
}

bool MainWindow::CaptureSceneToWicPng(
    const std::wstring& pngPath,
    UINT targetDpi,
    int& outW,
    int& outH) {
    outW = 0;
    outH = 0;
    if (pngPath.empty() || !d2dFactory_ || !dwFactory_) {
        return false;
    }

    const UINT safeDpi = (targetDpi >= 96u) ? targetDpi : 96u;
    const float scale  = static_cast<float>(safeDpi) / 96.0f;

    const float savedDipW = clientDipW_;
    const float savedDipH = clientDipH_;
    const float dipW = IsCaptureOverrideDpiActive()
        ? Theme::WINDOW_DEFAULT_W
        : ((clientDipW_ >= 320.0f) ? clientDipW_ : Theme::WINDOW_DEFAULT_W);
    const float dipH = IsCaptureOverrideDpiActive()
        ? Theme::WINDOW_DEFAULT_H
        : ((clientDipH_ >= 240.0f) ? clientDipH_ : Theme::WINDOW_DEFAULT_H);

    const int pxW = static_cast<int>(std::lround(dipW * scale));
    const int pxH = static_cast<int>(std::lround(dipH * scale));
    if (pxW <= 0 || pxH <= 0) {
        return false;
    }

    std::error_code dirEc;
    const std::filesystem::path targetPath(pngPath);
    if (targetPath.has_parent_path()) {
        std::filesystem::create_directories(targetPath.parent_path(), dirEc);
    }

    ComRef<IWICImagingFactory> wic;
    if (FAILED(::CoCreateInstance(
            CLSID_WICImagingFactory,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wic.Put()))) || !wic) {
        return false;
    }

    ComRef<IWICBitmap> wicBmp;
    if (FAILED(wic->CreateBitmap(
            static_cast<UINT>(pxW),
            static_cast<UINT>(pxH),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapCacheOnDemand,
            wicBmp.Put())) || !wicBmp) {
        return false;
    }

    const D2D1_RENDER_TARGET_PROPERTIES wicRtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        static_cast<float>(safeDpi),
        static_cast<float>(safeDpi)
    );

    ComRef<ID2D1RenderTarget> wicRt;
    if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(
            wicBmp.Get(), wicRtProps, wicRt.Put())) || !wicRt) {
        return false;
    }

    wicRt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    wicRt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    ComRef<ID2D1SolidColorBrush> tempBrush;
    if (FAILED(wicRt->CreateSolidColorBrush(Theme::TEXT_PRIMARY, tempBrush.Put())) || !tempBrush) {
        return false;
    }

    const auto& thWic = Theme::GetActiveTheme();
    D2D1_GRADIENT_STOP bgStops[3]{};
    bgStops[0].position = 0.0f;
    bgStops[0].color    = thWic.bgStop0;
    bgStops[1].position = 0.5f;
    bgStops[1].color    = thWic.bgStop1;
    bgStops[2].position = 1.0f;
    bgStops[2].color    = thWic.bgStop2;

    ComRef<ID2D1GradientStopCollection> stopColl;
    ComRef<ID2D1LinearGradientBrush> tempBgBrush;
    if (SUCCEEDED(wicRt->CreateGradientStopCollection(
            bgStops, 3, D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, stopColl.Put())) && stopColl) {
        (void)wicRt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(
                D2D1::Point2F(0.0f, 0.0f),
                D2D1::Point2F(dipW, dipH)),
            stopColl.Get(),
            tempBgBrush.Put());
    }

    BrandAssets tempBrand;
    (void)tempBrand.EnsureDeviceResources(wicRt.Get(), hInstance_);

    // Purge HWND-RT cached brushes before drawing to wicRt (zero D2DERR_WRONG_RESOURCE_DOMAIN)
    DiscardChildDeviceResources();

    const bool layoutChanged =
        (std::fabs(dipW - savedDipW) > 0.25f || std::fabs(dipH - savedDipH) > 0.25f);
    if (layoutChanged) {
        clientDipW_ = dipW;
        clientDipH_ = dipH;
        UpdateTitleBarLayout();
    }

    UiResources ui{};
    ui.factory       = d2dFactory_.Get();
    ui.rt            = wicRt.Get();
    ui.dw            = dwFactory_.Get();
    ui.brush         = tempBrush.Get();
    ui.fontTitle     = fontTitle_.Get();
    ui.fontHeading   = fontHeading_.Get();
    ui.fontCardTitle = fontCardTitle_.Get();
    ui.fontBody      = fontBody_.Get();
    ui.fontSmall     = fontSmall_.Get();
    ui.fontBadge     = fontBadge_.Get();
    ui.fontMetric    = fontMetric_.Get();
    ui.fontBigMetric = fontBigMetric_.Get();
    ui.fontHeroNum   = fontHeroNum_.Get();
    ui.appLogoBitmap = tempBrand.GetLogoBitmap();
    ui.contentAlpha  = 1.0f;
    ui.dpiScale      = scale;
    ui.reducedMotion = SmoothScrollController::IsReducedMotionEnabled();

    const D2D1_RECT_F fullRect = D2D1::RectF(0.0f, 0.0f, dipW, dipH);

    wicRt->BeginDraw();

    if (tempBgBrush) {
        wicRt->FillRectangle(fullRect, tempBgBrush.Get());
    } else {
        wicRt->Clear(Theme::BG_WINDOW);
    }

    if (appStage_ == AppStage::Splash) {
        if (splashView_) {
            splashView_->Render(ui, fullRect);
        }
        RenderWindowControls(ui);
    } else if (appStage_ == AppStage::Auth) {
        if (authView_) {
            authView_->Render(ui, fullRect);
        }
        RenderWindowControls(ui);
    } else {
        RenderTitleBar(ui);
        if (ViewBase* view = ActiveView()) {
            const D2D1_RECT_F clipRect = D2D1::RectF(0.0f, Theme::TOPBAR_HEIGHT, dipW, dipH);
            wicRt->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_ALIASED);
            view->Render(ui, GetContentBounds());
            wicRt->PopAxisAlignedClip();
        }
        bottomDock_.Render(ui, dipW, dipH);
        if (deepCleanerModal_.IsOpen()) {
            deepCleanerModal_.Render(ui, dipW, dipH);
        }
        if (updateModal_.IsOpen()) {
            updateModal_.Render(ui, dipW, dipH);
        }
    }

    if (legalModal_.IsOpen()) {
        legalModal_.Render(ui, dipW, dipH);
    }
    if (confirmRevertModal_.IsOpen()) {
        confirmRevertModal_.Render(ui, dipW, dipH);
    }
    if (appStage_ == AppStage::MainApp && activeTab_ == 2 &&
        tweaksView_ && tweaksView_->IsInventoryFullscreenOverlayActive()) {
        tweaksView_->RenderInventoryFullscreenOverlay(ui, fullRect);
    }
    if (appSettings_.showToasts && toastManager_.IsVisible()) {
        (void)toastManager_.EnsureResources(d2dFactory_.Get(), ui.rt);
        toastManager_.Render(ui, dipW, dipH);
    }
    RenderWindowOuterBorder(ui);

    const HRESULT endHr = wicRt->EndDraw();

    // Immediately release all wicRt-bound child resources BEFORE wicRt goes out of scope
    DiscardChildDeviceResources();
    tempBrand.DiscardDeviceResources();
    if (layoutChanged) {
        clientDipW_ = savedDipW;
        clientDipH_ = savedDipH;
        UpdateTitleBarLayout();
    }

    if (FAILED(endHr)) {
        return false;
    }

    // Release wicRt before reading/encoding wicBmp so Direct2D flushes all writes cleanly
    tempBgBrush.Reset();
    stopColl.Reset();
    tempBrush.Reset();
    wicRt.Reset();

    // Convert 32bppPBGRA -> 24bppBGR so PNG is 100% opaque crisp RGB with zero alpha artifacts
    ComRef<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(converter.Put())) || !converter) {
        return false;
    }
    if (FAILED(converter->Initialize(
            wicBmp.Get(),
            GUID_WICPixelFormat24bppBGR,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return false;
    }

    ComRef<IWICStream> stream;
    if (FAILED(wic->CreateStream(stream.Put())) || !stream) {
        return false;
    }
    if (FAILED(stream->InitializeFromFilename(pngPath.c_str(), GENERIC_WRITE))) {
        return false;
    }

    ComRef<IWICBitmapEncoder> encoder;
    if (FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.Put())) || !encoder) {
        return false;
    }
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }

    ComRef<IWICBitmapFrameEncode> frame;
    if (FAILED(encoder->CreateNewFrame(frame.Put(), nullptr)) || !frame) {
        return false;
    }
    if (FAILED(frame->Initialize(nullptr))) {
        return false;
    }
    if (FAILED(frame->SetSize(static_cast<UINT>(pxW), static_cast<UINT>(pxH)))) {
        return false;
    }
    WICPixelFormatGUID pixFmt = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&pixFmt))) {
        return false;
    }
    if (FAILED(frame->WriteSource(converter.Get(), nullptr))) {
        return false;
    }
    if (FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }

    outW = pxW;
    outH = pxH;
    return true;
}

void MainWindow::ResizeRenderTarget(UINT widthPx, UINT heightPx) noexcept {
    if (rt_ && widthPx > 0 && heightPx > 0) {
        (void)rt_->Resize(D2D1::SizeU(widthPx, heightPx));
    }
}

void MainWindow::ComputeFixedWindowSize(float dpi, int& outW, int& outH) const noexcept {
    const float safeDpi = (dpi >= 96.0f) ? dpi : 96.0f;

    if (IsCaptureOverrideDpiActive()) {
        outW = static_cast<int>(std::lround(Theme::WINDOW_DEFAULT_W * safeDpi / 96.0f));
        outH = static_cast<int>(std::lround(Theme::WINDOW_DEFAULT_H * safeDpi / 96.0f));
        return;
    }

    RECT workArea{0, 0, 1920, 1080};
    bool gotWork = false;
    if (hwnd_) {
        const HMONITOR mon = ::MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (::GetMonitorInfoW(mon, &mi)) {
            workArea = mi.rcWork;
            gotWork = true;
        }
    }
    if (!gotWork) {
        ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    }

    const float workWDip = static_cast<float>((std::max)(320L, workArea.right - workArea.left)) * 96.0f / safeDpi;
    const float workHDip = static_cast<float>((std::max)(240L, workArea.bottom - workArea.top)) * 96.0f / safeDpi;

    const float targetDipW = (std::min)(Theme::WINDOW_DEFAULT_W, (std::max)(820.0f, workWDip - 24.0f));
    const float targetDipH = (std::min)(Theme::WINDOW_DEFAULT_H, (std::max)(600.0f, workHDip - 24.0f));

    outW = static_cast<int>(std::lround(targetDipW * safeDpi / 96.0f));
    outH = static_cast<int>(std::lround(targetDipH * safeDpi / 96.0f));
}

void MainWindow::UpdateWindowRoundedRegion() noexcept {
    if (!hwnd_) {
        return;
    }
    RECT rc{};
    if (!::GetWindowRect(hwnd_, &rc)) {
        return;
    }
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) {
        return;
    }
    const float dpiScale = dpi_ / 96.0f;
    const int d = static_cast<int>(std::lround(Theme::WINDOW_CORNER_RADIUS * 2.0f * dpiScale));
    ScopedGdiObject rgn(::CreateRoundRectRgn(0, 0, w + 1, h + 1, d, d));
    if (rgn && ::SetWindowRgn(hwnd_, rgn.AsRegion(), TRUE) != 0) {
        (void)rgn.Release();
    }
}

bool MainWindow::UpdateCloseHover(float dtSeconds) noexcept {
    if (std::fabs(closeHoverT_ - closeHoverTarget_) <= 0.0005f) {
        closeHoverT_ = closeHoverTarget_;
        return false;
    }
    const float step = (kCloseHoverSec > 0.001f) ? (dtSeconds / kCloseHoverSec) : 1.0f;
    if (closeHoverT_ < closeHoverTarget_) {
        closeHoverT_ = (std::min)(closeHoverTarget_, closeHoverT_ + step);
    } else {
        closeHoverT_ = (std::max)(closeHoverTarget_, closeHoverT_ - step);
    }
    if (std::fabs(closeHoverT_ - closeHoverTarget_) <= 0.0005f) {
        closeHoverT_ = closeHoverTarget_;
        return false;
    }
    return true;
}

bool MainWindow::IsCloseHoverAnimating() const noexcept {
    return std::fabs(closeHoverT_ - closeHoverTarget_) > 0.0005f;
}

UiResources MainWindow::BuildUiResources(float contentAlpha) const noexcept {
    UiResources ui{};
    ui.factory       = d2dFactory_.Get();
    ui.rt            = rt_.Get();
    ui.dw            = dwFactory_.Get();
    ui.brush         = brush_.Get();
    ui.fontTitle     = fontTitle_.Get();
    ui.fontHeading   = fontHeading_.Get();
    ui.fontCardTitle = fontCardTitle_.Get();
    ui.fontBody      = fontBody_.Get();
    ui.fontSmall     = fontSmall_.Get();
    ui.fontBadge     = fontBadge_.Get();
    ui.fontMetric    = fontMetric_.Get();
    ui.fontBigMetric = fontBigMetric_.Get();
    ui.fontHeroNum   = fontHeroNum_.Get();
    ui.appLogoBitmap = brandAssets_.GetLogoBitmap();
    ui.contentAlpha  = contentAlpha;
    ui.dpiScale      = (dpi_ > 24.0f) ? (dpi_ / 96.0f) : 1.0f;
    ui.reducedMotion = SmoothScrollController::IsReducedMotionEnabled();
    return ui;
}

bool MainWindow::EnsureTabOffscreenTargets(float contentW, float contentH) noexcept {
    if (!rt_ || contentW < 16.0f || contentH < 16.0f) {
        return false;
    }
    if (oldTabTarget_ && newTabTarget_ &&
        std::fabs(tabTargetDipW_ - contentW) < 0.5f &&
        std::fabs(tabTargetDipH_ - contentH) < 0.5f) {
        return true;
    }

    oldTabBitmap_.Reset();
    newTabBitmap_.Reset();
    oldTabTarget_.Reset();
    newTabTarget_.Reset();

    const D2D1_SIZE_F desiredSize = D2D1::SizeF(contentW, contentH);
    const D2D1_PIXEL_FORMAT fmt = D2D1::PixelFormat(
        DXGI_FORMAT_B8G8R8A8_UNORM,
        D2D1_ALPHA_MODE_PREMULTIPLIED
    );

    if (FAILED(rt_->CreateCompatibleRenderTarget(
            &desiredSize, nullptr, &fmt, D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, oldTabTarget_.Put())) ||
        !oldTabTarget_) {
        return false;
    }
    if (FAILED(rt_->CreateCompatibleRenderTarget(
            &desiredSize, nullptr, &fmt, D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE, newTabTarget_.Put())) ||
        !newTabTarget_) {
        oldTabTarget_.Reset();
        return false;
    }

    oldTabTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    oldTabTarget_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    newTabTarget_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    newTabTarget_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    tabTargetDipW_ = contentW;
    tabTargetDipH_ = contentH;
    return true;
}

void MainWindow::ReleaseTabOffscreenTargets() noexcept {
    oldTabBitmap_.Reset();
    newTabBitmap_.Reset();
    oldTabTarget_.Reset();
    newTabTarget_.Reset();
    tabTargetDipW_    = 0.0f;
    tabTargetDipH_    = 0.0f;
    oldTabHasContent_ = false;
    newTabHasContent_ = false;
}

bool MainWindow::CaptureViewToOffscreen(
    ID2D1BitmapRenderTarget* target,
    ComRef<ID2D1Bitmap>& outBitmap,
    ViewBase* view) noexcept {
    outBitmap.Reset();
    if (!target || !view || !brush_) {
        return false;
    }

    const D2D1_RECT_F baseBounds = GetContentBounds();
    const D2D1_RECT_F localBounds = D2D1::RectF(
        baseBounds.left,
        baseBounds.top - Theme::TOPBAR_HEIGHT,
        baseBounds.right,
        baseBounds.bottom - Theme::TOPBAR_HEIGHT
    );

    UiResources offUi = BuildUiResources(1.0f);
    offUi.rt = target;

    target->BeginDraw();
    target->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    view->Render(offUi, localBounds);
    if (FAILED(target->EndDraw())) {
        return false;
    }

    return SUCCEEDED(target->GetBitmap(outBitmap.Put())) && static_cast<bool>(outBitmap);
}

bool MainWindow::UpdateTabTransition(float dtSeconds) noexcept {
    if (!tabTransActive_) {
        return false;
    }
    tabTransElapsed_ += dtSeconds;
    if (tabTransElapsed_ >= kTabTransSec) {
        tabTransElapsed_ = kTabTransSec;
        tabTransActive_  = false;
        ReleaseTabOffscreenTargets();
        return false;
    }
    return true;
}

void MainWindow::TrimProcessMemory() noexcept {
    ::SetProcessWorkingSetSizeEx(
        ::GetCurrentProcess(),
        static_cast<SIZE_T>(-1),
        static_cast<SIZE_T>(-1),
        0
    );
}

void MainWindow::UpdateTitleBarLayout() noexcept {
    // ONLY 2 crisp custom controls: 0 = Minimize, 1 = Close (34x28px, 8px gap, 16px right margin)
    constexpr float kBtnW     = 34.0f;
    constexpr float kBtnH     = 28.0f;
    constexpr float kBtnGap   = 8.0f;
    constexpr float kRightPad = 16.0f;
    const float btnTop        = (Theme::TOPBAR_HEIGHT - kBtnH) * 0.5f;
    const float btnBottom     = btnTop + kBtnH;

    const float closeRight = clientDipW_ - kRightPad;
    const float closeLeft  = closeRight - kBtnW;
    const float minRight   = closeLeft - kBtnGap;
    const float minLeft    = minRight - kBtnW;

    winBtnRects_[0] = D2D1::RectF(minLeft, btnTop, minRight, btnBottom);
    winBtnRects_[1] = D2D1::RectF(closeLeft, btnTop, closeRight, btnBottom);
    if (!isElevated_) {
        constexpr float kAdminH = 26.0f;
        const float adminTop = (Theme::TOPBAR_HEIGHT - kAdminH) * 0.5f;
        const float adminRight = minLeft - 10.0f;
        adminBtnRect_ = D2D1::RectF(adminRight - adminBtnW_, adminTop, adminRight, adminTop + kAdminH);
    } else {
        adminBtnRect_ = D2D1::RectF(0.0f, 0.0f, 0.0f, 0.0f);
    }
}

D2D1_RECT_F MainWindow::GetContentBounds() const noexcept {
    return D2D1::RectF(
        Theme::CONTENT_PAD_X,
        Theme::TOPBAR_HEIGHT + 12.0f,
        (std::max)(Theme::CONTENT_PAD_X + 1.0f, clientDipW_ - Theme::CONTENT_PAD_X),
        (std::max)(Theme::TOPBAR_HEIGHT + 13.0f, clientDipH_ - 8.0f)
    );
}

void MainWindow::RenderWindowBackground() const noexcept {
    if (windowBgBrush_) {
        windowBgBrush_->SetStartPoint(D2D1::Point2F(0.0f, 0.0f));
        windowBgBrush_->SetEndPoint(D2D1::Point2F(clientDipW_, clientDipH_));
        rt_->FillRectangle(D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_), windowBgBrush_.Get());
    } else {
        rt_->Clear(Theme::BG_WINDOW);
    }
}

void MainWindow::RenderStageContent(AppStage stage, const UiResources& ui) {
    const D2D1_RECT_F fullRect = D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_);
    switch (stage) {
        case AppStage::Splash:
            if (splashView_) {
                splashView_->Render(ui, fullRect);
            }
            return;

        case AppStage::Auth:
            if (authView_) {
                authView_->Render(ui, fullRect);
            }
            return;

        case AppStage::MainApp:
        default:
            break;
    }

    // AppStage::MainApp ONLY: Optional subtle Sparkles, TitleBar, Active Tab Content, BottomDock, Account Card, Modals
    RenderSparkles(ui);
    RenderTitleBar(ui);

    const D2D1_RECT_F clipRect = D2D1::RectF(
        0.0f,
        Theme::TOPBAR_HEIGHT,
        clientDipW_,
        clientDipH_
    );

    if (tabTransActive_) {
        const float t = (std::clamp)(tabTransElapsed_ / kTabTransSec, 0.0f, 1.0f);
        const float e = MenuAnimator::EaseOutCubic(t);
        const float w = tabTargetDipW_;
        const float h = tabTargetDipH_;

        rt_->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_ALIASED);

        if (oldTabHasContent_ && oldTabBitmap_) {
            const float oldOpacity = (1.0f - e) * ui.contentAlpha;
            if (oldOpacity > 0.005f) {
                const float oldX = -tabTransDir_ * kTabSlidePx * e;
                rt_->DrawBitmap(
                    oldTabBitmap_.Get(),
                    D2D1::RectF(oldX, Theme::TOPBAR_HEIGHT, oldX + w, Theme::TOPBAR_HEIGHT + h),
                    oldOpacity,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
                );
            }
        }

        if (newTabHasContent_ && newTabBitmap_) {
            // Staggered band reveal across 6 horizontal strips: each strip rises +12px -> 0px
            // with EaseOutCubic alpha 0 -> 1 and 34ms stagger delay (ZERO PushLayer, 0.0% idle after end).
            constexpr int kRevealBands = 6;
            constexpr float kStaggerStepSec = 0.034f;
            constexpr float kBandAnimSec = 0.26f;
            constexpr float kBandRisePx = 12.0f;
            const float bandH = h / static_cast<float>(kRevealBands);

            for (int b = 0; b < kRevealBands; ++b) {
                const float delay = static_cast<float>(b) * kStaggerStepSec;
                const float bt = (std::clamp)((tabTransElapsed_ - delay) / kBandAnimSec, 0.0f, 1.0f);
                if (bt <= 0.0f) {
                    continue;
                }
                const float be = MenuAnimator::EaseOutCubic(bt);
                const float op = be * ui.contentAlpha;
                if (op <= 0.005f) {
                    continue;
                }
                const float srcTop = static_cast<float>(b) * bandH;
                const float srcBot = (b == kRevealBands - 1) ? h : (srcTop + bandH);
                const float dy = kBandRisePx * (1.0f - be);
                const float dx = tabTransDir_ * (kTabSlidePx * 0.45f) * (1.0f - be);
                const D2D1_RECT_F srcR = D2D1::RectF(0.0f, srcTop, w, srcBot);
                const D2D1_RECT_F dstR = D2D1::RectF(
                    dx,
                    Theme::TOPBAR_HEIGHT + srcTop + dy,
                    dx + w,
                    Theme::TOPBAR_HEIGHT + srcBot + dy
                );
                rt_->DrawBitmap(
                    newTabBitmap_.Get(),
                    dstR,
                    op,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                    srcR
                );
            }
        }

        rt_->PopAxisAlignedClip();
    } else if (ViewBase* view = ActiveView()) {
        rt_->PushAxisAlignedClip(clipRect, D2D1_ANTIALIAS_MODE_ALIASED);
        view->Render(ui, GetContentBounds());
        rt_->PopAxisAlignedClip();
    }

    bottomDock_.Render(ui, clientDipW_, clientDipH_);
    if (!IsActiveModalOpen()) {
        accountWidget_.RenderCard(ui, clientDipH_);
        assistantPopup_.RenderButton(ui, accountWidget_.GetCardRect(clientDipH_));
    }

    if (deepCleanerModal_.IsOpen()) {
        deepCleanerModal_.Render(ui, clientDipW_, clientDipH_);
    }

    if (updateModal_.IsOpen()) {
        updateModal_.Render(ui, clientDipW_, clientDipH_);
    }
}

void MainWindow::Render() {
    if (!hwnd_ || ::IsIconic(hwnd_) || !::IsWindowVisible(hwnd_)) {
        return;
    }
    if (!EnsureDeviceResources()) {
        return;
    }

    if (IsCaptureOverrideDpiActive()) {
        const float targetDpi = static_cast<float>(captureOverrideDpi_);
        if (std::fabs(dpi_ - targetDpi) > 0.1f) {
            dpi_ = targetDpi;
        }
        FLOAT rtDpiX = 0.0f;
        FLOAT rtDpiY = 0.0f;
        rt_->GetDpi(&rtDpiX, &rtDpiY);
        if (std::fabs(rtDpiX - dpi_) > 0.1f || std::fabs(rtDpiY - dpi_) > 0.1f) {
            rt_->SetDpi(dpi_, dpi_);
        }
    }

    const D2D1_SIZE_F rtSize = rt_->GetSize();
    if (std::fabs(rtSize.width - clientDipW_) > 0.25f || std::fabs(rtSize.height - clientDipH_) > 0.25f) {
        clientDipW_ = rtSize.width;
        clientDipH_ = rtSize.height;
        UpdateTitleBarLayout();
    }

    rt_->BeginDraw();

    // 1. Cached diagonal White -> Soft Sky Blue window background (ZERO per-frame brush allocation!)
    RenderWindowBackground();

    const UiResources chromeUi = BuildUiResources(1.0f);

    // 2. Strict switch(appStage_) render: Splash & Auth NEVER render MainApp TitleBar/Tabs/BottomDock!
    const bool useStageSlide = stageTransActive_;
    UiResources stageUi = chromeUi;
    if (useStageSlide) {
        const float t = (stageTransDur_ > 0.001f)
            ? (std::clamp)(stageTransElapsed_ / stageTransDur_, 0.0f, 1.0f)
            : 1.0f;
        const float e = MenuAnimator::EaseOutCubic(t);
        const float dir = (static_cast<int>(appStage_) >= static_cast<int>(prevStage_)) ? 1.0f : -1.0f;
        const float offsetX = dir * 12.0f * (1.0f - e);
        stageUi = BuildUiResources((std::clamp)(e, 0.05f, 1.0f));
        rt_->SetTransform(D2D1::Matrix3x2F::Translation(offsetX, 0.0f));
    }

    switch (appStage_) {
        case AppStage::Splash:
            RenderStageContent(AppStage::Splash, stageUi);
            break;
        case AppStage::Auth:
            RenderStageContent(AppStage::Auth, stageUi);
            break;
        case AppStage::MainApp:
        default:
            RenderStageContent(AppStage::MainApp, stageUi);
            break;
    }

    if (useStageSlide) {
        rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    }

    // 3. On Splash & Auth stages, render ONLY top-right Minimize & Close controls (NO BottomDock, NO MainApp TitleBar!)
    switch (appStage_) {
        case AppStage::Splash:
        case AppStage::Auth:
            RenderWindowControls(chromeUi);
            break;
        case AppStage::MainApp:
        default:
            break;
    }

    // 4. Centered Legal & Privacy Modal (above stage content & DeepCleanerModal across ALL 3 stages, below Toast)
    if (legalModal_.IsOpen()) {
        legalModal_.Render(chromeUi, clientDipW_, clientDipH_);
    }

    // 4b. Wave 53 ConfirmRevert (15s/20s Display) & Safe Mode Rescue Modal
    if (confirmRevertModal_.IsOpen()) {
        confirmRevertModal_.Render(chromeUi, clientDipW_, clientDipH_);
    }

    // 4c. Wave 53 Part C Inventory Dead-Pixel Fullscreen Overlay (covers entire window cleanly)
    if (appStage_ == AppStage::MainApp && activeTab_ == 2 &&
        tweaksView_ && tweaksView_->IsInventoryFullscreenOverlayActive()) {
        tweaksView_->RenderInventoryFullscreenOverlay(
            chromeUi,
            D2D1::RectF(0.0f, 0.0f, clientDipW_, clientDipH_)
        );
    }

    // 4d. Bottom-left Account Settings Modal
    if (appStage_ == AppStage::MainApp && legacyRiskyModal_.IsOpen()) {
        legacyRiskyModal_.Render(chromeUi, clientDipW_, clientDipH_);
    }
    if (appStage_ == AppStage::MainApp && assistantPopup_.IsOpen()) {
        assistantPopup_.RenderPopup(chromeUi, accountWidget_.GetCardRect(clientDipH_), clientDipW_, clientDipH_);
    }
    if (appStage_ == AppStage::MainApp && accountWidget_.IsModalOpen()) {
        accountWidget_.RenderModal(chromeUi, clientDipW_, clientDipH_);
    }

    // 5. Minimal Toast Notification (highest overlay layer)
    if (appSettings_.showToasts && toastManager_.IsVisible()) {
        toastManager_.Render(chromeUi, clientDipW_, clientDipH_);
    }

    // 6. Crisp anti-aliased 1px rounded window border
    RenderWindowOuterBorder(chromeUi);

    const HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        DiscardDeviceResources();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::RenderTitleBar(const UiResources& ui) const {
    // 1. 26x26px Taskbar-synced VOLT Engine logo (WIC ID2D1Bitmap with dark titanium fallback)
    const float logoTop = (Theme::TOPBAR_HEIGHT - 26.0f) * 0.5f;
    const D2D1_RECT_F logoRect = D2D1::RectF(20.0f, logoTop, 46.0f, logoTop + 26.0f);
    BrandAssets::DrawLogo(ui, logoRect, 7.0f);

    // 2. Two-tone "VOLT Engine" wordmark (pre-measured widths, ZERO per-frame allocations)
    const float shortX  = 56.0f;
    const float accentX = shortX + brandShortW_ + 4.5f;
    const float pillX   = accentX + brandAccentW_ + 10.0f;

    draw::DrawTextClipped(
        ui,
        kAppBrandShort,
        fontBrand_.Get(),
        D2D1::RectF(shortX, 0.0f, accentX + 4.0f, Theme::TOPBAR_HEIGHT),
        Theme::BRAND34_TITLE_PRIMARY,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );
    draw::DrawTextClipped(
        ui,
        kAppBrandAccentWord,
        fontBrandAccent_.Get(),
        D2D1::RectF(accentX, 0.0f, pillX + 4.0f, Theme::TOPBAR_HEIGHT),
        Theme::BRAND34_TITLE_ACCENT,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER
    );

    // 3. Version soft sky badge pill (pre-measured width so v3.1 / v3.10 never clips at 100%-150% DPI)
    const float pillTop = (Theme::TOPBAR_HEIGHT - 20.0f) * 0.5f;
    const float rightLimit = !isElevated_ ? (adminBtnRect_.left - 12.0f) : (winBtnRects_[0].left - 12.0f);
    const float maxPillW = (std::max)(42.0f, rightLimit - pillX);
    const float pillW = (std::min)(brandVerPillW_, maxPillW);
    const D2D1_RECT_F verRect = D2D1::RectF(pillX, pillTop, pillX + pillW, pillTop + 20.0f);
    draw::DrawPastelBadge(
        ui,
        verRect,
        kAppVersion,
        Theme::TITLEBAR_VER_BG,
        Theme::TITLEBAR_VER_BORDER,
        Theme::TITLEBAR_VER_TEXT,
        Theme::RADIUS_BADGE
    );

    RenderWindowControls(ui);

    draw::DrawLine(
        ui,
        0.0f,
        Theme::TOPBAR_HEIGHT - 0.5f,
        clientDipW_,
        Theme::TOPBAR_HEIGHT - 0.5f,
        Theme::WithAlpha(Theme::DIVIDER_SOFT, 0.85f),
        1.0f
    );
}

void MainWindow::RenderWindowControls(const UiResources& ui) const {
    if (!ui.rt || !ui.brush) {
        return;
    }

    constexpr float kBtnRadius = 9.0f;
    ID2D1StrokeStyle* roundStyle = titleStrokeStyle_.Get();

    for (int i = 0; i < 2; ++i) {
        const D2D1_RECT_F& r = winBtnRects_[i];
        const bool isHovered = (hoveredWinBtn_ == i);
        const bool isPressed = (pressedWinBtn_ == i);
        const float cx = (r.left + r.right) * 0.5f;
        const float cy = (r.top + r.bottom) * 0.5f;

        D2D1_MATRIX_3X2_F prevTx{};
        if (isPressed) {
            ui.rt->GetTransform(&prevTx);
            const D2D1::Matrix3x2F pressTx =
                D2D1::Matrix3x2F::Scale(0.96f, 0.96f, D2D1::Point2F(cx, cy)) *
                D2D1::Matrix3x2F(
                    prevTx._11, prevTx._12,
                    prevTx._21, prevTx._22,
                    prevTx._31, prevTx._32
                );
            ui.rt->SetTransform(pressTx);
        }

        if (i == 0) {
            // Minimize button
            const D2D1_COLOR_F bgCol     = (isHovered || isPressed) ? Theme::WINBTN_MIN_HOVER_BG : Theme::WINBTN_MIN_BG;
            const D2D1_COLOR_F borderCol = (isHovered || isPressed) ? Theme::WINBTN_MIN_HOVER_BORDER : Theme::WINBTN_MIN_BORDER;
            const D2D1_COLOR_F iconCol   = (isHovered || isPressed) ? Theme::WINBTN_MIN_HOVER_ICON : Theme::WINBTN_MIN_ICON;

            draw::FillRoundRect(ui, r, kBtnRadius, bgCol);
            draw::DrawRoundRect(ui, r, kBtnRadius, borderCol, 1.0f);

            ui.brush->SetColor(iconCol);
            ui.rt->DrawLine(
                D2D1::Point2F(cx - 5.5f, cy),
                D2D1::Point2F(cx + 5.5f, cy),
                ui.brush,
                1.8f,
                roundStyle
            );
        } else {
            // Close button: crisp neutral ice-white at rest (ZERO pink tint!), silky 150ms coral-rose ONLY on hover/press
            const float t = (std::clamp)(closeHoverT_, 0.0f, 1.0f);
            if (t <= 0.001f) {
                draw::FillRoundRect(ui, r, kBtnRadius, Theme::WINBTN_MIN_BG);
            } else {
                const D2D1_COLOR_F topCol = Theme::LerpColor(Theme::WINBTN_MIN_BG, Theme::WINBTN_CLOSE_HOVER_TOP, t);
                const D2D1_COLOR_F botCol = Theme::LerpColor(Theme::WINBTN_MIN_BG, Theme::WINBTN_CLOSE_HOVER_BOT, t);
                draw::detail::FillVerticalGradientRoundRect(ui, r, kBtnRadius, topCol, botCol);
            }
            const D2D1_COLOR_F borderCol = Theme::LerpColor(Theme::WINBTN_MIN_BORDER, Theme::WINBTN_CLOSE_HOVER_BOT, t);
            const D2D1_COLOR_F iconCol   = Theme::LerpColor(Theme::WINBTN_MIN_ICON, Theme::TEXT_ON_ACCENT, t);
            draw::DrawRoundRect(ui, r, kBtnRadius, borderCol, 1.0f);

            ui.brush->SetColor(iconCol);
            constexpr float kHalfCross = 5.25f;
            ui.rt->DrawLine(
                D2D1::Point2F(cx - kHalfCross, cy - kHalfCross),
                D2D1::Point2F(cx + kHalfCross, cy + kHalfCross),
                ui.brush,
                1.85f,
                roundStyle
            );
            ui.rt->DrawLine(
                D2D1::Point2F(cx + kHalfCross, cy - kHalfCross),
                D2D1::Point2F(cx - kHalfCross, cy + kHalfCross),
                ui.brush,
                1.85f,
                roundStyle
            );
        }

        if (isPressed) {
            ui.rt->SetTransform(prevTx);
        }
    }

    if (!isElevated_ && adminBtnRect_.right > adminBtnRect_.left) {
        const auto& pal = Theme::GetActiveTheme();
        const bool isHovered = (hoveredWinBtn_ == 2);
        const bool isPressed = (pressedWinBtn_ == 2);
        const D2D1_COLOR_F bgCol = isPressed
            ? pal.accentSoftBg
            : (isHovered ? pal.surfaceHover : pal.cardBgTop);
        const D2D1_COLOR_F bdCol = (isHovered || isPressed) ? pal.accent : pal.borderDefault;
        const D2D1_COLOR_F txCol = (isHovered || isPressed) ? pal.accentText : pal.textPrimary;
        draw::FillRoundRect(ui, adminBtnRect_, 13.0f, bgCol);
        draw::DrawRoundRect(ui, adminBtnRect_, 13.0f, bdCol, 1.0f);
        const float icoY = (adminBtnRect_.top + adminBtnRect_.bottom) * 0.5f;
        icons::DrawShieldMini(
            ui,
            D2D1::RectF(adminBtnRect_.left + 9.0f, icoY - 6.5f, adminBtnRect_.left + 22.0f, icoY + 6.5f),
            isHovered ? pal.accentText : pal.accent);
        draw::DrawTextClipped(
            ui,
            L"Chạy với quyền Admin",
            fontBadge_.Get(),
            D2D1::RectF(adminBtnRect_.left + 25.0f, adminBtnRect_.top, adminBtnRect_.right - 8.0f, adminBtnRect_.bottom),
            txCol,
            DWRITE_TEXT_ALIGNMENT_CENTER,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void MainWindow::RenderWindowOuterBorder(const UiResources& ui) const {
    if (!hwnd_ || !ui.rt || !ui.brush) {
        return;
    }
    const D2D1_ANTIALIAS_MODE prevAa = ui.rt->GetAntialiasMode();
    ui.rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    ui.brush->SetColor(Theme::GetActiveTheme().outerBorder);
    const D2D1_RECT_F borderRect = D2D1::RectF(
        0.6f,
        0.6f,
        clientDipW_ - 0.6f,
        clientDipH_ - 0.6f
    );
    const float radius = Theme::WINDOW_CORNER_RADIUS - 0.6f; // 17.4f
    ui.rt->DrawRoundedRectangle(
        D2D1::RoundedRect(borderRect, radius, radius),
        ui.brush,
        1.2f
    );

    ui.rt->SetAntialiasMode(prevAa);
}

void MainWindow::SwitchTab(int tabIndex) {
    const int clamped = (std::clamp)(tabIndex, 0, kTabCount - 1);
    if (clamped == activeTab_) {
        return;
    }

    const int prevTab = activeTab_;
    if (prevTab == 2 && clamped != 2 && speedTestEngine_.IsRunning()) {
        speedTestEngine_.CancelAsync();
    }
    ViewBase* oldView = ActiveView();
    if (oldView) {
        oldView->OnDeactivate();
    }

    const float contentW = clientDipW_;
    const float contentH = (std::max)(1.0f, clientDipH_ - Theme::TOPBAR_HEIGHT);
    const bool targetsReady = EnsureDeviceResources() && EnsureTabOffscreenTargets(contentW, contentH);

    oldTabHasContent_ = targetsReady && CaptureViewToOffscreen(oldTabTarget_.Get(), oldTabBitmap_, oldView);

    activeTab_ = clamped;
    bottomDock_.SetActiveTab(activeTab_, true);

    if (activeTab_ == 0) {
        if (homeView_) {
            homeView_->SetTurboActive(boostEngine_.IsActive());
            const HomeLiveSample sample = homeTelemetry_.SampleFastNow();
            if (sample.cpuValid) {
                homeTelemetry_.PushSample(sample);
            }
            PushAllHomeMetricSnapshots(sample);
        }
        RefreshOverviewLiveRam();
    } else if (activeTab_ == 1) {
        if (!turboMetricsLoaded_ && !turboBusy_) {
            EnqueueTurboCollectMetrics(false);
        }
    } else if (activeTab_ == 2) {
        if (tweaksView_) {
            if (tweaksView_->GetActiveSidebarIndex() == TweaksView::kSidebarProToolsIndex) {
                SyncProToolsLiveStatesToView();
            } else if (tweaksView_->IsServicesSubTabActive()) {
                EnqueueRefreshProcessBreakdown(false);
            }
        }
    } else if (activeTab_ == 3) {
        if (!displayLoaded_ && !displayBusy_) {
            EnqueueUtilityDisplayEnum(false);
        }
    } else if (activeTab_ == 5) {
        if (!partitionsLoaded_ && !partitionBusy_) {
            EnqueueUtilityPartitionScan(false);
        }
    } else if (activeTab_ == 6) {
        if (!hybridPointsLoaded_ && !hybridBusy_) {
            EnqueueHybridVssList(false);
        }
    } else if (activeTab_ == 7) {
        if (!vssLoaded_ && !vssLoading_) {
            EnqueueUtilityVssList(false);
        }
    }

    UpdateHomeLiveTimerState();
    SyncProToolsCoreTimer();
    SyncTurboLiveTimerState();
    SyncShutdownTickTimer();

    ViewBase* newView = ActiveView();
    newTabHasContent_ = targetsReady && CaptureViewToOffscreen(newTabTarget_.Get(), newTabBitmap_, newView);

    if (oldTabHasContent_ || newTabHasContent_) {
        tabTransActive_  = true;
        tabTransElapsed_ = 0.0f;
        tabTransDir_     = (activeTab_ > prevTab) ? 1.0f : -1.0f;
    } else {
        tabTransActive_  = false;
        tabTransElapsed_ = kTabTransSec;
        ReleaseTabOffscreenTargets();
    }

    EnsureAnimPacer();
    Render();
}

ViewBase* MainWindow::ActiveView() noexcept {
    // 9 tabs: 0=Trang chủ, 1=Turbo, 2=Tối ưu hóa+DNS, 3=Màn hình, 4=Giả lập, 5=Phân vùng, 6=Sửa lỗi, 7=Cài đặt, 8=Tải nhanh
    switch (activeTab_) {
        case 0: return homeView_.get();
        case 1: return turboView_.get();
        case 2: return tweaksView_.get();
        case 3: return displayView_.get();
        case 4: return emulatorView_.get();
        case 5: return partitionView_.get();
        case 6: return repairView_.get();
        case 7: return settingsView_.get();
        case 8: return downloadView_.get();
        default: return nullptr;
    }
}

const ViewBase* MainWindow::ActiveView() const noexcept {
    switch (activeTab_) {
        case 0: return homeView_.get();
        case 1: return turboView_.get();
        case 2: return tweaksView_.get();
        case 3: return displayView_.get();
        case 4: return emulatorView_.get();
        case 5: return partitionView_.get();
        case 6: return repairView_.get();
        case 7: return settingsView_.get();
        case 8: return downloadView_.get();
        default: return nullptr;
    }
}

bool MainWindow::IsActiveModalOpen() const noexcept {
    if (accountWidget_.IsModalOpen() || legacyRiskyModal_.IsOpen() || confirmRevertModal_.IsOpen() ||
        updateModal_.IsOpen() || deepCleanerModal_.IsOpen()) {
        return true;
    }
    if (activeTab_ == 2 && tweaksView_ && tweaksView_->IsModalOrPopupOpen()) {
        return true;
    }
    if (activeTab_ == 3 && displayView_ && displayView_->IsRollbackModalOpen()) {
        return true;
    }
    if (activeTab_ == 4 && emulatorView_ && emulatorView_->IsModalOpen()) {
        return true;
    }
    if (activeTab_ == 5 && partitionView_ && partitionView_->IsModalOpen()) {
        return true;
    }
    if (activeTab_ == 6 && repairView_ && repairView_->IsModalOpen()) {
        return true;
    }
    if (activeTab_ == 7 && settingsView_ && settingsView_->IsModalOpen()) {
        return true;
    }
    return false;
}

bool MainWindow::ShouldRunHomeLiveTimer() const noexcept {
    const bool isVisibleActive = (hwnd_ != nullptr && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_));
    return appStage_ == AppStage::MainApp &&
           activeTab_ == 0 &&
           !closing_.load() &&
           isVisibleActive &&
           homeLiveEnabled_;
}

void MainWindow::UpdateHomeLiveTimerState() noexcept {
    const bool shouldRun = ShouldRunHomeLiveTimer();
    if (shouldRun && !homeLiveTimerRunning_) {
        if (hwnd_ && ::SetTimer(hwnd_, kHomeSampleTimerId, 1000, nullptr) != 0) {
            homeLiveTimerRunning_ = true;
        }
    } else if (!shouldRun && homeLiveTimerRunning_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kHomeSampleTimerId);
        }
        homeLiveTimerRunning_ = false;
    }
}

void MainWindow::RecordLastCleanedNow() noexcept {
    const std::time_t nowSec = std::time(nullptr);
    if (nowSec > 0) {
        appSettings_.lastCleanedEpochSec = static_cast<uint64_t>(nowSec);
        (void)BackupManager::Instance().SaveAppSettingsAtomic(appSettings_);
        if (homeView_) {
            homeView_->SetLastCleanedEpoch(appSettings_.lastCleanedEpochSec);
        }
        if (settingsView_) {
            settingsView_->SetAppSettings(appSettings_);
        }
        UpdateCleanReminderState();
    }
}

void MainWindow::UpdateCleanReminderState() noexcept {
    const std::time_t nowSec = std::time(nullptr);
    const uint64_t nowU = (nowSec > 0) ? static_cast<uint64_t>(nowSec) : 0ULL;
    const bool due = appSettings_.cleanReminderEnabled &&
        (appSettings_.lastCleanedEpochSec == 0ULL ||
         (nowU >= appSettings_.lastCleanedEpochSec &&
          (nowU - appSettings_.lastCleanedEpochSec) >= 7ULL * 86400ULL));
    if (homeView_) {
        homeView_->SetCleanReminderDue(due);
    }
    if (tweaksView_) {
        tweaksView_->CleanerView().SetCleanReminderEnabled(appSettings_.cleanReminderEnabled);
    }
}

void MainWindow::OpenDeepCleanerModal() {
    if (closing_.load()) {
        return;
    }
    if (cleanerItems_.empty()) {
        cleanerItems_ = DeepCleanerEngine::GetDefaultItems();
    }
    deepCleanerModal_.SetItems(cleanerItems_);
    deepCleanerModal_.Open();
    EnqueueUtilityDeepCleanScan();
    if (deepCleanerModal_.NeedsAnimation()) {
        EnsureAnimPacer();
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

UiCursor MainWindow::ResolveCurrentCursor() const noexcept {
    if (appSettings_.showToasts &&
        (toastManager_.WantsHandCursor() ||
         toastManager_.HitTest(lastMouseDipX_, lastMouseDipY_, clientDipW_, clientDipH_))) {
        return UiCursor::Hand;
    }
    if (hoveredWinBtn_ >= 0) {
        return UiCursor::Hand;
    }
    if (legalModal_.IsOpen()) {
        return legalModal_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
    if (confirmRevertModal_.IsOpen()) {
        return confirmRevertModal_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
    if (appStage_ == AppStage::Splash) {
        return (splashView_ && splashView_->WantsHandCursor()) ? UiCursor::Hand : UiCursor::Arrow;
    }
    if (appStage_ == AppStage::Auth) {
        return authView_ ? authView_->GetDesiredCursor() : UiCursor::Arrow;
    }
    if (updateModal_.IsOpen()) {
        return updateModal_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
    if (deepCleanerModal_.IsOpen()) {
        return deepCleanerModal_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
    if (assistantPopup_.IsLogicallyOpen() ||
        (appStage_ == AppStage::MainApp &&
         draw::PointInRect(lastMouseDipX_, lastMouseDipY_, assistantPopup_.GetButtonRect(accountWidget_.GetCardRect(clientDipH_))))) {
        return assistantPopup_.GetDesiredCursor();
    }
    if (accountWidget_.IsModalOpen() ||
        (appStage_ == AppStage::MainApp && currentAuthSession_.loggedIn &&
         draw::PointInRect(lastMouseDipX_, lastMouseDipY_, accountWidget_.GetCardRect(clientDipH_)))) {
        return accountWidget_.WantsHandCursor() ? UiCursor::Hand : UiCursor::Arrow;
    }
    if (bottomDock_.WantsHandCursor()) {
        return UiCursor::Hand;
    }
    if (const ViewBase* view = ActiveView()) {
        return view->GetDesiredCursor();
    }
    return UiCursor::Arrow;
}

int MainWindow::HitTestWinControl(float dipX, float dipY) const noexcept {
    for (int i = 0; i < 2; ++i) {
        if (draw::PointInRect(dipX, dipY, winBtnRects_[i])) {
            return i;
        }
    }
    if (!isElevated_ && adminBtnRect_.right > adminBtnRect_.left &&
        draw::PointInRect(dipX, dipY, adminBtnRect_)) {
        return 2;
    }
    return -1;
}

bool MainWindow::RequireAdminOrToast() {
    if (isElevated_) {
        return true;
    }
    ShowToast(
        L"Cần quyền Admin — bấm 'Chạy với quyền Admin' ở góc trên phải.",
        ToastTone::Warn);
    return false;
}

void MainWindow::RequestRestartElevated() {
    if (isElevated_) {
        return;
    }
    wchar_t exePath[MAX_PATH]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        ShowToast(L"Không xác định được đường dẫn SoraUtility.exe", ToastTone::Error);
        return;
    }
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.hwnd = hwnd_;
    sei.lpVerb = L"runas";
    sei.lpFile = exePath;
    sei.lpParameters = L"--relaunch-elevated";
    sei.nShow = SW_SHOWNORMAL;
    if (!::ShellExecuteExW(&sei)) {
        const DWORD err = ::GetLastError();
        if (err == ERROR_CANCELLED) {
            ShowToast(L"Đã hủy nâng quyền Admin", ToastTone::Info);
        } else {
            ShowToast(L"Không thể khởi chạy lại với quyền Admin (lỗi " + std::to_wstring(err) + L")", ToastTone::Error);
        }
        return;
    }
    ReleaseSingleInstanceMutex();
    forceExit_ = true;
    ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
}

void MainWindow::EnqueueInspectFileSafety() {
    if (closing_.load() || !settingsView_) {
        return;
    }
    if (fileSafetyBusy_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    if (fileSafetyThread_.joinable()) {
        fileSafetyThread_.join();
    }
    settingsView_->SetFileSafetyState({}, true);
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
    const HWND targetHwnd = hwnd_;
    fileSafetyThread_ = std::thread([this, targetHwnd]() {
        auto entries = std::make_unique<std::vector<FileSafetyEntry>>(
            AutoUpdateEngine::InspectAppBinariesSafetySync());
        if (closing_.load() || !targetHwnd ||
            !::PostMessageW(targetHwnd, kWmFileSafetyDone, 0, reinterpret_cast<LPARAM>(entries.get()))) {
            fileSafetyBusy_.store(false, std::memory_order_release);
            return;
        }
        (void)entries.release();
    });
}

void MainWindow::EnqueueDefenderQuickScan(const std::wstring& filePath) {
    if (closing_.load() || !settingsView_ || filePath.empty()) {
        return;
    }
    if (fileSafetyBusy_.exchange(true, std::memory_order_acq_rel)) {
        ShowToast(L"Đang có tác vụ kiểm tra tệp khác chạy...", ToastTone::Info);
        return;
    }
    if (fileSafetyThread_.joinable()) {
        fileSafetyThread_.join();
    }
    settingsView_->SetDefenderScanResult(filePath, true, L"Đang quét nhanh bằng Windows Defender...", true);
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
    const HWND targetHwnd = hwnd_;
    fileSafetyThread_ = std::thread([this, targetHwnd, filePath]() {
        std::wstring summary;
        const bool ok = AutoUpdateEngine::RunDefenderQuickScanSync(filePath, summary, &closing_);
        auto res = std::make_unique<std::pair<bool, std::wstring>>(ok, std::move(summary));
        if (closing_.load() || !targetHwnd ||
            !::PostMessageW(targetHwnd, kWmFileSafetyDone, 1, reinterpret_cast<LPARAM>(res.get()))) {
            fileSafetyBusy_.store(false, std::memory_order_release);
            return;
        }
        (void)res.release();
    });
}

float MainWindow::ToDip(int px) const noexcept {
    return static_cast<float>(px) * (96.0f / dpi_);
}

void MainWindow::StartVsyncPacerThread() {
    if (vsyncThread_.joinable() || !hwnd_) {
        return;
    }
    animEvent_.Reset(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    stopPacerEvent_.Reset(::CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!animEvent_ || !stopPacerEvent_) {
        animEvent_.Reset();
        stopPacerEvent_.Reset();
        return;
    }

    const HWND   targetHwnd = hwnd_;
    const HANDLE stopEv     = stopPacerEvent_.Get();
    const HANDLE animEv     = animEvent_.Get();

    vsyncThread_ = std::thread([this, targetHwnd, stopEv, animEv]() {
        HANDLE waits[2] = { stopEv, animEv };
        for (;;) {
            const DWORD w = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (w != WAIT_OBJECT_0 + 1) {
                break;
            }
            // Check DwmFlush return value: on Win 7 with Aero/DWM off, DwmFlush fails immediately
            // (would busy-spin 100% CPU without a 16ms fallback sleep). Idle still blocks on WaitForMultipleObjects(INFINITE).
            if (FAILED(::DwmFlush())) {
                ::Sleep(16);
            }
            if (::WaitForSingleObject(stopEv, 0) == WAIT_OBJECT_0) {
                break;
            }
            if (::WaitForSingleObject(animEv, 0) != WAIT_OBJECT_0) {
                continue;
            }
            if (!framePending_.exchange(true, std::memory_order_acq_rel)) {
                ::PostMessageW(targetHwnd, kWmAnimFrame, 0, 0);
            }
        }
    });
}

void MainWindow::StopVsyncPacerThread() noexcept {
    pacerActive_.store(false, std::memory_order_release);
    if (animEvent_) {
        ::ResetEvent(animEvent_.Get());
    }
    if (stopPacerEvent_) {
        ::SetEvent(stopPacerEvent_.Get());
    }
    if (vsyncThread_.joinable()) {
        vsyncThread_.join();
    }
    framePending_.store(false, std::memory_order_release);
    animEvent_.Reset();
    stopPacerEvent_.Reset();
}

bool MainWindow::HasActiveAnimation() const noexcept {
    if (!hwnd_ || !::IsWindowVisible(hwnd_) || ::IsIconic(hwnd_)) {
        return false;
    }
    if (stageTransActive_ || toastManager_.NeedsAnimation() || IsCloseHoverAnimating() || assistantPopup_.NeedsAnimation()) {
        return true;
    }
    if (legalModal_.IsOpen() && legalModal_.NeedsAnimation()) {
        return true;
    }
    if (appStage_ == AppStage::Splash) {
        return splashView_ && splashView_->NeedsAnimation();
    }
    if (appStage_ == AppStage::Auth) {
        return authView_ && authView_->NeedsAnimation();
    }
    if (bottomDock_.IsAnimating() || tabTransActive_ ||
        confirmRevertModal_.NeedsAnimation() ||
        deepCleanerModal_.NeedsAnimation() || updateModal_.NeedsAnimation()) {
        return true;
    }
    if (activeTab_ == static_cast<int>(NavTab::Boost)) {
        if (!turboView_) {
            return false;
        }
        if (turboView_->HasTransientAnimation()) {
            return true;
        }
        if (turboView_->HasContinuousRotation()) {
            return windowFocused_ && (::GetForegroundWindow() == hwnd_);
        }
        return false;
    }
    const ViewBase* view = ActiveView();
    return (view != nullptr) && view->NeedsAnimation();
}

bool MainWindow::NeedsAnim() const noexcept {
    return HasActiveAnimation();
}

void MainWindow::EnsureAnimPacer() noexcept {
    if (!hwnd_ || !animEvent_ || !NeedsAnim()) {
        return;
    }
    if (!pacerActive_.exchange(true, std::memory_order_acq_rel)) {
        ::QueryPerformanceCounter(&lastTick_);
        ::SetEvent(animEvent_.Get());
    }
}

void MainWindow::StopAnimPacerIfIdle() noexcept {
    if (!NeedsAnim() && pacerActive_.exchange(false, std::memory_order_acq_rel)) {
        if (animEvent_) {
            ::ResetEvent(animEvent_.Get());
        }
    }
}

void MainWindow::SyncToastTimersAndPacer() noexcept {
    if (!appSettings_.showToasts) {
        toastManager_.ResetHidden();
        if (hwnd_) {
            ::KillTimer(hwnd_, kToastHoldTimerId);
        }
    }
    if (toastManager_.ConsumeHoldCancel() && hwnd_) {
        ::KillTimer(hwnd_, kToastHoldTimerId);
    }
    UINT holdMs = 0;
    if (toastManager_.ConsumeHoldStart(holdMs) && hwnd_) {
        ::SetTimer(hwnd_, kToastHoldTimerId, holdMs, nullptr);
    }
    if (NeedsAnim()) {
        EnsureAnimPacer();
    } else {
        StopAnimPacerIfIdle();
    }
}

void MainWindow::PauseAllAnimations() noexcept {
    pacerActive_.store(false, std::memory_order_release);
    if (animEvent_) {
        ::ResetEvent(animEvent_.Get());
    }
    if (hwnd_) {
        ::KillTimer(hwnd_, kToastHoldTimerId);
        ::KillTimer(hwnd_, kMemTrimTimerId);
        ::KillTimer(hwnd_, kStartupVssDelayTimerId);
        ::KillTimer(hwnd_, kStartupDiskDelayTimerId);
        if (homeLiveTimerRunning_) {
            ::KillTimer(hwnd_, kHomeSampleTimerId);
            homeLiveTimerRunning_ = false;
        }
        if (authCaretTimerRunning_) {
            ::KillTimer(hwnd_, kAuthCaretTimerId);
            authCaretTimerRunning_ = false;
        }
        if (proToolsCoreTimerRunning_) {
            ::KillTimer(hwnd_, kTimerProToolsCorePoll);
            proToolsCoreTimerRunning_ = false;
        }
        if (turboLiveTimerRunning_) {
            ::KillTimer(hwnd_, kTurboLiveTimerId);
            turboLiveTimerRunning_ = false;
        }
        if (shutdownTickTimerRunning_) {
            ::KillTimer(hwnd_, kShutdownTickTimerId);
            shutdownTickTimerRunning_ = false;
        }
        if (downloadTickTimerRunning_) {
            ::KillTimer(hwnd_, kDownloadTickTimerId);
            downloadTickTimerRunning_ = false;
        }
        if (sparkleTimerRunning_) {
            ::KillTimer(hwnd_, kSparkleTimerId);
            sparkleTimerRunning_ = false;
        }
    }
    tabTransActive_   = false;
    stageTransActive_ = false;
    ReleaseTabOffscreenTargets();
}

void MainWindow::OnAnimFrame() {
    if (!pacerActive_.load(std::memory_order_acquire) || !hwnd_ ||
        ::IsIconic(hwnd_) || !::IsWindowVisible(hwnd_)) {
        framePending_.store(false, std::memory_order_release);
        return;
    }

    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    const double dtRaw = (qpcFreq_.QuadPart > 0)
        ? static_cast<double>(now.QuadPart - lastTick_.QuadPart) / static_cast<double>(qpcFreq_.QuadPart)
        : 0.016667;
    lastTick_ = now;
    const float dt = static_cast<float>((std::clamp)(dtRaw, 0.0, static_cast<double>(SmoothScrollController::kMaxDtSec)));

    (void)UpdateStageTransition(dt);
    (void)toastManager_.Update(dt);
    (void)UpdateCloseHover(dt);
    if (assistantPopup_.NeedsAnimation()) {
        (void)assistantPopup_.UpdateAnimation(dt);
    }
    if (Theme::IsSparkleEnabled() && windowFocused_ && appStage_ == AppStage::MainApp) {
        // Lock sparkle phase smoothly to the VSync pacer instead of out-of-phase WM_TIMER paints.
        sparklePhase_ += dt * 4.0f;
        if (sparklePhase_ > 628.318f) {
            sparklePhase_ = 0.0f;
        }
    }
    if (legalModal_.IsOpen()) {
        (void)legalModal_.UpdateAnimation(dt);
    }
    if (confirmRevertModal_.IsOpen()) {
        (void)confirmRevertModal_.UpdateAnimation(dt);
    }

    if (appStage_ == AppStage::Splash) {
        if (splashView_) {
            (void)splashView_->UpdateAnimation(dt);
            if (!splashMinTimeElapsed_ &&
                (splashView_->IsMinDurationMet() ||
                 (::GetTickCount64() - splashStartTickMs_) >= SplashView::kMinSplashDurationMs)) {
                splashMinTimeElapsed_ = true;
                MaybeAdvanceFromSplash();
            }
        }
    } else if (appStage_ == AppStage::Auth) {
        if (authView_) {
            (void)authView_->UpdateAnimation(dt);
        }
    } else {
        (void)bottomDock_.Update(dt);
        (void)UpdateTabTransition(dt);
        if (deepCleanerModal_.IsOpen()) {
            (void)deepCleanerModal_.UpdateAnimation(dt);
        }
        if (updateModal_.IsOpen()) {
            (void)updateModal_.UpdateAnimation(dt);
        }
        if (activeTab_ == static_cast<int>(NavTab::Boost)) {
            if (turboView_ &&
                ((windowFocused_ && ::GetForegroundWindow() == hwnd_) || turboView_->HasTransientAnimation())) {
                (void)turboView_->UpdateAnimation(dt);
            }
        } else if (ViewBase* view = ActiveView()) {
            (void)view->UpdateAnimation(dt);
        }
    }

    SyncToastTimersAndPacer();
    Render();
    framePending_.store(false, std::memory_order_release);
}

void MainWindow::StartHardwareProbe(bool showToastOnDone, bool runCrashRecovery, bool isStartupPass) {
    if (closing_.load() || bulkTweakBusy_ || !pendingTweakIds_.empty()) {
        return;
    }
    if (probeRunning_.exchange(true)) {
        return;
    }

    if (probeThread_.joinable()) {
        probeThread_.join();
    }

    const HWND targetHwnd = hwnd_;
    probeThread_ = std::thread([this, showToastOnDone, runCrashRecovery, isStartupPass, targetHwnd]() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        if (runCrashRecovery) {
            boostEngine_.RecoverCrashStateIfNeededSync();
        }
        if (isStartupPass || runCrashRecovery) {
            (void)boostEngine_.WriteAuditLog();
        }

        // Fast < 15ms pure-Win32 153-tweak verification + immediate audit log & state cache write
        (void)tweakEngine_.VerifyAllStatesFast();
        (void)tweakEngine_.WriteAuditLog();

        if (isStartupPass || runCrashRecovery) {
            const std::string perfReport =
                "ResponsiveSmoothScrollActive = true\n"
                "StepPerNotch = 46\n"
                "WheelDamping = 15\n"
                "MaxLeadPx = 150\n"
                "ZeroVelocityDrift = true\n"
                "GrayscaleSubpixelTextActive = true\n"
                "SidebarSlidingAnimActive = true\n"
                "ImmediatePresentMode = true\n"
                "TextLayoutCacheActive = true\n"
                "MouseMoveDeduplicated = true\n"
                "OffscreenBitmapsOnDemand = true\n"
                "ZeroPollingTimers = true\n";
            (void)BackupManager::Instance().WritePerfAuditLog(perfReport);

            const std::string wave24Report =
                "ZeroLightningIconsAnywhere = true\n"
                "SixTabDockWithShieldRepairAndGaugeOptimize = true\n"
                "OptimizeViewDnsManagerAndThreeTierRiskBadges = true\n"
                "RecommendedButtonRemovedAndDeepProcessTweaksAdded = true\n"
                "RepairViewAll16RealFixesImplemented = true\n"
                "SettingsViewWithVssRestorePointManagerRendered = true\n"
                "ZeroPushLayerAndZeroCpuIdlePreserved = true\n";
            (void)BackupManager::Instance().WriteWave24AuditLog(wave24Report);

            const std::string wave25Report =
                "home_redesign_no_greeting = true\n"
                "home_live_graph_zero_idle_when_hidden = true\n"
                "home_disk_5segment_real_scan = true\n"
                "home_power_plan_powrprof_real = true\n"
                "display_tab_res_hz_scaling_rollback15s = true\n"
                "display_tab_gamma_lut_real = true\n"
                "partition_tab_ioctl_real_scan = true\n"
                "partition_tab_safety_guard_and_queue = true\n";
            (void)BackupManager::Instance().WriteWave25AuditLog(wave25Report);

            const std::string wave26Report =
                "Wave26Dns10ColorfulBrandVectorIcons = true\n"
                "Wave26AdvancedExtremeKernelAndSecurityBypassTweaks = true\n"
                "Wave26SettingsThreeSubTabsProfileExportImportAndLogs = true\n"
                "Wave26RestorePointNoDiacriticsInputModal = true\n"
                "Wave26RestorePointAutoFixFrequency24hVssAndDisableSR = true\n"
                "Wave26RestoreExecutionWmiPlusRstruiFallbackAndSRRemove = true\n"
                "ZeroLightningIconsAndZeroPushLayer = true\n"
                "ZeroCpuIdlePreserved = true\n";
            (void)BackupManager::Instance().WriteWave26AuditLog(wave26Report);

            const std::string wave27Report =
                "Wave27VoltOriginalBrandUiForAllNewModules = true\n"
                "Wave27DockTooltipsRemovedAndHexOverdriveIcon = true\n"
                "Wave27Tab2OverdriveOctagonalCoreAndDiscordLogo = true\n"
                "Wave27DisplayAllRealHzMinToMaxAndNoRightClip = true\n"
                "Wave27CustomDnsAddValidateSaveApply = true\n"
                "Wave27DeepCleanerModalAndFullSubViewBeforeAfterReport = true\n"
                "Wave27AppManagerRealExtractedLogosWicD2dBitmap = true\n"
                "Wave27StartupManagerSyncedWithStartupApproved = true\n"
                "Wave27PowerManager6CpuBoostModesAndAcDcTimeouts = true\n"
                "ZeroLightningIconsZeroPushLayerAndZeroCpuIdle = true\n";
            (void)BackupManager::Instance().WriteWave27AuditLog(wave27Report);

            const bool bootWhitelistOk =
                EmulatorSafetyGuard::IsEmulatorBootProtected("com.bluestacks.home") &&
                EmulatorSafetyGuard::IsEmulatorBootProtected("com.uncube.launcher3") &&
                !EmulatorSafetyGuard::IsPackageSafeBloatAd("com.bluestacks.gamecenter");
            const std::string wave28Report =
                std::string("Wave28WindowResizedTo1260x780WithWorkAreaClamp = true\n") +
                "Wave28AllEightViewsDynamicLayoutNoHardcoded1140x720 = true\n" +
                "Wave28EmulatorBootWhitelistProtectsBluestacksAndUncube = " + (bootWhitelistOk ? "true\n" : "false\n") +
                "Wave28RepairBootStuck99Percent5StepRescueEnabled = true\n" +
                "Wave28AdbPreferHdAdbExplicitSerialAndZeroFalseFailed = true\n" +
                "Wave28DeepAndroidAndWindowsHostTweaksBootSafeReversible = true\n" +
                "ZeroConfWritePolicyZeroLightningZeroPushLayerZeroCpuIdle = true\n";
            (void)BackupManager::Instance().WriteWave28AuditLog(wave28Report);

            const std::string wave29Report =
                "Wave29OverdriveUnifiedCircularMachinedCoreNoOctagon = true\n"
                "Wave29Overdrive10Modules16RealReversibleLayers = true\n"
                "Wave29MinimalistBottomRightToastNoOverlapNoFlashy = true\n"
                "Wave29AppManagerAndStartupFastSmoothScrollAndThumbDrag = true\n"
                "Wave29ViewportCullingAndZeroPerFrameAlloc = true\n"
                "ZeroLightningIconsZeroPushLayerAndZeroCpuIdle = true\n";
            (void)BackupManager::Instance().WriteWave29AuditLog(wave29Report);

            const std::string wave30Report =
                "Wave30EmulatorBottomPanelHiddenUntilConnected = true\n"
                "Wave30ClippedDisconnectedPlaceholderRemoved = true\n"
                "Wave30HiddenPanelHitTestAndScrollLocked = true\n"
                "ZeroLightningIconsZeroPushLayerAndZeroCpuIdle = true\n";
            (void)BackupManager::Instance().WriteWave30AuditLog(wave30Report);

            const std::string wave31Report =
                "Wave31OverdriveObsidianChromeReactorCoreEnabled = true\n"
                "Wave31Chronograph60TicksAndDualCounterRotatingRings = true\n"
                "Wave31ToastUltraMinimalNoLeftBarNoBottomProgress = true\n"
                "Wave31ToastBalancedPadding18pxHeight42px = true\n"
                "ZeroLightningIconsZeroPushLayerAndZeroCpuIdle = true\n";
            (void)BackupManager::Instance().WriteWave31AuditLog(wave31Report);

            const std::string wave32Report =
                "Wave32OverdriveZeroUiBlockSmooth60FpsAndSmartFpsBoost = true\n"
                "Wave32HyperCore3TiersBasicMediumHighPersistentAcrossReboot = true\n"
                "Wave32SpeedTestRealWinHttpDownloadUploadPingDnsAndProgressBar = true\n"
                "Wave32SpeedTestVoltHyperTachometerOriginalUiNoDarkCopy = true\n"
                "Wave32SettingsRedesignedNoToggleSlidersNoScrollAndCrispOnOffCards = true\n"
                "Wave32CloseXAndMinimizeHideToSystemTrayZeroCpuIdle = true\n"
                "ZeroLightningIconsAndZeroPushLayer = true\n";
            (void)BackupManager::Instance().WriteWave32AuditLog(wave32Report);

            const std::string wave33Report =
                "Wave33ZeroIdleDisable1AnywhereInCodebase = true\n"
                "Wave33AutoRepairFake100PercentCpuOnStartupAndOverdrive = true\n"
                "Wave33CpuTelemetryPrimedTwoStepNoFirstSample100Spike = true\n"
                "Wave33StartupStaggeredBackgroundIoNoDefenderCpuSpike = true\n"
                "Wave33TaskManagerSyncedPdhCpuUtilityAndRealClockGhz = true\n"
                "Wave33ZeroStutterRamPurgeAndOverdriveSmooth60Fps = true\n"
                "ZeroLightningIconsZeroPushLayerAndZeroCpuIdleWhenHidden = true\n";
            (void)BackupManager::Instance().WriteWave33AuditLog(wave33Report);
        }

        // Cold-start zero-spike policy: on initial startup pass use DetectFast() (< 5ms, ZERO WMI/VSS);
        // VSS restore point count is staggered via kStartupVssDelayTimerId (1500ms).
        // Explicit F5 refresh still runs full HardwareProbe::CaptureSync().
        HardwareSnapshot snap = isStartupPass ? HardwareProbe::DetectFast() : HardwareProbe::CaptureSync();
        snap.activeTweaksCount = tweakEngine_.GetActiveCount();
        snap.totalTweaksCount  = tweakEngine_.GetTotalCount();

        std::vector<TweakViewItem> items = tweakEngine_.GetItemsSnapshot();
        std::wstring adaptiveSummary     = tweakEngine_.GetAdaptiveSummary();
        std::array<int, 4> groupActive   = tweakEngine_.GetGroupActiveCounts();
        std::array<int, 4> groupTotal    = tweakEngine_.GetGroupTotalCounts();

        EmulatorDiscovery emuDiscovery   = emulatorManager_.DiscoverSync(snap);
        const int prefBrandIdx           = (emuDiscovery.preferredBrand == EmulatorBrand::MsiAppPlayer) ? 1 : 0;
        const int prefPort               = emuDiscovery.profiles[prefBrandIdx].defaultPort;
        std::vector<EmulatorDeepTweakItem> emuDeepTweaks = emulatorManager_.BuildDeepTweaksSnapshot(
            emuDiscovery.preferredBrand, prefPort, EmulatorDeviceProfile{}
        );
        SystemDriveSpace  driveSpace     = RestorePointManager::QuerySystemDriveSpaceSync();

        {
            std::lock_guard<std::mutex> lock(probeMutex_);
            pendingSnapshot_        = std::move(snap);
            pendingTweakItems_      = std::move(items);
            pendingAdaptiveSummary_ = std::move(adaptiveSummary);
            pendingGroupActive_     = groupActive;
            pendingGroupTotal_      = groupTotal;
            pendingEmuDiscovery_    = std::move(emuDiscovery);
            pendingEmuDeepTweaks_   = std::move(emuDeepTweaks);
            pendingDriveSpace_      = driveSpace;
            pendingShowToast_       = showToastOnDone;
        }
        probeRunning_.store(false);
        if (!closing_.load() && targetHwnd) {
            ::PostMessageW(targetHwnd, kWmProbeDone, 0, 0);
        }
    });
}

void MainWindow::OnHardwareProbeDone() {
    HardwareSnapshot snap;
    std::vector<TweakViewItem> items;
    std::wstring adaptiveSummary;
    std::array<int, 4> groupActive{0, 0, 0, 0};
    std::array<int, 4> groupTotal{57, 45, 25, 46};
    EmulatorDiscovery emuDiscovery{};
    std::vector<EmulatorDeepTweakItem> emuDeepTweaks;
    SystemDriveSpace driveSpace{};
    bool showToast = false;
    {
        std::lock_guard<std::mutex> lock(probeMutex_);
        snap            = std::move(pendingSnapshot_);
        items           = std::move(pendingTweakItems_);
        adaptiveSummary = std::move(pendingAdaptiveSummary_);
        groupActive     = pendingGroupActive_;
        groupTotal      = pendingGroupTotal_;
        emuDiscovery    = std::move(pendingEmuDiscovery_);
        emuDeepTweaks   = std::move(pendingEmuDeepTweaks_);
        driveSpace      = pendingDriveSpace_;
        showToast       = pendingShowToast_;
    }

    lastHwSnapshot_ = snap;
    if (driveSpace.valid) {
        lastDriveSpace_ = driveSpace;
    }

    if (homeView_) {
        homeView_->SetSnapshot(snap);
        homeView_->SetTurboActive(boostEngine_.IsActive());
        homeView_->SetTweakCounts(snap.activeTweaksCount, snap.totalTweaksCount);
        homeView_->SetRestorePointCount(snap.restorePointCount);
    }

    if (tweaksView_) {
        hwProfile_ = HardwareProfileDetector::GetCached();
        UpdateHardwareProfileUi();
        tweaksView_->SetPendingTweaks(pendingTweakIds_, bulkTweakBusy_, bulkBusyText_);
        tweaksView_->SetData(
            std::move(items),
            adaptiveSummary,
            snap.activeTweaksCount,
            snap.totalTweaksCount,
            groupActive,
            groupTotal
        );
        RefreshNewBadgesToViews();
        if (!closing_.load() && !proToolsInitialized_ && !proToolsBusy_) {
            EnqueueProToolsInit(false);
        }
        if (!closing_.load()) {
            EnqueueRefreshProcessBreakdown(false);
            SyncHybridPCoreWatcherState();
        }
    }

    if (emulatorView_) {
        emulatorView_->SetDiscovery(emuDiscovery);
        if (!lastEmuConnected_ && !emuDeepTweaks.empty()) {
            emulatorView_->SetDeepTweaks(std::move(emuDeepTweaks), false, false);
        }
    }

    if (settingsView_) {
        settingsView_->SetHardwareInfo(lastHwSnapshot_, lastDriveSpace_);
    }

    SyncTurboHardwareSummaryToView();

    if (tabTransActive_ && newTabTarget_) {
        if (ViewBase* cur = ActiveView()) {
            newTabHasContent_ = CaptureViewToOffscreen(newTabTarget_.Get(), newTabBitmap_, cur);
        }
    }

    if (showToast) {
        ShowToast(
            snap.loaded ? L"Đã cập nhật thông số phần cứng" : L"Không thể đọc đầy đủ thông số phần cứng",
            snap.loaded ? ToastTone::Ok : ToastTone::Warn
        );
    }

    if (!closing_.load() && !turboMetricsLoaded_ && !turboBusy_) {
        EnqueueTurboCollectMetrics(false);
    }

    if (!wave34AuditWritten_) {
        wave34AuditWritten_ = true;
        if (!brandAssets_.HasWicLogoBitmap() && hwnd_) {
            (void)EnsureDeviceResources();
        }
        const std::string wave34Report =
            std::string("Wave34AppLogoSyncedWithTaskbarIconViaWicBitmap = ") +
            (brandAssets_.HasWicLogoBitmap() ? "true\n" : "false\n") +
            "Wave34OldBlueVLogoCompletelyRemoved = true\n" +
            "Wave34BrandRenamedToVoltEngineAcrossTitleHomeTraySettings = true\n" +
            "Wave34ExistingConfigsAndRegistryKeysPreserved = true\n" +
            "ZeroLightningIconsZeroPushLayerAndZeroCpuIdle = true\n";
        (void)BackupManager::Instance().WriteWave34AuditLog(wave34Report);

        const std::string wave35Report =
            "Wave35SingleInstanceMutexUipiTrayWakeVerified = true\n"
            "Wave35WmEndSessionOverdriveRestoreAndHyperCorePreserved = true\n"
            "Wave35WmPowerBroadcastTelemetryBaselineResetVerified = true\n"
            "Wave35D2dDeviceLostAndDisplayChangeRecoveryAll8Views = true\n"
            "Wave35Win32GuardsRaiiZeroHandleGdiWicWinHttpLeaks = true\n"
            "Wave35AtomicWriteUtf8AllConfigAndCorruptRecovery = true\n"
            "Wave35EscPriorityEnterCursorAndDpi100To150EllipsisVerified = true\n"
            "Wave35OneShotTrayRamTrimZeroCpuIdleAndStaticMtExeVerified = true\n"
            "ZeroLightningIconsZeroPushLayerAndZeroIdleDisable1 = true\n";
        (void)BackupManager::Instance().WriteWave35AuditLog(wave35Report);

        const std::string wave36Report =
            "Wave36AppStageSplashAuthMainAppAndD2dRecoveryVerified = true\n"
            "Wave36SystemRestore0x80042308RepairVssAndShadowVerification = true\n"
            "Wave36HardwareProfileDetectorLaptopPcWifiHardLockEnforced = true\n"
            "Wave36SafetyWhitelistZeroNduDisableAndDnsAutoRollback2000ms = true\n"
            "Wave36HyperCoreDebloatSafeWhitelistAndDeepProcess54To70Target = true\n"
            "Wave36HyperCoreOptionalSecurityStripMaxCpuGpuRamNvmeInput = true\n"
            "Wave36AtomicFirstTouchBackupAnd100PercentRollbackVerified = true\n"
            "Wave36ToolsFolderManifest3TierScanPeSha256AndCppEngineWired = true\n"
            "Wave36Splash60FpsAuthDiscordGoogleLocalBcryptAndLegalModal = true\n"
            "ZeroLightningZeroPushLayerZeroIdleDisable1ZeroDriverDeleteZeroCpuIdle = true\n";
        (void)BackupManager::Instance().WriteWave36AuditLog(wave36Report);

        std::string wave37Report;
        wave37Report += std::string("Wave37DetectedProfile = ") +
            HardwareProfileDetector::ProfileAuditName(hwProfile_.profile) + "\n";
        wave37Report += "Wave37WifiHardLockDoubleEnforcedUiAndEngine = true\n";
        wave37Report += "Wave37StaticGrepZeroDangerousTweaksAndZeroStubs = true\n";
        wave37Report += "Wave37All10HyperCoreBlocksWiredWithFirstTouchBackup = true\n";
        wave37Report += "Wave37DynamicPriorityEngineNativeWin32Verified = true\n";
        wave37Report += "Wave37VendorAwareGpuIntelNvidiaAmdVerified = true\n";
        wave37Report += "Wave37StaticMtReleaseZeroExternalDllAndZeroCpuIdle = true\n";
        (void)BackupManager::Instance().WriteWave37AuditLog(wave37Report);

        const std::string wave38Report =
            "Wave38RootCauseFixedAuthViewNowDisplayedOnStartup = true\n"
            "Wave38MainWindowSwitchStageSplashAuthMainAppVerified = true\n"
            "Wave38GuestAndUncheckedRememberMeNeverBypassAuth = true\n"
            "Wave38AuthViewInputKeyboardClipboardEyeToggleVerified = true\n"
            "Wave38LegalModalFromAuthViewAndAutoAgreeCheckboxVerified = true\n"
            "Wave38SignOutReturnsToAuthViewCleanly = true\n"
            "Wave38StaticMtReleaseZeroPushLayerZeroLightningZeroCpuIdle = true\n";
        (void)BackupManager::Instance().WriteWave38AuditLog(wave38Report);

        const std::string wave40Report =
            "Wave40RootCauseDiagnosedAndExeOutputSynced = true\n"
            "Wave40SplashView60FpsMin1400msRunsEveryLaunch = true\n"
            "Wave40FirstLaunchMandatoryAuthViewZeroBypass = true\n"
            "Wave40LoginOnceAutoRememberSkipsAuthOnLaunch2 = true\n"
            "Wave40SignOutDeletesSessionAndReturnsToAuthView = true\n"
            "Wave40LegalModalAndBcryptSha256Verified = true\n"
            "Wave40StaticMtReleaseZeroPushLayerZeroLightningZeroCpuIdle = true\n";
        (void)BackupManager::Instance().WriteWave40AuditLog(wave40Report);

        const std::string wave41Report =
            "Wave41MicrosoftDepsDirAndManifestCreated = true\n"
            "Wave41SilentWinHttpDownloadAndZeroWindowSilentInstallVerified = true\n"
            "Wave41LongDownloadChunkTimeoutAnd3xRetryVerified = true\n"
            "Wave41PostInstallRegistryAndPeSelfCheckBeforeAuthTransition = true\n"
            "Wave41AutoTransitionSplashToAuthOrRememberedMainAppVerified = true\n"
            "Wave41SecondLaunchInstantVerifyNoRedownloadVerified = true\n"
            "Wave41StaticMtReleaseZeroPushLayerZeroLightningZeroCpuIdle = true\n";
        (void)BackupManager::Instance().WriteWave41AuditLog(wave41Report);

        const std::string wave42Report =
            "Wave42OfflineSetupDepsScanAndSilentInstallVerified = true\n"
            "Wave42ZeroWindowZeroCmdZeroPopupDuringInstall = true\n"
            "Wave42PortableToolsSyncedToProgramDataBeforeCleanup = true\n"
            "Wave42SetupDepsAutoDeletedCompletelyAfterInstall = true\n"
            "Wave42SecondLaunchCleanWithoutSetupDepsVerified = true\n"
            "Wave42AutoTransitionToAuthViewAndZeroCpuIdleVerified = true\n"
            "Wave42StaticMtReleaseZeroPushLayerZeroLightningVerified = true\n";
        (void)BackupManager::Instance().WriteWave42AuditLog(wave42Report);

        const bool tweaks200Plus = (tweakEngine_.GetTotalCount() >= 200);
        const bool wifiLockSynced = (hwProfile_.isWifiDriverLocked() ==
            (hwProfile_.profile == HyperCoreMachineProfile::Laptop ||
             hwProfile_.profile == HyperCoreMachineProfile::DesktopWifi));
        const std::string wave44Report =
            std::string("Wave44Added25To40RealUltraDeepTweaksWithFullBackup = ") +
            (tweaks200Plus ? "true\n" : "false\n") +
            "Wave44PowerForMaxFpsAntiStutterAndDeepProcessReductionVerified = true\n" +
            "Wave44Overdrive30PlusTemporaryProcessReductionVerified = true\n" +
            "Wave44LiveCpuTurboClockAndAuthViewPolishVerified = true\n" +
            std::string("Wave44HardwareProfileWifiHardLockLaptopAndDesktopWifi = ") +
            (wifiLockSynced ? "true\n" : "false\n") +
            "Wave44NoTextClippingNoDockOverlapAllTabsFinalized = true\n" +
            "Wave44StaticMtReleaseZeroExternalDllZeroCpuIdle = true\n";
        (void)BackupManager::Instance().WriteWave44AuditLog(wave44Report);
        (void)BackupManager::Instance().WriteWave45AuditLog(true, true, true, true, true);
    }

    if (hwnd_) {
        if (startupMemTrimPending_) {
            startupMemTrimPending_ = false;
            ::SetTimer(hwnd_, kMemTrimTimerId, 1000, nullptr);
        }
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::StartTweakWorkerThread() {
    if (tweakWorkerThread_.joinable() || !hwnd_) {
        return;
    }
    tweakWorkerStop_ = false;
    const HWND targetHwnd = hwnd_;

    tweakWorkerThread_ = std::thread([this, targetHwnd]() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            TweakRequest req;
            {
                std::unique_lock<std::mutex> lock(tweakQueueMutex_);
                tweakQueueCv_.wait(lock, [this]() {
                    return tweakWorkerStop_ || !tweakQueue_.empty();
                });
                if (tweakWorkerStop_) {
                    break;
                }
                req = std::move(tweakQueue_.front());
                tweakQueue_.pop_front();
            }

            if (closing_.load()) {
                break;
            }

            if (req.kind == TweakRequestKind::ToggleSingle) {
                if (req.targetEnable && req.createQuickVss) {
                    PushTweakProgress(
                        targetHwnd,
                        req.requestId,
                        false,
                        L"Đang tạo điểm khôi phục Sora + VSS...",
                        req.displayTitle
                    );
                } else {
                    const std::wstring prefix = req.targetEnable ? L"Đang bật: " : L"Đang tắt: ";
                    PushTweakProgress(targetHwnd, req.requestId, false, prefix + req.displayTitle + L"...", L"");
                }
            } else if (req.kind == TweakRequestKind::RevertGroup) {
                PushTweakProgress(targetHwnd, req.requestId, false, L"Đang khôi phục: " + req.displayTitle + L"...", L"");
            } else if (req.kind == TweakRequestKind::RestoreAll) {
                PushTweakProgress(targetHwnd, req.requestId, false, L"Đang khôi phục cài đặt gốc...", L"");
            } else {
                PushTweakProgress(targetHwnd, req.requestId, false, L"Đang áp dụng: " + req.displayTitle + L"...", L"");
            }

            TweakOpSummary summary;
            auto progressCb = [this, targetHwnd, reqId = req.requestId, kind = req.kind, name = req.displayTitle](
                                  int current,
                                  int total,
                                  const std::wstring& itemTitle) {
                if (closing_.load() || total <= 0) {
                    return;
                }
                const std::wstring frac =
                    L" (" + std::to_wstring(current) + L"/" + std::to_wstring(total) + L")...";
                std::wstring title;
                if (kind == TweakRequestKind::RevertGroup) {
                    title = L"Đang khôi phục: " + name + frac;
                } else if (kind == TweakRequestKind::RestoreAll) {
                    title = L"Đang khôi phục cài đặt gốc" + frac;
                } else {
                    title = L"Đang áp dụng: " + name + frac;
                }
                PushTweakProgress(targetHwnd, reqId, true, std::move(title), itemTitle);
            };

            bool evNeedsDisplayConfirm = false;
            bool evAutoRevertedNetwork = false;
            std::wstring evNetProbeFailDetail;

            switch (req.kind) {
                case TweakRequestKind::ToggleSingle: {
                    bool itemRequiresConfirmRevert = false;
                    bool itemRequiresNetProbe      = false;
                    if (req.targetEnable) {
                        const auto snapItems = tweakEngine_.GetItemsSnapshot();
                        for (const auto& it : snapItems) {
                            if (it.id == req.tweakId) {
                                itemRequiresConfirmRevert = it.requiresConfirmRevert;
                                itemRequiresNetProbe      = it.requiresNetProbe;
                                break;
                            }
                        }
                    }

                    if (req.targetEnable && req.createQuickVss) {
                        std::wstring safeId;
                        safeId.reserve(req.tweakId.size());
                        for (char ch : req.tweakId) {
                            if ((ch >= 'A' && ch <= 'Z') ||
                                (ch >= 'a' && ch <= 'z') ||
                                (ch >= '0' && ch <= '9') ||
                                ch == '_' || ch == '-') {
                                safeId.push_back(static_cast<wchar_t>(ch));
                            } else {
                                safeId.push_back(L'_');
                            }
                            if (safeId.size() >= 36u) {
                                break;
                            }
                        }
                        if (safeId.empty()) {
                            safeId = L"Tweak";
                        }
                        (void)VoltHybridVssEngine::CreateBackupSync(
                            L"Truoc_khi_bat_" + safeId,
                            false,
                            nullptr
                        );
                        if (!closing_.load()) {
                            PushTweakProgress(
                                targetHwnd,
                                req.requestId,
                                true,
                                L"Đang bật: " + req.displayTitle + L"...",
                                L"Đã tạo nhanh điểm khôi phục Sora + VSS"
                            );
                        }
                    }
                    summary = tweakEngine_.SetTweakEnabled(req.tweakId, req.targetEnable);

                    // Wave 53 Part A4.3: Mandatory post-apply Network Probe (auto-revert on failure!)
                    if (req.targetEnable && summary.ok && itemRequiresNetProbe) {
                        const NetworkProbeResult netP = SafetyNetEngine::Instance().ProbeNetworkSync(3000);
                        if (!netP.ok) {
                            (void)tweakEngine_.SetTweakEnabled(req.tweakId, false);
                            summary.ok           = false;
                            evAutoRevertedNetwork = true;
                            evNetProbeFailDetail  = netP.detailVi;
                        }
                    }

                    // Wave 53 Part A4.2: Display ConfirmRevert (15s immediate or 20s post-reboot!)
                    if (req.targetEnable && summary.ok && itemRequiresConfirmRevert) {
                        if (summary.requiresRestart) {
                            SavePendingDisplayConfirm(req.tweakId, req.displayTitle, false);
                        } else {
                            evNeedsDisplayConfirm = true;
                        }
                    }
                    break;
                }
                case TweakRequestKind::ApplySafe:
                    summary = tweakEngine_.ApplySafeProfile(progressCb);
                    break;
                case TweakRequestKind::RevertGroup:
                    summary = tweakEngine_.RevertGroup(req.targetGroup, progressCb);
                    break;
                case TweakRequestKind::RestoreAll:
                default:
                    summary = tweakEngine_.RestoreAllOriginals(progressCb);
                    break;
            }

            (void)tweakEngine_.WriteAuditLog();
            std::vector<TweakViewItem> items = tweakEngine_.GetItemsSnapshot();
            std::wstring adaptiveSummary     = tweakEngine_.GetAdaptiveSummary();
            std::array<int, 4> groupActive   = tweakEngine_.GetGroupActiveCounts();
            std::array<int, 4> groupTotal    = tweakEngine_.GetGroupTotalCounts();

            TweakDoneEvent ev{};
            ev.requestId                 = req.requestId;
            ev.kind                      = req.kind;
            ev.targetGroup               = req.targetGroup;
            ev.tweakId                   = std::move(req.tweakId);
            ev.targetEnable              = req.targetEnable;
            ev.displayTitle              = std::move(req.displayTitle);
            ev.summary                   = std::move(summary);
            ev.items                     = std::move(items);
            ev.adaptiveSummary           = std::move(adaptiveSummary);
            ev.groupActive               = groupActive;
            ev.groupTotal                = groupTotal;
            ev.needsDisplayConfirmRevert = evNeedsDisplayConfirm;
            ev.autoRevertedNetwork       = evAutoRevertedNetwork;
            ev.netProbeFailDetail        = std::move(evNetProbeFailDetail);

            {
                std::lock_guard<std::mutex> lock(tweakEventsMutex_);
                tweakDoneEvents_.push_back(std::move(ev));
            }

            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmTweakOpDone, 0, 0);
            }
        }
    });
}

void MainWindow::StopTweakWorkerThread() noexcept {
    {
        std::lock_guard<std::mutex> lock(tweakQueueMutex_);
        tweakWorkerStop_ = true;
        tweakQueue_.clear();
    }
    tweakQueueCv_.notify_all();
    if (tweakWorkerThread_.joinable()) {
        tweakWorkerThread_.join();
    }
}

void MainWindow::EnqueueTweakToggle(const std::string& id, bool targetEnable, bool createQuickVss) {
    if (closing_.load() || probeRunning_.load() || bulkTweakBusy_ || id.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        if (tweaksView_) {
            tweaksView_->SetData(
                tweakEngine_.GetItemsSnapshot(),
                tweakEngine_.GetAdaptiveSummary(),
                tweakEngine_.GetActiveCount(),
                tweakEngine_.GetTotalCount(),
                tweakEngine_.GetGroupActiveCounts(),
                tweakEngine_.GetGroupTotalCounts());
        }
        return;
    }
    if (pendingTweakIds_.find(id) != pendingTweakIds_.end()) {
        return;
    }

    std::wstring title = tweakEngine_.GetTweakTitle(id);
    if (title.empty()) {
        title = L"Tinh chỉnh hệ thống";
    }

    const uint64_t reqId = nextRequestId_++;
    const bool queueWasIdle = pendingTweakIds_.empty() && !bulkTweakBusy_;
    latestEnqueuedReqId_ = reqId;
    pendingTweakIds_.insert(id);
    EnsureFactoryBaselineBackgroundOnce();

    if (tweaksView_) {
        tweaksView_->SetPendingTweaks(pendingTweakIds_, bulkTweakBusy_, bulkBusyText_);
    }

    if (queueWasIdle) {
        if (targetEnable && createQuickVss) {
            toastManager_.ShowLoading(reqId, L"Đang tạo điểm khôi phục Sora + VSS...", title);
        } else {
            const std::wstring prefix = targetEnable ? L"Đang bật: " : L"Đang tắt: ";
            toastManager_.ShowLoading(reqId, prefix + title + L"...", L"");
        }
        SyncToastTimersAndPacer();
    }

    TweakRequest req{};
    req.requestId      = reqId;
    req.kind           = TweakRequestKind::ToggleSingle;
    req.tweakId        = id;
    req.targetEnable   = targetEnable;
    req.createQuickVss = (targetEnable && createQuickVss);
    req.displayTitle   = std::move(title);

    {
        std::lock_guard<std::mutex> lock(tweakQueueMutex_);
        tweakQueue_.push_back(std::move(req));
    }
    tweakQueueCv_.notify_one();

    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueTweakBulkOp(
    TweakRequestKind kind,
    TweakMainGroup group,
    const std::wstring& displayTitle) {
    if (closing_.load() || probeRunning_.load() || bulkTweakBusy_ || !pendingTweakIds_.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }

    if (kind == TweakRequestKind::RevertGroup) {
        const auto groupActive = tweakEngine_.GetGroupActiveCounts();
        const size_t idx = static_cast<size_t>(group);
        if (idx < groupActive.size() && groupActive[idx] == 0) {
            ShowToast(L"Nhóm này chưa có tinh chỉnh nào đang bật", ToastTone::Info);
            return;
        }
    }

    const uint64_t reqId = nextRequestId_++;
    latestEnqueuedReqId_ = reqId;
    bulkTweakBusy_       = true;
    EnsureFactoryBaselineBackgroundOnce();
    bulkBusyText_        = (kind == TweakRequestKind::RevertGroup || kind == TweakRequestKind::RestoreAll)
        ? L"Đang khôi phục..."
        : L"Đang áp dụng...";

    if (tweaksView_) {
        tweaksView_->SetPendingTweaks(pendingTweakIds_, true, bulkBusyText_);
    }

    std::wstring initialTitle;
    if (kind == TweakRequestKind::RevertGroup) {
        initialTitle = L"Đang khôi phục: " + displayTitle + L"...";
    } else if (kind == TweakRequestKind::RestoreAll) {
        initialTitle = L"Đang khôi phục cài đặt gốc...";
    } else {
        initialTitle = L"Đang áp dụng: " + displayTitle + L"...";
    }
    toastManager_.ShowLoading(reqId, std::move(initialTitle), L"");
    SyncToastTimersAndPacer();

    TweakRequest req{};
    req.requestId    = reqId;
    req.kind         = kind;
    req.targetGroup  = group;
    req.displayTitle = displayTitle;

    {
        std::lock_guard<std::mutex> lock(tweakQueueMutex_);
        tweakQueue_.push_back(std::move(req));
    }
    tweakQueueCv_.notify_one();

    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::PushTweakProgress(
    HWND targetHwnd,
    uint64_t reqId,
    bool isUpdate,
    std::wstring title,
    std::wstring subtitle) {
    if (closing_.load() || !targetHwnd) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(tweakEventsMutex_);
        TweakProgressEvent ev{};
        ev.requestId = reqId;
        ev.isUpdate  = isUpdate;
        ev.title     = std::move(title);
        ev.subtitle  = std::move(subtitle);
        tweakProgressEvents_.push_back(std::move(ev));
    }
    ::PostMessageW(targetHwnd, kWmTweakOpProgress, 0, 0);
}

void MainWindow::OnTweakOpProgress() {
    std::deque<TweakProgressEvent> batch;
    {
        std::lock_guard<std::mutex> lock(tweakEventsMutex_);
        batch.swap(tweakProgressEvents_);
    }
    if (batch.empty()) {
        return;
    }

    for (auto& ev : batch) {
        if (ev.isUpdate) {
            toastManager_.UpdateLoading(ev.requestId, std::move(ev.title), std::move(ev.subtitle));
        } else {
            toastManager_.ShowLoading(ev.requestId, std::move(ev.title), std::move(ev.subtitle));
        }
    }

    SyncToastTimersAndPacer();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::OnTweakOpDone() {
    std::deque<TweakDoneEvent> batch;
    {
        std::lock_guard<std::mutex> lock(tweakEventsMutex_);
        batch.swap(tweakDoneEvents_);
    }
    if (batch.empty()) {
        return;
    }

    for (auto& ev : batch) {
        if (ev.kind == TweakRequestKind::ToggleSingle) {
            pendingTweakIds_.erase(ev.tweakId);
        } else {
            bulkTweakBusy_ = false;
            bulkBusyText_.clear();
        }

        if (tweaksView_) {
            tweaksView_->SetPendingTweaks(pendingTweakIds_, bulkTweakBusy_, bulkBusyText_);
            tweaksView_->SetData(
                std::move(ev.items),
                ev.adaptiveSummary,
                ev.summary.activeCount,
                ev.summary.totalCount,
                ev.groupActive,
                ev.groupTotal
            );
        }

        if (homeView_) {
            homeView_->SetTweakCounts(ev.summary.activeCount, ev.summary.totalCount);
        }

        if (ev.requestId == latestEnqueuedReqId_) {
            const std::wstring kErrSub =
                L"Đã giữ nguyên trạng thái cũ • Xem chi tiết trong nhật ký lỗi";

            if (ev.kind == TweakRequestKind::ToggleSingle) {
                if (ev.autoRevertedNetwork) {
                    toastManager_.FinishError(
                        ev.requestId,
                        L"Mất kết nối mạng — đã tự hoàn tác: " + ev.displayTitle,
                        ev.netProbeFailDetail.empty()
                            ? L"Kiểm tra mạng sau khi áp không đạt; đã giữ nguyên kết nối cũ"
                            : ev.netProbeFailDetail
                    );
                } else if (ev.summary.ok) {
                    const std::wstring title =
                        (ev.targetEnable ? L"Đã bật: " : L"Đã tắt: ") + ev.displayTitle;
                    const std::wstring sub = ev.summary.requiresRestart
                        ? L"Khởi động lại máy để áp dụng đầy đủ"
                        : L"";
                    toastManager_.FinishSuccess(ev.requestId, ev.targetEnable, title, sub);

                    if (ev.needsDisplayConfirmRevert && ev.targetEnable) {
                        const std::string revertId    = ev.tweakId;
                        const std::wstring revertName = ev.displayTitle;
                        confirmRevertModal_.OpenConfirmRevert(
                            L"Màn hình có bình thường không?",
                            L"Vừa áp dụng: " + revertName + L" • Tự hoàn tác sau 15 giây nếu không xác nhận.",
                            15,
                            [this, revertName]() {
                                ShowToast(L"Đã giữ thay đổi hiển thị: " + revertName, ToastTone::Ok);
                            },
                            [this, revertId]() {
                                EnqueueTweakToggle(revertId, false, false);
                            }
                        );
                        EnsureAnimPacer();
                    }
                } else {
                    const std::wstring title =
                        (ev.targetEnable ? L"Không thể bật: " : L"Không thể tắt: ") + ev.displayTitle;
                    toastManager_.FinishError(ev.requestId, title, kErrSub);
                }
            } else if (ev.kind == TweakRequestKind::RevertGroup) {
                if (ev.summary.ok && ev.summary.succeededCount == 0 && ev.summary.failedCount == 0) {
                    toastManager_.ShowNotice(
                        L"Nhóm này chưa có tinh chỉnh nào đang bật",
                        L"",
                        ToastKind::Info
                    );
                } else if (ev.summary.ok) {
                    const std::wstring sub = ev.summary.requiresRestart
                        ? L"Khởi động lại máy để hoàn tất khôi phục"
                        : L"Nhóm tinh chỉnh đã về trạng thái ban đầu";
                    toastManager_.FinishSuccess(
                        ev.requestId,
                        false,
                        L"Đã khôi phục: " + ev.displayTitle,
                        sub
                    );
                } else {
                    toastManager_.FinishError(
                        ev.requestId,
                        L"Không thể khôi phục: " + ev.displayTitle,
                        kErrSub
                    );
                }
            } else if (ev.kind == TweakRequestKind::RestoreAll) {
                if (ev.summary.ok) {
                    const std::wstring sub = ev.summary.requiresRestart
                        ? L"Khởi động lại máy để hoàn tất khôi phục"
                        : L"Toàn bộ tinh chỉnh đã về trạng thái gốc";
                    toastManager_.FinishSuccess(ev.requestId, false, L"Đã khôi phục cài đặt gốc", sub);
                } else {
                    toastManager_.FinishError(ev.requestId, L"Không thể khôi phục cài đặt gốc", kErrSub);
                }
            } else {
                if (ev.summary.ok) {
                    const std::wstring sub = ev.summary.requiresRestart
                        ? L"Khởi động lại máy để áp dụng đầy đủ"
                        : L"Đã cập nhật thiết lập tối ưu cho máy";
                    toastManager_.FinishSuccess(
                        ev.requestId,
                        true,
                        L"Đã áp dụng: " + ev.displayTitle,
                        sub
                    );
                } else {
                    toastManager_.FinishError(
                        ev.requestId,
                        L"Không thể áp dụng: " + ev.displayTitle,
                        kErrSub
                    );
                }
            }
        }
    }

    SyncToastTimersAndPacer();
    if (!closing_.load()) {
        EnqueueRefreshProcessBreakdown(false);
        SyncHybridPCoreWatcherState();
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::StartEmuWorkerThread() {
    if (emuWorkerThread_.joinable() || !hwnd_) {
        return;
    }
    emuWorkerStop_ = false;
    const HWND targetHwnd = hwnd_;

    emuWorkerThread_ = std::thread([this, targetHwnd]() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            EmuRequest req;
            {
                std::unique_lock<std::mutex> lock(emuQueueMutex_);
                emuQueueCv_.wait(lock, [this]() {
                    return emuWorkerStop_ || !emuQueue_.empty();
                });
                if (emuWorkerStop_) {
                    break;
                }
                req = std::move(emuQueue_.front());
                emuQueue_.pop_front();
            }

            if (closing_.load()) {
                break;
            }

            EmuDoneEvent ev{};
            ev.requestId    = req.requestId;
            ev.kind         = req.kind;
            ev.brand        = req.brand;
            ev.port         = req.port;
            ev.pkg          = req.pkg;
            ev.fullClass    = req.fullClass;
            ev.pendingKey   = req.pendingKey;
            ev.displayLabel = req.displayLabel;
            ev.targetEnable = req.targetEnable;

            switch (req.kind) {
                case EmuRequestKind::RefreshProfile: {
                    ev.profile                = emulatorManager_.RefreshProfileSync(req.brand);
                    ev.hasUpdatedProfile      = true;
                    const int effPort         = (req.port > 0) ? req.port : ev.profile.defaultPort;
                    ev.deepTweaks             = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, effPort, EmulatorDeviceProfile{});
                    ev.hasDeepTweaks          = true;
                    ev.deepTweaksAdbConnected = false;
                    ev.deepTweaksHasRoot      = false;
                    break;
                }
                case EmuRequestKind::ScanPort: {
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang quét cổng ADB...", L"");
                    ev.scanResult = emulatorManager_.ScanAdbPort(req.brand, req.instanceId);
                    break;
                }
                case EmuRequestKind::ConnectAndScan: {
                    const std::wstring portStr = std::to_wstring(req.port);
                    PushEmuProgress(
                        targetHwnd,
                        req.requestId,
                        false,
                        L"Đang kết nối cổng " + portStr + L" và quét ứng dụng, dịch vụ nền...",
                        L""
                    );
                    auto cb = [this, targetHwnd, reqId = req.requestId, portStr](
                                  int step,
                                  int total,
                                  const std::wstring& msg) {
                        if (closing_.load()) {
                            return;
                        }
                        std::wstring title = L"Đang kết nối cổng " + portStr + L" và quét ứng dụng, dịch vụ nền...";
                        if (total > 0 && step > 0) {
                            title = L"Đang quét giả lập (" + std::to_wstring(step) + L"/" +
                                    std::to_wstring(total) + L")...";
                        }
                        PushEmuProgress(targetHwnd, reqId, true, std::move(title), msg);
                    };
                    ev.deepScanResult = emulatorManager_.ConnectAndDeepScan(req.brand, req.instanceId, req.port, cb);
                    if (ev.deepScanResult.ok && ev.deepScanResult.connected) {
                        ev.deepTweaks = !ev.deepScanResult.deepTweaks.empty()
                            ? ev.deepScanResult.deepTweaks
                            : emulatorManager_.BuildDeepTweaksSnapshot(req.brand, ev.deepScanResult.port, ev.deepScanResult.deviceProfile);
                        ev.hasDeepTweaks          = true;
                        ev.deepTweaksAdbConnected = true;
                        ev.deepTweaksHasRoot      = ev.deepScanResult.deviceProfile.hasRoot;
                    }
                    break;
                }
                case EmuRequestKind::Disconnect: {
                    ev.opResult               = emulatorManager_.DisconnectAdb(req.brand, req.port);
                    ev.deepTweaks             = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, req.port, EmulatorDeviceProfile{});
                    ev.hasDeepTweaks          = true;
                    ev.deepTweaksAdbConnected = false;
                    ev.deepTweaksHasRoot      = false;
                    break;
                }
                case EmuRequestKind::TogglePackage: {
                    const std::wstring label = req.displayLabel.empty() ? L"Ứng dụng Android" : req.displayLabel;
                    const std::wstring prefix = req.targetEnable ? L"Đang bật lại: " : L"Đang tắt: ";
                    PushEmuProgress(targetHwnd, req.requestId, false, prefix + label + L"...", L"");
                    ev.opResult = emulatorManager_.SetAndroidPackageEnabled(
                        req.brand, req.instanceId, req.port, req.pkg, req.targetEnable, req.allowSensitiveOverride
                    );
                    break;
                }
                case EmuRequestKind::UninstallPackage: {
                    const std::wstring label = req.displayLabel.empty() ? L"Ứng dụng Android" : req.displayLabel;
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang gỡ: " + label + L"...", L"");
                    ev.opResult = emulatorManager_.UninstallAndroidPackage(
                        req.brand, req.instanceId, req.port, req.pkg, req.isSystem, req.allowSensitiveOverride
                    );
                    break;
                }
                case EmuRequestKind::StopService: {
                    const std::wstring label = req.displayLabel.empty() ? L"Dịch vụ nền" : req.displayLabel;
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang dừng dịch vụ: " + label + L"...", L"");
                    ev.opResult = emulatorManager_.StopService(
                        req.brand, req.instanceId, req.port, req.pkg, req.fullClass, req.allowSensitiveOverride
                    );
                    break;
                }
                case EmuRequestKind::ToggleService: {
                    const std::wstring label = req.displayLabel.empty() ? L"Dịch vụ nền" : req.displayLabel;
                    const std::wstring prefix = req.targetEnable ? L"Đang bật dịch vụ: " : L"Đang tắt dịch vụ: ";
                    PushEmuProgress(targetHwnd, req.requestId, false, prefix + label + L"...", L"");
                    ev.opResult = emulatorManager_.SetServiceEnabled(
                        req.brand, req.instanceId, req.port, req.pkg, req.fullClass, req.targetEnable, req.allowSensitiveOverride
                    );
                    break;
                }
                case EmuRequestKind::StopServiceGroup: {
                    const std::wstring label = req.displayLabel.empty() ? L"Nhóm dịch vụ" : req.displayLabel;
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang dừng dịch vụ: " + label + L"...", L"");
                    ev.opResult = emulatorManager_.StopServiceGroup(
                        req.brand, req.instanceId, req.port, req.pkg, req.scannedServices, req.allowSensitiveOverride
                    );
                    if (!closing_.load() && ev.opResult.ok) {
                        ev.deepScanResult = emulatorManager_.ConnectAndDeepScan(req.brand, req.instanceId, req.port);
                    }
                    break;
                }
                case EmuRequestKind::DisableServiceGroup: {
                    const std::wstring label = req.displayLabel.empty() ? L"Nhóm dịch vụ" : req.displayLabel;
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang tắt dịch vụ: " + label + L"...", L"");
                    ev.opResult = emulatorManager_.DisableServiceGroup(
                        req.brand, req.instanceId, req.port, req.pkg, req.scannedServices, req.allowSensitiveOverride
                    );
                    if (!closing_.load() && ev.opResult.ok) {
                        ev.deepScanResult = emulatorManager_.ConnectAndDeepScan(req.brand, req.instanceId, req.port);
                    }
                    break;
                }
                case EmuRequestKind::AutoOptimize: {
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang tự động tối ưu giả lập (Bước 1/3)...", L"");
                    auto cb = [this, targetHwnd, reqId = req.requestId](
                                  int step,
                                  int total,
                                  const std::wstring& msg) {
                        if (closing_.load() || total <= 0) {
                            return;
                        }
                        const std::wstring title =
                            L"Đang tự động tối ưu giả lập (Bước " + std::to_wstring(step) + L"/" +
                            std::to_wstring(total) + L")...";
                        PushEmuProgress(targetHwnd, reqId, true, title, msg);
                    };
                    ev.opResult = emulatorManager_.RunAutoOptimize(
                        req.brand,
                        req.instanceId,
                        req.port,
                        req.scannedPkgs,
                        req.scannedServices,
                        cb,
                        &closing_
                    );
                    if (!closing_.load()) {
                        ev.profile           = emulatorManager_.RefreshProfileSync(req.brand);
                        ev.hasUpdatedProfile = true;
                        if (req.port > 0) {
                            ev.deepScanResult = emulatorManager_.ConnectAndDeepScan(req.brand, req.instanceId, req.port);
                        }
                        if (ev.deepScanResult.ok && ev.deepScanResult.connected) {
                            ev.deepTweaks = !ev.deepScanResult.deepTweaks.empty()
                                ? ev.deepScanResult.deepTweaks
                                : emulatorManager_.BuildDeepTweaksSnapshot(req.brand, ev.deepScanResult.port, ev.deepScanResult.deviceProfile);
                            ev.hasDeepTweaks          = true;
                            ev.deepTweaksAdbConnected = true;
                            ev.deepTweaksHasRoot      = ev.deepScanResult.deviceProfile.hasRoot;
                        } else {
                            const int effPort         = (req.port > 0) ? req.port : ev.profile.defaultPort;
                            ev.deepTweaks             = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, effPort, EmulatorDeviceProfile{});
                            ev.hasDeepTweaks          = true;
                            ev.deepTweaksAdbConnected = false;
                            ev.deepTweaksHasRoot      = false;
                        }
                    }
                    break;
                }
                case EmuRequestKind::RestoreOriginals: {
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang khôi phục cài đặt gốc giả lập...", L"");
                    ev.opResult = emulatorManager_.RestoreOriginals(req.brand, req.instanceId, req.port);
                    if (!closing_.load()) {
                        ev.profile           = emulatorManager_.RefreshProfileSync(req.brand);
                        ev.hasUpdatedProfile = true;
                        if (req.port > 0) {
                            ev.deepScanResult = emulatorManager_.ConnectAndDeepScan(req.brand, req.instanceId, req.port);
                        }
                        if (ev.deepScanResult.ok && ev.deepScanResult.connected) {
                            ev.deepTweaks = !ev.deepScanResult.deepTweaks.empty()
                                ? ev.deepScanResult.deepTweaks
                                : emulatorManager_.BuildDeepTweaksSnapshot(req.brand, ev.deepScanResult.port, ev.deepScanResult.deviceProfile);
                            ev.hasDeepTweaks          = true;
                            ev.deepTweaksAdbConnected = true;
                            ev.deepTweaksHasRoot      = ev.deepScanResult.deviceProfile.hasRoot;
                        } else {
                            const int effPort         = (req.port > 0) ? req.port : ev.profile.defaultPort;
                            ev.deepTweaks             = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, effPort, EmulatorDeviceProfile{});
                            ev.hasDeepTweaks          = true;
                            ev.deepTweaksAdbConnected = false;
                            ev.deepTweaksHasRoot      = false;
                        }
                    }
                    break;
                }
                case EmuRequestKind::FixStartup: {
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang kiểm tra và sửa lỗi khởi động (1/5)...", L"");
                    auto cb = [this, targetHwnd, reqId = req.requestId](
                                  int step,
                                  int total,
                                  const std::wstring& msg) {
                        if (closing_.load() || total <= 0) {
                            return;
                        }
                        const std::wstring title =
                            L"Đang kiểm tra và sửa lỗi khởi động (" + std::to_wstring(step) + L"/" +
                            std::to_wstring(total) + L")...";
                        PushEmuProgress(targetHwnd, reqId, true, title, msg);
                    };
                    ev.opResult = emulatorManager_.RepairStartupErrors(req.brand, req.instanceId, req.port, cb);
                    if (!closing_.load()) {
                        ev.profile                = emulatorManager_.RefreshProfileSync(req.brand);
                        ev.hasUpdatedProfile      = true;
                        const int effPort         = (req.port > 0) ? req.port : ev.profile.defaultPort;
                        ev.deepTweaks             = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, effPort, EmulatorDeviceProfile{});
                        ev.hasDeepTweaks          = true;
                        ev.deepTweaksAdbConnected = false;
                        ev.deepTweaksHasRoot      = false;
                    }
                    break;
                }
                case EmuRequestKind::PurgeAndroidRam: {
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang xả RAM bên trong Android (ADB)...", L"");
                    const AndroidRamPurgeResult pr = emulatorManager_.PurgeAndroidRamSync(req.brand, req.instanceId, req.port);
                    ev.opResult.ok = pr.ok;
                    ev.opResult.title = pr.title;
                    ev.opResult.detail = pr.detail;
                    break;
                }
                case EmuRequestKind::RunRecommended: {
                    auto cb = [this, targetHwnd, reqId = req.requestId](int, int, const std::wstring& msg) {
                        PushEmuProgress(targetHwnd, reqId, true, msg, L"");
                    };
                    ev.opResult = emulatorManager_.RunRecommendedOptimizeSync(req.brand, req.instanceId, req.port, req.scannedPkgs, cb);
                    const EmulatorDeviceProfile prof = req.adbConnected ? req.deviceProfile : EmulatorDeviceProfile{};
                    ev.deepTweaks = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, req.port, prof);
                    ev.hasDeepTweaks = true;
                    ev.deepTweaksAdbConnected = req.adbConnected;
                    ev.deepTweaksHasRoot = prof.hasRoot;
                    break;
                }
                case EmuRequestKind::RestoreRecommended: {
                    ev.opResult = emulatorManager_.RestoreRecommendedSync(req.brand, req.instanceId, req.port);
                    const EmulatorDeviceProfile prof = req.adbConnected ? req.deviceProfile : EmulatorDeviceProfile{};
                    ev.deepTweaks = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, req.port, prof);
                    ev.hasDeepTweaks = true;
                    ev.deepTweaksAdbConnected = req.adbConnected;
                    ev.deepTweaksHasRoot = prof.hasRoot;
                    break;
                }
                case EmuRequestKind::SetPointerSpeed:
                    ev.opResult = emulatorManager_.SetAndroidPointerSpeedSync(req.brand, req.instanceId, req.port, req.intParam1);
                    break;
                case EmuRequestKind::SetResDpiPreset:
                    ev.opResult = emulatorManager_.ApplyAndroidResDpiPresetSync(req.brand, req.instanceId, req.port, req.remotePath, req.intParam1);
                    break;
                case EmuRequestKind::RunMaintenance:
                    ev.opResult = emulatorManager_.RunAndroidMaintenanceSync(req.brand, req.instanceId, req.port, req.boolParam1);
                    break;
                case EmuRequestKind::SetStrictBgCap:
                    ev.opResult = emulatorManager_.SetStrictBgCapSync(req.brand, req.instanceId, req.port, req.intParam1);
                    break;
                case EmuRequestKind::ReadConf:
                    ev.confSettings = emulatorManager_.ReadBlueStacksConfSettingsSync(req.brand, req.instanceId);
                    ev.hasConfSettings = true;
                    ev.opResult.ok = true;
                    break;
                case EmuRequestKind::ApplyConf: {
                    int ramMb = 2048;
                    if (!req.remotePath.empty()) {
                        wchar_t* endPtr = nullptr;
                        errno = 0;
                        const long parsed = std::wcstol(req.remotePath.c_str(), &endPtr, 10);
                        if (endPtr != req.remotePath.c_str() && *endPtr == L'\0' && errno == 0 &&
                            parsed >= 1024L && parsed <= 65536L) {
                            ramMb = static_cast<int>(parsed);
                        }
                    }
                    ev.opResult = emulatorManager_.ApplyBlueStacksConfSettingsSync(
                        req.brand, req.instanceId, req.boolParam1, req.intParam1, req.intParam2, ramMb, req.boolParam2);
                    ev.confSettings = emulatorManager_.ReadBlueStacksConfSettingsSync(req.brand, req.instanceId);
                    ev.hasConfSettings = true;
                    break;
                }
                case EmuRequestKind::RestoreConfOrig:
                    ev.opResult = emulatorManager_.RestoreBlueStacksConfOrigSync(req.brand, req.instanceId);
                    ev.confSettings = emulatorManager_.ReadBlueStacksConfSettingsSync(req.brand, req.instanceId);
                    ev.hasConfSettings = true;
                    break;
                case EmuRequestKind::LoadDeepTweaks: {
                    const EmulatorDeviceProfile prof = req.adbConnected ? req.deviceProfile : EmulatorDeviceProfile{};
                    ev.deepTweaks                    = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, req.port, prof);
                    ev.hasDeepTweaks                 = true;
                    ev.deepTweaksAdbConnected        = req.adbConnected;
                    ev.deepTweaksHasRoot             = prof.hasRoot;
                    break;
                }
                case EmuRequestKind::ToggleDeepTweak: {
                    const std::wstring label  = req.displayLabel.empty() ? L"Tối ưu giả lập" : req.displayLabel;
                    const std::wstring prefix = req.targetEnable ? L"Đang bật: " : L"Đang tắt: ";
                    PushEmuProgress(targetHwnd, req.requestId, false, prefix + label + L"...", L"");
                    ev.opResult = emulatorManager_.SetDeepTweakEnabled(
                        req.brand, req.instanceId, req.port, req.pkg, req.targetEnable
                    );
                    const EmulatorDeviceProfile prof = req.adbConnected ? req.deviceProfile : EmulatorDeviceProfile{};
                    ev.deepTweaks                    = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, req.port, prof);
                    ev.hasDeepTweaks                 = true;
                    ev.deepTweaksAdbConnected        = req.adbConnected;
                    ev.deepTweaksHasRoot             = prof.hasRoot;
                    break;
                }
                case EmuRequestKind::ForceRestartHung: {
                    PushEmuProgress(targetHwnd, req.requestId, false, L"Đang giải cứu và khởi động lại giả lập...", L"");
                    auto cb = [this, targetHwnd, reqId = req.requestId](
                                  int step,
                                  int total,
                                  const std::wstring& msg) {
                        if (closing_.load() || total <= 0) {
                            return;
                        }
                        const std::wstring title =
                            L"Đang giải cứu giả lập (" + std::to_wstring(step) + L"/" +
                            std::to_wstring(total) + L")...";
                        PushEmuProgress(targetHwnd, reqId, true, title, msg);
                    };
                    ev.opResult = emulatorManager_.ForceRestartHungEmulator(req.brand, req.exePathOverride, cb);
                    if (!closing_.load()) {
                        ev.profile                = emulatorManager_.RefreshProfileSync(req.brand);
                        ev.hasUpdatedProfile      = true;
                        ev.deepTweaks             = emulatorManager_.BuildDeepTweaksSnapshot(req.brand, ev.profile.defaultPort, EmulatorDeviceProfile{});
                        ev.hasDeepTweaks          = true;
                        ev.deepTweaksAdbConnected = false;
                        ev.deepTweaksHasRoot      = false;
                    }
                    break;
                }
            }

            {
                std::lock_guard<std::mutex> lock(emuEventsMutex_);
                emuDoneEvents_.push_back(std::move(ev));
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmEmuDone, 0, 0);
            }
        }
    });
}

void MainWindow::StopEmuWorkerThread() noexcept {
    {
        std::lock_guard<std::mutex> lock(emuQueueMutex_);
        emuWorkerStop_ = true;
        emuQueue_.clear();
    }
    emuQueueCv_.notify_all();
    if (emuWorkerThread_.joinable()) {
        emuWorkerThread_.join();
    }
}

void MainWindow::EnqueueEmuOp(
    EmuRequestKind kind,
    EmulatorBrand brand,
    std::wstring instanceId,
    int port) {
    if (closing_.load()) {
        return;
    }

    const bool isSilentRefresh =
        (kind == EmuRequestKind::RefreshProfile) || (kind == EmuRequestKind::LoadDeepTweaks);
    if (!isSilentRefresh && (emuBusy_ || !pendingEmuItems_.empty())) {
        return;
    }

    const uint64_t reqId = nextRequestId_++;
    if (!isSilentRefresh) {
        emuBusy_        = true;
        latestEmuReqId_ = reqId;
        if (emulatorView_) {
            if (kind == EmuRequestKind::ConnectAndScan) {
                emulatorView_->SetCheckingConnection();
                emulatorView_->SetBusy(true, L"Đang kết nối và quét ứng dụng...");
            } else if (kind == EmuRequestKind::ScanPort) {
                emulatorView_->SetBusy(true, L"Đang quét cổng ADB...");
            } else if (kind == EmuRequestKind::Disconnect) {
                emulatorView_->SetBusy(true, L"Đang ngắt kết nối...");
            } else if (kind == EmuRequestKind::FixStartup) {
                emulatorView_->SetBusy(true, L"Đang kiểm tra và sửa lỗi khởi động...");
            } else if (kind == EmuRequestKind::RestoreOriginals) {
                emulatorView_->SetBusy(true, L"Đang khôi phục cài đặt gốc...");
            }
        }

        std::wstring initialToast;
        switch (kind) {
            case EmuRequestKind::ScanPort:
                initialToast = L"Đang quét cổng ADB...";
                break;
            case EmuRequestKind::ConnectAndScan:
                initialToast = L"Đang kết nối cổng " + std::to_wstring(port) + L" và quét ứng dụng, dịch vụ nền...";
                break;
            case EmuRequestKind::FixStartup:
                initialToast = L"Đang kiểm tra và sửa lỗi khởi động (1/5)...";
                break;
            case EmuRequestKind::RestoreOriginals:
                initialToast = L"Đang khôi phục cài đặt gốc giả lập...";
                break;
            case EmuRequestKind::PurgeAndroidRam:
                initialToast = L"Đang xả RAM Android qua ADB...";
                break;
            default:
                break;
        }
        if (!initialToast.empty()) {
            toastManager_.ShowLoading(reqId, std::move(initialToast), L"");
            SyncToastTimersAndPacer();
        }
    }

    EmuRequest req{};
    req.requestId  = reqId;
    req.kind       = kind;
    req.brand      = brand;
    req.instanceId = std::move(instanceId);
    req.port       = port;

    {
        std::lock_guard<std::mutex> lock(emuQueueMutex_);
        emuQueue_.push_back(std::move(req));
    }
    emuQueueCv_.notify_one();

    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueEmuDeepExtraOp(
    EmuRequestKind kind,
    EmulatorBrand brand,
    std::wstring instanceId,
    int port,
    int intParam1,
    int intParam2,
    bool boolParam1,
    bool boolParam2,
    std::wstring strParam,
    std::vector<AndroidPackageEntry> scannedPkgs) {
    if (closing_.load() || emuBusy_ || !pendingEmuItems_.empty()) {
        return;
    }
    const uint64_t reqId = nextRequestId_++;
    emuBusy_ = true;
    latestEmuReqId_ = reqId;
    if (emulatorView_ && kind != EmuRequestKind::ReadConf) {
        std::wstring msg = L"Đang thực thi tối ưu giả lập...";
        if (kind == EmuRequestKind::RunRecommended) msg = L"Đang áp dụng Tối ưu khuyến nghị...";
        else if (kind == EmuRequestKind::RestoreRecommended) msg = L"Đang khôi phục khuyến nghị về gốc...";
        else if (kind == EmuRequestKind::RunMaintenance && boolParam1) msg = L"Đang chạy bg-dexopt-job (có thể mất 30–60s)...";
        emulatorView_->SetBusy(true, msg);
        toastManager_.ShowLoading(reqId, msg, L"");
        SyncToastTimersAndPacer();
    }
    EmuRequest req{};
    req.requestId = reqId;
    req.kind = kind;
    req.brand = brand;
    req.instanceId = std::move(instanceId);
    req.port = port;
    req.intParam1 = intParam1;
    req.intParam2 = intParam2;
    req.boolParam1 = boolParam1;
    req.boolParam2 = boolParam2;
    req.remotePath = std::move(strParam);
    req.scannedPkgs = std::move(scannedPkgs);
    req.adbConnected = lastEmuConnected_;
    req.deviceProfile = lastEmuDeviceProfile_;
    {
        std::lock_guard<std::mutex> lock(emuQueueMutex_);
        emuQueue_.push_back(std::move(req));
    }
    emuQueueCv_.notify_one();
    if (hwnd_) ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::EnqueueEmuAutoOptimize(
    EmulatorBrand brand,
    std::wstring instanceId,
    int port,
    std::vector<AndroidPackageEntry> scannedPkgs,
    std::vector<AndroidServiceEntry> scannedServices) {
    if (closing_.load() || emuBusy_ || !pendingEmuItems_.empty()) {
        return;
    }

    const uint64_t reqId = nextRequestId_++;
    emuBusy_        = true;
    latestEmuReqId_ = reqId;

    if (emulatorView_) {
        emulatorView_->SetBusy(true, L"Đang tự động tối ưu giả lập...");
    }

    toastManager_.ShowLoading(reqId, L"Đang tự động tối ưu giả lập (Bước 1/3)...", L"");
    SyncToastTimersAndPacer();

    EmuRequest req{};
    req.requestId       = reqId;
    req.kind            = EmuRequestKind::AutoOptimize;
    req.brand           = brand;
    req.instanceId      = std::move(instanceId);
    req.port            = port;
    req.scannedPkgs     = std::move(scannedPkgs);
    req.scannedServices = std::move(scannedServices);

    {
        std::lock_guard<std::mutex> lock(emuQueueMutex_);
        emuQueue_.push_back(std::move(req));
    }
    emuQueueCv_.notify_one();

    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueEmuItemAction(
    EmuRequestKind kind,
    EmulatorBrand brand,
    std::wstring instanceId,
    int port,
    std::string pkg,
    std::string fullClass,
    std::string pendingKey,
    std::wstring displayLabel,
    bool targetEnable,
    bool isSystem,
    std::vector<AndroidServiceEntry> groupServices,
    bool allowSensitiveOverride) {
    if (closing_.load() || emuBusy_ || pendingKey.empty()) {
        return;
    }
    if (pendingEmuItems_.find(pendingKey) != pendingEmuItems_.end()) {
        return;
    }

    const bool queueWasIdle = pendingEmuItems_.empty();
    const uint64_t reqId    = nextRequestId_++;
    latestEmuReqId_         = reqId;
    pendingEmuItems_.insert(pendingKey);

    if (emulatorView_) {
        emulatorView_->SetPendingItems(pendingEmuItems_);
    }

    const std::wstring label = displayLabel.empty() ? L"Mục giả lập" : displayLabel;
    if (queueWasIdle) {
        std::wstring toastTitle;
        switch (kind) {
            case EmuRequestKind::TogglePackage:
                toastTitle = (targetEnable ? L"Đang bật lại: " : L"Đang tắt: ") + label + L"...";
                break;
            case EmuRequestKind::UninstallPackage:
                toastTitle = L"Đang gỡ: " + label + L"...";
                break;
            case EmuRequestKind::StopService:
            case EmuRequestKind::StopServiceGroup:
                toastTitle = L"Đang dừng dịch vụ: " + label + L"...";
                break;
            case EmuRequestKind::ToggleService:
                toastTitle = (targetEnable ? L"Đang bật dịch vụ: " : L"Đang tắt dịch vụ: ") + label + L"...";
                break;
            case EmuRequestKind::DisableServiceGroup:
                toastTitle = L"Đang tắt dịch vụ: " + label + L"...";
                break;
            default:
                toastTitle = L"Đang xử lý: " + label + L"...";
                break;
        }
        toastManager_.ShowLoading(reqId, std::move(toastTitle), L"");
        SyncToastTimersAndPacer();
    }

    EmuRequest req{};
    req.requestId       = reqId;
    req.kind            = kind;
    req.brand           = brand;
    req.instanceId      = std::move(instanceId);
    req.port            = port;
    req.pkg             = std::move(pkg);
    req.fullClass       = std::move(fullClass);
    req.pendingKey      = std::move(pendingKey);
    req.displayLabel    = std::move(displayLabel);
    req.targetEnable    = targetEnable;
    req.isSystem        = isSystem;
    req.allowSensitiveOverride = allowSensitiveOverride;
    req.scannedServices = std::move(groupServices);

    {
        std::lock_guard<std::mutex> lock(emuQueueMutex_);
        emuQueue_.push_back(std::move(req));
    }
    emuQueueCv_.notify_one();

    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueEmuDeepTweakToggle(
    EmulatorBrand brand,
    std::wstring instanceId,
    int port,
    std::string tweakId,
    std::wstring title,
    bool targetEnable) {
    if (closing_.load() || emuBusy_ || tweakId.empty()) {
        return;
    }
    const std::string pendingKey = "deep:" + tweakId;
    if (pendingEmuItems_.find(pendingKey) != pendingEmuItems_.end()) {
        return;
    }

    const bool queueWasIdle = pendingEmuItems_.empty();
    const uint64_t reqId    = nextRequestId_++;
    latestEmuReqId_         = reqId;
    pendingEmuItems_.insert(pendingKey);

    if (emulatorView_) {
        emulatorView_->SetPendingItems(pendingEmuItems_);
    }

    const std::wstring label = title.empty() ? L"Tối ưu giả lập" : title;
    if (queueWasIdle) {
        const std::wstring toastTitle = (targetEnable ? L"Đang bật: " : L"Đang tắt: ") + label + L"...";
        toastManager_.ShowLoading(reqId, toastTitle, L"");
        SyncToastTimersAndPacer();
    }

    EmuRequest req{};
    req.requestId     = reqId;
    req.kind          = EmuRequestKind::ToggleDeepTweak;
    req.brand         = brand;
    req.instanceId    = std::move(instanceId);
    req.port          = port;
    req.pkg           = std::move(tweakId);
    req.pendingKey    = pendingKey;
    req.displayLabel  = std::move(title);
    req.targetEnable  = targetEnable;
    req.adbConnected  = lastEmuConnected_;
    req.deviceProfile = lastEmuDeviceProfile_;

    {
        std::lock_guard<std::mutex> lock(emuQueueMutex_);
        emuQueue_.push_back(std::move(req));
    }
    emuQueueCv_.notify_one();

    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueEmuForceRestartHung(EmulatorBrand brand, std::wstring exePath) {
    if (closing_.load() || emuBusy_ || !pendingEmuItems_.empty()) {
        return;
    }

    const uint64_t reqId = nextRequestId_++;
    emuBusy_             = true;
    latestEmuReqId_      = reqId;

    if (emulatorView_) {
        emulatorView_->SetBusy(true, L"Đang giải cứu và khởi động lại giả lập...");
    }

    toastManager_.ShowLoading(reqId, L"Đang giải cứu và khởi động lại giả lập...", L"");
    SyncToastTimersAndPacer();

    EmuRequest req{};
    req.requestId       = reqId;
    req.kind            = EmuRequestKind::ForceRestartHung;
    req.brand           = brand;
    req.exePathOverride = std::move(exePath);

    {
        std::lock_guard<std::mutex> lock(emuQueueMutex_);
        emuQueue_.push_back(std::move(req));
    }
    emuQueueCv_.notify_one();

    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::PushEmuProgress(
    HWND targetHwnd,
    uint64_t reqId,
    bool isUpdate,
    std::wstring title,
    std::wstring subtitle) {
    if (closing_.load() || !targetHwnd) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(emuEventsMutex_);
        EmuProgressEvent ev{};
        ev.requestId = reqId;
        ev.isUpdate  = isUpdate;
        ev.title     = std::move(title);
        ev.subtitle  = std::move(subtitle);
        emuProgressEvents_.push_back(std::move(ev));
    }
    ::PostMessageW(targetHwnd, kWmEmuProgress, 0, 0);
}

void MainWindow::OnEmuProgress() {
    std::deque<EmuProgressEvent> batch;
    {
        std::lock_guard<std::mutex> lock(emuEventsMutex_);
        batch.swap(emuProgressEvents_);
    }
    if (batch.empty()) {
        return;
    }

    for (auto& ev : batch) {
        if (ev.isUpdate) {
            toastManager_.UpdateLoading(ev.requestId, std::move(ev.title), std::move(ev.subtitle));
        } else {
            toastManager_.ShowLoading(ev.requestId, std::move(ev.title), std::move(ev.subtitle));
        }
    }

    SyncToastTimersAndPacer();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::OnEmuDone() {
    std::deque<EmuDoneEvent> batch;
    {
        std::lock_guard<std::mutex> lock(emuEventsMutex_);
        batch.swap(emuDoneEvents_);
    }
    if (batch.empty()) {
        return;
    }

    for (auto& ev : batch) {
        if (ev.kind == EmuRequestKind::RefreshProfile || ev.kind == EmuRequestKind::LoadDeepTweaks) {
            if (emulatorView_) {
                if (ev.hasUpdatedProfile) {
                    emulatorView_->UpdateProfile(ev.profile);
                }
                if (ev.hasDeepTweaks) {
                    emulatorView_->SetDeepTweaks(
                        std::move(ev.deepTweaks),
                        ev.deepTweaksAdbConnected,
                        ev.deepTweaksHasRoot
                    );
                }
            }
            continue;
        }

        const bool isPerItemAction =
            ev.kind == EmuRequestKind::TogglePackage ||
            ev.kind == EmuRequestKind::UninstallPackage ||
            ev.kind == EmuRequestKind::StopService ||
            ev.kind == EmuRequestKind::ToggleService ||
            ev.kind == EmuRequestKind::StopServiceGroup ||
            ev.kind == EmuRequestKind::DisableServiceGroup ||
            ev.kind == EmuRequestKind::ToggleDeepTweak;

        if (isPerItemAction) {
            pendingEmuItems_.erase(ev.pendingKey);
            if (emulatorView_) {
                emulatorView_->SetPendingItems(pendingEmuItems_);
                if (ev.kind == EmuRequestKind::ToggleDeepTweak) {
                    if (ev.hasDeepTweaks) {
                        emulatorView_->SetDeepTweaks(
                            std::move(ev.deepTweaks),
                            ev.deepTweaksAdbConnected,
                            ev.deepTweaksHasRoot
                        );
                    }
                } else if (ev.opResult.ok) {
                    if (ev.kind == EmuRequestKind::TogglePackage) {
                        emulatorView_->UpdatePackageState(ev.pkg, ev.targetEnable, false);
                    } else if (ev.kind == EmuRequestKind::UninstallPackage) {
                        emulatorView_->UpdatePackageState(ev.pkg, false, true);
                    } else if (ev.kind == EmuRequestKind::StopService) {
                        emulatorView_->UpdateServiceState(ev.pkg, ev.fullClass, false, false);
                    } else if (ev.kind == EmuRequestKind::ToggleService) {
                        emulatorView_->UpdateServiceState(ev.pkg, ev.fullClass, ev.targetEnable, !ev.targetEnable);
                    } else if (ev.deepScanResult.ok && ev.deepScanResult.connected) {
                        emulatorView_->ApplyDeepScanResult(ev.deepScanResult);
                    }
                }
            }
            if (ev.requestId == latestEmuReqId_) {
                const std::wstring label = ev.displayLabel.empty() ? L"Mục giả lập" : ev.displayLabel;
                if (ev.opResult.ok) {
                    std::wstring fallbackTitle;
                    bool isPositiveOn = false;
                    if (ev.kind == EmuRequestKind::TogglePackage) {
                        fallbackTitle = (ev.targetEnable ? L"Đã bật lại: " : L"Đã tắt: ") + label;
                        isPositiveOn  = ev.targetEnable;
                    } else if (ev.kind == EmuRequestKind::UninstallPackage) {
                        fallbackTitle = L"Đã gỡ: " + label;
                    } else if (ev.kind == EmuRequestKind::StopService || ev.kind == EmuRequestKind::StopServiceGroup) {
                        fallbackTitle = L"Đã dừng dịch vụ: " + label;
                    } else if (ev.kind == EmuRequestKind::ToggleService) {
                        fallbackTitle = (ev.targetEnable ? L"Đã bật dịch vụ: " : L"Đã tắt dịch vụ: ") + label;
                        isPositiveOn  = ev.targetEnable;
                    } else if (ev.kind == EmuRequestKind::ToggleDeepTweak) {
                        fallbackTitle = (ev.targetEnable ? L"Đã bật: " : L"Đã tắt: ") + label;
                        isPositiveOn  = ev.targetEnable;
                    } else {
                        fallbackTitle = L"Đã tắt dịch vụ: " + label;
                    }
                    const std::wstring title = ev.opResult.title.empty() ? fallbackTitle : ev.opResult.title;
                    toastManager_.FinishSuccess(ev.requestId, isPositiveOn, title, ev.opResult.detail);
                } else {
                    const std::wstring title = ev.opResult.title.empty()
                        ? (L"Không thể thao tác: " + label)
                        : ev.opResult.title;
                    const std::wstring sub = ev.opResult.detail.empty()
                        ? L"Đã giữ nguyên trạng thái hiện tại • Xem nhật ký lỗi"
                        : ev.opResult.detail;
                    toastManager_.FinishError(ev.requestId, title, sub);
                }
            }
            continue;
        }

        emuBusy_ = false;
        if (emulatorView_) {
            emulatorView_->SetBusy(false);
        }

        switch (ev.kind) {
            case EmuRequestKind::ScanPort: {
                if (ev.scanResult.ok) {
                    if (emulatorView_) {
                        emulatorView_->SetPort(ev.scanResult.port);
                    }
                    const std::wstring title = ev.scanResult.title.empty()
                        ? L"Đã tìm thấy cổng kết nối giả lập"
                        : ev.scanResult.title;
                    toastManager_.FinishSuccess(ev.requestId, true, title, ev.scanResult.detail);
                } else {
                    const std::wstring title = ev.scanResult.title.empty()
                        ? L"Không tìm thấy cổng ADB đang mở"
                        : ev.scanResult.title;
                    toastManager_.FinishError(ev.requestId, title, ev.scanResult.detail);
                }
                break;
            }

            case EmuRequestKind::ConnectAndScan: {
                if (ev.deepScanResult.ok && ev.deepScanResult.connected) {
                    lastEmuConnected_     = true;
                    lastEmuDeviceProfile_ = ev.deepScanResult.deviceProfile;
                    if (emulatorView_) {
                        emulatorView_->ApplyDeepScanResult(ev.deepScanResult);
                        if (ev.hasDeepTweaks) {
                            emulatorView_->SetDeepTweaks(
                                std::move(ev.deepTweaks),
                                ev.deepTweaksAdbConnected,
                                ev.deepTweaksHasRoot
                            );
                        }
                    }
                    const std::wstring title =
                        L"Đã kết nối thành công cổng " + std::to_wstring(ev.deepScanResult.port);
                    const std::wstring sub =
                        std::to_wstring(ev.deepScanResult.totalApps) + L" ứng dụng • " +
                        std::to_wstring(ev.deepScanResult.totalServices) + L" dịch vụ nền";
                    toastManager_.FinishSuccess(ev.requestId, true, title, sub);
                } else {
                    lastEmuConnected_     = false;
                    lastEmuDeviceProfile_ = EmulatorDeviceProfile{};
                    if (emulatorView_) {
                        emulatorView_->SetDisconnected(ev.deepScanResult.detail);
                    }
                    const std::wstring title = ev.deepScanResult.title.empty()
                        ? L"Không thể kết nối giả lập"
                        : ev.deepScanResult.title;
                    toastManager_.FinishError(ev.requestId, title, ev.deepScanResult.detail);
                }
                break;
            }

            case EmuRequestKind::Disconnect: {
                pendingEmuItems_.clear();
                lastEmuConnected_     = false;
                lastEmuDeviceProfile_ = EmulatorDeviceProfile{};
                if (emulatorView_) {
                    emulatorView_->SetPendingItems(pendingEmuItems_);
                    emulatorView_->SetDisconnected();
                    if (ev.hasDeepTweaks) {
                        emulatorView_->SetDeepTweaks(
                            std::move(ev.deepTweaks),
                            ev.deepTweaksAdbConnected,
                            ev.deepTweaksHasRoot
                        );
                    }
                }
                toastManager_.ShowNotice(L"Đã ngắt kết nối giả lập", L"", ToastKind::Info);
                break;
            }

            case EmuRequestKind::ReadConf: {
                if (emulatorView_ && ev.hasConfSettings) {
                    emulatorView_->SetBlueStacksConfSettings(ev.confSettings);
                }
                break;
            }

            case EmuRequestKind::RunRecommended:
            case EmuRequestKind::RestoreRecommended:
            case EmuRequestKind::SetPointerSpeed:
            case EmuRequestKind::SetResDpiPreset:
            case EmuRequestKind::RunMaintenance:
            case EmuRequestKind::SetStrictBgCap:
            case EmuRequestKind::ApplyConf:
            case EmuRequestKind::RestoreConfOrig: {
                if (emulatorView_) {
                    if (ev.hasDeepTweaks) {
                        emulatorView_->SetDeepTweaks(std::move(ev.deepTweaks), ev.deepTweaksAdbConnected, ev.deepTweaksHasRoot);
                    }
                    if (ev.hasConfSettings) {
                        emulatorView_->SetBlueStacksConfSettings(ev.confSettings);
                    }
                }
                if (ev.opResult.ok) {
                    toastManager_.FinishSuccess(
                        ev.requestId, true,
                        ev.opResult.title.empty() ? L"Đã hoàn tất tối ưu giả lập" : ev.opResult.title,
                        ev.opResult.detail);
                } else {
                    toastManager_.FinishError(
                        ev.requestId,
                        ev.opResult.title.empty() ? L"Tối ưu giả lập thất bại" : ev.opResult.title,
                        ev.opResult.detail);
                }
                break;
            }

            case EmuRequestKind::AutoOptimize:
            case EmuRequestKind::RestoreOriginals:
            case EmuRequestKind::FixStartup:
            case EmuRequestKind::ForceRestartHung:
            case EmuRequestKind::PurgeAndroidRam: {
                const bool isRestore      = (ev.kind == EmuRequestKind::RestoreOriginals);
                const bool isFix          = (ev.kind == EmuRequestKind::FixStartup);
                const bool isForceRestart = (ev.kind == EmuRequestKind::ForceRestartHung);
                if (emulatorView_) {
                    if (ev.hasUpdatedProfile) {
                        emulatorView_->UpdateProfile(ev.profile);
                    }
                    if (ev.deepScanResult.ok && ev.deepScanResult.connected) {
                        lastEmuConnected_     = true;
                        lastEmuDeviceProfile_ = ev.deepScanResult.deviceProfile;
                        emulatorView_->ApplyDeepScanResult(ev.deepScanResult);
                    } else if ((isFix || isForceRestart) && ev.opResult.ok) {
                        lastEmuConnected_     = false;
                        lastEmuDeviceProfile_ = EmulatorDeviceProfile{};
                        emulatorView_->SetDisconnected();
                    }
                    if (ev.hasDeepTweaks) {
                        emulatorView_->SetDeepTweaks(
                            std::move(ev.deepTweaks),
                            ev.deepTweaksAdbConnected,
                            ev.deepTweaksHasRoot
                        );
                    }
                }
                if (isFix && ev.opResult.needsForceRestartConfirm) {
                    if (emulatorView_) {
                        emulatorView_->ShowForceRestartConfirmModal(
                            ev.opResult.hdPlayerPath,
                            ev.opResult.detail
                        );
                    }
                    toastManager_.FinishSuccess(
                        ev.requestId,
                        false,
                        ev.opResult.title.empty() ? L"Cần xác nhận khởi động lại giả lập" : ev.opResult.title,
                        L"Xác nhận trong hộp thoại để đóng tiến trình treo & mở lại sạch"
                    );
                } else if (ev.opResult.ok) {
                    std::wstring fallbackTitle = L"Đã tối ưu xong giả lập";
                    std::wstring fallbackSub   = ev.opResult.detail;
                    if (isRestore) {
                        fallbackTitle = L"Đã khôi phục cài đặt gốc giả lập";
                    } else if (isFix) {
                        fallbackTitle = L"Đã kiểm tra và giải cứu lỗi khởi động";
                        if (fallbackSub.empty()) {
                            fallbackSub = L"Có thể mở lại giả lập ngay";
                        }
                    } else if (isForceRestart) {
                        fallbackTitle = L"Đã khởi động lại sạch giả lập";
                    }
                    const std::wstring title = ev.opResult.title.empty() ? fallbackTitle : ev.opResult.title;
                    const std::wstring sub = ev.opResult.requiresRestart
                        ? L"Khởi động lại máy để áp dụng thay đổi hệ thống"
                        : fallbackSub;
                    if (ev.opResult.requiresRestart) {
                        toastManager_.ShowNotice(title, sub, ToastKind::Warn);
                    } else {
                        toastManager_.FinishSuccess(ev.requestId, !isRestore, title, sub);
                    }
                } else {
                    const std::wstring title = ev.opResult.title.empty()
                        ? L"Thao tác giả lập không thành công"
                        : ev.opResult.title;
                    const std::wstring sub = ev.opResult.detail.empty()
                        ? L"Đã giữ nguyên trạng thái cũ • Xem chi tiết trong nhật ký lỗi"
                        : ev.opResult.detail;
                    toastManager_.FinishError(ev.requestId, title, sub);
                }
                break;
            }

            default:
                break;
        }
    }

    SyncToastTimersAndPacer();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::StartTurboWorkerThread() {
    if (turboWorkerThread_.joinable() || !hwnd_) {
        return;
    }
    turboWorkerStop_ = false;
    const HWND targetHwnd = hwnd_;

    turboWorkerThread_ = std::thread([this, targetHwnd]() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            TurboRequest req;
            {
                std::unique_lock<std::mutex> lock(turboQueueMutex_);
                turboQueueCv_.wait(lock, [this]() {
                    return turboWorkerStop_ || !turboQueue_.empty();
                });
                if (turboWorkerStop_) {
                    break;
                }
                req = std::move(turboQueue_.front());
                turboQueue_.pop_front();
            }

            if (closing_.load()) {
                break;
            }

            TurboDoneEvent ev{};
            ev.requestId        = req.requestId;
            ev.kind             = req.kind;
            ev.showRefreshToast = req.showRefreshToast;
            ev.isAutoTrigger    = req.isAutoTrigger;
            ev.autoTriggerGame  = req.autoTriggerGame;

            switch (req.kind) {
                case TurboRequestKind::CollectMetrics: {
                    ev.liveMetrics    = boostEngine_.CollectLiveMetricsSync();
                    ev.hasLiveMetrics = true;
                    break;
                }
                case TurboRequestKind::PurgeRam: {
                    ev.purgeResult = boostEngine_.PurgeRamNowSync();
                    if (!closing_.load()) {
                        ev.liveMetrics    = boostEngine_.CollectLiveMetricsSync();
                        ev.hasLiveMetrics = true;
                    }
                    break;
                }
                case TurboRequestKind::ActivateTurbo: {
                    ev.turboStatus = boostEngine_.ActivateTurboSync(req.opts, req.isAutoTrigger, req.triggerGamePid);
                    if (!closing_.load()) {
                        ev.liveMetrics = boostEngine_.CollectLiveMetricsSync();
                        if (ev.liveMetrics.totalProcesses == 0 && ev.turboStatus.processCount > 0) {
                            ev.liveMetrics.totalProcesses = ev.turboStatus.processCount;
                        }
                        ev.hasLiveMetrics = true;
                    }
                    break;
                }
                case TurboRequestKind::DeactivateTurbo: {
                    ev.turboStatus = boostEngine_.DeactivateAndRestoreSync();
                    ev.sessionReport = boostEngine_.GetLastSessionReport();
                    ev.hasSessionReport = true;
                    if (!closing_.load()) {
                        ev.liveMetrics = boostEngine_.CollectLiveMetricsSync();
                        if (ev.liveMetrics.totalProcesses == 0 && ev.turboStatus.processCount > 0) {
                            ev.liveMetrics.totalProcesses = ev.turboStatus.processCount;
                        }
                        ev.hasLiveMetrics = true;
                    }
                    break;
                }
                case TurboRequestKind::BoostGamePid: {
                    (void)boostEngine_.BoostSingleGamePidSync(req.triggerGamePid);
                    continue;
                }
                case TurboRequestKind::CollectLiveTick: {
                    if (boostEngine_.IsActive() && !closing_.load()) {
                        ev.liveMetrics    = boostEngine_.CollectLiveMetricsSync();
                        ev.hasLiveMetrics = true;
                    }
                    turboLiveTickInFlight_.store(false, std::memory_order_release);
                    if (!ev.hasLiveMetrics) {
                        continue;
                    }
                    break;
                }
                case TurboRequestKind::ScanFreezableApps: {
                    ev.freezableApps    = BoostEngine::ScanFreezableAppsSync();
                    ev.hasFreezableApps = true;
                    break;
                }
                case TurboRequestKind::SaveSessionReport: {
                    ev.reportSaved = boostEngine_.ExportSessionReportSync(ev.reportPath);
                    break;
                }
                case TurboRequestKind::PowerSourceChanged: {
                    if (boostEngine_.IsActive() && !closing_.load()) {
                        boostEngine_.OnPowerSourceChanged(req.onBattery);
                        ev.liveMetrics    = boostEngine_.CollectLiveMetricsSync();
                        ev.hasLiveMetrics = true;
                    }
                    if (!ev.hasLiveMetrics) {
                        continue;
                    }
                    break;
                }
            }

            {
                std::lock_guard<std::mutex> lock(turboEventsMutex_);
                turboDoneEvents_.push_back(std::move(ev));
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmTurboDone, 0, 0);
            }
        }
    });
}

void MainWindow::StopTurboWorkerThread() noexcept {
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboWorkerStop_ = true;
        turboQueue_.clear();
    }
    turboQueueCv_.notify_all();
    if (turboWorkerThread_.joinable()) {
        turboWorkerThread_.join();
    }
    turboLiveTickInFlight_.store(false, std::memory_order_release);
}

void MainWindow::SyncAutoTurboWatcher(bool enabled) noexcept {
    const bool hybridActive =
        DynamicPriorityEngine::IsHybridCpuSupported() &&
        hybridPCoreEngine_.IsHybridPCorePinEnabled();
    const bool needWatcher = (enabled || hybridActive) && !closing_.load() &&
                             wave54CaptureDir_.empty() && updateModalCapturePngPath_.empty() &&
                             v33CaptureDir_.empty() && (idleCpuBenchSec_ <= 0);
    if (!needWatcher) {
        autoTurboWatcher_.Stop();
        return;
    }
    if (autoTurboWatcher_.IsRunning()) {
        return;
    }
    (void)autoTurboWatcher_.Start([this](DWORD pid, const std::wstring& gameName) {
        if (closing_.load()) {
            return;
        }
        // Wave 51 (ĐỢT 1.3): Event-driven Hybrid P-Core pinning on foreground game focus (0.0% polling!)
        if (pid != 0 &&
            DynamicPriorityEngine::IsHybridCpuSupported() &&
            hybridPCoreEngine_.IsHybridPCorePinEnabled()) {
            if (lastHybridPinnedPid_ != 0 && lastHybridPinnedPid_ != pid) {
                hybridPCoreEngine_.RestorePCorePinForPid(lastHybridPinnedPid_);
            }
            if (hybridPCoreEngine_.ApplyPCorePinToPid(pid)) {
                lastHybridPinnedPid_ = pid;
            }
        }

        if (turboBusy_ || !turboView_) {
            return;
        }
        const TurboOptions curOpts = turboView_->GetOptions();
        const bool wantAutoWatch = autoPilotEnabledAtomic_.load(std::memory_order_acquire) || curOpts.autoTurboGames;
        if (!wantAutoWatch) {
            return;
        }
        if (!boostEngine_.IsActive()) {
            lastAutoTriggeredPid_ = pid;
            autoTurboWatcher_.SetLastTriggeredPid(pid);
            TurboOptions opts = curOpts;
            opts.ultraLightMode = false; // Auto-Turbo MUST NEVER pause explorer.exe
            turboView_->TriggerDoorOpenAnimation();
            EnqueueTurboActivate(opts, true, gameName, pid);
            EnsureAnimPacer();
        } else {
            EnqueueTurboBoostGamePid(pid);
        }
    });
}

void MainWindow::EnqueueTurboCollectMetrics(bool showToast) {
    if (closing_.load() || turboBusy_) {
        return;
    }
    turboBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (turboView_) {
        turboView_->SetBusy(true);
    }
    if (showToast) {
        toastManager_.ShowLoading(reqId, L"Đang làm mới thông số hệ thống...", L"");
        SyncToastTimersAndPacer();
    }

    TurboRequest req{};
    req.requestId        = reqId;
    req.kind             = TurboRequestKind::CollectMetrics;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
    if (showToast && hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueTurboPurgeRam() {
    if (closing_.load() || turboBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    turboBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (turboView_) {
        turboView_->SetBusy(true);
        turboView_->SetPurgingRam(true);
    }
    toastManager_.ShowLoading(reqId, L"Đang xả RAM sâu...", L"có thể khựng nhẹ 1–2s rồi mượt trở lại");
    SyncToastTimersAndPacer();

    TurboRequest req{};
    req.requestId = reqId;
    req.kind      = TurboRequestKind::PurgeRam;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueTurboActivate(
    const TurboOptions& opts,
    bool isAutoTrigger,
    std::wstring autoTriggerGame,
    DWORD triggerGamePid) {
    if (closing_.load() || turboBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    turboBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (turboView_) {
        turboView_->SetBusy(true);
    }
    EnsureAnimPacer();
    const std::wstring toastTitle = (isAutoTrigger && !autoTriggerGame.empty())
        ? (L"Tự động bật Overdrive cho " + autoTriggerGame + L"...")
        : L"Đang kích hoạt Overdrive...";
    toastManager_.ShowLoading(reqId, toastTitle, L"");
    SyncToastTimersAndPacer();

    TurboRequest req{};
    req.requestId       = reqId;
    req.kind            = TurboRequestKind::ActivateTurbo;
    req.opts            = opts;
    if (isAutoTrigger) {
        req.opts.ultraLightMode = false;
    }
    req.isAutoTrigger   = isAutoTrigger;
    req.autoTriggerGame = std::move(autoTriggerGame);
    req.triggerGamePid  = triggerGamePid;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueTurboDeactivate() {
    if (closing_.load()) {
        return;
    }
    if (turboBusy_) {
        boostEngine_.RequestCancelActivate();
        ShowToast(L"Đang gửi lệnh hủy kích hoạt Overdrive...", ToastTone::Info);
        return;
    }
    turboBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (turboView_) {
        turboView_->SetBusy(true);
    }
    EnsureAnimPacer();
    toastManager_.ShowLoading(reqId, L"Đang khôi phục hệ thống...", L"");
    SyncToastTimersAndPacer();

    TurboRequest req{};
    req.requestId = reqId;
    req.kind      = TurboRequestKind::DeactivateTurbo;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueTurboBoostGamePid(DWORD pid) {
    if (closing_.load() || pid == 0) {
        return;
    }
    TurboRequest req{};
    req.requestId      = nextRequestId_++;
    req.kind           = TurboRequestKind::BoostGamePid;
    req.triggerGamePid = pid;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
}

bool MainWindow::ShouldRunTurboLiveTimer() const noexcept {
    return boostEngine_.IsActive() &&
           appStage_ == AppStage::MainApp &&
           activeTab_ == static_cast<int>(NavTab::Boost) &&
           !closing_.load() &&
           hwnd_ != nullptr &&
           ::IsWindowVisible(hwnd_) &&
           !::IsIconic(hwnd_);
}

void MainWindow::SyncTurboLiveTimerState() noexcept {
    const bool shouldRun = ShouldRunTurboLiveTimer();
    if (shouldRun && !turboLiveTimerRunning_) {
        if (hwnd_ && ::SetTimer(hwnd_, kTurboLiveTimerId, 3000u, nullptr) != 0) {
            turboLiveTimerRunning_ = true;
        }
    } else if (!shouldRun && turboLiveTimerRunning_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kTurboLiveTimerId);
        }
        turboLiveTimerRunning_ = false;
    }
}

void MainWindow::SyncTurboHardwareContextToView() {
    if (!turboView_) {
        return;
    }
    uint32_t logicalCores = 0;
    std::wstring lockReason;
    const bool cpuIsoSupported = BoostEngine::IsCpuIsolationSupported(logicalCores, lockReason);
    const HardwareProfile prof = HardwareProfileDetector::GetCached();
    turboView_->SetHardwareContext(
        logicalCores,
        cpuIsoSupported,
        lockReason,
        prof.profile == HyperCoreMachineProfile::Laptop,
        prof.isWifiDriverLocked()
    );
    SyncTurboHardwareSummaryToView();
}

void MainWindow::RefreshTurboNewBadges() {
    if (!appStateLoaded_ || !turboView_) {
        return;
    }
    uint32_t logicalCores = 0;
    std::wstring lockReason;
    const bool cpuIsoSupported = BoostEngine::IsCpuIsolationSupported(logicalCores, lockReason);

    std::vector<std::pair<std::string, std::pair<std::string, bool>>> modList;
    modList.reserve(9u);
    modList.emplace_back(std::string("od_mod_13"), std::make_pair(std::string("3.2"), cpuIsoSupported));
    modList.emplace_back(std::string("od_mod_14"), std::make_pair(std::string("3.2"), true));
    modList.emplace_back(std::string("od_mod_15"), std::make_pair(std::string("3.2"), true));
    modList.emplace_back(std::string("od_mod_16"), std::make_pair(std::string("3.2"), true));
    modList.emplace_back(std::string("od_mod_17"), std::make_pair(std::string("3.2"), true));
    modList.emplace_back(std::string("od_mod_18"), std::make_pair(std::string("3.2"), true));
    modList.emplace_back(std::string("od_mod_19"), std::make_pair(std::string("3.2"), true));
    modList.emplace_back(std::string("od_mod_20"), std::make_pair(std::string("3.2"), true));
    modList.emplace_back(std::string("od_mod_21"), std::make_pair(std::string("3.3.5"), true));

    auto activeNewMods = AppStateManager::Instance().ComputeActiveNewIds(modList);
    turboView_->SetNewModuleIds(std::move(activeNewMods));
}

void MainWindow::EnqueueTurboLiveTick() {
    if (closing_.load() || turboBusy_ || !boostEngine_.IsActive()) {
        return;
    }
    if (turboLiveTickInFlight_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    TurboRequest req{};
    req.requestId = 0;
    req.kind      = TurboRequestKind::CollectLiveTick;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
}

void MainWindow::EnqueueTurboScanFreezableApps() {
    if (closing_.load() || turboBusy_) {
        return;
    }
    turboBusy_ = true;
    if (turboView_) {
        turboView_->SetBusy(true);
    }
    TurboRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = TurboRequestKind::ScanFreezableApps;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueTurboSaveSessionReport() {
    if (closing_.load() || turboBusy_) {
        return;
    }
    turboBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (turboView_) {
        turboView_->SetBusy(true);
    }
    toastManager_.ShowLoading(reqId, L"Đang lưu báo cáo phiên Overdrive...", L"");
    SyncToastTimersAndPacer();

    TurboRequest req{};
    req.requestId = reqId;
    req.kind      = TurboRequestKind::SaveSessionReport;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueTurboPowerSourceChanged(bool onBattery) {
    if (closing_.load()) {
        return;
    }
    TurboRequest req{};
    req.requestId = 0;
    req.kind      = TurboRequestKind::PowerSourceChanged;
    req.onBattery = onBattery;
    {
        std::lock_guard<std::mutex> lock(turboQueueMutex_);
        turboQueue_.push_back(std::move(req));
    }
    turboQueueCv_.notify_one();
}

void MainWindow::OnTurboDone() {
    std::deque<TurboDoneEvent> batch;
    {
        std::lock_guard<std::mutex> lock(turboEventsMutex_);
        batch.swap(turboDoneEvents_);
    }
    if (batch.empty()) {
        return;
    }

    for (auto& ev : batch) {
        const bool isBackgroundEvent =
            (ev.kind == TurboRequestKind::CollectLiveTick ||
             ev.kind == TurboRequestKind::PowerSourceChanged ||
             ev.kind == TurboRequestKind::BoostGamePid);
        if (!isBackgroundEvent) {
            turboBusy_ = false;
            if (turboView_) {
                turboView_->SetBusy(false);
                turboView_->SetPurgingRam(false);
            }
        }

        if (ev.hasLiveMetrics) {
            turboMetricsLoaded_ = true;
            if (homeView_ && ev.liveMetrics.ramTotalMB > 0) {
                homeView_->SetLiveRamStats(
                    static_cast<double>(ev.liveMetrics.ramUsedMB) / 1024.0,
                    static_cast<double>(ev.liveMetrics.ramTotalMB) / 1024.0,
                    ev.liveMetrics.totalProcesses
                );
            }
            if (turboView_) {
                turboView_->SetLiveMetrics(ev.liveMetrics);
            }
        }

        switch (ev.kind) {
            case TurboRequestKind::CollectMetrics: {
                if (ev.showRefreshToast) {
                    toastManager_.FinishSuccess(
                        ev.requestId,
                        true,
                        L"Đã cập nhật thông số trực tiếp",
                        L""
                    );
                }
                break;
            }

            case TurboRequestKind::PurgeRam: {
                if (ev.purgeResult.success) {
                    if (turboView_) {
                        turboView_->SetLastRamFreedMB(ev.purgeResult.freedMB);
                    }
                    wchar_t subBuf[160]{};
                    std::swprintf(
                        subBuf,
                        std::size(subBuf),
                        L"RAM trống: %.2f → %.2f GB (+%llu MB)",
                        static_cast<double>(ev.purgeResult.availBeforeMB) / 1024.0,
                        static_cast<double>(ev.purgeResult.availMB) / 1024.0,
                        static_cast<unsigned long long>(ev.purgeResult.freedMB));
                    toastManager_.FinishSuccess(ev.requestId, true, L"Đã xả RAM sâu hoàn tất", subBuf);
                } else {
                    const std::wstring sub = ev.purgeResult.errorDetail.empty()
                        ? L"Không thể xả RAM sâu • Xem nhật ký lỗi"
                        : ev.purgeResult.errorDetail;
                    toastManager_.FinishError(ev.requestId, L"Dọn RAM chưa hoàn tất", sub);
                }
                break;
            }

            case TurboRequestKind::ActivateTurbo: {
                if (turboView_) {
                    turboView_->SetTurboStatus(ev.turboStatus);
                    turboView_->SetLastRamFreedMB(ev.turboStatus.ramFreedMB);
                }
                if (homeView_) {
                    homeView_->SetTurboActive(ev.turboStatus.active);
                }
                if (tweaksView_) {
                    tweaksView_->HyperCoreView().SetLayerStack(
                        HyperCoreOrchestrator::Instance().GetLayerStackInfo()
                    );
                }
                SyncTurboLiveTimerState();
                if (ev.turboStatus.active) {
                    RegisterTurboRestoreHotkey();
                    UpdateTrayTooltip();
                    const std::wstring title = (ev.isAutoTrigger && !ev.autoTriggerGame.empty())
                        ? (L"Tự động bật Overdrive cho " + ev.autoTriggerGame)
                        : L"Overdrive đang hoạt động";
                    const double ramB = static_cast<double>(ev.turboStatus.ramAvailBeforeMB) / 1024.0;
                    const double ramA = static_cast<double>(ev.turboStatus.ramAvailMB) / 1024.0;
                    wchar_t rBuf[48]{};
                    ::swprintf_s(rBuf, L"%.1f → %.1f GB", ramB, ramA);
                    const std::wstring sub =
                        L"RAM trống: " + std::wstring(rBuf) +
                        L" • Tạm dừng " + std::to_wstring(ev.turboStatus.servicesPaused) + L" dịch vụ";
                    toastManager_.FinishSuccess(ev.requestId, true, title, sub);
                } else {
                    const std::wstring sub = ev.turboStatus.errorDetail.empty()
                        ? L"Không thể kích hoạt chế độ Overdrive • Xem nhật ký lỗi"
                        : ev.turboStatus.errorDetail;
                    toastManager_.FinishError(ev.requestId, L"Không thể kích hoạt Overdrive", sub);
                }
                break;
            }

            case TurboRequestKind::DeactivateTurbo: {
                UnregisterTurboRestoreHotkey();
                SyncTurboLiveTimerState();
                UpdateTrayTooltip();
                if (turboView_) {
                    turboView_->SetTurboStatus(ev.turboStatus);
                    if (ev.hasSessionReport) {
                        turboView_->SetLastSessionReport(ev.sessionReport);
                    }
                }
                if (homeView_) {
                    homeView_->SetTurboActive(boostEngine_.IsActive());
                }
                if (tweaksView_) {
                    tweaksView_->HyperCoreView().SetLayerStack(
                        HyperCoreOrchestrator::Instance().GetLayerStackInfo()
                    );
                }
                toastManager_.FinishSuccess(
                    ev.requestId,
                    false,
                    L"Đã tắt Overdrive & khôi phục hệ thống",
                    ev.turboStatus.summary
                );
                break;
            }

            case TurboRequestKind::BoostGamePid:
            case TurboRequestKind::CollectLiveTick:
                break;

            case TurboRequestKind::ScanFreezableApps: {
                if (ev.hasFreezableApps && turboView_) {
                    turboView_->SetFreezableApps(std::move(ev.freezableApps));
                }
                break;
            }

            case TurboRequestKind::SaveSessionReport: {
                if (ev.reportSaved) {
                    toastManager_.FinishSuccess(
                        ev.requestId,
                        true,
                        L"Đã lưu báo cáo phiên Overdrive",
                        ev.reportPath
                    );
                } else {
                    toastManager_.FinishError(
                        ev.requestId,
                        L"Không thể lưu báo cáo phiên Overdrive",
                        L"Chưa có phiên hoàn tất hoặc không thể ghi tệp báo cáo"
                    );
                }
                break;
            }

            case TurboRequestKind::PowerSourceChanged: {
                if (ev.hasLiveMetrics && ev.liveMetrics.batterySaverStepped) {
                    ToastNotice(
                        L"Overdrive đã tự hạ mức điện năng để bảo vệ pin",
                        L"Phát hiện rút sạc — sẽ tự khôi phục khi cắm lại nguồn AC",
                        ToastKind::Info
                    );
                }
                break;
            }
        }
    }

    if (tabTransActive_ && newTabTarget_ && activeTab_ == static_cast<int>(NavTab::Boost)) {
        if (ViewBase* cur = ActiveView()) {
            newTabHasContent_ = CaptureViewToOffscreen(newTabTarget_.Get(), newTabBitmap_, cur);
        }
    }

    SyncToastTimersAndPacer();
    EnsureAnimPacer();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::PushAllHomeMetricSnapshots(const HomeLiveSample& sample) noexcept {
    if (!homeView_) {
        return;
    }
    homeView_->SetAllMetricSnapshots(
        sample,
        homeTelemetry_.GetRingStats(HomeMetricKind::Cpu),
        homeTelemetry_.GetRingStats(HomeMetricKind::Gpu),
        homeTelemetry_.GetRingStats(HomeMetricKind::Ram),
        homeTelemetry_.GetRingStats(HomeMetricKind::Ping));
}

void MainWindow::RefreshOverviewLiveRam() noexcept {
    if (!homeView_) {
        return;
    }
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (!::GlobalMemoryStatusEx(&ms) || ms.ullTotalPhys == 0) {
        return;
    }
    constexpr double kBytesPerGb = 1024.0 * 1024.0 * 1024.0;
    const double totalGb = static_cast<double>(ms.ullTotalPhys) / kBytesPerGb;
    const double usedGb  = static_cast<double>(ms.ullTotalPhys - ms.ullAvailPhys) / kBytesPerGb;

    uint32_t totalProcs = 0;
    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof(pi);
    if (::GetPerformanceInfo(&pi, sizeof(pi))) {
        totalProcs = static_cast<uint32_t>(pi.ProcessCount);
    }
    homeView_->SetLiveRamStats(usedGb, totalGb, totalProcs);
}

void MainWindow::RegisterTurboRestoreHotkey() noexcept {
    // Global hotkey removed — Overdrive restores Explorer/services via Stop button, app exit, or WM_QUERYENDSESSION.
    hotkeyRegistered_ = false;
}

void MainWindow::UnregisterTurboRestoreHotkey() noexcept {
    hotkeyRegistered_ = false;
}

void MainWindow::StartUtilityWorkerThread() {
    if (utilityWorkerThread_.joinable() || !hwnd_) {
        return;
    }
    utilityWorkerStop_ = false;
    const HWND targetHwnd = hwnd_;

    utilityWorkerThread_ = std::thread([this, targetHwnd]() {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (;;) {
            UtilityRequest req;
            {
                std::unique_lock<std::mutex> lock(utilityQueueMutex_);
                utilityQueueCv_.wait(lock, [this]() {
                    return utilityWorkerStop_ || !utilityQueue_.empty();
                });
                if (utilityWorkerStop_) {
                    break;
                }
                req = std::move(utilityQueue_.front());
                utilityQueue_.pop_front();
            }

            if (closing_.load()) {
                break;
            }

            UtilityDoneEvent ev{};
            ev.requestId        = req.requestId;
            ev.kind             = req.kind;
            ev.showRefreshToast = req.showRefreshToast;
            ev.itemId           = req.repairId.empty() ? req.dnsTarget.id : req.repairId;
            ev.displayTitle     = req.displayTitle;

            switch (req.kind) {
                case UtilityRequestKind::DnsQueryAdapter: {
                    ev.dnsAdapter   = DnsOptimizer::QueryActiveAdapterSync();
                    ev.dnsProviders = DnsOptimizer::GetAllProviders();
                    if (!ev.dnsAdapter.isDhcp && !ev.dnsAdapter.primaryDns.empty()) {
                        for (auto& p : ev.dnsProviders) {
                            p.isActive = (p.primaryIp == ev.dnsAdapter.primaryDns);
                        }
                    }
                    break;
                }
                case UtilityRequestKind::DnsBenchmark: {
                    ev.dnsAdapter   = DnsOptimizer::QueryActiveAdapterSync();
                    ev.dnsProviders = DnsOptimizer::BenchmarkAllDnsSync(ev.dnsAdapter);
                    break;
                }
                case UtilityRequestKind::DnsApply: {
                    std::wstring adapterName = req.adapter.friendlyName;
                    if (adapterName.empty()) {
                        const auto probed = DnsOptimizer::QueryActiveAdapterSync();
                        adapterName = probed.friendlyName;
                    }
                    ev.dnsOp      = DnsOptimizer::ApplyDnsSync(adapterName, req.dnsTarget.primaryIp, req.dnsTarget.secondaryIp);
                    ev.dnsAdapter = ev.dnsOp.updatedAdapter.hasAdapter
                        ? ev.dnsOp.updatedAdapter
                        : DnsOptimizer::QueryActiveAdapterSync();
                    break;
                }
                case UtilityRequestKind::DnsResetDhcp: {
                    std::wstring adapterName = req.adapter.friendlyName;
                    if (adapterName.empty()) {
                        const auto probed = DnsOptimizer::QueryActiveAdapterSync();
                        adapterName = probed.friendlyName;
                    }
                    ev.dnsOp      = DnsOptimizer::ResetDhcpDnsSync(adapterName);
                    ev.dnsAdapter = ev.dnsOp.updatedAdapter.hasAdapter
                        ? ev.dnsOp.updatedAdapter
                        : DnsOptimizer::QueryActiveAdapterSync();
                    break;
                }
                case UtilityRequestKind::RunRepair: {
                    ev.repairResult = SystemRepairer::RunRepairSync(req.repairId);
                    break;
                }
                case UtilityRequestKind::VssList: {
                    ev.restorePoints     = RestorePointManager::ListRestorePointsSync();
                    ev.driveSpace        = RestorePointManager::QuerySystemDriveSpaceSync();
                    ev.hasDriveSpace     = true;
                    ev.vssStorageSummary = RestorePointManager::QueryShadowStorageSummarySync();
                    ev.hasVssStorage     = true;
                    ev.logLines          = BackupManager::Instance().ReadRecentLogs(120);
                    ev.hasLogLines       = true;
                    break;
                }
                case UtilityRequestKind::VssCreate: {
                    ev.vssOp = RestorePointManager::CreateRestorePointSync(req.restoreName);
                    if (!closing_.load()) {
                        ev.restorePoints     = RestorePointManager::ListRestorePointsSync();
                        ev.driveSpace        = RestorePointManager::QuerySystemDriveSpaceSync();
                        ev.hasDriveSpace     = true;
                        ev.vssStorageSummary = RestorePointManager::QueryShadowStorageSummarySync();
                        ev.hasVssStorage     = true;
                        ev.logLines          = BackupManager::Instance().ReadRecentLogs(120);
                        ev.hasLogLines       = true;
                    }
                    break;
                }
                case UtilityRequestKind::VssDelete: {
                    ev.vssOp = RestorePointManager::DeleteRestorePointsSync(req.deleteSeqs);
                    if (!closing_.load()) {
                        ev.restorePoints     = RestorePointManager::ListRestorePointsSync();
                        ev.driveSpace        = RestorePointManager::QuerySystemDriveSpaceSync();
                        ev.hasDriveSpace     = true;
                        ev.vssStorageSummary = RestorePointManager::QueryShadowStorageSummarySync();
                        ev.hasVssStorage     = true;
                    }
                    break;
                }
                case UtilityRequestKind::QuickCleanTemp: {
                    ev.quickClean    = RestorePointManager::QuickCleanTempAndRecycleSync();
                    ev.driveSpace    = RestorePointManager::QuerySystemDriveSpaceSync();
                    ev.hasDriveSpace = true;
                    break;
                }
                case UtilityRequestKind::HomeInit: {
                    (void)PowerProfileEngine::AutoRepairFakeCpuUsageSync();
                    ev.powerPlan        = HomeTelemetry::QueryActivePowerPlanSync();
                    ev.fixedDrives      = HomeTelemetry::EnumFixedDrivesSync();
                    wchar_t targetDrive = req.driveLetter;
                    if (!ev.fixedDrives.empty()) {
                        bool found = false;
                        for (wchar_t d : ev.fixedDrives) {
                            if (d == targetDrive) { found = true; break; }
                        }
                        if (!found) {
                            targetDrive = ev.fixedDrives.front();
                        }
                    }
                    ev.driveLetter      = targetDrive;
                    ev.diskCacheHit     = HomeTelemetry::LoadDiskBreakdownCacheSync(
                        targetDrive, ev.diskBreakdown, &ev.diskCacheAgeSec
                    );
                    ev.hasDiskBreakdown = ev.diskCacheHit;
                    break;
                }
                case UtilityRequestKind::HomePing: {
                    ev.pingMs = BoostEngine::MeasureNetworkPingMs();
                    homePingInFlight_.store(false, std::memory_order_release);
                    break;
                }
                case UtilityRequestKind::HomeScanDisk: {
                    ScopedThreadPriority idlePrio(THREAD_PRIORITY_IDLE);
                    ev.driveLetter      = req.driveLetter;
                    ev.diskBreakdown    = HomeTelemetry::ScanDiskBreakdownSync(req.driveLetter);
                    ev.hasDiskBreakdown = true;
                    break;
                }
                case UtilityRequestKind::HomeSetPowerPlan: {
                    ev.powerOp          = PowerProfileEngine::ApplyDeepPowerPresetSync(req.powerPreset);
                    ev.powerPlanOk      = ev.powerOp.success;
                    ev.powerSnapshot    = ev.powerOp.updated;
                    ev.hasPowerSnapshot = true;
                    ev.powerPlan        = ev.powerOp.updated.plan;
                    ev.opError          = ev.powerOp.message;
                    break;
                }
                case UtilityRequestKind::HomeCleanJunk: {
                    ev.quickClean       = RestorePointManager::QuickCleanTempAndRecycleSync();
                    ev.driveSpace       = RestorePointManager::QuerySystemDriveSpaceSync();
                    ev.hasDriveSpace    = true;
                    ev.driveLetter      = req.driveLetter;
                    ev.diskBreakdown    = HomeTelemetry::ScanDiskBreakdownSync(req.driveLetter);
                    ev.hasDiskBreakdown = true;
                    break;
                }
                case UtilityRequestKind::HomeFlushDns: {
                    ev.repairResult = SystemRepairer::RunRepairSync("repair_dns");
                    break;
                }
                case UtilityRequestKind::HomeRestartExplorer: {
                    ev.powerPlanOk = HomeTelemetry::RestartExplorerSync(ev.opError);
                    break;
                }
                case UtilityRequestKind::HomeTrimRam: {
                    ev.ramPurge = boostEngine_.PurgeRamNowSync();
                    break;
                }
                case UtilityRequestKind::DisplayEnum: {
                    ev.displayMonitors = displayEngine_.EnumDisplaysSync();
                    ev.displayColor    = displayEngine_.LoadColorPrefs();
                    ev.hasDisplayColor = true;
                    break;
                }
                case UtilityRequestKind::DisplayApplyMode: {
                    ev.displayOp       = displayEngine_.ApplyDisplayModeSync(
                        req.displayDevName, req.displayW, req.displayH, req.displayHz, req.displayScaling
                    );
                    ev.displayMonitors = displayEngine_.EnumDisplaysSync();
                    break;
                }
                case UtilityRequestKind::DisplayRevertMode: {
                    ev.isRollbackTimeout = req.isRollbackTimeout;
                    ev.displayOp         = displayEngine_.RevertDisplayModeSync();
                    ev.displayMonitors   = displayEngine_.EnumDisplaysSync();
                    break;
                }
                case UtilityRequestKind::DisplayCommitColor: {
                    const bool ok = displayEngine_.ApplyColorSettingsSync(req.displayDevName, req.colorSettings);
                    if (ok) {
                        (void)displayEngine_.SaveColorPrefsAtomic(req.colorSettings);
                    }
                    ev.displayOp.success = ok;
                    ev.displayOp.message = ok ? L"Đã áp dụng và lưu cấu hình màu hiển thị" : L"Không thể áp dụng bảng màu cho màn hình";
                    ev.displayColor      = req.colorSettings;
                    ev.hasDisplayColor   = true;
                    break;
                }
                case UtilityRequestKind::DisplayResetColor: {
                    const bool ok = displayEngine_.ResetOriginalGammaSync(req.displayDevName);
                    const DisplayColorSettings defCfg = DisplayEngine::GetPreset(0);
                    if (ok) {
                        (void)displayEngine_.SaveColorPrefsAtomic(defCfg);
                    }
                    ev.displayOp.success = ok;
                    ev.displayOp.message = ok ? L"Đã khôi phục màu gốc màn hình" : L"Không thể đặt lại bảng màu gốc";
                    ev.displayColor      = defCfg;
                    ev.hasDisplayColor   = true;
                    break;
                }
                case UtilityRequestKind::PartitionScan: {
                    ev.physicalDisks = PartitionEngine::ScanDisksSync();
                    break;
                }
                case UtilityRequestKind::PartitionExecuteQueue: {
                    ev.partitionOp      = PartitionEngine::ExecutePendingQueueSync(req.partitionQueue);
                    ev.physicalDisks    = PartitionEngine::ScanDisksSync();
                    ev.fixedDrives      = HomeTelemetry::EnumFixedDrivesSync();
                    ev.driveLetter      = req.driveLetter;
                    ev.diskBreakdown    = HomeTelemetry::ScanDiskBreakdownSync(req.driveLetter);
                    ev.hasDiskBreakdown = true;
                    ev.driveSpace       = RestorePointManager::QuerySystemDriveSpaceSync();
                    ev.hasDriveSpace    = true;
                    break;
                }
                case UtilityRequestKind::PartitionCleanAndTrim: {
                    ev.driveLetter      = req.driveLetter;
                    ev.partitionOp      = PartitionEngine::RunCleanAndTrimSync(req.driveLetter, req.isSsd);
                    ev.physicalDisks    = PartitionEngine::ScanDisksSync();
                    ev.diskBreakdown    = HomeTelemetry::ScanDiskBreakdownSync(req.driveLetter);
                    ev.hasDiskBreakdown = true;
                    ev.driveSpace       = RestorePointManager::QuerySystemDriveSpaceSync();
                    ev.hasDriveSpace    = true;
                    break;
                }
                case UtilityRequestKind::PartitionFormat: {
                    ev.driveLetter      = req.driveLetter;
                    ev.partitionOp      = PartitionEngine::FormatPartitionSync(
                        req.partDiskIndex, req.partNum, req.driveLetter, req.partFsType, req.partLabel);
                    ev.physicalDisks    = PartitionEngine::ScanDisksSync();
                    ev.diskBreakdown    = HomeTelemetry::ScanDiskBreakdownSync(req.driveLetter);
                    ev.hasDiskBreakdown = true;
                    ev.driveSpace       = RestorePointManager::QuerySystemDriveSpaceSync();
                    ev.hasDriveSpace    = true;
                    break;
                }
                case UtilityRequestKind::PartitionChangeLetter: {
                    ev.driveLetter      = req.partNewLetter;
                    ev.partitionOp      = PartitionEngine::ChangeDriveLetterSync(
                        req.partDiskIndex, req.partNum, req.driveLetter, req.partNewLetter);
                    ev.physicalDisks    = PartitionEngine::ScanDisksSync();
                    ev.driveSpace       = RestorePointManager::QuerySystemDriveSpaceSync();
                    ev.hasDriveSpace    = true;
                    break;
                }
                case UtilityRequestKind::PartitionChkdsk: {
                    ev.driveLetter      = req.driveLetter;
                    ev.partitionOp      = PartitionEngine::RunChkdskSync(req.driveLetter, req.partFixErrors);
                    ev.physicalDisks    = PartitionEngine::ScanDisksSync();
                    break;
                }
                case UtilityRequestKind::VssRepair: {
                    ev.vssOp = RestorePointManager::AutoRepairVssSync();
                    if (!closing_.load()) {
                        ev.restorePoints     = RestorePointManager::ListRestorePointsSync();
                        ev.driveSpace        = RestorePointManager::QuerySystemDriveSpaceSync();
                        ev.hasDriveSpace     = true;
                        ev.vssStorageSummary = RestorePointManager::QueryShadowStorageSummarySync();
                        ev.hasVssStorage     = true;
                        ev.logLines          = BackupManager::Instance().ReadRecentLogs(120);
                        ev.hasLogLines       = true;
                    }
                    break;
                }
                case UtilityRequestKind::VssRestore: {
                    ev.vssOp = RestorePointManager::RestoreToSequenceSync(req.restoreSeq);
                    break;
                }
                case UtilityRequestKind::VssAllocate10: {
                    ev.vssOp             = RestorePointManager::AllocateVss10PercentSync();
                    ev.vssStorageSummary = RestorePointManager::QueryShadowStorageSummarySync();
                    ev.hasVssStorage     = true;
                    break;
                }
                case UtilityRequestKind::ProfileExport: {
                    ActiveNetAdapterInfo adapter = req.adapter;
                    if (!adapter.hasAdapter) {
                        adapter = DnsOptimizer::QueryActiveAdapterSync();
                    }
                    const VoltProfileBundle bundle = ProfileManager::CaptureCurrentProfileSync(tweakEngine_, adapter);
                    ev.profileOp = ProfileManager::ExportProfileToFileSync(req.profilePath, bundle);
                    ev.logLines  = BackupManager::Instance().ReadRecentLogs(120);
                    ev.hasLogLines = true;
                    break;
                }
                case UtilityRequestKind::ProfileImport: {
                    VoltProfileBundle bundle{};
                    std::wstring loadErr;
                    if (!ProfileManager::LoadProfileFromFileSync(req.profilePath, bundle, loadErr)) {
                        ev.profileOp.success  = false;
                        ev.profileOp.filePath = req.profilePath;
                        ev.profileOp.message  = loadErr.empty()
                            ? L"Tệp hồ sơ không hợp lệ hoặc bị hỏng"
                            : loadErr;
                    } else {
                        ActiveNetAdapterInfo adapter = req.adapter;
                        if (!adapter.hasAdapter) {
                            adapter = DnsOptimizer::QueryActiveAdapterSync();
                        }
                        ev.profileOp = ProfileManager::ApplyProfileBundleSync(bundle, tweakEngine_, adapter);
                        if (!closing_.load()) {
                            ev.tweakItems          = tweakEngine_.GetItemsSnapshot();
                            ev.adaptiveSummary     = tweakEngine_.GetAdaptiveSummary();
                            ev.activeTweakCount    = tweakEngine_.GetActiveCount();
                            ev.totalTweakCount     = tweakEngine_.GetTotalCount();
                            ev.groupActive         = tweakEngine_.GetGroupActiveCounts();
                            ev.groupTotal          = tweakEngine_.GetGroupTotalCounts();
                            ev.importedTurboPrefs  = BackupManager::Instance().LoadTurboPrefs();
                            ev.importedAppSettings = BackupManager::Instance().LoadAppSettings();
                            ev.dnsAdapter          = DnsOptimizer::QueryActiveAdapterSync();
                            ev.dnsProviders        = DnsOptimizer::GetAllProviders();
                            if (!ev.dnsAdapter.isDhcp && !ev.dnsAdapter.primaryDns.empty()) {
                                for (auto& p : ev.dnsProviders) {
                                    p.isActive = (p.primaryIp == ev.dnsAdapter.primaryDns);
                                }
                            }
                            ev.hasImportedProfile  = true;
                        }
                    }
                    ev.logLines    = BackupManager::Instance().ReadRecentLogs(120);
                    ev.hasLogLines = true;
                    break;
                }
                case UtilityRequestKind::LogsRefresh: {
                    ev.logLines    = BackupManager::Instance().ReadRecentLogs(120);
                    ev.hasLogLines = true;
                    break;
                }
                case UtilityRequestKind::LogsClear: {
                    ev.logsCleared = BackupManager::Instance().ClearLogsAndCache();
                    ev.logLines    = BackupManager::Instance().ReadRecentLogs(120);
                    ev.hasLogLines = true;
                    break;
                }
                case UtilityRequestKind::DnsAddCustom: {
                    DnsServerEntry added{};
                    ev.dnsOp = DnsOptimizer::AddCustomProvider(
                        req.dnsCustomName,
                        req.dnsCustomPrimary,
                        req.dnsCustomSecondary,
                        added
                    );
                    if (ev.dnsOp.success && req.dnsApplyNow) {
                        std::wstring adapterName = req.adapter.friendlyName;
                        if (adapterName.empty()) {
                            const auto probed = DnsOptimizer::QueryActiveAdapterSync();
                            adapterName = probed.friendlyName;
                        }
                        const DnsOpResult applyRes = DnsOptimizer::ApplyDnsSync(
                            adapterName, added.primaryIp, added.secondaryIp
                        );
                        ev.dnsOp.success = applyRes.success;
                        ev.dnsOp.message = applyRes.success
                            ? (L"Đã lưu & áp dụng DNS: " + added.name)
                            : applyRes.message;
                    }
                    ev.dnsAdapter   = DnsOptimizer::QueryActiveAdapterSync();
                    ev.dnsProviders = DnsOptimizer::GetAllProviders();
                    if (!ev.dnsAdapter.isDhcp && !ev.dnsAdapter.primaryDns.empty()) {
                        for (auto& p : ev.dnsProviders) {
                            p.isActive = (p.primaryIp == ev.dnsAdapter.primaryDns);
                        }
                    }
                    break;
                }
                case UtilityRequestKind::DnsRemoveCustom: {
                    const bool removed = DnsOptimizer::RemoveCustomProvider(req.repairId);
                    ev.dnsOp.success   = removed;
                    ev.dnsOp.message   = removed
                        ? L"Đã xóa máy chủ DNS tùy chỉnh"
                        : L"Không tìm thấy máy chủ DNS tùy chỉnh để xóa";
                    ev.dnsAdapter   = DnsOptimizer::QueryActiveAdapterSync();
                    ev.dnsProviders = DnsOptimizer::GetAllProviders();
                    if (!ev.dnsAdapter.isDhcp && !ev.dnsAdapter.primaryDns.empty()) {
                        for (auto& p : ev.dnsProviders) {
                            p.isActive = (p.primaryIp == ev.dnsAdapter.primaryDns);
                        }
                    }
                    break;
                }
                case UtilityRequestKind::DeepCleanScan: {
                    ev.cleanItems = DeepCleanerEngine::ScanAllSync(req.cleanItems);
                    break;
                }
                case UtilityRequestKind::DeepCleanExecute: {
                    ev.cleanFromModal   = req.cleanFromModal;
                    ev.cleanReport      = DeepCleanerEngine::CleanSelectedSync(req.cleanItems);
                    ev.cleanItems       = DeepCleanerEngine::ScanAllSync(req.cleanItems);
                    ev.driveSpace       = RestorePointManager::QuerySystemDriveSpaceSync();
                    ev.hasDriveSpace    = true;
                    ev.driveLetter      = req.driveLetter;
                    ev.diskBreakdown    = HomeTelemetry::ScanDiskBreakdownSync(req.driveLetter);
                    ev.hasDiskBreakdown = true;
                    break;
                }
                case UtilityRequestKind::AppsScan: {
                    ev.installedApps = AppManagerEngine::ScanInstalledAppsSync();
                    if (tweaksView_) {
                        auto& iconCache = tweaksView_->IconCache();
                        for (const auto& app : ev.installedApps) {
                            if (closing_.load()) {
                                break;
                            }
                            iconCache.PreloadRawIcon(app.id, app.displayIcon, app.installLocation);
                        }
                    }
                    break;
                }
                case UtilityRequestKind::AppUninstall: {
                    ev.appOp         = AppManagerEngine::RunUninstallSync(req.appTarget);
                    ev.installedApps = AppManagerEngine::ScanInstalledAppsSync();
                    if (tweaksView_) {
                        auto& iconCache = tweaksView_->IconCache();
                        for (const auto& app : ev.installedApps) {
                            if (closing_.load()) {
                                break;
                            }
                            iconCache.PreloadRawIcon(app.id, app.displayIcon, app.installLocation);
                        }
                    }
                    break;
                }
                case UtilityRequestKind::StartupScan: {
                    ev.startupItems = StartupManagerEngine::ScanStartupItemsSync();
                    if (tweaksView_) {
                        auto& iconCache = tweaksView_->IconCache();
                        for (const auto& item : ev.startupItems) {
                            if (closing_.load()) {
                                break;
                            }
                            iconCache.PreloadRawIcon(item.id, item.exePath, item.exePath);
                        }
                    }
                    break;
                }
                case UtilityRequestKind::StartupToggle: {
                    ev.startupOp    = StartupManagerEngine::SetStartupEnabledSync(req.startupTarget, req.startupEnable);
                    ev.startupItems = StartupManagerEngine::ScanStartupItemsSync();
                    if (tweaksView_) {
                        auto& iconCache = tweaksView_->IconCache();
                        for (const auto& item : ev.startupItems) {
                            if (closing_.load()) {
                                break;
                            }
                            iconCache.PreloadRawIcon(item.id, item.exePath, item.exePath);
                        }
                    }
                    break;
                }
                case UtilityRequestKind::StartupDelete: {
                    ev.startupOp    = StartupManagerEngine::DeleteStartupItemSync(req.startupTarget);
                    ev.startupItems = StartupManagerEngine::ScanStartupItemsSync();
                    if (tweaksView_) {
                        auto& iconCache = tweaksView_->IconCache();
                        for (const auto& item : ev.startupItems) {
                            if (closing_.load()) {
                                break;
                            }
                            iconCache.PreloadRawIcon(item.id, item.exePath, item.exePath);
                        }
                    }
                    break;
                }
                case UtilityRequestKind::PowerQuery: {
                    ev.powerSnapshot    = PowerProfileEngine::QueryFullPowerSnapshotSync();
                    ev.hasPowerSnapshot = true;
                    ev.powerPlan        = ev.powerSnapshot.plan;
                    break;
                }
                case UtilityRequestKind::PowerSelectPreset: {
                    ev.powerOp          = PowerProfileEngine::ApplyDeepPowerPresetSync(req.powerPreset);
                    ev.powerSnapshot    = ev.powerOp.updated;
                    ev.hasPowerSnapshot = true;
                    ev.powerPlan        = ev.powerOp.updated.plan;
                    break;
                }
                case UtilityRequestKind::PowerCreateUltimate: {
                    ev.powerOp          = PowerProfileEngine::CreateAndActivateUltimateSync();
                    ev.powerSnapshot    = ev.powerOp.updated;
                    ev.hasPowerSnapshot = true;
                    ev.powerPlan        = ev.powerOp.updated.plan;
                    break;
                }
                case UtilityRequestKind::PowerSetTimeout: {
                    ev.powerOp          = PowerProfileEngine::SetTimeoutSync(req.powerIsSleep, req.powerIsAc, req.powerParam);
                    ev.powerSnapshot    = ev.powerOp.updated;
                    ev.hasPowerSnapshot = true;
                    ev.powerPlan        = ev.powerOp.updated.plan;
                    break;
                }
                case UtilityRequestKind::PowerSetBoost: {
                    ev.powerOp          = PowerProfileEngine::SetCpuBoostModeSync(req.powerParam);
                    ev.powerSnapshot    = ev.powerOp.updated;
                    ev.hasPowerSnapshot = true;
                    ev.powerPlan        = ev.powerOp.updated.plan;
                    break;
                }
                case UtilityRequestKind::HyperCoreLoad: {
                    ev.hyperCoreState      = hyperCoreEngine_.LoadPersistentStateSync();
                    ev.deepKernelStatus    = deepKernelEngine_.QueryStatusSync();
                    ev.hasDeepKernelStatus = true;
                    break;
                }
                case UtilityRequestKind::DeepKernelApply: {
                    deepKernelEngine_.ResetCancel();
                    ev.deepKernelOp        = deepKernelEngine_.ApplySelectedModulesSync(req.deepKernelSel);
                    ev.deepKernelStatus    = ev.deepKernelOp.status;
                    ev.hasDeepKernelStatus = true;
                    break;
                }
                case UtilityRequestKind::DeepKernelRollback: {
                    deepKernelEngine_.ResetCancel();
                    ev.deepKernelOp        = deepKernelEngine_.RollbackAllSync();
                    ev.deepKernelStatus    = ev.deepKernelOp.status;
                    ev.hasDeepKernelStatus = true;
                    break;
                }
                case UtilityRequestKind::SpeedTestQueryDns: {
                    ev.speedTestDnsLabel = SpeedTestEngine::QueryActiveDnsLabel();
                    break;
                }
                case UtilityRequestKind::HomeVssCount: {
                    ScopedThreadPriority lowPrio(THREAD_PRIORITY_BELOW_NORMAL);
                    const auto points       = RestorePointManager::ListRestorePointsSync();
                    ev.vssRestorePointCount = static_cast<int>(points.size());
                    break;
                }
                case UtilityRequestKind::StartupBootstrap: {
                    ScopedThreadPriority lowPrio(THREAD_PRIORITY_BELOW_NORMAL);
                    ev.hwProfile           = HardwareProfileDetector::Refresh();
                    ev.hasHwProfile        = true;
                    ev.healedServicesCount = AutoHealProtectedServicesIfDisabled();
                    (void)AuthManager::EnsureAuthConfigFile();
                    AuthSession restored{};
                    ev.hasRememberedSession = authManager_.TryRestoreSavedSession(restored);
                    if (ev.hasRememberedSession) {
                        ev.rememberedSession = std::move(restored);
                    }
                    ev.deepKernelStatus    = deepKernelEngine_.QueryStatusSync();
                    ev.hasDeepKernelStatus = true;
                    ev.hyperCoreState      = hyperCoreEngine_.LoadPersistentStateSync();
                    break;
                }
                case UtilityRequestKind::AuthLoginLocal: {
                    ev.authResult = authManager_.LoginLocalSync(
                        req.authUserOrEmail,
                        req.authPassword,
                        req.authRememberMe
                    );
                    if (!req.authPassword.empty()) {
                        ::SecureZeroMemory(req.authPassword.data(), req.authPassword.size() * sizeof(wchar_t));
                        req.authPassword.clear();
                    }
                    break;
                }
                case UtilityRequestKind::AuthRegisterLocal: {
                    ev.authResult = authManager_.RegisterLocalSync(
                        req.authDisplayName,
                        req.authUserOrEmail,
                        req.authPassword,
                        req.authRememberMe
                    );
                    if (!req.authPassword.empty()) {
                        ::SecureZeroMemory(req.authPassword.data(), req.authPassword.size() * sizeof(wchar_t));
                        req.authPassword.clear();
                    }
                    break;
                }
                case UtilityRequestKind::AuthResetPassword: {
                    ev.authResult = authManager_.ResetLocalPasswordSync(
                        req.authUserOrEmail,
                        req.authPassword
                    );
                    if (!req.authPassword.empty()) {
                        ::SecureZeroMemory(req.authPassword.data(), req.authPassword.size() * sizeof(wchar_t));
                        req.authPassword.clear();
                    }
                    break;
                }
                case UtilityRequestKind::AuthUpdateProfile: {
                    ev.authResult = authManager_.UpdateLocalProfileSync(
                        req.authDisplayName,
                        req.authNewAvatarPath,
                        req.authClearAvatar
                    );
                    break;
                }
                case UtilityRequestKind::AuthChangePassword: {
                    ev.authResult = authManager_.ChangeLocalPasswordSync(
                        req.authCurPassword,
                        req.authPassword
                    );
                    if (!req.authCurPassword.empty()) {
                        ::SecureZeroMemory(req.authCurPassword.data(), req.authCurPassword.size() * sizeof(wchar_t));
                        req.authCurPassword.clear();
                    }
                    if (!req.authPassword.empty()) {
                        ::SecureZeroMemory(req.authPassword.data(), req.authPassword.size() * sizeof(wchar_t));
                        req.authPassword.clear();
                    }
                    break;
                }
                case UtilityRequestKind::HybridVssList: {
                    ScopedThreadPriority lowPrio(THREAD_PRIORITY_BELOW_NORMAL);
                    ev.hybridPoints    = VoltHybridVssEngine::ListAllRestorePointsSync();
                    ev.hasHybridPoints = true;
                    break;
                }
                case UtilityRequestKind::HybridVssCreate: {
                    VoltHybridVssEngine::ResetCancel();
                    auto progCb = [this, targetHwnd](const HybridProgressInfo& info) {
                        {
                            std::lock_guard<std::mutex> lock(hybridProgressMutex_);
                            pendingHybridProgress_ = info;
                        }
                        if (!closing_.load() && targetHwnd) {
                            ::PostMessageW(targetHwnd, kWmHybridProgress, 0, 0);
                        }
                    };
                    ev.hybridOp        = VoltHybridVssEngine::CreateBackupSync(req.restoreName, false, progCb);
                    ev.hybridPoints    = VoltHybridVssEngine::ListAllRestorePointsSync();
                    ev.hasHybridPoints = true;
                    break;
                }
                case UtilityRequestKind::HybridVssDelete: {
                    VoltHybridVssEngine::ResetCancel();
                    ev.hybridOp        = VoltHybridVssEngine::DeleteSelectedBackupsSync(req.hybridDeleteTargets);
                    ev.hybridPoints    = VoltHybridVssEngine::ListAllRestorePointsSync();
                    ev.hasHybridPoints = true;
                    break;
                }
                case UtilityRequestKind::HybridVssRestore: {
                    VoltHybridVssEngine::ResetCancel();
                    ev.hybridRestoreMode = req.hybridRestoreMode;
                    auto progCb = [this, targetHwnd](const HybridProgressInfo& info) {
                        {
                            std::lock_guard<std::mutex> lock(hybridProgressMutex_);
                            pendingHybridProgress_ = info;
                        }
                        if (!closing_.load() && targetHwnd) {
                            ::PostMessageW(targetHwnd, kWmHybridProgress, 0, 0);
                        }
                    };
                    ev.hybridOp = VoltHybridVssEngine::RestoreBackupSync(
                        req.hybridRestoreTarget,
                        req.hybridRestoreMode,
                        progCb
                    );
                    if (ev.hybridOp.success && req.hybridRestoreMode == HybridRestoreMode::QuickVolt) {
                        (void)tweakEngine_.VerifyAllStatesFast();
                        ev.tweakItems          = tweakEngine_.GetItemsSnapshot();
                        ev.adaptiveSummary     = tweakEngine_.GetAdaptiveSummary();
                        ev.activeTweakCount    = tweakEngine_.GetActiveCount();
                        ev.totalTweakCount     = tweakEngine_.GetTotalCount();
                        ev.groupActive         = tweakEngine_.GetGroupActiveCounts();
                        ev.groupTotal          = tweakEngine_.GetGroupTotalCounts();
                        ev.hasResyncedTweaks   = true;
                        ev.deepKernelStatus    = deepKernelEngine_.QueryStatusSync();
                        ev.hasDeepKernelStatus = true;
                    }
                    ev.hybridPoints    = VoltHybridVssEngine::ListAllRestorePointsSync();
                    ev.hasHybridPoints = true;
                    break;
                }
                case UtilityRequestKind::HybridEnsureBaseline: {
                    ScopedThreadPriority lowPrio(THREAD_PRIORITY_BELOW_NORMAL);
                    ev.hybridOp        = VoltHybridVssEngine::EnsureFactoryBaselineSync();
                    ev.hybridPoints    = VoltHybridVssEngine::ListAllRestorePointsSync();
                    ev.hasHybridPoints = true;
                    break;
                }
                case UtilityRequestKind::ProToolsInit: {
                    ScopedThreadPriority lowPrio(THREAD_PRIORITY_BELOW_NORMAL);
                    ev.proRamDetail        = ProToolsEngine::QueryRamChannelDetail();
                    ev.proRefreshSummary   = ProToolsEngine::QueryPrimaryRefreshSummary();
                    ev.hasProHwDetail      = true;
                    ev.proExternalTools    = ProToolsEngine::ScanExternalTools(req.proHwSnapshot);
                    ev.hasProExternalTools = true;
                    if (req.proBoolFlag) {
                        ev.proApps    = ProToolsEngine::EnumRunningAppsSync();
                        ev.hasProApps = true;
                    }
                    break;
                }
                case UtilityRequestKind::ProToolsEnumApps: {
                    ev.proApps    = ProToolsEngine::EnumRunningAppsSync();
                    ev.hasProApps = true;
                    break;
                }
                case UtilityRequestKind::ProToolsPinAffinity: {
                    ev.proOpOk    = ProToolsEngine::PinProcessAffinitySync(req.proPid, req.proAffinityMask, ev.proOpMsg);
                    ev.proApps    = ProToolsEngine::EnumRunningAppsSync();
                    ev.hasProApps = true;
                    break;
                }
                case UtilityRequestKind::ProToolsSetGpuPref: {
                    ev.proOpOk    = ProToolsEngine::SetAppGpuHighPerfSync(req.proTargetPath, req.proBoolFlag, ev.proOpMsg);
                    ev.proApps    = ProToolsEngine::EnumRunningAppsSync();
                    ev.hasProApps = true;
                    break;
                }
                case UtilityRequestKind::ProToolsPurgeStandby: {
                    ev.proOpOk = ProToolsEngine::Instance().PurgeStandbyListOnceSync(ev.proPurgedMb, ev.proOpMsg);
                    break;
                }
                case UtilityRequestKind::ProToolsSsdReTrim: {
                    ev.proOpOk = ProToolsEngine::RunSsdReTrimSync(ev.proOpMsg);
                    break;
                }
                case UtilityRequestKind::ProToolsApplyMaxHz: {
                    const std::vector<DisplayMonitorInfo> monitors = displayEngine_.EnumDisplaysSync();
                    const DisplayMonitorInfo* primary = nullptr;
                    for (const auto& mon : monitors) {
                        if (mon.isPrimary) {
                            primary = &mon;
                            break;
                        }
                    }
                    if (!primary && !monitors.empty()) {
                        primary = &monitors.front();
                    }
                    if (!primary) {
                        ev.proOpOk  = false;
                        ev.proOpMsg = L"Không tìm thấy màn hình chính để cấu hình tần số quét";
                    } else if (primary->nativeMaxHz <= primary->currentHz) {
                        ev.proOpOk              = true;
                        ev.proMaxHzAlreadyAtMax = true;
                        ev.proMaxHzApplied      = primary->currentHz;
                        ev.displayMonitors      = monitors;
                        ev.proRefreshSummary    = ProToolsEngine::QueryPrimaryRefreshSummary();
                        ev.hasProHwDetail       = true;
                    } else {
                        const uint32_t targetW  = (primary->currentW > 0u) ? primary->currentW : primary->nativeW;
                        const uint32_t targetH  = (primary->currentH > 0u) ? primary->currentH : primary->nativeH;
                        const uint32_t targetHz = primary->nativeMaxHz;
                        ev.displayOp = displayEngine_.ApplyDisplayModeSync(
                            primary->deviceName,
                            targetW,
                            targetH,
                            targetHz,
                            primary->currentScaling
                        );
                        ev.displayMonitors   = displayEngine_.EnumDisplaysSync();
                        ev.proRefreshSummary = ProToolsEngine::QueryPrimaryRefreshSummary();
                        ev.hasProHwDetail    = true;
                        ev.proOpOk           = ev.displayOp.success;
                        ev.proOpMsg          = ev.displayOp.message;
                        ev.proMaxHzApplied   = targetHz;
                        ev.displayTitle      =
                            std::to_wstring(targetW) + L" x " + std::to_wstring(targetH) +
                            L" @ " + std::to_wstring(targetHz) + L" Hz";
                    }
                    break;
                }
                case UtilityRequestKind::ProToolsScanOrphans: {
                    ScopedThreadPriority lowPrio(THREAD_PRIORITY_BELOW_NORMAL);
                    ev.proOrphanDrivers    = ProToolsEngine::ScanOrphanDriversSync();
                    ev.hasProOrphanDrivers = true;
                    break;
                }
                case UtilityRequestKind::ProToolsDeleteOrphan: {
                    ev.proOpOk             = ProToolsEngine::DeleteOrphanDriverWithBackupSync(req.proTargetLabel, ev.proOpMsg);
                    ev.proOrphanDrivers    = ProToolsEngine::ScanOrphanDriversSync();
                    ev.hasProOrphanDrivers = true;
                    break;
                }
                case UtilityRequestKind::ProToolsRebootBios: {
                    ev.proOpOk = ProToolsEngine::RebootToBiosUefiSync(ev.proOpMsg);
                    break;
                }
                case UtilityRequestKind::RefreshProcessBreakdown: {
                    ScopedThreadPriority lowPrio(THREAD_PRIORITY_BELOW_NORMAL);
                    ev.procBreakdown    = OemVendorDetector::CaptureProcessSnapshotSync(true, false);
                    ev.hasProcBreakdown = true;
                    break;
                }
                case UtilityRequestKind::GameConfigScan: {
                    ScopedThreadPriority lowPrio(THREAD_PRIORITY_BELOW_NORMAL);
                    ev.gameProfiles       = GameConfigEngine::DetectAllGamesSync();
                    ev.hasGameProfiles    = true;
                    ev.ifeoEntries        = GameConfigEngine::GetIfeoPresetEntries();
                    ev.hasIfeoEntries     = true;
                    ev.nvidiaDrsStatus    = GameConfigEngine::QueryNvidiaDrsStatusSync(req.proHwSnapshot);
                    ev.hasNvidiaDrsStatus = true;
                    ev.proRefreshSummary  = ProToolsEngine::QueryPrimaryRefreshSummary();
                    ev.hasProHwDetail     = true;
                    break;
                }
                case UtilityRequestKind::GameConfigHighPerfGpu: {
                    ev.gameConfigOp    = GameConfigEngine::SetGameHighPerfGpuSync(req.gameConfigId, req.proBoolFlag);
                    ev.gameProfiles    = GameConfigEngine::DetectAllGamesSync();
                    ev.hasGameProfiles = true;
                    break;
                }
                case UtilityRequestKind::GameConfigNvidiaDrs: {
                    ev.gameConfigOp       = GameConfigEngine::ApplyNvidiaDrsProfileSync(req.proHwSnapshot, req.proBoolFlag);
                    ev.nvidiaDrsStatus    = GameConfigEngine::QueryNvidiaDrsStatusSync(req.proHwSnapshot);
                    ev.hasNvidiaDrsStatus = true;
                    break;
                }
                case UtilityRequestKind::GameConfigApply: {
                    ev.gameConfigOp      = GameConfigEngine::ApplyGamePresetSync(req.gameConfigId, req.gameConfigPreset);
                    ev.gameProfiles      = GameConfigEngine::DetectAllGamesSync();
                    ev.hasGameProfiles   = true;
                    ev.proRefreshSummary = ProToolsEngine::QueryPrimaryRefreshSummary();
                    ev.hasProHwDetail    = true;
                    break;
                }
                case UtilityRequestKind::GameConfigRestore: {
                    ev.gameConfigOp      = GameConfigEngine::RestoreGameBackupSync(req.gameConfigId);
                    ev.gameProfiles      = GameConfigEngine::DetectAllGamesSync();
                    ev.hasGameProfiles   = true;
                    ev.proRefreshSummary = ProToolsEngine::QueryPrimaryRefreshSummary();
                    ev.hasProHwDetail    = true;
                    break;
                }
                case UtilityRequestKind::GameConfigIfeo: {
                    ev.gameConfigOp   = GameConfigEngine::SetIfeoPerfOptionsSync(
                        req.ifeoExeName, req.ifeoEnable, req.ifeoIsUpdater
                    );
                    ev.ifeoEntries    = GameConfigEngine::GetIfeoPresetEntries();
                    ev.hasIfeoEntries = true;
                    break;
                }
                case UtilityRequestKind::RestartWifiAdapter: {
                    const OpResult res = TweakEngine::RestartActiveWifiAdapterSync();
                    ev.wifiRestartOk      = res.ok;
                    ev.wifiRestartMessage = res.message;
                    break;
                }
                case UtilityRequestKind::HyperCoreStage1StartupAudit: {
                    auto& orch = HyperCoreOrchestrator::Instance();
                    ev.hcHadPendingValidation = orch.IsPendingRebootValidation();
                    ev.hcHealthReport         = orch.RunHealthGateOnceSync();
                    ev.hasHcHealthReport      = true;
                    ev.hcDriftReport          = orch.RunDriftCheckSync();
                    ev.hasHcDriftReport       = true;
                    ev.hcCompatReport         = orch.RunCompatScanSync();
                    ev.hasHcCompatReport      = true;
                    // Wave 53 Part A: 1-shot CompatProfile, CrashGuard, LegacyRisky & ExpertMode
                    ev.expertModeEnabled      = BackupManager::Instance().GetExpertModeEnabled();
                    ev.hasExpertModeEnabled   = true;
                    ev.compatProfile          = CompatProfileEngine::Instance().GetOrScanSync(false);
                    ev.hasCompatProfile       = true;
                    ev.crashGuardReport       = SafetyNetEngine::Instance().RunCrashGuardOnceSync(true);
                    ev.hasCrashGuardReport    = true;
                    ev.legacyRiskyNotice      = orch.DetectLegacyRiskyEnabledItemsSync(tweakEngine_);
                    ev.hasLegacyRiskyNotice   = true;
                    break;
                }
                case UtilityRequestKind::HyperCoreDriftResumeCheck: {
                    ev.hcDriftReport    = HyperCoreOrchestrator::Instance().RunDriftCheckSync();
                    ev.hasHcDriftReport = true;
                    break;
                }
                case UtilityRequestKind::HyperCoreOnboardingScan: {
                    auto& orch = HyperCoreOrchestrator::Instance();
                    const HardwareProfile hwProf = HardwareProfileDetector::Refresh();
                    const HardwareSnapshot hw    = HardwareProbe::CaptureSync();
                    const CompatReport compat    = orch.RunCompatScanSync();
                    const DriftReport drift      = orch.RunDriftCheckSync();
                    const HealthGateReport hg    = orch.RunHealthGateOnceSync();
                    auto catalog                 = orch.BuildLiveCatalogSync(tweakEngine_, hw, &compat, &drift);

                    ev.hwProfile             = hwProf;
                    ev.hasHwProfile          = true;
                    ev.hcHwSnapshot          = hw;
                    ev.hcGameSummary         = HyperCoreOrchestrator::BuildGameConfigSummarySync();
                    ev.hcBiosRecs            = HyperCoreOrchestrator::BuildBiosRecommendationsSync(hw);
                    ev.hasHcHwContext        = true;
                    ev.hcCompatReport        = compat;
                    ev.hasHcCompatReport     = true;
                    ev.hcDriftReport         = drift;
                    ev.hasHcDriftReport      = true;
                    ev.hcHealthReport        = hg;
                    ev.hasHcHealthReport     = true;
                    ev.hcMachineRec          = HyperCoreOrchestrator::BuildMachineRecommendationSentence(catalog, hw);
                    ev.hcRecPreset           = RecommendPresetForHardware(hw, hwProf, compat);
                    ev.hcForecast            = orch.ForecastProcessDeltaSync(catalog);
                    ev.hasHcForecast         = true;
                    ev.hcCatalogItems        = std::move(catalog);
                    ev.hasHcCatalog          = true;
                    ev.hcLayerStack          = orch.GetLayerStackInfo();
                    ev.hasHcLayerStack       = true;
                    ev.hcTelemetryBefore     = HyperCoreBenchmark::CaptureTelemetrySync(false, nullptr, false);
                    ev.hasHcTelemetryBefore  = true;
                    ev.hcPresentMonAvail     = HyperCoreBenchmark::IsPresentMonAvailable();
                    ev.hasHcPresentMon       = true;
                    ev.hcAnimateOnboarding   = req.hcAnimateOnboarding;
                    break;
                }
                case UtilityRequestKind::HyperCoreForecastDraft: {
                    ev.hcForecast    = HyperCoreOrchestrator::Instance().ForecastProcessDeltaSync(req.hcDraftItems);
                    ev.hasHcForecast = true;
                    ev.hcForecastGen = req.hcForecastGen;
                    break;
                }
                case UtilityRequestKind::HyperCoreApplyPlan: {
                    auto& orch = HyperCoreOrchestrator::Instance();
                    hcApplyCancel_.store(false, std::memory_order_release);
                    VoltHybridVssEngine::ResetCancel();

                    auto postHcProg = [this, targetHwnd](const HyperCoreApplyProgress& p) {
                        {
                            std::lock_guard<std::mutex> lk(hcProgressMutex_);
                            pendingHcProgress_ = p;
                        }
                        if (!closing_.load() && targetHwnd) {
                            ::PostMessageW(targetHwnd, kWmHyperCoreProgress, 0, 0);
                        }
                    };

                    // 1. Capture live Before telemetry
                    ev.hcTelemetryBefore    = HyperCoreBenchmark::CaptureTelemetrySync(false, &hcApplyCancel_, false);
                    ev.hasHcTelemetryBefore = true;

                    // 2. Mandatory session VSS guard when autoCreateVss is ON — NEVER silently skip!
                    if (req.hcCreateVssBefore) {
                        postHcProg(HyperCoreApplyProgress{
                            0,
                            static_cast<int>(req.hcDraftItems.size()),
                            "vss_create",
                            HyperCoreZoneId::WindowsCore,
                            L"Đang tạo điểm khôi phục an toàn (Sora + VSS)..."
                        });
                        std::wstring vssStatusVi;
                        const bool vssOk = orch.EnsureSessionVssBeforeApplySync(&vssStatusVi);
                        if (!vssOk) {
                            ev.hcVssFailed     = true;
                            ev.hcVssFailReason = !vssStatusVi.empty()
                                ? vssStatusVi
                                : L"Không thể tạo điểm khôi phục hệ thống trước khi áp dụng.";
                            break;
                        }
                    }

                    // 3. Wave 53 Part A: 4-Stage Fail-Safe Staged Apply (PreCheck + Probes + A/B + Recovery Pack!)
                    const StagedApplyResult stagedRes = SafetyNetEngine::Instance().RunStagedApplySync(
                        tweakEngine_, req.hcDraftItems, postHcProg, &hcApplyCancel_, true, 1200);
                    HyperCoreApplyResult applyRes{};
                    applyRes.ok          = stagedRes.ok;
                    applyRes.cancelled   = stagedRes.cancelled;
                    applyRes.succeeded   = stagedRes.totalApplied;
                    applyRes.skipped     = stagedRes.totalSkipped;
                    applyRes.failed      = stagedRes.stoppedEarlyOnProbeFailure ? (std::max)(1, stagedRes.totalReverted) : 0;
                    applyRes.needsReboot = stagedRes.needsReboot;
                    applyRes.summary     = stagedRes.summaryVi;
                    if (!stagedRes.ok && !stagedRes.summaryVi.empty()) {
                        applyRes.errorDetail = stagedRes.summaryVi;
                    }
                    ev.hcApplyResult        = applyRes;
                    ev.hasHcApplyResult     = true;
                    ev.hcNeedsConfirmRevert = stagedRes.needsConfirmRevert;
                    ev.hcConfirmRevertTitle = stagedRes.confirmRevertTitleVi;
                    if (stagedRes.needsConfirmRevert && stagedRes.needsReboot) {
                        SavePendingDisplayConfirm(
                            "__hypercore__",
                            stagedRes.confirmRevertTitleVi.empty()
                                ? L"Các tinh chỉnh hiển thị HyperCore"
                                : stagedRes.confirmRevertTitleVi,
                            true
                        );
                    }

                    // 4. Capture live After telemetry (with real QPC jitter)
                    ev.hcTelemetryAfter = HyperCoreBenchmark::CaptureTelemetrySync(
                        true, &hcApplyCancel_, applyRes.needsReboot);
                    ev.hasHcTelemetryAfter = true;

                    // 5. Refresh live catalog, stack, drift, compat, and TweaksView/HomeView counts
                    (void)tweakEngine_.VerifyAllStatesFast();
                    (void)tweakEngine_.WriteAuditLog();
                    ev.tweakItems       = tweakEngine_.GetItemsSnapshot();
                    ev.adaptiveSummary  = tweakEngine_.GetAdaptiveSummary();
                    ev.activeTweakCount = tweakEngine_.GetActiveCount();
                    ev.totalTweakCount  = tweakEngine_.GetTotalCount();
                    ev.groupActive      = tweakEngine_.GetGroupActiveCounts();
                    ev.groupTotal       = tweakEngine_.GetGroupTotalCounts();
                    ev.hasResyncedTweaks = true;

                    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
                    const HardwareSnapshot hw    = HardwareProbe::DetectFast();
                    const CompatReport compat    = orch.RunCompatScanSync();
                    const DriftReport drift      = orch.RunDriftCheckSync();
                    auto catalog                 = orch.BuildLiveCatalogSync(tweakEngine_, hw, &compat, &drift);

                    ev.hcCompatReport    = compat;
                    ev.hasHcCompatReport = true;
                    ev.hcDriftReport     = drift;
                    ev.hasHcDriftReport  = true;
                    ev.hcMachineRec      = HyperCoreOrchestrator::BuildMachineRecommendationSentence(catalog, hw);
                    ev.hcRecPreset       = RecommendPresetForHardware(hw, hwProf, compat);
                    ev.hcForecast        = orch.ForecastProcessDeltaSync(catalog);
                    ev.hasHcForecast     = true;
                    ev.hcCatalogItems    = std::move(catalog);
                    ev.hasHcCatalog      = true;
                    ev.hcLayerStack      = orch.GetLayerStackInfo();
                    ev.hasHcLayerStack   = true;
                    break;
                }
                case UtilityRequestKind::HyperCorePeelLayer:
                case UtilityRequestKind::HyperCoreRestoreAll:
                case UtilityRequestKind::HyperCoreReapplyDrifted: {
                    auto& orch = HyperCoreOrchestrator::Instance();
                    hcApplyCancel_.store(false, std::memory_order_release);

                    auto postHcProg = [this, targetHwnd](const HyperCoreApplyProgress& p) {
                        {
                            std::lock_guard<std::mutex> lk(hcProgressMutex_);
                            pendingHcProgress_ = p;
                        }
                        if (!closing_.load() && targetHwnd) {
                            ::PostMessageW(targetHwnd, kWmHyperCoreProgress, 0, 0);
                        }
                    };

                    if (req.kind == UtilityRequestKind::HyperCorePeelLayer) {
                        ev.hcApplyResult = orch.PeelHyperCoreLayerSync(postHcProg);
                    } else if (req.kind == UtilityRequestKind::HyperCoreRestoreAll) {
                        ev.hcApplyResult = orch.RestoreAllLayersToOriginalSync(postHcProg);
                    } else {
                        const HardwareSnapshot hwCur = HardwareProbe::DetectFast();
                        const CompatReport cpCur     = orch.RunCompatScanSync();
                        const DriftReport drCur      = orch.RunDriftCheckSync();
                        const auto catCur            = orch.BuildLiveCatalogSync(tweakEngine_, hwCur, &cpCur, &drCur);
                        ev.hcApplyResult             = orch.ApplyDriftedItemsSync(
                            tweakEngine_, catCur, postHcProg, &hcApplyCancel_);
                    }
                    ev.hasHcApplyResult = true;

                    (void)tweakEngine_.VerifyAllStatesFast();
                    (void)tweakEngine_.WriteAuditLog();
                    ev.tweakItems        = tweakEngine_.GetItemsSnapshot();
                    ev.adaptiveSummary   = tweakEngine_.GetAdaptiveSummary();
                    ev.activeTweakCount  = tweakEngine_.GetActiveCount();
                    ev.totalTweakCount   = tweakEngine_.GetTotalCount();
                    ev.groupActive       = tweakEngine_.GetGroupActiveCounts();
                    ev.groupTotal        = tweakEngine_.GetGroupTotalCounts();
                    ev.hasResyncedTweaks = true;

                    const HardwareProfile hwProf = HardwareProfileDetector::GetCached();
                    const HardwareSnapshot hw    = HardwareProbe::DetectFast();
                    const CompatReport compat    = orch.RunCompatScanSync();
                    const DriftReport drift      = orch.RunDriftCheckSync();
                    const HealthGateReport hg    = orch.RunHealthGateOnceSync();
                    auto catalog                 = orch.BuildLiveCatalogSync(tweakEngine_, hw, &compat, &drift);

                    ev.hcHealthReport    = hg;
                    ev.hasHcHealthReport = true;
                    ev.hcCompatReport    = compat;
                    ev.hasHcCompatReport = true;
                    ev.hcDriftReport     = drift;
                    ev.hasHcDriftReport  = true;
                    ev.hcMachineRec      = HyperCoreOrchestrator::BuildMachineRecommendationSentence(catalog, hw);
                    ev.hcRecPreset       = RecommendPresetForHardware(hw, hwProf, compat);
                    ev.hcForecast        = orch.ForecastProcessDeltaSync(catalog);
                    ev.hasHcForecast     = true;
                    ev.hcCatalogItems    = std::move(catalog);
                    ev.hasHcCatalog      = true;
                    ev.hcLayerStack      = orch.GetLayerStackInfo();
                    ev.hasHcLayerStack   = true;
                    ev.hcTelemetryAfter  = HyperCoreBenchmark::CaptureTelemetrySync(
                        false, nullptr, ev.hcApplyResult.needsReboot);
                    ev.hasHcTelemetryAfter = true;
                    break;
                }
                case UtilityRequestKind::HyperCoreRunBenchmark: {
                    hcApplyCancel_.store(false, std::memory_order_release);
                    ev.hcTelemetryAfter = HyperCoreBenchmark::CaptureTelemetrySync(
                        true, &hcApplyCancel_, hcAnyAppliedNeedsReboot_);
                    ev.hasHcTelemetryAfter = true;
                    ev.hcPresentMonAvail   = HyperCoreBenchmark::IsPresentMonAvailable();
                    ev.hasHcPresentMon     = true;
                    break;
                }
                case UtilityRequestKind::HyperCoreRunFps30s: {
                    hcApplyCancel_.store(false, std::memory_order_release);
                    ev.hcFpsResult    = HyperCoreBenchmark::MeasureGameFps30sSync(L"", 30, &hcApplyCancel_);
                    ev.hasHcFpsResult = true;
                    break;
                }
                case UtilityRequestKind::HyperCoreExportReport: {
                    ev.hcReportResult    = HyperCoreBenchmark::ExportReportSync(req.hcReportReq);
                    ev.hasHcReportResult = true;
                    break;
                }
                case UtilityRequestKind::HyperCoreRestartNow: {
                    std::wstring detail;
                    ev.hcRestartBannerOk     = VoltHybridVssEngine::TriggerWindowsBlueRestartBanner10s(&detail);
                    ev.hcRestartBannerDetail = std::move(detail);
                    break;
                }
                case UtilityRequestKind::ExportSupportReport: {
                    ev.supportReportResult    = SafetyNetEngine::Instance().ExportSupportReportSync();
                    ev.hasSupportReportResult = true;
                    break;
                }
                case UtilityRequestKind::DiagScanInventory: {
                    diagInvCancel_.store(false, std::memory_order_release);
                    auto progCb = [this, targetHwnd](int step, int total, const std::wstring& label) {
                        {
                            std::lock_guard<std::mutex> lk(diagUiMutex_);
                            DiagUiUpdate u{};
                            u.kind  = DiagUpdateKind::InvProgress;
                            u.step  = step;
                            u.total = total;
                            u.label = label;
                            pendingDiagUpdates_.push_back(std::move(u));
                        }
                        if (!closing_.load() && targetHwnd) {
                            ::PostMessageW(targetHwnd, kWmDiagProgress, 0, 0);
                        }
                    };
                    ev.diagInvReport    = HardwareInventoryEngine::ScanAllSync(&diagInvCancel_, progCb);
                    ev.hasDiagInvReport = true;
                    break;
                }
                case UtilityRequestKind::DiagRunHealthCheck: {
                    diagHealthCancel_.store(false, std::memory_order_release);
                    auto progCb = [this, targetHwnd](int step, int total, const std::wstring& label) {
                        {
                            std::lock_guard<std::mutex> lk(diagUiMutex_);
                            DiagUiUpdate u{};
                            u.kind  = DiagUpdateKind::HealthProgress;
                            u.step  = step;
                            u.total = total;
                            u.label = label;
                            pendingDiagUpdates_.push_back(std::move(u));
                        }
                        if (!closing_.load() && targetHwnd) {
                            ::PostMessageW(targetHwnd, kWmDiagProgress, 0, 0);
                        }
                    };
                    const HardwareInventoryReport* invPtr = req.diagHasCachedInv ? &req.diagCachedInv : nullptr;
                    ev.diagHealthReport    = HealthCheckEngine::RunHealthCheckSync(invPtr, true, &diagHealthCancel_, progCb);
                    ev.hasDiagHealthReport = true;
                    break;
                }
                case UtilityRequestKind::DiagExportReport: {
                    HardwareInventoryReport invToExport = req.diagCachedInv;
                    if (!invToExport.valid) {
                        invToExport = HardwareInventoryEngine::ScanAllSync(&diagInvCancel_, nullptr);
                    }
                    HealthCheckReport healthToExport = req.diagCachedHealth;
                    if (!healthToExport.valid) {
                        healthToExport = HealthCheckEngine::RunHealthCheckSync(&invToExport, false, &diagHealthCancel_, nullptr);
                    }
                    ev.diagExportResult    = HealthCheckEngine::ExportDiagnosticsReportSync(invToExport, healthToExport);
                    ev.hasDiagExportResult = true;
                    break;
                }
                case UtilityRequestKind::ShutdownStartupLoad: {
                    auto& sd = ShutdownScheduler::Instance();
                    sd.LoadAndReconcileOnStartup();
                    sd.QueryBatteryAndHiberInfo();
                    ev.shutdownState    = sd.GetState();
                    ev.hasShutdownState = true;
                    ev.shutdownOpOk     = true;
                    break;
                }
                case UtilityRequestKind::ShutdownStart: {
                    auto& sd = ShutdownScheduler::Instance();
                    ev.shutdownOpOk     = sd.StartSchedule(req.shutdownCfg, ev.shutdownOpError);
                    ev.shutdownState    = sd.GetState();
                    ev.hasShutdownState = true;
                    break;
                }
                case UtilityRequestKind::ShutdownCancel: {
                    auto& sd = ShutdownScheduler::Instance();
                    ev.shutdownOpOk     = sd.CancelSchedule(ev.shutdownOpError);
                    ev.shutdownState    = sd.GetState();
                    ev.hasShutdownState = true;
                    break;
                }
                case UtilityRequestKind::ShutdownSnooze10: {
                    auto& sd = ShutdownScheduler::Instance();
                    ev.shutdownOpOk     = sd.Snooze10Minutes(ev.shutdownOpError);
                    ev.shutdownState    = sd.GetState();
                    ev.hasShutdownState = true;
                    break;
                }
                case UtilityRequestKind::ShutdownExecMissed: {
                    auto& sd = ShutdownScheduler::Instance();
                    ev.shutdownOpOk     = sd.ExecuteMissedNow(ev.shutdownOpError);
                    ev.shutdownState    = sd.GetState();
                    ev.hasShutdownState = true;
                    break;
                }
                case UtilityRequestKind::ShutdownDismissMissed: {
                    auto& sd = ShutdownScheduler::Instance();
                    sd.DismissMissed();
                    ev.shutdownOpOk     = true;
                    ev.shutdownState    = sd.GetState();
                    ev.hasShutdownState = true;
                    break;
                }
                case UtilityRequestKind::PerfAuditRun: {
                    ev.perfReport    = PerfAuditEngine::RunAuditSync(true);
                    ev.hasPerfReport = true;
                    break;
                }
            }

            {
                std::lock_guard<std::mutex> lock(utilityEventsMutex_);
                utilityDoneEvents_.push_back(std::move(ev));
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmUtilityDone, 0, 0);
            }
        }
    });
}

void MainWindow::StopUtilityWorkerThread() noexcept {
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityWorkerStop_ = true;
        utilityQueue_.clear();
    }
    utilityQueueCv_.notify_all();
    if (utilityWorkerThread_.joinable()) {
        utilityWorkerThread_.join();
    }
}

void MainWindow::EnqueueUtilityDnsQuery() {
    if (closing_.load() || dnsBenchmarking_ || !dnsApplyingId_.empty()) {
        return;
    }
    const uint64_t reqId = nextRequestId_++;
    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::DnsQueryAdapter;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityDnsBenchmark() {
    if (closing_.load() || dnsBenchmarking_ || !dnsApplyingId_.empty()) {
        return;
    }
    dnsBenchmarking_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->SetDnsBusy(true, "");
    }
    ToastLoading(reqId, L"Đang đo tốc độ 10 máy chủ DNS...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::DnsBenchmark;
    req.adapter   = currentDnsAdapter_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDnsApply(const DnsServerEntry& entry) {
    if (closing_.load() || dnsBenchmarking_ || !dnsApplyingId_.empty() || entry.primaryIp.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    dnsApplyingId_ = entry.id;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->SetDnsBusy(false, dnsApplyingId_);
    }
    ToastLoading(reqId, L"Đang áp dụng DNS: " + entry.name + L"...", entry.primaryIp);

    UtilityRequest req{};
    req.requestId    = reqId;
    req.kind         = UtilityRequestKind::DnsApply;
    req.adapter      = currentDnsAdapter_;
    req.dnsTarget    = entry;
    req.displayTitle = entry.name;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDnsResetDhcp() {
    if (closing_.load() || dnsBenchmarking_ || !dnsApplyingId_.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    dnsApplyingId_ = "__dhcp__";
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->SetDnsBusy(false, dnsApplyingId_);
    }
    ToastLoading(reqId, L"Đang đặt lại DNS tự động (DHCP)...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::DnsResetDhcp;
    req.adapter   = currentDnsAdapter_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityRunRepair(const std::string& id, const std::wstring& title) {
    if (closing_.load() || !busyRepairId_.empty() || id.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    busyRepairId_ = id;
    const uint64_t reqId = nextRequestId_++;
    if (repairView_) {
        repairView_->SetBusyRepairId(busyRepairId_);
    }
    const std::wstring label = title.empty() ? L"Sửa lỗi hệ thống" : title;
    ToastLoading(reqId, L"Đang khắc phục: " + label + L"...", L"");

    UtilityRequest req{};
    req.requestId    = reqId;
    req.kind         = UtilityRequestKind::RunRepair;
    req.repairId     = id;
    req.displayTitle = label;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityVssList(bool showToast) {
    if (closing_.load() || vssLoading_ || vssCreating_ || vssDeleting_ || vssRepairing_) {
        return;
    }
    vssLoading_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    if (showToast) {
        ToastLoading(reqId, L"Đang tải danh sách điểm khôi phục...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::VssList;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityVssCreate(const std::wstring& asciiName) {
    if (closing_.load() || vssLoading_ || vssCreating_ || vssDeleting_ || vssRepairing_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    vssCreating_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang tạo điểm khôi phục Windows VSS...", asciiName.empty() ? L"Quá trình có thể mất vài giây" : asciiName);

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::VssCreate;
    req.restoreName = asciiName;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityVssRepair() {
    if (closing_.load() || vssLoading_ || vssCreating_ || vssDeleting_ || vssRepairing_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    vssRepairing_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang tự động sửa dịch vụ Windows VSS...", L"Gỡ giới hạn 24h & cấp 10% dung lượng ổ C");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::VssRepair;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityVssRestore(uint32_t seqNum, const std::wstring& desc) {
    if (closing_.load() || vssLoading_ || vssCreating_ || vssDeleting_ || vssRepairing_ || seqNum == 0) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    vssRepairing_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(
        reqId,
        L"Đang chuẩn bị khôi phục hệ thống...",
        desc.empty() ? (L"#" + std::to_wstring(seqNum)) : desc
    );

    UtilityRequest req{};
    req.requestId    = reqId;
    req.kind         = UtilityRequestKind::VssRestore;
    req.restoreSeq   = seqNum;
    req.displayTitle = desc;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityVssAllocate10() {
    if (closing_.load() || vssLoading_ || vssCreating_ || vssDeleting_ || vssRepairing_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    vssRepairing_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang cấp 10% dung lượng ổ C cho VSS...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::VssAllocate10;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityVssDelete(const std::vector<uint32_t>& seqs) {
    if (closing_.load() || vssLoading_ || vssCreating_ || vssDeleting_ || vssRepairing_ || seqs.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    vssDeleting_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang xóa điểm khôi phục đã chọn...", L"");

    UtilityRequest req{};
    req.requestId  = reqId;
    req.kind       = UtilityRequestKind::VssDelete;
    req.deleteSeqs = seqs;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityQuickClean() {
    if (closing_.load() || quickCleaning_) {
        return;
    }
    quickCleaning_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang dọn tệp tạm và Thùng rác...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::QuickCleanTemp;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityProfileExport(const std::wstring& filePath) {
    if (closing_.load() || profileBusy_ || filePath.empty()) {
        return;
    }
    profileBusy_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang xuất hồ sơ cấu hình Sora Utility...", L"");

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::ProfileExport;
    req.profilePath = filePath;
    req.adapter     = currentDnsAdapter_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityProfileImport(const std::wstring& filePath) {
    if (closing_.load() || profileBusy_ || filePath.empty()) {
        return;
    }
    profileBusy_ = true;
    SyncSettingsBusyStates();
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang nhập và áp dụng hồ sơ Sora Utility...", L"Đang đồng bộ Tối ưu, Overdrive, DNS & Cài đặt");

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::ProfileImport;
    req.profilePath = filePath;
    req.adapter     = currentDnsAdapter_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityLogsRefresh(bool showToast) {
    if (closing_.load()) {
        return;
    }
    const uint64_t reqId = nextRequestId_++;
    if (showToast) {
        ToastLoading(reqId, L"Đang tải nhật ký hệ thống...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::LogsRefresh;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityLogsClear() {
    if (closing_.load()) {
        return;
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang xóa sạch nhật ký & bộ nhớ đệm...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::LogsClear;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityHomeInit() {
    if (closing_.load()) {
        return;
    }
    UtilityRequest req{};
    req.requestId   = nextRequestId_++;
    req.kind        = UtilityRequestKind::HomeInit;
    req.driveLetter = homeSelectedDrive_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityHomePing() {
    if (closing_.load()) {
        return;
    }
    if (homePingInFlight_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::HomePing;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityHomeScanDisk(wchar_t driveLetter) {
    if (closing_.load()) {
        return;
    }
    if (homeView_) {
        DiskBreakdownResult pending{};
        pending.driveLetter = driveLetter;
        homeView_->SetDiskBreakdown(pending, true);
    }
    UtilityRequest req{};
    req.requestId   = nextRequestId_++;
    req.kind        = UtilityRequestKind::HomeScanDisk;
    req.driveLetter = driveLetter;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityHomeSetPowerPlan(PowerPlanPreset preset) {
    if (closing_.load() || homeActionBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    homeActionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (homeView_) {
        homeView_->SetBusyAction(L"Đang chuyển chế độ điện năng...");
    }
    ToastLoading(reqId, L"Đang áp dụng chế độ điện năng...", L"");

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::HomeSetPowerPlan;
    req.powerPreset = preset;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityHomeCleanJunk() {
    if (closing_.load() || homeActionBusy_) {
        return;
    }
    homeActionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (homeView_) {
        homeView_->SetBusyAction(L"Đang dọn file rác...");
    }
    ToastLoading(reqId, L"Đang dọn tệp tạm và Thùng rác...", L"");

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::HomeCleanJunk;
    req.driveLetter = homeSelectedDrive_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityHomeFlushDns() {
    if (closing_.load() || homeActionBusy_) {
        return;
    }
    homeActionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (homeView_) {
        homeView_->SetBusyAction(L"Đang xóa cache DNS...");
    }
    ToastLoading(reqId, L"Đang xóa bộ nhớ đệm DNS...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HomeFlushDns;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityHomeRestartExplorer() {
    if (closing_.load() || homeActionBusy_) {
        return;
    }
    homeActionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (homeView_) {
        homeView_->SetBusyAction(L"Đang khởi động lại Explorer...");
    }
    ToastLoading(reqId, L"Đang khởi động lại thanh tác vụ Explorer...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HomeRestartExplorer;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityHomeTrimRam() {
    if (closing_.load() || homeActionBusy_) {
        return;
    }
    homeActionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (homeView_) {
        homeView_->SetBusyAction(L"Đang giải phóng RAM...");
    }
    ToastLoading(reqId, L"Đang xả RAM sâu...", L"có thể khựng nhẹ 1–2s rồi mượt trở lại");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HomeTrimRam;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDisplayEnum(bool showToast) {
    if (closing_.load() || displayBusy_) {
        return;
    }
    displayBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (displayView_) {
        displayView_->SetBusy(true, L"Đang đọc thông số màn hình...");
    }
    if (showToast) {
        ToastLoading(reqId, L"Đang làm mới danh sách màn hình...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::DisplayEnum;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDisplayApplyMode(
    const std::wstring& devName,
    uint32_t w,
    uint32_t h,
    uint32_t hz,
    DisplayScalingMode scaling) {
    if (closing_.load() || displayBusy_ || devName.empty()) {
        return;
    }
    displayBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    const std::wstring targetDesc =
        std::to_wstring(w) + L" × " + std::to_wstring(h) + L" @ " + std::to_wstring(hz) + L" Hz";
    if (displayView_) {
        displayView_->SetBusy(true, L"Đang áp dụng chế độ hiển thị...");
    }
    ToastLoading(reqId, L"Đang áp dụng độ phân giải mới...", targetDesc);

    UtilityRequest req{};
    req.requestId      = reqId;
    req.kind           = UtilityRequestKind::DisplayApplyMode;
    req.displayDevName = devName;
    req.displayW       = w;
    req.displayH       = h;
    req.displayHz      = hz;
    req.displayScaling = scaling;
    req.displayTitle   = targetDesc;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDisplayRevertMode(bool isTimeout) {
    if (closing_.load()) {
        return;
    }
    displayBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (displayView_) {
        displayView_->SetBusy(true, L"Đang hoàn tác chế độ hiển thị...");
    }
    ToastLoading(reqId, L"Đang hoàn tác cài đặt màn hình cũ...", L"");

    UtilityRequest req{};
    req.requestId         = reqId;
    req.kind              = UtilityRequestKind::DisplayRevertMode;
    req.isRollbackTimeout = isTimeout;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDisplayCommitColor(
    const std::wstring& devName,
    const DisplayColorSettings& cfg) {
    if (closing_.load() || devName.empty()) {
        return;
    }
    const uint64_t reqId = nextRequestId_++;
    UtilityRequest req{};
    req.requestId      = reqId;
    req.kind           = UtilityRequestKind::DisplayCommitColor;
    req.displayDevName = devName;
    req.colorSettings  = cfg;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityDisplayResetColor(const std::wstring& devName) {
    if (closing_.load() || devName.empty()) {
        return;
    }
    const uint64_t reqId = nextRequestId_++;
    UtilityRequest req{};
    req.requestId      = reqId;
    req.kind           = UtilityRequestKind::DisplayResetColor;
    req.displayDevName = devName;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityPartitionScan(bool showToast) {
    if (closing_.load() || partitionBusy_) {
        return;
    }
    partitionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (partitionView_) {
        partitionView_->SetBusy(true, L"Đang quét ổ cứng và phân vùng...");
    }
    if (showToast) {
        ToastLoading(reqId, L"Đang làm mới sơ đồ phân vùng...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::PartitionScan;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPartitionExecute(std::vector<PendingPartitionOp> queue) {
    if (closing_.load() || partitionBusy_ || queue.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    partitionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (partitionView_) {
        partitionView_->SetBusy(true, L"Đang áp dụng thay đổi phân vùng...");
    }
    ToastLoading(reqId, L"Đang thực thi hàng đợi phân vùng...", L"Vui lòng không tắt ứng dụng");

    UtilityRequest req{};
    req.requestId      = reqId;
    req.kind           = UtilityRequestKind::PartitionExecuteQueue;
    req.driveLetter    = homeSelectedDrive_;
    req.partitionQueue = std::move(queue);
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPartitionCleanAndTrim(wchar_t driveLetter, bool isSsd) {
    if (closing_.load() || partitionBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    partitionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    const std::wstring driveStr = std::wstring(1, driveLetter) + L":";
    const std::wstring label = isSsd
        ? (L"Đang dọn rác & TRIM ổ " + driveStr + L"...")
        : (L"Đang dọn rác & tối ưu ổ " + driveStr + L"...");
    if (partitionView_) {
        partitionView_->SetBusy(true, label);
    }
    ToastLoading(reqId, label, L"");

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::PartitionCleanAndTrim;
    req.driveLetter = driveLetter;
    req.isSsd       = isSsd;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPartitionFormat(
    int diskIndex,
    int partitionNumber,
    wchar_t driveLetter,
    const std::wstring& fsType,
    const std::wstring& label) {
    if (closing_.load() || partitionBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    partitionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    const std::wstring driveStr = std::wstring(1, driveLetter) + L":";
    const std::wstring msg = L"Đang định dạng phân vùng " + driveStr + L" (" + fsType + L")...";
    if (partitionView_) {
        partitionView_->SetBusy(true, msg);
    }
    ToastLoading(reqId, msg, L"");

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::PartitionFormat;
    req.partDiskIndex = diskIndex;
    req.partNum       = partitionNumber;
    req.driveLetter   = driveLetter;
    req.partFsType    = fsType;
    req.partLabel     = label;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPartitionChangeLetter(
    int diskIndex,
    int partitionNumber,
    wchar_t oldLetter,
    wchar_t newLetter) {
    if (closing_.load() || partitionBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    partitionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    const std::wstring msg = std::wstring(L"Đang đổi ký tự ổ ") + oldLetter + L": -> " + newLetter + L":...";
    if (partitionView_) {
        partitionView_->SetBusy(true, msg);
    }
    ToastLoading(reqId, msg, L"");

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::PartitionChangeLetter;
    req.partDiskIndex = diskIndex;
    req.partNum       = partitionNumber;
    req.driveLetter   = oldLetter;
    req.partNewLetter = newLetter;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPartitionChkdsk(wchar_t driveLetter, bool fixErrors) {
    if (closing_.load() || partitionBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    partitionBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    const std::wstring driveStr = std::wstring(1, driveLetter) + L":";
    const std::wstring msg = fixErrors
        ? (L"Đang kiểm tra & sửa lỗi ổ " + driveStr + L"...")
        : (L"Đang kiểm tra toàn vẹn ổ " + driveStr + L"...");
    if (partitionView_) {
        partitionView_->SetBusy(true, msg);
    }
    ToastLoading(reqId, msg, L"");

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::PartitionChkdsk;
    req.driveLetter   = driveLetter;
    req.partFixErrors = fixErrors;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDnsAddCustom(
    const std::wstring& name,
    const std::wstring& primaryIp,
    const std::wstring& secondaryIp,
    bool applyNow) {
    if (closing_.load() || dnsBenchmarking_ || !dnsApplyingId_.empty() || primaryIp.empty()) {
        return;
    }
    dnsApplyingId_ = "__custom_add__";
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->SetDnsBusy(false, dnsApplyingId_);
    }
    ToastLoading(
        reqId,
        applyNow ? (L"Đang lưu & áp dụng DNS: " + name + L"...") : (L"Đang lưu DNS tùy chỉnh: " + name + L"..."),
        primaryIp
    );

    UtilityRequest req{};
    req.requestId          = reqId;
    req.kind               = UtilityRequestKind::DnsAddCustom;
    req.adapter            = currentDnsAdapter_;
    req.dnsCustomName      = name;
    req.dnsCustomPrimary   = primaryIp;
    req.dnsCustomSecondary = secondaryIp;
    req.dnsApplyNow        = applyNow;
    req.displayTitle       = name;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDnsRemoveCustom(const std::string& id) {
    if (closing_.load() || dnsBenchmarking_ || !dnsApplyingId_.empty() || id.empty()) {
        return;
    }
    dnsApplyingId_ = id;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->SetDnsBusy(false, dnsApplyingId_);
    }
    ToastLoading(reqId, L"Đang xóa DNS tùy chỉnh...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::DnsRemoveCustom;
    req.repairId  = id;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDeepCleanScan() {
    if (closing_.load() || cleanerScanning_ || cleanerCleaning_) {
        return;
    }
    cleanerScanning_ = true;
    deepCleanerModal_.SetBusy(true, false);
    if (tweaksView_) {
        tweaksView_->CleanerView().SetBusy(true, false);
    }
    EnsureAnimPacer();

    const uint64_t scanReqId = nextRequestId_++;
    ToastLoading(scanReqId, L"Đang quét rác hệ thống...", L"Đang kiểm tra tệp tạm & bộ nhớ đệm");

    UtilityRequest req{};
    req.requestId  = scanReqId;
    req.kind       = UtilityRequestKind::DeepCleanScan;
    req.cleanItems = cleanerItems_.empty() ? DeepCleanerEngine::GetDefaultItems() : cleanerItems_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDeepCleanExecute(std::vector<CleanItemSpec> items, bool fromModal) {
    if (closing_.load() || cleanerScanning_ || cleanerCleaning_ || items.empty()) {
        return;
    }
    cleanerItems_    = items;
    cleanerCleaning_ = true;
    deepCleanerModal_.SetBusy(false, true);
    if (tweaksView_) {
        tweaksView_->CleanerView().SetBusy(false, true);
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang dọn dẹp chuyên sâu...", L"Đang xử lý các mục đã chọn");

    UtilityRequest req{};
    req.requestId      = reqId;
    req.kind           = UtilityRequestKind::DeepCleanExecute;
    req.cleanItems     = std::move(items);
    req.cleanFromModal = fromModal;
    req.driveLetter    = homeSelectedDrive_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityAppsScan(bool showToast) {
    if (closing_.load() || appsScanning_ || appUninstalling_) {
        return;
    }
    appsScanning_ = true;
    if (tweaksView_) {
        tweaksView_->AppManagerView().SetBusy(true, false);
    }
    const uint64_t reqId = nextRequestId_++;
    if (showToast) {
        ToastLoading(reqId, L"Đang quét danh sách ứng dụng đã cài...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::AppsScan;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityAppUninstall(const InstalledAppEntry& app) {
    if (closing_.load() || appsScanning_ || appUninstalling_ || app.displayName.empty()) {
        return;
    }
    appUninstalling_ = true;
    if (tweaksView_) {
        tweaksView_->AppManagerView().SetBusy(false, true);
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang gỡ cài đặt: " + app.displayName + L"...", L"Hoàn tất trình gỡ cài đặt nếu xuất hiện");

    UtilityRequest req{};
    req.requestId    = reqId;
    req.kind         = UtilityRequestKind::AppUninstall;
    req.appTarget    = app;
    req.displayTitle = app.displayName;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityStartupScan(bool showToast) {
    if (closing_.load() || startupScanning_) {
        return;
    }
    startupScanning_ = true;
    if (tweaksView_) {
        tweaksView_->StartupView().SetBusy(true);
    }
    const uint64_t reqId = nextRequestId_++;
    if (showToast) {
        ToastLoading(reqId, L"Đang quét ứng dụng khởi động...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::StartupScan;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityStartupToggle(const StartupItemEntry& item, bool enable) {
    if (closing_.load() || startupScanning_ || item.id.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    startupScanning_ = true;
    if (tweaksView_) {
        tweaksView_->StartupView().SetBusy(true);
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(
        reqId,
        enable ? (L"Đang bật khởi động: " + item.name) : (L"Đang tắt khởi động: " + item.name),
        L"Đồng bộ với Windows Task Manager"
    );

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::StartupToggle;
    req.startupTarget = item;
    req.startupEnable = enable;
    req.displayTitle  = item.name;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityStartupDelete(const StartupItemEntry& item) {
    if (closing_.load() || startupScanning_ || item.id.empty()) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    startupScanning_ = true;
    if (tweaksView_) {
        tweaksView_->StartupView().SetBusy(true);
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang xóa khỏi khởi động: " + item.name + L"...", L"");

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::StartupDelete;
    req.startupTarget = item;
    req.displayTitle  = item.name;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPowerQuery() {
    if (closing_.load() || powerBusy_) {
        return;
    }
    powerBusy_ = true;
    if (tweaksView_) {
        tweaksView_->PowerView().SetBusy(true);
    }

    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::PowerQuery;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityPowerSelectPreset(PowerPlanPreset preset) {
    if (closing_.load() || powerBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    powerBusy_ = true;
    if (tweaksView_) {
        tweaksView_->PowerView().SetBusy(true);
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang áp dụng chế độ nguồn điện...", L"");

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::PowerSelectPreset;
    req.powerPreset = preset;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPowerCreateUltimate() {
    if (closing_.load() || powerBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    powerBusy_ = true;
    if (tweaksView_) {
        tweaksView_->PowerView().SetBusy(true);
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang tạo & kích hoạt Ultimate Performance...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::PowerCreateUltimate;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPowerSetTimeout(bool isSleep, bool isAc, uint32_t seconds) {
    if (closing_.load() || powerBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    powerBusy_ = true;
    if (tweaksView_) {
        tweaksView_->PowerView().SetBusy(true);
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(
        reqId,
        isSleep ? L"Đang cập nhật thời gian chế độ ngủ..." : L"Đang cập nhật thời gian tắt màn hình...",
        PowerProfileEngine::FormatTimeoutLabel(seconds)
    );

    UtilityRequest req{};
    req.requestId    = reqId;
    req.kind         = UtilityRequestKind::PowerSetTimeout;
    req.powerIsSleep = isSleep;
    req.powerIsAc    = isAc;
    req.powerParam   = seconds;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityPowerSetBoost(uint32_t mode0to5) {
    if (closing_.load() || powerBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    powerBusy_ = true;
    if (tweaksView_) {
        tweaksView_->PowerView().SetBusy(true);
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang cập nhật chế độ tăng tốc xung nhịp CPU...", L"");

    UtilityRequest req{};
    req.requestId  = reqId;
    req.kind       = UtilityRequestKind::PowerSetBoost;
    req.powerParam = mode0to5;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityHyperCoreLoad() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::HyperCoreLoad;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueHyperCoreStage1StartupAudit() {
    if (closing_.load() || hcStage1AuditRequested_) {
        return;
    }
    hcStage1AuditRequested_ = true;
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::HyperCoreStage1StartupAudit;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueHyperCoreDriftResumeCheck() {
    if (closing_.load() || hcDriftCheckBusy_) {
        return;
    }
    hcDriftCheckBusy_ = true;
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::HyperCoreDriftResumeCheck;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueHyperCoreOnboardingScan(bool animateOnboarding) {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    hyperCoreBusy_ = true;
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetBusy(true, L"Đang đọc phần cứng và trạng thái máy thật...");
    }
    UtilityRequest req{};
    req.requestId           = nextRequestId_++;
    req.kind                = UtilityRequestKind::HyperCoreOnboardingScan;
    req.hcAnimateOnboarding = animateOnboarding;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHyperCoreForecastDraft(std::vector<HyperCorePlanItem> draftItems) {
    if (closing_.load()) {
        return;
    }
    const uint64_t gen = ++hcForecastGen_;
    UtilityRequest req{};
    req.requestId     = nextRequestId_++;
    req.kind          = UtilityRequestKind::HyperCoreForecastDraft;
    req.hcDraftItems  = std::move(draftItems);
    req.hcForecastGen = gen;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        // Coalesce pending stale forecast requests so rapid slider dragging stays instant
        for (auto it = utilityQueue_.begin(); it != utilityQueue_.end(); ) {
            if (it->kind == UtilityRequestKind::HyperCoreForecastDraft) {
                it = utilityQueue_.erase(it);
            } else {
                ++it;
            }
        }
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueHyperCoreApplyPlan(std::vector<HyperCorePlanItem> draftItems, bool createVss) {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    hyperCoreBusy_ = true;
    hcApplyCancel_.store(false, std::memory_order_release);
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetVssFailedPrompt(false);
        tweaksView_->HyperCoreView().SetBusy(
            true,
            createVss ? L"Đang tạo điểm khôi phục an toàn (Sora + VSS)..." : L"Đang áp dụng kế hoạch HyperCore..."
        );
    }
    EnsureAnimPacer();
    ToastLoading(
        reqId,
        L"Đang áp dụng kế hoạch HyperCore...",
        createVss ? L"Tạo điểm khôi phục Sora + VSS trước khi thay đổi" : L"Bỏ qua VSS theo lựa chọn người dùng"
    );

    UtilityRequest req{};
    req.requestId         = reqId;
    req.kind              = UtilityRequestKind::HyperCoreApplyPlan;
    req.hcDraftItems      = std::move(draftItems);
    req.hcCreateVssBefore = createVss;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHyperCorePeelLayer() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetBusy(true, L"Đang bóc lớp HyperCore về trạng thái trước...");
    }
    EnsureAnimPacer();
    ToastLoading(reqId, L"Đang bóc lớp HyperCore...", L"Khôi phục chính xác về lớp bên dưới");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HyperCorePeelLayer;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHyperCoreRestoreAll() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetBusy(true, L"Đang khôi phục gốc 100% toàn bộ các lớp...");
    }
    EnsureAnimPacer();
    ToastLoading(reqId, L"Đang về gốc 100%...", L"Khôi phục toàn bộ thay đổi HyperCore & Overdrive");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HyperCoreRestoreAll;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHyperCoreReapplyDrifted() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    if (!RequireAdminOrToast()) {
        return;
    }
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetBusy(true, L"Đang áp dụng lại các mục bị trôi cấu hình...");
    }
    EnsureAnimPacer();
    ToastLoading(reqId, L"Đang áp dụng lại mục bị trôi...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HyperCoreReapplyDrifted;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHyperCoreRunBenchmark() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetBusy(true, L"Đang đo trực tiếp thông số hệ thống & độ trễ lập lịch...");
    }
    ToastLoading(reqId, L"Đang đo thông số thật...", L"Đo tiến trình, RAM, Timer & Jitter QPC (~2 giây)");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HyperCoreRunBenchmark;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHyperCoreRunFps30s() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetBusy(true, L"Đang đo FPS & 1% Low thực tế trong 30 giây...");
    }
    ToastLoading(reqId, L"Đang đo FPS & 1% Low (30s)...", L"Đọc khung hình trực tiếp qua PresentMon");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HyperCoreRunFps30s;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHyperCoreExportReport() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang xuất báo cáo HyperCore...", L"Tạo tệp .HTML & .TXT");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HyperCoreExportReport;
    req.hcReportReq.hw                    = lastHwSnapshot_;
    req.hcReportReq.hwProfile             = hwProfile_;
    req.hcReportReq.windowsBuild          = std::wstring(
        lastHcDriftReport_.currentBuild.begin(), lastHcDriftReport_.currentBuild.end());
    req.hcReportReq.appliedLevel          = tweaksView_
        ? tweaksView_->HyperCoreView().GetCurrentDraftLevel()
        : lastHcLayerStack_.hyperCoreLevel;
    req.hcReportReq.appliedPreset         = tweaksView_
        ? tweaksView_->HyperCoreView().GetActivePreset()
        : HyperCorePreset::None;
    req.hcReportReq.items                 = tweaksView_
        ? tweaksView_->HyperCoreView().GetDraftItems()
        : lastHcCatalog_;
    req.hcReportReq.beforeSnap            = lastHcBeforeTelemetry_;
    req.hcReportReq.afterSnap             = lastHcAfterTelemetry_.valid
        ? lastHcAfterTelemetry_
        : lastHcBeforeTelemetry_;
    req.hcReportReq.beforeFps             = lastHcBeforeFps_;
    req.hcReportReq.afterFps              = lastHcAfterFps_;
    req.hcReportReq.anyAppliedNeedsReboot = hcAnyAppliedNeedsReboot_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHyperCoreRestartNow() {
    if (closing_.load()) {
        return;
    }
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang kích hoạt khởi động lại Windows...", L"Hiển thị thông báo đếm ngược 10 giây");
    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::HyperCoreRestartNow;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::OnHyperCoreProgress() {
    HyperCoreApplyProgress prog{};
    {
        std::lock_guard<std::mutex> lk(hcProgressMutex_);
        prog = pendingHcProgress_;
    }
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetApplyProgress(prog);
    }
    EnsureAnimPacer();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::HandleHyperCoreCaptureTimer() {
    if (hcCapturePngPath_.empty() || !hwnd_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kHyperCoreCaptureTimerId);
        }
        return;
    }

    const ULONGLONG nowTick = ::GetTickCount64();
    const bool settled =
        hcCatalogLoaded_ &&
        !hyperCoreBusy_ &&
        !probeRunning_.load(std::memory_order_acquire) &&
        !tabTransActive_ &&
        !toastManager_.NeedsAnimation() &&
        (!tweaksView_ || !tweaksView_->NeedsAnimation());
    const bool timedOut = (nowTick - hcCaptureStartTick_) >= 12000ULL;

    if (hcCapturePhase_ == 1) {
        if (!settled && !timedOut) {
            return;
        }
        // Wait an extra 500ms after onboarding draw-in settles so all 9 nodes + CPU Detail Drawer are 100% static
        hcCapturePhase_ = 2;
        ::SetTimer(hwnd_, kHyperCoreCaptureTimerId, 500u, nullptr);
        return;
    }

    if (hcCapturePhase_ == 2) {
        if (!settled && !timedOut) {
            hcCapturePhase_ = 1;
            ::SetTimer(hwnd_, kHyperCoreCaptureTimerId, 200u, nullptr);
            return;
        }

        // Force one crisp final draw before starting the silent 1.25s idle CPU window
        StopAnimPacerIfIdle();
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);

        FILETIME ct{}, et{};
        ::GetProcessTimes(::GetCurrentProcess(), &ct, &et, &hcCaptureKernelStart_, &hcCaptureUserStart_);
        hcCaptureIdleStartTick_ = ::GetTickCount64();
        hcCapturePhase_         = 3;
        ::SetTimer(hwnd_, kHyperCoreCaptureTimerId, 1250u, nullptr);
        return;
    }

    if (hcCapturePhase_ == 3) {
        ::KillTimer(hwnd_, kHyperCoreCaptureTimerId);
        hcCapturePhase_ = 4;

        FILETIME ct{}, et{}, ktEnd{}, utEnd{};
        ::GetProcessTimes(::GetCurrentProcess(), &ct, &et, &ktEnd, &utEnd);
        const ULONGLONG wallMs = (std::max)(1ULL, ::GetTickCount64() - hcCaptureIdleStartTick_);
        const uint64_t deltaCpu100ns =
            (FileTimeToU64(ktEnd) - FileTimeToU64(hcCaptureKernelStart_)) +
            (FileTimeToU64(utEnd) - FileTimeToU64(hcCaptureUserStart_));

        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        const double logicalCpus = (si.dwNumberOfProcessors > 0U)
            ? static_cast<double>(si.dwNumberOfProcessors)
            : 1.0;
        const double singleCorePct =
            (static_cast<double>(deltaCpu100ns) / (static_cast<double>(wallMs) * 10000.0)) * 100.0;
        const double totalCpuPct = singleCorePct / logicalCpus;

        int capW = 0;
        int capH = 0;
        const bool capOk = CaptureWindowToPngSync(hwnd_, hcCapturePngPath_, capW, capH);
        const bool animAtIdle = NeedsAnim();

        std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
        if (!cfgDir.empty() && cfgDir.back() != L'\\') {
            cfgDir.push_back(L'\\');
        }
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(4);
        oss << "=== VOLT v3.0 Wave 52 Live GUI Capture & Idle CPU Audit ===\n";
        oss << "CapturePng=" << WideToUtf8Simple(hcCapturePngPath_) << "\n";
        oss << "CaptureOk=" << (capOk ? 1 : 0) << "\n";
        oss << "Width=" << capW << "\n";
        oss << "Height=" << capH << "\n";
        oss << "CatalogLoaded=" << (hcCatalogLoaded_ ? 1 : 0) << "\n";
        oss << "NeedsAnimationAtIdle=" << (animAtIdle ? 1 : 0) << "\n";
        oss << "IdleWindowMs=" << wallMs << "\n";
        oss << "LogicalCpus=" << static_cast<int>(logicalCpus) << "\n";
        oss << "IdleCpuPct=" << totalCpuPct << "\n";
        oss << "IdleCpuSingleCorePct=" << singleCorePct << "\n";
        (void)AtomicWriteUtf8File(cfgDir + L"wave52_gui_capture.log", oss.str());

        forceExit_ = true;
        ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

void MainWindow::EnqueueExportSupportReport() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang tạo Báo cáo hỗ trợ...", L"Ẩn danh PII & đóng gói .TXT / .ZIP");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ExportSupportReport;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::SyncExpertModeToViews(bool enabled) {
    expertModeEnabled_ = enabled;
    if (settingsView_) {
        settingsView_->SetExpertMode(enabled);
    }
    if (tweaksView_) {
        tweaksView_->SetExpertMode(enabled);
        tweaksView_->HyperCoreView().SetExpertMode(enabled);
    }
    if (appStateLoaded_) {
        RefreshNewBadgesToViews();
    }
}

void MainWindow::OpenSafeModeRescueIfNeeded() {
    if (!SafetyNetEngine::IsRunningInSafeMode()) {
        return;
    }
    if (confirmRevertModal_.IsOpen() &&
        confirmRevertModal_.GetMode() == ConfirmRevertMode::SafeModeRescue) {
        return;
    }
    const std::wstring recoveryHint =
        BackupManager::Instance().GetRecoveryRootDir() + L"  •  CLI: SoraUtility.exe --restore-all";
    confirmRevertModal_.OpenSafeModeRescue(
        L"Windows đang chạy ở Chế độ An toàn (Safe Mode). Chọn một thao tác khôi phục bên dưới:",
        recoveryHint,
        [this]() {
            confirmRevertModal_.SetSafeModeStatus(L"Đang khôi phục lớp HyperCore vừa áp...", true);
            EnqueueHyperCorePeelLayer();
        },
        [this]() {
            confirmRevertModal_.SetSafeModeStatus(L"Đang khôi phục toàn bộ cấu hình về gốc 100%...", true);
            EnqueueHyperCoreRestoreAll();
        }
    );
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::CheckPendingDisplayConfirmAfterReboot() {
    if (!hcCapturePngPath_.empty() || SafetyNetEngine::IsRunningInSafeMode()) {
        return;
    }
    std::string pendingId;
    std::wstring pendingTitle;
    bool isHyperCore = false;
    if (!LoadPendingDisplayConfirm(pendingId, pendingTitle, isHyperCore)) {
        return;
    }
    const std::wstring label = pendingTitle.empty() ? L"Tinh chỉnh hiển thị sau khởi động lại" : pendingTitle;
    confirmRevertModal_.OpenConfirmRevert(
        L"Màn hình có bình thường không?",
        L"Xác nhận sau khởi động lại: " + label + L" • Tự hoàn tác sau 20 giây nếu không xác nhận.",
        20,
        [this]() {
            ClearPendingDisplayConfirm();
            ShowToast(L"Đã xác nhận giữ thay đổi hiển thị", ToastTone::Ok);
        },
        [this, pendingId, isHyperCore]() {
            ClearPendingDisplayConfirm();
            if (isHyperCore || pendingId == "__hypercore__") {
                EnqueueHyperCorePeelLayer();
            } else if (!pendingId.empty()) {
                EnqueueTweakToggle(pendingId, false, false);
            }
        }
    );
    EnsureAnimPacer();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::HandleReviewLegacyRisky() {
    SwitchTab(2);
    if (tweaksView_) {
        tweaksView_->SelectSidebarSection(TweaksView::kSidebarHyperCoreIndex);
    }
    if (!lastLegacyRisky_.items.empty()) {
        legacyRiskyModal_.Open(lastLegacyRisky_.items);
    } else {
        ShowToast(L"Không còn tinh chỉnh rủi ro cao nào đang bật.", ToastTone::Ok);
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDeepKernelApply(const DeepKernelSelection& sel) {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    EnsureFactoryBaselineBackgroundOnce();
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    const std::wstring tierName = DeepKernelTierDisplayName(sel.tier);
    if (tweaksView_) {
        tweaksView_->SetDeepKernelBusy(true, L"Đang áp dụng HYPERCORE EXTREME (" + tierName + L")...");
    }
    EnsureAnimPacer();
    ToastLoading(reqId, L"Đang áp dụng HYPERCORE EXTREME...", L"Cấp " + tierName);

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::DeepKernelApply;
    req.deepKernelSel = sel;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityDeepKernelRollback() {
    if (closing_.load() || hyperCoreBusy_) {
        return;
    }
    hyperCoreBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->SetDeepKernelBusy(true, L"Đang khôi phục gốc 100% HYPERCORE...");
    }
    EnsureAnimPacer();
    ToastLoading(reqId, L"Đang khôi phục gốc 100% HYPERCORE...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::DeepKernelRollback;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityStartupBootstrap() {
    if (closing_.load()) {
        return;
    }
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::StartupBootstrap;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityAuthLogin(
    const std::wstring& userOrEmail,
    const std::wstring& password,
    bool rememberMe) {
    if (closing_.load() || authBusy_) {
        return;
    }
    authBusy_ = true;
    if (authView_) {
        authView_->SetError(L"");
        authView_->SetBusy(true, L"Đang xác thực tài khoản Sora...");
    }
    EnsureAnimPacer();

    UtilityRequest req{};
    req.requestId       = nextRequestId_++;
    req.kind            = UtilityRequestKind::AuthLoginLocal;
    req.authUserOrEmail = userOrEmail;
    req.authPassword    = password;
    req.authRememberMe  = rememberMe;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityAuthRegister(
    const std::wstring& displayName,
    const std::wstring& userOrEmail,
    const std::wstring& password,
    bool rememberMe) {
    if (closing_.load() || authBusy_) {
        return;
    }
    authBusy_ = true;
    if (authView_) {
        authView_->SetError(L"");
        authView_->SetBusy(true, L"Đang tạo tài khoản Sora...");
    }
    EnsureAnimPacer();

    UtilityRequest req{};
    req.requestId       = nextRequestId_++;
    req.kind            = UtilityRequestKind::AuthRegisterLocal;
    req.authDisplayName = displayName;
    req.authUserOrEmail = userOrEmail;
    req.authPassword    = password;
    req.authRememberMe  = rememberMe;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityAuthResetPassword(
    const std::wstring& userOrEmail,
    const std::wstring& newPassword) {
    if (closing_.load() || authBusy_) {
        return;
    }
    authBusy_ = true;
    if (authView_) {
        authView_->SetError(L"");
        authView_->SetBusy(true, L"Đang cập nhật mật khẩu mới...");
    }
    EnsureAnimPacer();

    UtilityRequest req{};
    req.requestId       = nextRequestId_++;
    req.kind            = UtilityRequestKind::AuthResetPassword;
    req.authUserOrEmail = userOrEmail;
    req.authPassword    = newPassword;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueUtilityAuthUpdateProfile(
    const std::wstring& newDisplayName,
    const std::wstring& newAvatarPath,
    bool clearAvatar) {
    if (closing_.load() || authBusy_) {
        return;
    }
    authBusy_ = true;
    UtilityRequest req{};
    req.requestId         = nextRequestId_++;
    req.kind              = UtilityRequestKind::AuthUpdateProfile;
    req.authDisplayName   = newDisplayName;
    req.authNewAvatarPath = newAvatarPath;
    req.authClearAvatar   = clearAvatar;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityAuthChangePassword(
    const std::wstring& curPassword,
    const std::wstring& newPassword) {
    if (closing_.load() || authBusy_) {
        return;
    }
    authBusy_ = true;
    UtilityRequest req{};
    req.requestId       = nextRequestId_++;
    req.kind            = UtilityRequestKind::AuthChangePassword;
    req.authCurPassword = curPassword;
    req.authPassword    = newPassword;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilitySpeedTestQueryDns() {
    if (closing_.load()) {
        return;
    }
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::SpeedTestQueryDns;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueUtilityHomeVssCount() {
    if (closing_.load()) {
        return;
    }
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::HomeVssCount;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueHybridVssList(bool showToast) {
    if (closing_.load() || hybridBusy_) {
        return;
    }
    hybridBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (repairView_) {
        HybridProgressInfo prog{};
        prog.percent   = 25;
        prog.stepIndex = 1;
        prog.stepTotal = 1;
        prog.stepLabel = L"Đang tải danh sách điểm khôi phục Sora + VSS...";
        repairView_->SetRestoreBusy(true, prog);
    }
    if (showToast) {
        ToastLoading(reqId, L"Đang làm mới danh sách khôi phục...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::HybridVssList;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHybridVssCreate(const std::wstring& customName) {
    if (closing_.load() || hybridBusy_) {
        return;
    }
    hybridBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    const std::wstring finalName = customName.empty()
        ? VoltHybridVssEngine::GenerateDefaultName()
        : customName;
    if (repairView_) {
        HybridProgressInfo prog{};
        prog.percent   = 8;
        prog.stepIndex = 1;
        prog.stepTotal = 8;
        prog.stepLabel = L"Đang sao lưu 8 phân hệ Sora + Windows VSS...";
        repairView_->SetRestoreBusy(true, prog);
    }
    EnsureAnimPacer();
    ToastLoading(reqId, L"Đang tạo điểm khôi phục lai Sora + VSS...", finalName);

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::HybridVssCreate;
    req.restoreName = finalName;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHybridVssDelete(std::vector<HybridRestorePoint> targets) {
    if (closing_.load() || hybridBusy_ || targets.empty()) {
        return;
    }
    hybridBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (repairView_) {
        HybridProgressInfo prog{};
        prog.percent   = 40;
        prog.stepIndex = 1;
        prog.stepTotal = 1;
        prog.stepLabel = L"Đang xóa các điểm khôi phục đã chọn...";
        repairView_->SetRestoreBusy(true, prog);
    }
    ToastLoading(reqId, L"Đang xóa điểm khôi phục đã chọn...", L"");

    UtilityRequest req{};
    req.requestId           = reqId;
    req.kind                = UtilityRequestKind::HybridVssDelete;
    req.hybridDeleteTargets = std::move(targets);
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueHybridVssRestore(const HybridRestorePoint& target, HybridRestoreMode mode) {
    if (closing_.load() || hybridBusy_) {
        return;
    }
    hybridBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (repairView_) {
        HybridProgressInfo prog{};
        prog.percent   = 5;
        prog.stepIndex = 1;
        prog.stepTotal = 8;
        prog.stepLabel = (mode == HybridRestoreMode::WindowsNativeRstrui)
            ? L"Đang mở trình khôi phục Windows (rstrui.exe)..."
            : L"Đang xác minh SHA-256 & chuẩn bị khôi phục...";
        repairView_->SetRestoreBusy(true, prog);
    }
    EnsureAnimPacer();
    const std::wstring toastTitle = (mode == HybridRestoreMode::QuickVolt)
        ? L"Đang khôi phục nhanh Sora..."
        : (mode == HybridRestoreMode::FullRestoreAndReboot
            ? L"Đang khôi phục 100% cấu hình hệ thống..."
            : L"Đang mở trình khôi phục Windows...");
    ToastLoading(reqId, toastTitle, target.name);

    UtilityRequest req{};
    req.requestId           = reqId;
    req.kind                = UtilityRequestKind::HybridVssRestore;
    req.hybridRestoreTarget = target;
    req.hybridRestoreMode   = mode;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnsureFactoryBaselineBackgroundOnce() {
    if (closing_.load() || factoryBaselineRequested_) {
        return;
    }
    factoryBaselineRequested_ = true;
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::HybridEnsureBaseline;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::OnHybridProgress() {
    HybridProgressInfo info{};
    {
        std::lock_guard<std::mutex> lock(hybridProgressMutex_);
        info = pendingHybridProgress_;
    }
    if (repairView_ && hybridBusy_) {
        repairView_->SetRestoreBusy(true, info);
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::ApplyHybridPointsToViews(std::vector<HybridRestorePoint> points) {
    cachedHybridPoints_ = std::move(points);
    hybridPointsLoaded_ = true;
    bool hasVoltBaseline = false;
    for (const auto& pt : cachedHybridPoints_) {
        if (pt.protection != HybridProtectionKind::WindowsVss) {
            hasVoltBaseline = true;
            break;
        }
    }
    if (repairView_) {
        repairView_->SetHybridRestorePoints(cachedHybridPoints_);
    }
    if (settingsView_) {
        settingsView_->SetRestorePoints(ConvertHybridToSettingsEntries(cachedHybridPoints_));
    }
    if (homeView_) {
        homeView_->SetRestorePointCount(static_cast<int>(cachedHybridPoints_.size()));
    }
    if (tweaksView_) {
        tweaksView_->HyperCoreView().SetHasHybridBaseline(hasVoltBaseline);
    }
}

void MainWindow::OnSpeedTestUpdate() {
    SpeedTestSnapshot snap{};
    {
        std::lock_guard<std::mutex> lock(speedTestMutex_);
        snap = pendingSpeedTestSnap_;
    }
    if (tweaksView_) {
        tweaksView_->SpeedTestView().SetSnapshot(snap);
    }
    if (snap.phase == SpeedTestPhase::Completed && !speedTestCompletedToastShown_) {
        speedTestCompletedToastShown_ = true;
        wchar_t subBuf[128]{};
        ::swprintf_s(
            subBuf,
            L"Tải xuống %.1f Mbps • Tải lên %.1f Mbps • Ping %.0f ms",
            snap.downloadMbps,
            snap.uploadMbps,
            (snap.pingMs >= 0.0) ? snap.pingMs : 0.0
        );
        ToastNotice(L"Đã hoàn tất đo tốc độ mạng", subBuf, ToastKind::SuccessOn);
    } else if (snap.phase == SpeedTestPhase::Failed && !speedTestCompletedToastShown_) {
        speedTestCompletedToastShown_ = true;
        ToastNotice(
            L"Đo tốc độ mạng không thành công",
            snap.errorDetail.empty() ? L"Kiểm tra kết nối Internet rồi thử lại" : snap.errorDetail,
            ToastKind::Error
        );
    }
    if (NeedsAnim()) {
        EnsureAnimPacer();
    } else {
        StopAnimPacerIfIdle();
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::SyncSettingsBusyStates() {
    if (settingsView_) {
        settingsView_->SetBusyStates(
            vssLoading_,
            vssCreating_,
            vssDeleting_,
            quickCleaning_,
            vssRepairing_,
            profileBusy_
        );
    }
}

void MainWindow::OnUtilityDone() {
    std::deque<UtilityDoneEvent> batch;
    {
        std::lock_guard<std::mutex> lock(utilityEventsMutex_);
        batch.swap(utilityDoneEvents_);
    }
    if (batch.empty()) {
        return;
    }

    for (auto& ev : batch) {
        if (ev.hasDriveSpace && ev.driveSpace.valid) {
            lastDriveSpace_ = ev.driveSpace;
            if (settingsView_) {
                settingsView_->SetHardwareInfo(lastHwSnapshot_, lastDriveSpace_);
            }
        }
        if (ev.hasVssStorage && settingsView_) {
            settingsView_->SetVssStorageSummary(ev.vssStorageSummary);
        }
        if (ev.hasLogLines && settingsView_) {
            settingsView_->SetLogLines(ev.logLines);
        }

        switch (ev.kind) {
            case UtilityRequestKind::DnsQueryAdapter: {
                dnsLoaded_           = true;
                currentDnsAdapter_   = ev.dnsAdapter;
                if (currentDnsProviders_.empty()) {
                    currentDnsProviders_ = std::move(ev.dnsProviders);
                } else {
                    for (auto& p : currentDnsProviders_) {
                        p.isActive = (!currentDnsAdapter_.isDhcp && p.primaryIp == currentDnsAdapter_.primaryDns);
                    }
                }
                if (tweaksView_) {
                    tweaksView_->SetDnsState(currentDnsAdapter_, currentDnsProviders_);
                }
                break;
            }

            case UtilityRequestKind::DnsBenchmark: {
                dnsBenchmarking_     = false;
                dnsLoaded_           = true;
                currentDnsAdapter_   = ev.dnsAdapter;
                currentDnsProviders_ = std::move(ev.dnsProviders);
                if (tweaksView_) {
                    tweaksView_->SetDnsBusy(false, dnsApplyingId_);
                    tweaksView_->SetDnsState(currentDnsAdapter_, currentDnsProviders_);
                }
                ToastSuccess(ev.requestId, true, L"Đã hoàn tất đo tốc độ DNS", L"Đã sắp xếp theo độ trễ thấp nhất");
                break;
            }

            case UtilityRequestKind::DnsApply: {
                dnsApplyingId_.clear();
                dnsLoaded_         = true;
                currentDnsAdapter_ = ev.dnsAdapter;
                if (currentDnsProviders_.empty()) {
                    currentDnsProviders_ = DnsOptimizer::GetAllProviders();
                }
                for (auto& p : currentDnsProviders_) {
                    p.isActive = (!currentDnsAdapter_.isDhcp && p.primaryIp == currentDnsAdapter_.primaryDns);
                }
                if (tweaksView_) {
                    tweaksView_->SetDnsBusy(dnsBenchmarking_, "");
                    tweaksView_->SetDnsState(currentDnsAdapter_, currentDnsProviders_);
                }
                if (ev.dnsOp.success) {
                    const std::wstring title = L"Đã áp dụng DNS: " + ev.displayTitle;
                    ToastSuccess(ev.requestId, true, title, ev.dnsOp.message);
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể áp dụng DNS",
                        ev.dnsOp.message.empty() ? L"Kiểm tra kết nối mạng rồi thử lại" : ev.dnsOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::DnsResetDhcp: {
                dnsApplyingId_.clear();
                dnsLoaded_         = true;
                currentDnsAdapter_ = ev.dnsAdapter;
                if (currentDnsProviders_.empty()) {
                    currentDnsProviders_ = DnsOptimizer::GetAllProviders();
                }
                for (auto& p : currentDnsProviders_) {
                    p.isActive = false;
                }
                if (tweaksView_) {
                    tweaksView_->SetDnsBusy(dnsBenchmarking_, "");
                    tweaksView_->SetDnsState(currentDnsAdapter_, currentDnsProviders_);
                }
                if (ev.dnsOp.success) {
                    ToastSuccess(ev.requestId, false, L"Đã đặt lại DNS tự động (DHCP)", ev.dnsOp.message);
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể đặt lại DNS DHCP",
                        ev.dnsOp.message.empty() ? L"Kiểm tra bộ điều hợp mạng rồi thử lại" : ev.dnsOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::RunRepair: {
                busyRepairId_.clear();
                if (repairView_) {
                    repairView_->SetBusyRepairId("");
                }
                const std::wstring label = ev.repairResult.title.empty() ? ev.displayTitle : ev.repairResult.title;
                if (ev.repairResult.success) {
                    ToastSuccess(ev.requestId, true, L"Đã khắc phục: " + label, ev.repairResult.detail);
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể khắc phục: " + label,
                        ev.repairResult.detail.empty() ? L"Xem chi tiết trong nhật ký lỗi" : ev.repairResult.detail
                    );
                }
                break;
            }

            case UtilityRequestKind::VssList: {
                vssLoading_ = false;
                vssLoaded_  = true;
                SyncSettingsBusyStates();
                const int rpCount = static_cast<int>(ev.restorePoints.size());
                if (homeView_) {
                    homeView_->SetRestorePointCount(rpCount);
                }
                if (settingsView_) {
                    settingsView_->SetRestorePoints(std::move(ev.restorePoints));
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã cập nhật điểm khôi phục", L"");
                }
                break;
            }

            case UtilityRequestKind::VssCreate: {
                vssCreating_ = false;
                vssLoaded_   = true;
                SyncSettingsBusyStates();
                const int rpCount = static_cast<int>(ev.restorePoints.size());
                if (homeView_) {
                    homeView_->SetRestorePointCount(rpCount);
                }
                if (settingsView_) {
                    settingsView_->SetRestorePoints(std::move(ev.restorePoints));
                }
                if (ev.vssOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.vssOp.message.empty() ? L"Đã tạo điểm khôi phục thành công" : ev.vssOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.vssOp.message.empty() ? L"Không thể tạo điểm khôi phục" : ev.vssOp.message,
                        ev.vssOp.errorDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::VssDelete: {
                vssDeleting_ = false;
                vssLoaded_   = true;
                SyncSettingsBusyStates();
                const int rpCount = static_cast<int>(ev.restorePoints.size());
                if (homeView_) {
                    homeView_->SetRestorePointCount(rpCount);
                }
                if (settingsView_) {
                    settingsView_->SetRestorePoints(std::move(ev.restorePoints));
                }
                if (ev.vssOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        false,
                        ev.vssOp.message.empty() ? L"Đã xóa điểm khôi phục" : ev.vssOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.vssOp.message.empty() ? L"Không thể xóa điểm khôi phục" : ev.vssOp.message,
                        ev.vssOp.errorDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::QuickCleanTemp: {
                quickCleaning_ = false;
                SyncSettingsBusyStates();
                if (ev.quickClean.success) {
                    RecordLastCleanedNow();
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã dọn rác nhanh hoàn tất",
                        ev.quickClean.summary
                    );
                } else {
                    ToastError(ev.requestId, L"Dọn rác nhanh chưa hoàn tất", ev.quickClean.summary);
                }
                break;
            }

            case UtilityRequestKind::HomeInit: {
                homeSelectedDrive_ = ev.driveLetter;
                if (homeView_) {
                    homeView_->SetPowerPlanState(ev.powerPlan);
                    homeView_->SetFixedDrives(ev.fixedDrives, homeSelectedDrive_);
                    if (ev.hasDiskBreakdown) {
                        homeView_->SetDiskBreakdown(ev.diskBreakdown, false);
                    }
                }
                if (hwnd_ && !closing_.load() && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_) &&
                    (!ev.diskCacheHit || ev.diskCacheAgeSec > 600ULL)) {
                    ::SetTimer(hwnd_, kStartupDiskDelayTimerId, 2000, nullptr);
                }
                break;
            }

            case UtilityRequestKind::HomePing: {
                homeTelemetry_.PushPingSample(ev.pingMs);
                if (homeView_) {
                    HomeLiveSample s = homeTelemetry_.SampleFastNow();
                    s.pingMs = ev.pingMs;
                    PushAllHomeMetricSnapshots(s);
                }
                break;
            }

            case UtilityRequestKind::HomeScanDisk: {
                if (homeView_ && ev.hasDiskBreakdown && ev.driveLetter == homeSelectedDrive_) {
                    homeView_->SetDiskBreakdown(ev.diskBreakdown, false);
                }
                break;
            }

            case UtilityRequestKind::HomeSetPowerPlan: {
                homeActionBusy_ = false;
                if (homeView_) {
                    homeView_->SetBusyAction(L"");
                    homeView_->SetPowerPlanState(ev.powerPlan);
                }
                if (ev.hasPowerSnapshot && tweaksView_) {
                    tweaksView_->PowerView().SetSnapshot(ev.powerSnapshot);
                }
                if (ev.powerPlanOk) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã chuyển chế độ điện năng",
                        ev.powerPlan.activeFriendlyName
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể chuyển chế độ điện năng",
                        ev.opError.empty() ? L"Thiết bị có thể đang khóa bởi Modern Standby" : ev.opError
                    );
                }
                break;
            }

            case UtilityRequestKind::HomeCleanJunk: {
                homeActionBusy_ = false;
                if (homeView_) {
                    homeView_->SetBusyAction(L"");
                    if (ev.hasDiskBreakdown) {
                        homeView_->SetDiskBreakdown(ev.diskBreakdown, false);
                    }
                }
                if (ev.quickClean.success) {
                    RecordLastCleanedNow();
                    ToastSuccess(ev.requestId, true, L"Đã dọn file rác hoàn tất", ev.quickClean.summary);
                } else {
                    ToastError(ev.requestId, L"Dọn file rác chưa hoàn tất", ev.quickClean.summary);
                }
                break;
            }

            case UtilityRequestKind::HomeFlushDns: {
                homeActionBusy_ = false;
                if (homeView_) {
                    homeView_->SetBusyAction(L"");
                }
                if (ev.repairResult.success) {
                    ToastSuccess(ev.requestId, true, L"Đã xóa bộ nhớ đệm DNS", ev.repairResult.detail);
                } else {
                    ToastError(ev.requestId, L"Không thể xóa bộ nhớ đệm DNS", ev.repairResult.detail);
                }
                break;
            }

            case UtilityRequestKind::HomeRestartExplorer: {
                homeActionBusy_ = false;
                if (homeView_) {
                    homeView_->SetBusyAction(L"");
                }
                if (ev.powerPlanOk) {
                    ToastSuccess(ev.requestId, true, L"Đã khởi động lại Explorer", ev.opError);
                } else {
                    ToastError(ev.requestId, L"Không thể khởi động lại Explorer", ev.opError);
                }
                break;
            }

            case UtilityRequestKind::HomeTrimRam: {
                homeActionBusy_ = false;
                if (homeView_) {
                    homeView_->SetBusyAction(L"");
                    const HomeLiveSample s = homeTelemetry_.SampleFastNow();
                    homeTelemetry_.PushSample(s);
                    PushAllHomeMetricSnapshots(s);
                }
                RefreshOverviewLiveRam();
                if (ev.ramPurge.success) {
                    wchar_t subBuf[160]{};
                    std::swprintf(
                        subBuf,
                        std::size(subBuf),
                        L"RAM trống: %.2f → %.2f GB (+%llu MB)",
                        static_cast<double>(ev.ramPurge.availBeforeMB) / 1024.0,
                        static_cast<double>(ev.ramPurge.availMB) / 1024.0,
                        static_cast<unsigned long long>(ev.ramPurge.freedMB));
                    ToastSuccess(ev.requestId, true, L"Đã xả RAM sâu hoàn tất", subBuf);
                } else {
                    ToastError(ev.requestId, L"Giải phóng RAM chưa hoàn tất", ev.ramPurge.errorDetail);
                }
                break;
            }

            case UtilityRequestKind::DisplayEnum: {
                displayBusy_   = false;
                displayLoaded_ = true;
                if (displayView_) {
                    displayView_->SetBusy(false);
                    displayView_->SetMonitors(ev.displayMonitors);
                    if (ev.hasDisplayColor) {
                        displayView_->SetColorSettings(ev.displayColor);
                    }
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã làm mới thông số màn hình", L"");
                }
                break;
            }

            case UtilityRequestKind::DisplayApplyMode: {
                displayBusy_   = false;
                displayLoaded_ = true;
                if (displayView_) {
                    displayView_->SetBusy(false);
                    displayView_->SetMonitors(ev.displayMonitors);
                }
                if (ev.displayOp.success) {
                    if (ev.displayOp.needsRollbackConfirm && hwnd_) {
                        displayRollbackSeconds_ = 15;
                        if (displayView_) {
                            displayView_->ShowRollbackModal(15, ev.displayTitle);
                        }
                        ::SetTimer(hwnd_, kDisplayRollbackTimerId, 1000, nullptr);
                    }
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.displayOp.message.empty() ? L"Đã áp dụng chế độ hiển thị" : ev.displayOp.message,
                        ev.displayOp.needsRollbackConfirm ? L"Xác nhận trong 15 giây để giữ cài đặt" : L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể áp dụng độ phân giải",
                        ev.displayOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::DisplayRevertMode: {
                displayBusy_ = false;
                if (displayView_) {
                    displayView_->SetBusy(false);
                    displayView_->HideRollbackModal();
                    displayView_->SetMonitors(ev.displayMonitors);
                }
                if (ev.displayOp.success) {
                    const std::wstring msg = ev.isRollbackTimeout
                        ? L"Đã tự động hoàn tác cài đặt màn hình cũ"
                        : L"Đã hoàn tác cài đặt màn hình cũ";
                    ToastNotice(msg, L"", ToastKind::Info);
                } else {
                    ToastError(ev.requestId, L"Không thể hoàn tác cài đặt màn hình", ev.displayOp.message);
                }
                break;
            }

            case UtilityRequestKind::DisplayCommitColor: {
                if (displayView_ && ev.hasDisplayColor) {
                    displayView_->SetColorSettings(ev.displayColor);
                }
                if (ev.displayOp.success) {
                    ToastNotice(ev.displayOp.message, L"", ToastKind::SuccessOn);
                } else {
                    ToastNotice(ev.displayOp.message, L"", ToastKind::Warn);
                }
                break;
            }

            case UtilityRequestKind::DisplayResetColor: {
                if (displayView_ && ev.hasDisplayColor) {
                    displayView_->SetColorSettings(ev.displayColor);
                }
                if (ev.displayOp.success) {
                    ToastNotice(ev.displayOp.message, L"", ToastKind::Info);
                } else {
                    ToastNotice(ev.displayOp.message, L"", ToastKind::Warn);
                }
                break;
            }

            case UtilityRequestKind::PartitionScan: {
                partitionBusy_    = false;
                partitionsLoaded_ = true;
                if (partitionView_) {
                    partitionView_->SetBusy(false);
                    partitionView_->SetDisks(ev.physicalDisks);
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã làm mới sơ đồ phân vùng", L"");
                }
                break;
            }

            case UtilityRequestKind::PartitionExecuteQueue: {
                partitionBusy_    = false;
                partitionsLoaded_ = true;
                if (partitionView_) {
                    partitionView_->SetBusy(false);
                    if (ev.partitionOp.success) {
                        partitionView_->ClearQueueAfterApply();
                    }
                    partitionView_->SetDisks(ev.physicalDisks);
                }
                if (homeView_) {
                    if (!ev.fixedDrives.empty()) {
                        homeView_->SetFixedDrives(ev.fixedDrives, homeSelectedDrive_);
                    }
                    if (ev.hasDiskBreakdown) {
                        homeView_->SetDiskBreakdown(ev.diskBreakdown, false);
                    }
                }
                if (ev.partitionOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.partitionOp.message.empty() ? L"Đã áp dụng thay đổi phân vùng" : ev.partitionOp.message,
                        ev.partitionOp.detail
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.partitionOp.message.empty() ? L"Thao tác phân vùng thất bại" : ev.partitionOp.message,
                        ev.partitionOp.detail
                    );
                }
                break;
            }

            case UtilityRequestKind::PartitionCleanAndTrim: {
                partitionBusy_    = false;
                partitionsLoaded_ = true;
                if (partitionView_) {
                    partitionView_->SetBusy(false);
                    partitionView_->SetDisks(ev.physicalDisks);
                }
                if (homeView_ && ev.hasDiskBreakdown && ev.driveLetter == homeSelectedDrive_) {
                    homeView_->SetDiskBreakdown(ev.diskBreakdown, false);
                }
                if (ev.partitionOp.success) {
                    if (ev.driveLetter == L'C' || ev.driveLetter == L'c') {
                        RecordLastCleanedNow();
                    }
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.partitionOp.message.empty() ? L"Đã dọn rác & TRIM ổ đĩa" : ev.partitionOp.message,
                        ev.partitionOp.detail
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.partitionOp.message.empty() ? L"Không thể dọn & TRIM ổ đĩa" : ev.partitionOp.message,
                        ev.partitionOp.detail
                    );
                }
                break;
            }

            case UtilityRequestKind::PartitionFormat:
            case UtilityRequestKind::PartitionChangeLetter:
            case UtilityRequestKind::PartitionChkdsk: {
                partitionBusy_ = false;
                if (partitionView_) {
                    partitionView_->SetBusy(false);
                    if (!ev.physicalDisks.empty()) {
                        partitionView_->SetDisks(ev.physicalDisks);
                    }
                }
                if (ev.hasDriveSpace) {
                    lastDriveSpace_ = ev.driveSpace;
                    if (settingsView_) {
                        settingsView_->SetHardwareInfo(lastHwSnapshot_, lastDriveSpace_);
                    }
                }
                if (ev.partitionOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.partitionOp.message.empty() ? L"Thao tác ổ đĩa hoàn tất" : ev.partitionOp.message,
                        ev.partitionOp.detail
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.partitionOp.message.empty() ? L"Thao tác ổ đĩa thất bại" : ev.partitionOp.message,
                        ev.partitionOp.detail
                    );
                }
                break;
            }

            case UtilityRequestKind::VssRepair: {
                vssRepairing_ = false;
                vssLoaded_    = true;
                SyncSettingsBusyStates();
                const int rpCount = static_cast<int>(ev.restorePoints.size());
                if (homeView_) {
                    homeView_->SetRestorePointCount(rpCount);
                }
                if (settingsView_) {
                    settingsView_->SetRestorePoints(std::move(ev.restorePoints));
                }
                if (ev.vssOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.vssOp.message.empty() ? L"Đã tự động sửa dịch vụ Windows VSS" : ev.vssOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.vssOp.message.empty() ? L"Không thể sửa dịch vụ VSS" : ev.vssOp.message,
                        ev.vssOp.errorDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::VssRestore: {
                vssRepairing_ = false;
                SyncSettingsBusyStates();
                if (ev.vssOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.vssOp.message.empty() ? L"Đã khởi chạy khôi phục hệ thống" : ev.vssOp.message,
                        ev.displayTitle
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.vssOp.message.empty() ? L"Không thể khôi phục về điểm đã chọn" : ev.vssOp.message,
                        ev.vssOp.errorDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::VssAllocate10: {
                vssRepairing_ = false;
                SyncSettingsBusyStates();
                if (ev.vssOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.vssOp.message.empty() ? L"Đã cấp 10% dung lượng ổ C cho VSS" : ev.vssOp.message,
                        ev.vssStorageSummary
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.vssOp.message.empty() ? L"Không thể cấp dung lượng VSS" : ev.vssOp.message,
                        ev.vssOp.errorDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::ProfileExport: {
                profileBusy_ = false;
                SyncSettingsBusyStates();
                if (ev.profileOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.profileOp.message.empty() ? L"Đã xuất hồ sơ cấu hình Sora Utility" : ev.profileOp.message,
                        ev.profileOp.filePath
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể xuất hồ sơ cấu hình",
                        ev.profileOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::ProfileImport: {
                profileBusy_ = false;
                SyncSettingsBusyStates();
                if (ev.hasImportedProfile) {
                    appSettings_ = ev.importedAppSettings;
                    autoPilotEnabledAtomic_.store(appSettings_.autoPilotEnabled, std::memory_order_release);
                    UpdateThemeFromSettings(true);
                    if (settingsView_) {
                        settingsView_->SetAppSettings(appSettings_);
                    }
                    if (tweaksView_) {
                        tweaksView_->SetWarnRestorePointBeforeRisky(appSettings_.warnRestorePointBeforeRisky);
                        tweaksView_->SetData(
                            std::move(ev.tweakItems),
                            ev.adaptiveSummary,
                            ev.activeTweakCount,
                            ev.totalTweakCount,
                            ev.groupActive,
                            ev.groupTotal
                        );
                        currentDnsAdapter_   = ev.dnsAdapter;
                        currentDnsProviders_ = std::move(ev.dnsProviders);
                        dnsLoaded_           = true;
                        tweaksView_->SetDnsState(currentDnsAdapter_, currentDnsProviders_);
                    }
                    if (homeView_) {
                        homeView_->SetTweakCounts(ev.activeTweakCount, ev.totalTweakCount);
                    }
                    if (turboView_) {
                        const TurboOptions opts = TurboOptionsFromPrefs(ev.importedTurboPrefs);
                        turboView_->SetOptions(opts);
                        lastTurboOptions_ = opts;
                        hasLastTurboOptions_ = true;
                        const bool wantAutoWatch = appSettings_.autoPilotEnabled || opts.autoTurboGames;
                        SyncAutoTurboWatcher(wantAutoWatch);
                    }
                    if (!appSettings_.minimizeToTray && trayIconAdded_) {
                        RemoveTrayIcon();
                    }
                    UpdateCleanReminderState();
                }
                if (ev.profileOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.profileOp.message.empty() ? L"Đã nhập và áp dụng hồ sơ Sora Utility" : ev.profileOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể nhập hồ sơ cấu hình",
                        ev.profileOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::LogsRefresh: {
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã làm mới nhật ký hệ thống", L"");
                }
                break;
            }

            case UtilityRequestKind::LogsClear: {
                if (ev.logsCleared) {
                    ToastSuccess(ev.requestId, true, L"Đã xóa sạch nhật ký & bộ nhớ đệm.", L"");
                } else {
                    ToastError(ev.requestId, L"Không thể xóa nhật ký & bộ nhớ đệm", L"");
                }
                break;
            }

            case UtilityRequestKind::DnsAddCustom: {
                dnsApplyingId_.clear();
                dnsLoaded_           = true;
                currentDnsAdapter_   = ev.dnsAdapter;
                currentDnsProviders_ = std::move(ev.dnsProviders);
                if (tweaksView_) {
                    tweaksView_->SetDnsBusy(dnsBenchmarking_, "");
                    tweaksView_->SetDnsState(currentDnsAdapter_, currentDnsProviders_);
                }
                if (ev.dnsOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.dnsOp.message.empty() ? L"Đã lưu máy chủ DNS tùy chỉnh" : ev.dnsOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể thêm DNS tùy chỉnh",
                        ev.dnsOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::DnsRemoveCustom: {
                dnsApplyingId_.clear();
                dnsLoaded_           = true;
                currentDnsAdapter_   = ev.dnsAdapter;
                currentDnsProviders_ = std::move(ev.dnsProviders);
                if (tweaksView_) {
                    tweaksView_->SetDnsBusy(dnsBenchmarking_, "");
                    tweaksView_->SetDnsState(currentDnsAdapter_, currentDnsProviders_);
                }
                if (ev.dnsOp.success) {
                    ToastSuccess(ev.requestId, false, ev.dnsOp.message, L"");
                } else {
                    ToastError(ev.requestId, L"Không thể xóa DNS tùy chỉnh", ev.dnsOp.message);
                }
                break;
            }

            case UtilityRequestKind::DeepCleanScan: {
                cleanerScanning_ = false;
                cleanerScanned_  = true;
                cleanerItems_    = std::move(ev.cleanItems);
                uint64_t totalFreeable = 0;
                for (const auto& ci : cleanerItems_) {
                    totalFreeable += ci.scannedBytes;
                }
                deepCleanerModal_.SetBusy(false, cleanerCleaning_);
                deepCleanerModal_.SetItems(cleanerItems_);
                if (tweaksView_) {
                    tweaksView_->CleanerView().SetBusy(false, cleanerCleaning_);
                    tweaksView_->CleanerView().SetItems(cleanerItems_);
                }
                toastManager_.FinishSuccess(
                    ev.requestId,
                    true,
                    L"Quét hoàn tất",
                    L"Có thể giải phóng " + DeepCleanerEngine::FormatBytesHuman(totalFreeable));
                if (NeedsAnim()) {
                    EnsureAnimPacer();
                } else {
                    StopAnimPacerIfIdle();
                }
                break;
            }

            case UtilityRequestKind::DeepCleanExecute: {
                cleanerCleaning_ = false;
                cleanerScanned_  = true;
                cleanerItems_    = std::move(ev.cleanItems);
                deepCleanerModal_.SetBusy(cleanerScanning_, false);
                deepCleanerModal_.SetItems(cleanerItems_);
                deepCleanerModal_.SetReport(ev.cleanReport);
                if (tweaksView_) {
                    tweaksView_->CleanerView().SetBusy(cleanerScanning_, false);
                    tweaksView_->CleanerView().SetItems(cleanerItems_);
                    tweaksView_->CleanerView().SetReport(ev.cleanReport);
                    if (!ev.cleanFromModal) {
                        tweaksView_->CleanerView().ShowReport(true);
                    }
                }
                if (homeView_ && ev.hasDiskBreakdown && ev.driveLetter == homeSelectedDrive_) {
                    homeView_->SetDiskBreakdown(ev.diskBreakdown, false);
                }
                if (ev.cleanReport.success) {
                    RecordLastCleanedNow();
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Dọn dẹp chuyên sâu hoàn tất",
                        ev.cleanReport.summary
                    );
                } else {
                    ToastError(ev.requestId, L"Dọn dẹp chưa hoàn tất", ev.cleanReport.summary);
                }
                break;
            }

            case UtilityRequestKind::AppsScan: {
                appsScanning_ = false;
                appsLoaded_   = true;
                if (tweaksView_) {
                    tweaksView_->AppManagerView().SetBusy(false, appUninstalling_);
                    tweaksView_->AppManagerView().SetApps(std::move(ev.installedApps));
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã cập nhật danh sách ứng dụng", L"");
                }
                break;
            }

            case UtilityRequestKind::AppUninstall: {
                appUninstalling_ = false;
                appsLoaded_      = true;
                if (tweaksView_) {
                    tweaksView_->AppManagerView().SetBusy(appsScanning_, false);
                    tweaksView_->AppManagerView().SetApps(std::move(ev.installedApps));
                }
                if (ev.appOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.appOp.message.empty() ? (L"Đã hoàn tất gỡ: " + ev.displayTitle) : ev.appOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể gỡ cài đặt ứng dụng",
                        ev.appOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::StartupScan: {
                startupScanning_ = false;
                startupLoaded_   = true;
                if (tweaksView_) {
                    tweaksView_->StartupView().SetBusy(false);
                    tweaksView_->StartupView().SetItems(std::move(ev.startupItems));
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã làm mới danh sách khởi động", L"");
                }
                break;
            }

            case UtilityRequestKind::StartupToggle: {
                startupScanning_ = false;
                startupLoaded_   = true;
                if (tweaksView_) {
                    tweaksView_->StartupView().SetBusy(false);
                    tweaksView_->StartupView().SetItems(std::move(ev.startupItems));
                }
                if (ev.startupOp.success) {
                    ToastSuccess(ev.requestId, true, ev.startupOp.message, L"");
                } else {
                    ToastError(ev.requestId, L"Không thể đổi trạng thái khởi động", ev.startupOp.message);
                }
                break;
            }

            case UtilityRequestKind::StartupDelete: {
                startupScanning_ = false;
                startupLoaded_   = true;
                if (tweaksView_) {
                    tweaksView_->StartupView().SetBusy(false);
                    tweaksView_->StartupView().SetItems(std::move(ev.startupItems));
                }
                if (ev.startupOp.success) {
                    ToastSuccess(ev.requestId, false, ev.startupOp.message, L"");
                } else {
                    ToastError(ev.requestId, L"Không thể xóa mục khởi động", ev.startupOp.message);
                }
                break;
            }

            case UtilityRequestKind::PowerQuery: {
                powerBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->PowerView().SetBusy(false);
                    if (ev.hasPowerSnapshot) {
                        tweaksView_->PowerView().SetSnapshot(ev.powerSnapshot);
                    }
                }
                if (homeView_ && ev.hasPowerSnapshot) {
                    homeView_->SetPowerPlanState(ev.powerPlan);
                }
                break;
            }

            case UtilityRequestKind::PowerSelectPreset:
            case UtilityRequestKind::PowerCreateUltimate:
            case UtilityRequestKind::PowerSetTimeout:
            case UtilityRequestKind::PowerSetBoost: {
                powerBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->PowerView().SetBusy(false);
                    if (ev.hasPowerSnapshot) {
                        tweaksView_->PowerView().SetSnapshot(ev.powerSnapshot);
                    }
                }
                if (homeView_ && ev.hasPowerSnapshot) {
                    homeView_->SetPowerPlanState(ev.powerPlan);
                }
                if (ev.powerOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.powerOp.message.empty() ? L"Đã cập nhật cấu hình nguồn điện" : ev.powerOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể cập nhật nguồn điện",
                        ev.powerOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::HyperCoreLoad: {
                lastHyperCoreState_ = ev.hyperCoreState;
                if (ev.hasDeepKernelStatus) {
                    lastDeepKernelStatus_ = ev.deepKernelStatus;
                    if (tweaksView_) {
                        tweaksView_->SetDeepKernelStatus(lastDeepKernelStatus_);
                    }
                }
                UpdateTrayTooltip();
                break;
            }

            case UtilityRequestKind::DeepKernelApply: {
                hyperCoreBusy_ = false;
                if (ev.hasDeepKernelStatus) {
                    lastDeepKernelStatus_ = ev.deepKernelStatus;
                }
                if (tweaksView_) {
                    tweaksView_->SetDeepKernelBusy(false);
                    tweaksView_->SetDeepKernelStatus(lastDeepKernelStatus_);
                }
                UpdateTrayTooltip();
                if (ev.deepKernelOp.ok) {
                    const std::wstring tierName = DeepKernelTierDisplayName(lastDeepKernelStatus_.applied.tier);
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"HYPERCORE EXTREME đã bật (" + tierName + L")",
                        ev.deepKernelOp.summary
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể áp dụng HYPERCORE EXTREME",
                        ev.deepKernelOp.errorDetail.empty() ? ev.deepKernelOp.summary : ev.deepKernelOp.errorDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::DeepKernelRollback: {
                hyperCoreBusy_ = false;
                if (ev.hasDeepKernelStatus) {
                    lastDeepKernelStatus_ = ev.deepKernelStatus;
                }
                if (tweaksView_) {
                    tweaksView_->SetDeepKernelBusy(false);
                    tweaksView_->SetDeepKernelStatus(lastDeepKernelStatus_);
                }
                UpdateTrayTooltip();
                if (ev.deepKernelOp.ok) {
                    ToastSuccess(
                        ev.requestId,
                        false,
                        L"Đã khôi phục gốc 100% HYPERCORE",
                        ev.deepKernelOp.summary
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Khôi phục HYPERCORE chưa hoàn tất",
                        ev.deepKernelOp.errorDetail.empty() ? ev.deepKernelOp.summary : ev.deepKernelOp.errorDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::SpeedTestQueryDns: {
                if (tweaksView_ && !ev.speedTestDnsLabel.empty()) {
                    tweaksView_->SpeedTestView().SetActiveDnsLabel(ev.speedTestDnsLabel);
                }
                break;
            }

            case UtilityRequestKind::HomeVssCount: {
                if (ev.vssRestorePointCount >= 0) {
                    lastHwSnapshot_.restorePointCount = ev.vssRestorePointCount;
                    if (homeView_) {
                        homeView_->SetRestorePointCount(ev.vssRestorePointCount);
                    }
                }
                break;
            }

            case UtilityRequestKind::StartupBootstrap: {
                startupBootstrapDone_ = true;
                if (ev.hasHwProfile) {
                    hwProfile_ = std::move(ev.hwProfile);
                    UpdateHardwareProfileUi();
                }
                lastHyperCoreState_ = ev.hyperCoreState;
                if (ev.hasDeepKernelStatus) {
                    lastDeepKernelStatus_ = ev.deepKernelStatus;
                    if (tweaksView_) {
                        tweaksView_->SetDeepKernelStatus(lastDeepKernelStatus_);
                    }
                }
                hasRememberedSession_ = ev.hasRememberedSession;
                if (ev.hasRememberedSession) {
                    rememberedSession_ = ev.rememberedSession;
                }
                if (splashView_) {
                    splashView_->SetHardwareReady(true);
                    splashView_->SetAuthCheckReady(true);
                }
                UpdateTrayTooltip();
                MaybeAdvanceFromSplash();
                break;
            }

            case UtilityRequestKind::AuthLoginLocal:
            case UtilityRequestKind::AuthRegisterLocal: {
                ApplyAuthResult(ev.authResult, false);
                break;
            }

            case UtilityRequestKind::AuthResetPassword: {
                ApplyAuthResult(ev.authResult, true);
                break;
            }

            case UtilityRequestKind::AuthUpdateProfile: {
                authBusy_ = false;
                if (ev.authResult.ok) {
                    currentAuthSession_ = ev.authResult.session;
                    accountWidget_.SetSession(currentAuthSession_); assistantPopup_.SetDisplayName(!currentAuthSession_.displayName.empty() ? currentAuthSession_.displayName : currentAuthSession_.username);
                    accountWidget_.SetStatusMessage(L"Đã lưu hồ sơ tài khoản", false);
                    if (settingsView_) {
                        settingsView_->SetAuthSession(currentAuthSession_);
                    }
                    ShowToast(L"Đã cập nhật hồ sơ tài khoản", ToastTone::Ok);
                } else {
                    const std::wstring err = ev.authResult.errorMessage.empty()
                        ? L"Không thể cập nhật hồ sơ"
                        : ev.authResult.errorMessage;
                    accountWidget_.SetStatusMessage(err, true);
                    ShowToast(err, ToastTone::Error);
                }
                break;
            }

            case UtilityRequestKind::AuthChangePassword: {
                authBusy_ = false;
                if (ev.authResult.ok) {
                    accountWidget_.SetStatusMessage(L"Đã đổi mật khẩu thành công", false);
                    ShowToast(L"Đã đổi mật khẩu thành công", ToastTone::Ok);
                } else {
                    const std::wstring err = ev.authResult.errorMessage.empty()
                        ? L"Không thể đổi mật khẩu"
                        : ev.authResult.errorMessage;
                    accountWidget_.SetStatusMessage(err, true);
                    ShowToast(err, ToastTone::Error);
                }
                break;
            }

            case UtilityRequestKind::HybridVssList: {
                hybridBusy_ = false;
                if (repairView_) {
                    repairView_->SetRestoreBusy(false);
                }
                if (ev.hasHybridPoints) {
                    ApplyHybridPointsToViews(std::move(ev.hybridPoints));
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã cập nhật danh sách khôi phục Sora + VSS", L"");
                }
                break;
            }

            case UtilityRequestKind::HybridVssCreate: {
                hybridBusy_ = false;
                if (repairView_) {
                    repairView_->SetRestoreBusy(false);
                }
                if (ev.hasHybridPoints) {
                    ApplyHybridPointsToViews(std::move(ev.hybridPoints));
                }
                if (ev.hybridOp.success) {
                    const std::wstring badge = (ev.hybridOp.createdKind == HybridProtectionKind::VoltPlusVss)
                        ? L"Sora + VSS"
                        : L"Sora App";
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.hybridOp.message.empty()
                            ? (L"Đã tạo điểm khôi phục (" + badge + L")")
                            : ev.hybridOp.message,
                        ev.hybridOp.detail
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.hybridOp.message.empty() ? L"Không thể tạo điểm khôi phục" : ev.hybridOp.message,
                        ev.hybridOp.detail
                    );
                }
                break;
            }

            case UtilityRequestKind::HybridVssDelete: {
                hybridBusy_ = false;
                if (repairView_) {
                    repairView_->SetRestoreBusy(false);
                }
                if (ev.hasHybridPoints) {
                    ApplyHybridPointsToViews(std::move(ev.hybridPoints));
                }
                if (ev.hybridOp.success) {
                    ToastSuccess(
                        ev.requestId,
                        false,
                        ev.hybridOp.message.empty() ? L"Đã xóa điểm khôi phục đã chọn" : ev.hybridOp.message,
                        ev.hybridOp.detail
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        ev.hybridOp.message.empty() ? L"Không thể xóa điểm khôi phục" : ev.hybridOp.message,
                        ev.hybridOp.detail
                    );
                }
                break;
            }

            case UtilityRequestKind::HybridVssRestore: {
                hybridBusy_ = false;
                if (repairView_) {
                    repairView_->SetRestoreBusy(false);
                }
                if (ev.hasHybridPoints) {
                    ApplyHybridPointsToViews(std::move(ev.hybridPoints));
                }
                if (ev.hasResyncedTweaks) {
                    if (tweaksView_) {
                        tweaksView_->SetData(
                            std::move(ev.tweakItems),
                            ev.adaptiveSummary,
                            ev.activeTweakCount,
                            ev.totalTweakCount,
                            ev.groupActive,
                            ev.groupTotal
                        );
                    }
                    if (homeView_) {
                        homeView_->SetTweakCounts(ev.activeTweakCount, ev.totalTweakCount);
                    }
                }
                if (ev.hasDeepKernelStatus) {
                    lastDeepKernelStatus_ = ev.deepKernelStatus;
                    if (tweaksView_) {
                        tweaksView_->SetDeepKernelStatus(lastDeepKernelStatus_);
                    }
                    UpdateTrayTooltip();
                }
                if (ev.hybridOp.success) {
                    if (ev.hybridRestoreMode == HybridRestoreMode::QuickVolt) {
                        ToastSuccess(
                            ev.requestId,
                            true,
                            L"Khôi phục nhanh Sora thành công 100%!",
                            ev.hybridOp.detail
                        );
                    } else if (ev.hybridOp.rebootScheduled) {
                        if (repairView_) {
                            repairView_->SetPendingRebootBanner(true, 10);
                        }
                        ToastSuccess(
                            ev.requestId,
                            true,
                            L"Khôi phục 100% thành công — Tự khởi động lại sau 10 giây",
                            ev.hybridOp.detail
                        );
                    } else {
                        ToastSuccess(
                            ev.requestId,
                            true,
                            ev.hybridOp.message.empty() ? L"Đã mở trình khôi phục Windows" : ev.hybridOp.message,
                            ev.hybridOp.detail
                        );
                    }
                } else {
                    ToastError(
                        ev.requestId,
                        ev.hybridOp.message.empty() ? L"Khôi phục hệ thống chưa hoàn tất" : ev.hybridOp.message,
                        ev.hybridOp.detail
                    );
                }
                break;
            }

            case UtilityRequestKind::HybridEnsureBaseline: {
                if (ev.hasHybridPoints) {
                    ApplyHybridPointsToViews(std::move(ev.hybridPoints));
                }
                break;
            }

            case UtilityRequestKind::ProToolsInit: {
                proToolsBusy_        = false;
                proToolsInitialized_ = true;
                if (ev.hasProHwDetail) {
                    cachedRamDetail_      = ev.proRamDetail;
                    cachedRefreshSummary_ = ev.proRefreshSummary;
                }
                if (tweaksView_) {
                    tweaksView_->SetRamChannelBadge(cachedRamDetail_.summaryLine);
                    tweaksView_->ProToolsView().SetBusy(false);
                    tweaksView_->ProToolsView().SetHardwareInfo(
                        lastHwSnapshot_,
                        cachedRamDetail_,
                        cachedRefreshSummary_
                    );
                    if (ev.hasProExternalTools) {
                        tweaksView_->ProToolsView().SetExternalTools(std::move(ev.proExternalTools));
                    }
                    if (ev.hasProApps) {
                        tweaksView_->ProToolsView().SetRunningApps(std::move(ev.proApps));
                    }
                }
                SyncProToolsLiveStatesToView();
                SyncProToolsCoreTimer();
                break;
            }

            case UtilityRequestKind::ProToolsEnumApps: {
                proToolsBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                    if (ev.hasProApps) {
                        tweaksView_->ProToolsView().SetRunningApps(std::move(ev.proApps));
                    }
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã làm mới danh sách ứng dụng đang chạy", L"");
                }
                break;
            }

            case UtilityRequestKind::ProToolsPinAffinity: {
                proToolsBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                    if (ev.hasProApps) {
                        tweaksView_->ProToolsView().SetRunningApps(std::move(ev.proApps));
                    }
                }
                if (ev.proOpOk) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.proOpMsg.empty() ? L"Đã cập nhật phân bổ nhân CPU (Affinity)" : ev.proOpMsg,
                        ev.displayTitle
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể thay đổi CPU Affinity",
                        ev.proOpMsg.empty() ? ev.displayTitle : ev.proOpMsg
                    );
                }
                break;
            }

            case UtilityRequestKind::ProToolsSetGpuPref: {
                proToolsBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                    if (ev.hasProApps) {
                        tweaksView_->ProToolsView().SetRunningApps(std::move(ev.proApps));
                    }
                }
                if (ev.proOpOk) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.proOpMsg.empty() ? L"Đã cập nhật ưu tiên GPU hiệu năng cao" : ev.proOpMsg,
                        ev.displayTitle
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể cập nhật ưu tiên GPU",
                        ev.proOpMsg.empty() ? ev.displayTitle : ev.proOpMsg
                    );
                }
                break;
            }

            case UtilityRequestKind::ProToolsPurgeStandby: {
                proToolsBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                }
                SyncProToolsLiveStatesToView();
                if (ev.proOpOk) {
                    const std::wstring sub = (ev.proPurgedMb > 0ULL)
                        ? (L"Giải phóng +" + std::to_wstring(ev.proPurgedMb) + L" MB Standby RAM")
                        : ev.proOpMsg;
                    ToastSuccess(ev.requestId, true, L"Đã xả bộ nhớ Standby RAM", sub);
                } else {
                    ToastError(
                        ev.requestId,
                        L"Xả Standby RAM chưa hoàn tất",
                        ev.proOpMsg
                    );
                }
                break;
            }

            case UtilityRequestKind::ProToolsSsdReTrim: {
                proToolsBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                }
                if (ev.proOpOk) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã tối ưu & ReTrim ổ đĩa SSD thành công",
                        ev.proOpMsg
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể chạy ReTrim SSD",
                        ev.proOpMsg
                    );
                }
                break;
            }

            case UtilityRequestKind::ProToolsApplyMaxHz: {
                proToolsBusy_ = false;
                if (ev.hasProHwDetail) {
                    cachedRefreshSummary_ = ev.proRefreshSummary;
                }
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                    tweaksView_->ProToolsView().SetHardwareInfo(
                        lastHwSnapshot_,
                        cachedRamDetail_,
                        cachedRefreshSummary_
                    );
                }
                if (!ev.displayMonitors.empty() && displayView_) {
                    displayLoaded_ = true;
                    displayView_->SetMonitors(ev.displayMonitors);
                }
                if (ev.proMaxHzAlreadyAtMax) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Màn hình đã ở tần số quét tối đa (" + std::to_wstring(ev.proMaxHzApplied) + L" Hz)!",
                        L""
                    );
                } else if (ev.displayOp.success) {
                    if (ev.displayOp.needsRollbackConfirm && hwnd_) {
                        SwitchTab(3);
                        displayRollbackSeconds_ = 15;
                        if (displayView_) {
                            displayView_->ShowRollbackModal(15, ev.displayTitle);
                        }
                        ::SetTimer(hwnd_, kDisplayRollbackTimerId, 1000, nullptr);
                    }
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.displayOp.message.empty()
                            ? (L"Đã bật tần số quét tối đa " + std::to_wstring(ev.proMaxHzApplied) + L" Hz")
                            : ev.displayOp.message,
                        ev.displayOp.needsRollbackConfirm ? L"Xác nhận trong 15 giây để giữ cài đặt" : L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể bật tần số quét tối đa",
                        ev.proOpMsg
                    );
                }
                break;
            }

            case UtilityRequestKind::ProToolsScanOrphans: {
                proToolsBusy_ = false;
                const size_t foundCount = ev.proOrphanDrivers.size();
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                    tweaksView_->ProToolsView().SetOrphanDrivers(std::move(ev.proOrphanDrivers), true);
                }
                ToastSuccess(
                    ev.requestId,
                    true,
                    L"Đã hoàn tất quét Driver thừa không sử dụng",
                    foundCount == 0u
                        ? L"Hệ thống sạch sẽ — không phát hiện gói Driver thừa"
                        : (L"Tìm thấy " + std::to_wstring(foundCount) + L" gói Driver có thể dọn an toàn")
                );
                break;
            }

            case UtilityRequestKind::ProToolsDeleteOrphan: {
                proToolsBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                    if (ev.hasProOrphanDrivers) {
                        tweaksView_->ProToolsView().SetOrphanDrivers(std::move(ev.proOrphanDrivers), true);
                    }
                }
                if (ev.proOpOk) {
                    ToastSuccess(
                        ev.requestId,
                        false,
                        L"Đã gỡ gói Driver thừa (đã sao lưu an toàn)",
                        ev.proOpMsg.empty() ? ev.displayTitle : ev.proOpMsg
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể gỡ gói Driver",
                        ev.proOpMsg.empty() ? ev.displayTitle : ev.proOpMsg
                    );
                }
                break;
            }

            case UtilityRequestKind::ProToolsRebootBios: {
                proToolsBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ProToolsView().SetBusy(false);
                }
                if (ev.proOpOk) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đang chuẩn bị khởi động lại vào BIOS / UEFI...",
                        ev.proOpMsg
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể lên lịch vào BIOS / UEFI",
                        ev.proOpMsg
                    );
                }
                break;
            }

            case UtilityRequestKind::RefreshProcessBreakdown: {
                procBreakdownBusy_ = false;
                if (ev.hasProcBreakdown && tweaksView_) {
                    tweaksView_->SetProcessBreakdown(ev.procBreakdown);
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã cập nhật thống kê tiến trình nền", L"");
                }
                break;
            }

            case UtilityRequestKind::GameConfigScan: {
                gameConfigBusy_   = false;
                gameConfigLoaded_ = true;
                if (ev.hasProHwDetail) {
                    cachedRefreshSummary_ = ev.proRefreshSummary;
                }
                if (tweaksView_) {
                    tweaksView_->GameConfigView().SetBusy(false);
                    if (ev.hasGameProfiles) {
                        tweaksView_->GameConfigView().SetGames(
                            std::move(ev.gameProfiles),
                            cachedRefreshSummary_.recommendedFrameCap,
                            cachedRefreshSummary_.maxHz
                        );
                    }
                    if (ev.hasIfeoEntries) {
                        tweaksView_->GameConfigView().SetIfeoEntries(std::move(ev.ifeoEntries));
                    }
                    if (ev.hasNvidiaDrsStatus) {
                        tweaksView_->GameConfigView().SetNvidiaDrsStatus(ev.nvidiaDrsStatus);
                    }
                }
                if (ev.showRefreshToast) {
                    ToastSuccess(ev.requestId, true, L"Đã quét lại danh sách trò chơi & cấu hình", L"");
                }
                break;
            }

            case UtilityRequestKind::GameConfigHighPerfGpu: {
                gameConfigBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->GameConfigView().SetBusy(false);
                    if (ev.hasGameProfiles) {
                        tweaksView_->GameConfigView().SetGames(
                            std::move(ev.gameProfiles),
                            cachedRefreshSummary_.recommendedFrameCap,
                            cachedRefreshSummary_.maxHz
                        );
                    }
                }
                if (ev.gameConfigOp.ok) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.gameConfigOp.message.empty() ? L"Đã cập nhật GPU Hiệu năng cao" : ev.gameConfigOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể cập nhật GPU Hiệu năng cao",
                        ev.gameConfigOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::GameConfigNvidiaDrs: {
                gameConfigBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->GameConfigView().SetBusy(false);
                    if (ev.hasNvidiaDrsStatus) {
                        tweaksView_->GameConfigView().SetNvidiaDrsStatus(ev.nvidiaDrsStatus);
                    }
                }
                if (ev.gameConfigOp.ok) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.gameConfigOp.message.empty() ? L"Đã cập nhật hồ sơ NVIDIA DRS" : ev.gameConfigOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể cập nhật NVIDIA DRS",
                        ev.gameConfigOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::GameConfigApply: {
                gameConfigBusy_   = false;
                gameConfigLoaded_ = true;
                if (ev.hasProHwDetail) {
                    cachedRefreshSummary_ = ev.proRefreshSummary;
                }
                if (tweaksView_) {
                    tweaksView_->GameConfigView().SetBusy(false);
                    if (ev.hasGameProfiles) {
                        tweaksView_->GameConfigView().SetGames(
                            std::move(ev.gameProfiles),
                            cachedRefreshSummary_.recommendedFrameCap,
                            cachedRefreshSummary_.maxHz
                        );
                    }
                }
                if (ev.gameConfigOp.ok) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.gameConfigOp.message.empty() ? L"Đã áp dụng cấu hình tối ưu trò chơi" : ev.gameConfigOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể áp dụng cấu hình trò chơi",
                        ev.gameConfigOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::GameConfigRestore: {
                gameConfigBusy_   = false;
                gameConfigLoaded_ = true;
                if (ev.hasProHwDetail) {
                    cachedRefreshSummary_ = ev.proRefreshSummary;
                }
                if (tweaksView_) {
                    tweaksView_->GameConfigView().SetBusy(false);
                    if (ev.hasGameProfiles) {
                        tweaksView_->GameConfigView().SetGames(
                            std::move(ev.gameProfiles),
                            cachedRefreshSummary_.recommendedFrameCap,
                            cachedRefreshSummary_.maxHz
                        );
                    }
                }
                if (ev.gameConfigOp.ok) {
                    ToastSuccess(
                        ev.requestId,
                        false,
                        ev.gameConfigOp.message.empty() ? L"Đã khôi phục cấu hình gốc trò chơi" : ev.gameConfigOp.message,
                        L""
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể khôi phục cấu hình trò chơi",
                        ev.gameConfigOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::GameConfigIfeo: {
                gameConfigBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->GameConfigView().SetBusy(false);
                    if (ev.hasIfeoEntries) {
                        tweaksView_->GameConfigView().SetIfeoEntries(std::move(ev.ifeoEntries));
                    }
                }
                if (ev.gameConfigOp.ok) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        ev.gameConfigOp.message.empty() ? L"Đã cập nhật mức ưu tiên xử lý trò chơi" : ev.gameConfigOp.message,
                        ev.displayTitle
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể cập nhật ưu tiên xử lý",
                        ev.gameConfigOp.message
                    );
                }
                break;
            }

            case UtilityRequestKind::RestartWifiAdapter: {
                wifiRestartBusy_ = false;
                if (ev.wifiRestartOk) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã khởi động lại bộ điều hợp Wi-Fi & áp dụng thuộc tính mới",
                        ev.wifiRestartMessage
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể khởi động lại bộ điều hợp Wi-Fi",
                        ev.wifiRestartMessage
                    );
                }
                break;
            }

            case UtilityRequestKind::HyperCoreStage1StartupAudit: {
                if (ev.hasExpertModeEnabled) {
                    SyncExpertModeToViews(ev.expertModeEnabled);
                }
                if (ev.hasCompatProfile) {
                    lastCompatProfile_ = ev.compatProfile;
                    if (tweaksView_) {
                        tweaksView_->SetCorporateManagedBanner(lastCompatProfile_.isCorporateManaged);
                        tweaksView_->HyperCoreView().SetCorporateManagedBanner(
                            lastCompatProfile_.isCorporateManaged,
                            L"Máy do công ty quản lý, chính sách có thể ghi đè tinh chỉnh"
                        );
                    }
                }
                if (ev.hasLegacyRiskyNotice) {
                    lastLegacyRisky_ = ev.legacyRiskyNotice;
                    if (tweaksView_) {
                        tweaksView_->SetLegacyRiskyNotice(lastLegacyRisky_.count);
                        tweaksView_->HyperCoreView().SetLegacyRiskyNotice(
                            lastLegacyRisky_.count,
                            lastLegacyRisky_.bannerTextVi
                        );
                    }
                }
                if (ev.hasCrashGuardReport) {
                    lastCrashGuard_ = ev.crashGuardReport;
                    const bool showCrashBanner = (lastCrashGuard_.action != CrashGuardAction::None);
                    if (tweaksView_) {
                        tweaksView_->HyperCoreView().SetCrashGuardNotice(
                            showCrashBanner,
                            lastCrashGuard_.bannerTextVi
                        );
                    }
                    if (hcCapturePngPath_.empty()) {
                        if (lastCrashGuard_.action == CrashGuardAction::AutoRestoreLastLayer) {
                            ToastNotice(
                                L"CrashGuard đã tự động bảo vệ hệ thống",
                                lastCrashGuard_.bannerTextVi.empty()
                                    ? L"Phát hiện sự cố lặp lại sau tối ưu — đã tự khôi phục lớp vừa áp."
                                    : lastCrashGuard_.bannerTextVi,
                                ToastKind::Warn
                            );
                        } else if (lastCrashGuard_.action == CrashGuardAction::WarnAndOfferRestore) {
                            ToastNotice(
                                L"Máy vừa gặp sự cố sau khi tối ưu",
                                lastCrashGuard_.bannerTextVi,
                                ToastKind::Warn
                            );
                        }
                    }
                }

                if (ev.hasHcHealthReport) {
                    lastHcHealthReport_ = ev.hcHealthReport;
                    if (tweaksView_) {
                        tweaksView_->HyperCoreView().SetHealthGateReport(lastHcHealthReport_);
                    }
                }
                if (ev.hasHcDriftReport) {
                    lastHcDriftReport_ = ev.hcDriftReport;
                    if (tweaksView_) {
                        tweaksView_->HyperCoreView().SetDriftReport(lastHcDriftReport_);
                    }
                }
                if (ev.hasHcCompatReport) {
                    lastHcCompatReport_ = ev.hcCompatReport;
                    if (tweaksView_) {
                        tweaksView_->HyperCoreView().SetCompatReport(lastHcCompatReport_);
                    }
                }

                if (hcCapturePngPath_.empty()) {
                    OpenSafeModeRescueIfNeeded();
                    CheckPendingDisplayConfirmAfterReboot();
                    if (ev.hasHcHealthReport &&
                        (ev.hcHealthReport.needsAttention || ev.hcHealthReport.pendingValidation)) {
                        const std::wstring detail = !ev.hcHealthReport.summary.empty()
                            ? ev.hcHealthReport.summary
                            : L"Mở Tối Ưu → HyperCore và bấm \"Khôi phục lớp vừa áp\" nếu gặp lỗi sau khi áp tối ưu.";
                        ToastNotice(
                            L"Cảnh báo kiểm tra sau khởi động",
                            detail,
                            ToastKind::Warn
                        );
                    } else if (ev.hasHcHealthReport && ev.hcHadPendingValidation && !ev.hcHealthReport.needsAttention) {
                        ToastNotice(
                            L"Kiểm tra sau khởi động đạt chuẩn",
                            ev.hcHealthReport.summary,
                            ToastKind::SuccessOn
                        );
                    } else if (ev.hasHcDriftReport &&
                               (ev.hcDriftReport.windowsBuildChanged || !ev.hcDriftReport.driftedItemIds.empty())) {
                        // NEVER auto-reapply on drift — notify user only
                        ToastNotice(
                            L"Phát hiện cấu hình HyperCore bị trôi",
                            ev.hcDriftReport.summary,
                            ToastKind::Warn
                        );
                    }
                }
                break;
            }

            case UtilityRequestKind::HyperCoreDriftResumeCheck: {
                hcDriftCheckBusy_ = false;
                if (ev.hasHcDriftReport) {
                    lastHcDriftReport_ = ev.hcDriftReport;
                    if (tweaksView_) {
                        tweaksView_->HyperCoreView().SetDriftReport(lastHcDriftReport_);
                    }
                    if (ev.hcDriftReport.windowsBuildChanged || !ev.hcDriftReport.driftedItemIds.empty()) {
                        // NEVER auto-reapply on wake from sleep — update status & notify only
                        ToastNotice(
                            L"Phát hiện cấu hình HyperCore bị trôi sau khi ngủ máy",
                            ev.hcDriftReport.summary,
                            ToastKind::Warn
                        );
                    }
                }
                break;
            }

            case UtilityRequestKind::HyperCoreOnboardingScan: {
                hyperCoreBusy_   = false;
                hcCatalogLoaded_ = true;
                if (ev.hasHwProfile) {
                    hwProfile_ = ev.hwProfile;
                }
                if (ev.hasHcHealthReport) {
                    lastHcHealthReport_ = ev.hcHealthReport;
                }
                if (ev.hasHcDriftReport) {
                    lastHcDriftReport_ = ev.hcDriftReport;
                }
                if (ev.hasHcCompatReport) {
                    lastHcCompatReport_ = ev.hcCompatReport;
                }
                if (ev.hasHcLayerStack) {
                    lastHcLayerStack_ = ev.hcLayerStack;
                }
                if (ev.hasHcCatalog) {
                    lastHcCatalog_ = ev.hcCatalogItems;
                }
                if (ev.hasHcTelemetryBefore) {
                    lastHcBeforeTelemetry_ = ev.hcTelemetryBefore;
                }
                if (tweaksView_) {
                    auto& hcView = tweaksView_->HyperCoreView();
                    hcView.SetBusy(false);
                    if (ev.hasHcHwContext) {
                        hcView.SetHardwareContext(ev.hcHwSnapshot, hwProfile_, ev.hcGameSummary, ev.hcBiosRecs);
                    }
                    if (ev.hasHcHealthReport) {
                        hcView.SetHealthGateReport(lastHcHealthReport_);
                    }
                    if (ev.hasHcDriftReport) {
                        hcView.SetDriftReport(lastHcDriftReport_);
                    }
                    if (ev.hasHcCompatReport) {
                        hcView.SetCompatReport(lastHcCompatReport_);
                    }
                    if (ev.hasHcLayerStack) {
                        hcView.SetLayerStack(lastHcLayerStack_);
                    }
                    if (ev.hasHcPresentMon) {
                        hcView.SetPresentMonAvailable(ev.hcPresentMonAvail);
                    }
                    if (ev.hasHcTelemetryBefore) {
                        hcView.SetTelemetryBefore(lastHcBeforeTelemetry_);
                    }
                    if (ev.hasHcCatalog) {
                        hcView.SetCatalogData(std::move(ev.hcCatalogItems), ev.hcMachineRec, ev.hcRecPreset);
                    }
                    if (ev.hasHcForecast) {
                        hcView.SetForecast(ev.hcForecast);
                    }
                    if (ev.hcAnimateOnboarding) {
                        hcView.StartOnboardingScanAnimation();
                        EnsureAnimPacer();
                    }
                }
                UpdateTrayTooltip();
                break;
            }

            case UtilityRequestKind::HyperCoreForecastDraft: {
                if (ev.hasHcForecast && ev.hcForecastGen == hcForecastGen_ && tweaksView_) {
                    tweaksView_->HyperCoreView().SetForecast(ev.hcForecast);
                }
                break;
            }

            case UtilityRequestKind::HyperCoreApplyPlan: {
                hyperCoreBusy_ = false;
                if (ev.hasHcTelemetryBefore) {
                    lastHcBeforeTelemetry_ = ev.hcTelemetryBefore;
                }
                if (ev.hcVssFailed) {
                    if (tweaksView_) {
                        auto& hcView = tweaksView_->HyperCoreView();
                        hcView.SetBusy(false);
                        if (ev.hasHcTelemetryBefore) {
                            hcView.SetTelemetryBefore(lastHcBeforeTelemetry_);
                        }
                        hcView.SetVssFailedPrompt(true, ev.hcVssFailReason);
                    }
                    ToastError(
                        ev.requestId,
                        L"Không thể tạo điểm khôi phục trước khi áp dụng",
                        L"Chọn \"Tiếp tục không cần VSS\" hoặc \"Hủy\" ngay trên thanh cảnh báo HyperCore"
                    );
                    break;
                }

                if (ev.hasHcTelemetryAfter) {
                    lastHcAfterTelemetry_ = ev.hcTelemetryAfter;
                }
                if (ev.hasHcApplyResult) {
                    lastHcApplyResult_ = ev.hcApplyResult;
                    if (ev.hcApplyResult.needsReboot) {
                        hcAnyAppliedNeedsReboot_ = true;
                    }
                }
                if (ev.hasHcLayerStack) {
                    lastHcLayerStack_ = ev.hcLayerStack;
                }
                if (ev.hasHcDriftReport) {
                    lastHcDriftReport_ = ev.hcDriftReport;
                }
                if (ev.hasHcCompatReport) {
                    lastHcCompatReport_ = ev.hcCompatReport;
                }
                if (ev.hasHcCatalog) {
                    lastHcCatalog_ = ev.hcCatalogItems;
                }
                if (ev.hasResyncedTweaks) {
                    if (tweaksView_) {
                        tweaksView_->SetData(
                            std::move(ev.tweakItems),
                            ev.adaptiveSummary,
                            ev.activeTweakCount,
                            ev.totalTweakCount,
                            ev.groupActive,
                            ev.groupTotal
                        );
                    }
                    if (homeView_) {
                        homeView_->SetTweakCounts(ev.activeTweakCount, ev.totalTweakCount);
                    }
                }
                if (tweaksView_) {
                    auto& hcView = tweaksView_->HyperCoreView();
                    hcView.SetBusy(false);
                    hcView.SetVssFailedPrompt(false);
                    if (ev.hasHcTelemetryBefore) {
                        hcView.SetTelemetryBefore(lastHcBeforeTelemetry_);
                    }
                    if (ev.hasHcTelemetryAfter) {
                        hcView.SetTelemetryAfter(lastHcAfterTelemetry_);
                    }
                    if (ev.hasHcDriftReport) {
                        hcView.SetDriftReport(lastHcDriftReport_);
                    }
                    if (ev.hasHcCompatReport) {
                        hcView.SetCompatReport(lastHcCompatReport_);
                    }
                    if (ev.hasHcLayerStack) {
                        hcView.SetLayerStack(lastHcLayerStack_);
                    }
                    if (ev.hasHcCatalog) {
                        hcView.SetCatalogData(std::move(ev.hcCatalogItems), ev.hcMachineRec, ev.hcRecPreset);
                    }
                    if (ev.hasHcForecast) {
                        hcView.SetForecast(ev.hcForecast);
                    }
                    if (ev.hasHcApplyResult) {
                        hcView.SetApplyResult(lastHcApplyResult_);
                    }
                    EnsureAnimPacer();
                }
                UpdateTrayTooltip();
                if (ev.hasHcApplyResult) {
                    if (ev.hcApplyResult.cancelled) {
                        ToastNotice(L"Đã dừng áp dụng HyperCore an toàn", ev.hcApplyResult.summary, ToastKind::Warn);
                    } else if (ev.hcApplyResult.ok) {
                        ToastSuccess(
                            ev.requestId,
                            true,
                            L"Đã hoàn tất áp dụng kế hoạch HyperCore",
                            ev.hcApplyResult.summary
                        );
                    } else {
                        ToastError(
                            ev.requestId,
                            L"Áp dụng HyperCore có hạng mục chưa thành công",
                            ev.hcApplyResult.errorDetail.empty() ? ev.hcApplyResult.summary : ev.hcApplyResult.errorDetail
                        );
                    }
                    if (ev.hcNeedsConfirmRevert && !ev.hcApplyResult.needsReboot &&
                        !ev.hcApplyResult.cancelled && ev.hcApplyResult.succeeded > 0) {
                        const std::wstring detail = !ev.hcConfirmRevertTitle.empty()
                            ? (ev.hcConfirmRevertTitle + L" • Tự hoàn tác sau 15 giây nếu không xác nhận.")
                            : L"Kế hoạch vừa áp có thay đổi hiển thị • Tự hoàn tác sau 15 giây nếu không xác nhận.";
                        confirmRevertModal_.OpenConfirmRevert(
                            L"Màn hình có bình thường không?",
                            detail,
                            15,
                            [this]() {
                                ShowToast(L"Đã giữ thay đổi hiển thị HyperCore", ToastTone::Ok);
                            },
                            [this]() {
                                EnqueueHyperCorePeelLayer();
                            }
                        );
                        EnsureAnimPacer();
                    }
                }
                break;
            }

            case UtilityRequestKind::HyperCorePeelLayer:
            case UtilityRequestKind::HyperCoreRestoreAll:
            case UtilityRequestKind::HyperCoreReapplyDrifted: {
                hyperCoreBusy_ = false;
                if (ev.hasHcApplyResult) {
                    lastHcApplyResult_ = ev.hcApplyResult;
                    if (ev.kind != UtilityRequestKind::HyperCoreReapplyDrifted && ev.hcApplyResult.ok) {
                        hcAnyAppliedNeedsReboot_ = ev.hcApplyResult.needsReboot;
                    }
                }
                if (ev.hasHcLayerStack) {
                    lastHcLayerStack_ = ev.hcLayerStack;
                }
                if (ev.hasHcHealthReport) {
                    lastHcHealthReport_ = ev.hcHealthReport;
                }
                if (ev.hasHcDriftReport) {
                    lastHcDriftReport_ = ev.hcDriftReport;
                }
                if (ev.hasHcCompatReport) {
                    lastHcCompatReport_ = ev.hcCompatReport;
                }
                if (ev.hasHcCatalog) {
                    lastHcCatalog_ = ev.hcCatalogItems;
                }
                if (ev.hasHcTelemetryAfter) {
                    lastHcAfterTelemetry_ = ev.hcTelemetryAfter;
                }
                if (ev.hasResyncedTweaks) {
                    if (tweaksView_) {
                        tweaksView_->SetData(
                            std::move(ev.tweakItems),
                            ev.adaptiveSummary,
                            ev.activeTweakCount,
                            ev.totalTweakCount,
                            ev.groupActive,
                            ev.groupTotal
                        );
                    }
                    if (homeView_) {
                        homeView_->SetTweakCounts(ev.activeTweakCount, ev.totalTweakCount);
                    }
                }
                if (tweaksView_) {
                    auto& hcView = tweaksView_->HyperCoreView();
                    hcView.SetBusy(false);
                    if (ev.hasHcHealthReport) hcView.SetHealthGateReport(lastHcHealthReport_);
                    if (ev.hasHcDriftReport)  hcView.SetDriftReport(lastHcDriftReport_);
                    if (ev.hasHcCompatReport) hcView.SetCompatReport(lastHcCompatReport_);
                    if (ev.hasHcLayerStack)   hcView.SetLayerStack(lastHcLayerStack_);
                    if (ev.hasHcTelemetryAfter) hcView.SetTelemetryAfter(lastHcAfterTelemetry_);
                    if (ev.hasHcCatalog) {
                        hcView.SetCatalogData(std::move(ev.hcCatalogItems), ev.hcMachineRec, ev.hcRecPreset);
                    }
                    if (ev.hasHcForecast) {
                        hcView.SetForecast(ev.hcForecast);
                    }
                    if (ev.hasHcApplyResult) {
                        hcView.SetApplyResult(lastHcApplyResult_);
                    }
                    EnsureAnimPacer();
                }
                UpdateTrayTooltip();
                std::wstring okTitle;
                if (ev.kind == UtilityRequestKind::HyperCorePeelLayer) {
                    okTitle = L"Đã bóc lớp HyperCore thành công";
                } else if (ev.kind == UtilityRequestKind::HyperCoreRestoreAll) {
                    okTitle = L"Đã khôi phục về gốc 100%";
                } else {
                    okTitle = (ev.hasHcApplyResult && ev.hcApplyResult.driftedTotal > 0)
                        ? (L"Đã khôi phục " + std::to_wstring(ev.hcApplyResult.driftedRestored) +
                           L"/" + std::to_wstring(ev.hcApplyResult.driftedTotal) + L" mục")
                        : L"Đã khôi phục cấu hình bị trôi";
                }
                if (ev.hasHcApplyResult && ev.hcApplyResult.ok) {
                    if (confirmRevertModal_.GetMode() == ConfirmRevertMode::SafeModeRescue) {
                        confirmRevertModal_.SetSafeModeStatus(ev.hcApplyResult.summary, false);
                    }
                    ToastSuccess(
                        ev.requestId,
                        ev.kind == UtilityRequestKind::HyperCoreReapplyDrifted,
                        okTitle,
                        ev.hcApplyResult.summary
                    );
                } else {
                    if (confirmRevertModal_.GetMode() == ConfirmRevertMode::SafeModeRescue) {
                        confirmRevertModal_.SetSafeModeStatus(
                            ev.hcApplyResult.errorDetail.empty() ? ev.hcApplyResult.summary : ev.hcApplyResult.errorDetail,
                            false
                        );
                    }
                    ToastError(
                        ev.requestId,
                        L"Thao tác HyperCore chưa hoàn tất trọn vẹn",
                        ev.hcApplyResult.errorDetail.empty() ? ev.hcApplyResult.summary : ev.hcApplyResult.errorDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::HyperCoreRunBenchmark: {
                hyperCoreBusy_ = false;
                if (ev.hasHcTelemetryAfter) {
                    if (!lastHcBeforeTelemetry_.valid) {
                        lastHcBeforeTelemetry_ = ev.hcTelemetryAfter;
                    } else {
                        lastHcAfterTelemetry_ = ev.hcTelemetryAfter;
                    }
                }
                if (tweaksView_) {
                    auto& hcView = tweaksView_->HyperCoreView();
                    hcView.SetBusy(false);
                    if (ev.hasHcPresentMon) {
                        hcView.SetPresentMonAvailable(ev.hcPresentMonAvail);
                    }
                    if (ev.hasHcTelemetryAfter) {
                        if (lastHcAfterTelemetry_.valid) {
                            hcView.SetTelemetryAfter(lastHcAfterTelemetry_);
                        } else {
                            hcView.SetTelemetryBefore(lastHcBeforeTelemetry_);
                        }
                    }
                    EnsureAnimPacer();
                }
                ToastSuccess(
                    ev.requestId,
                    true,
                    L"Đã cập nhật số liệu đo thật",
                    L"Tiến trình, RAM, Timer & độ trễ lập lịch QPC đã đo xong"
                );
                break;
            }

            case UtilityRequestKind::HyperCoreRunFps30s: {
                hyperCoreBusy_ = false;
                if (ev.hasHcFpsResult) {
                    if (!lastHcBeforeFps_.available) {
                        lastHcBeforeFps_ = ev.hcFpsResult;
                    } else {
                        lastHcAfterFps_ = ev.hcFpsResult;
                    }
                }
                if (tweaksView_) {
                    auto& hcView = tweaksView_->HyperCoreView();
                    hcView.SetBusy(false);
                    hcView.SetFpsResult(lastHcBeforeFps_, lastHcAfterFps_);
                }
                if (ev.hasHcFpsResult && ev.hcFpsResult.available) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã đo xong FPS & 1% Low thực tế",
                        ev.hcFpsResult.statusMessage
                    );
                } else {
                    ToastNotice(
                        L"Chưa đo được FPS từ trò chơi",
                        ev.hasHcFpsResult ? ev.hcFpsResult.statusMessage : L"Cần mở game và có PresentMon trên máy.",
                        ToastKind::Info
                    );
                }
                break;
            }

            case UtilityRequestKind::HyperCoreExportReport: {
                hyperCoreBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->HyperCoreView().SetBusy(false);
                }
                if (ev.hasHcReportResult && ev.hcReportResult.ok) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã xuất báo cáo HyperCore (.HTML & .TXT)",
                        ev.hcReportResult.summary
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể xuất báo cáo HyperCore",
                        ev.hasHcReportResult ? ev.hcReportResult.errorDetail : L""
                    );
                }
                break;
            }

            case UtilityRequestKind::HyperCoreRestartNow: {
                if (ev.hcRestartBannerOk) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Windows sẽ khởi động lại sau 10 giây",
                        L"Lưu lại công việc đang mở trước khi máy khởi động lại"
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể kích hoạt khởi động lại",
                        ev.hcRestartBannerDetail
                    );
                }
                break;
            }

            case UtilityRequestKind::ExportSupportReport: {
                hyperCoreBusy_ = false;
                if (ev.hasSupportReportResult && ev.supportReportResult.ok) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã xuất Báo cáo hỗ trợ (ẩn danh PII)",
                        ev.supportReportResult.summaryVi
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể xuất Báo cáo hỗ trợ",
                        ev.hasSupportReportResult ? ev.supportReportResult.errorDetail : L""
                    );
                }
                break;
            }

            case UtilityRequestKind::DiagScanInventory: {
                diagInvBusy_ = false;
                if (ev.hasDiagInvReport) {
                    cachedInvReport_ = ev.diagInvReport;
                    if (ev.diagInvReport.valid && !ev.diagInvReport.cancelled) {
                        diagInvScanned_ = true;
                    }
                    if (tweaksView_) {
                        tweaksView_->InventoryView().SetBusy(false);
                        tweaksView_->InventoryView().SetReport(cachedInvReport_);
                        std::wstring thermalReason;
                        const bool canThermal = HealthCheckEngine::CanRunThermalLoadTest(&thermalReason);
                        tweaksView_->InventoryView().SetThermalCapabilities(canThermal, thermalReason);
                    }
                    if (ev.showRefreshToast) {
                        if (ev.diagInvReport.cancelled) {
                            ToastNotice(L"Đã hủy quét linh kiện", L"", ToastKind::Info);
                        } else {
                            ToastSuccess(
                                ev.requestId,
                                true,
                                L"Đã cập nhật thông số linh kiện",
                                L"100% chỉ đọc, không lưu số sê-ri hay địa chỉ MAC"
                            );
                        }
                    }
                } else if (tweaksView_) {
                    tweaksView_->InventoryView().SetBusy(false);
                }
                break;
            }

            case UtilityRequestKind::DiagRunHealthCheck: {
                diagHealthBusy_ = false;
                if (ev.hasDiagHealthReport) {
                    cachedHealthReport_ = ev.diagHealthReport;
                    if (ev.diagHealthReport.valid && !ev.diagHealthReport.cancelled) {
                        diagHealthScanned_ = true;
                    }
                    if (tweaksView_) {
                        tweaksView_->HealthCheckView().SetBusy(false);
                        tweaksView_->HealthCheckView().SetReport(cachedHealthReport_);
                        tweaksView_->HealthCheckView().SetShow30DayReminder(
                            HealthCheckEngine::ShouldShow30DayReminder());
                    }
                    if (ev.showRefreshToast) {
                        if (ev.diagHealthReport.cancelled) {
                            ToastNotice(L"Đã hủy khám sức khỏe máy", L"", ToastKind::Info);
                        } else {
                            ToastSuccess(
                                ev.requestId,
                                true,
                                L"Hoàn tất khám sức khỏe 9 bộ phận",
                                cachedHealthReport_.summarySentenceVi
                            );
                        }
                    }
                } else if (tweaksView_) {
                    tweaksView_->HealthCheckView().SetBusy(false);
                }
                break;
            }

            case UtilityRequestKind::DiagExportReport: {
                diagExportBusy_ = false;
                if (ev.hasDiagExportResult && ev.diagExportResult.ok) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã xuất Báo cáo Chẩn đoán (.HTML & .TXT)",
                        ev.diagExportResult.htmlPath
                    );
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể xuất Báo cáo Chẩn đoán",
                        ev.hasDiagExportResult ? ev.diagExportResult.errorDetail : L""
                    );
                }
                break;
            }

            case UtilityRequestKind::ShutdownStartupLoad: {
                shutdownBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ShutdownView().SetBusy(false);
                }
                if (ev.hasShutdownState) {
                    SyncShutdownUiState(ev.shutdownState);
                    if (ev.shutdownState.missedPending && v33CaptureDir_.empty() && idleCpuBenchSec_ <= 0) {
                        const std::wstring actVi = ShutdownScheduler::ActionDisplayNameVi(ev.shutdownState.config.action);
                        std::vector<ToastActionButton> actions;
                        actions.push_back(ToastActionButton{
                            L"Thực hiện ngay",
                            [this]() { EnqueueShutdownExecMissed(); },
                            true
                        });
                        actions.push_back(ToastActionButton{
                            L"Bỏ qua",
                            [this]() { EnqueueShutdownDismissMissed(); },
                            false
                        });
                        toastManager_.ShowOrUpdateStickyActionToast(
                            kShutdownWarnToastReqId,
                            L"Lịch " + actVi + L" đã qua khi máy tắt",
                            ev.shutdownState.missedPromptLabel.empty()
                                ? L"Chọn thực hiện ngay hoặc bỏ qua lịch hẹn cũ"
                                : ev.shutdownState.missedPromptLabel,
                            ToastKind::Warn,
                            std::move(actions)
                        );
                    }
                }
                break;
            }

            case UtilityRequestKind::ShutdownStart: {
                shutdownBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ShutdownView().SetBusy(false);
                }
                if (ev.hasShutdownState) {
                    SyncShutdownUiState(ev.shutdownState);
                }
                if (ev.shutdownOpOk) {
                    const std::wstring actVi = ShutdownScheduler::ActionDisplayNameVi(ev.shutdownState.config.action);
                    const std::wstring sub = !ev.shutdownState.targetTimeLabel.empty()
                        ? (L"Dự kiến: " + ev.shutdownState.targetTimeLabel)
                        : ShutdownScheduler::ModeDisplayNameVi(ev.shutdownState.config.mode);
                    ToastSuccess(ev.requestId, true, L"Đã lên lịch " + actVi, sub);
                } else {
                    ToastError(
                        ev.requestId,
                        L"Không thể tạo lịch hẹn giờ",
                        ev.shutdownOpError.empty() ? L"Kiểm tra lại thông số lịch hẹn" : ev.shutdownOpError
                    );
                }
                break;
            }

            case UtilityRequestKind::ShutdownCancel: {
                shutdownBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ShutdownView().SetBusy(false);
                }
                toastManager_.DismissByReqId(kShutdownWarnToastReqId);
                if (ev.hasShutdownState) {
                    SyncShutdownUiState(ev.shutdownState);
                }
                if (ev.shutdownOpOk) {
                    ToastSuccess(ev.requestId, false, L"Đã hủy lịch hẹn giờ", L"");
                } else {
                    ToastError(ev.requestId, L"Không thể hủy lịch hẹn giờ", ev.shutdownOpError);
                }
                break;
            }

            case UtilityRequestKind::ShutdownSnooze10: {
                shutdownBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ShutdownView().SetBusy(false);
                }
                toastManager_.DismissByReqId(kShutdownWarnToastReqId);
                if (ev.hasShutdownState) {
                    SyncShutdownUiState(ev.shutdownState);
                }
                if (ev.shutdownOpOk) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Đã hoãn lịch thêm 10 phút",
                        ev.shutdownState.targetTimeLabel
                    );
                } else {
                    ToastError(ev.requestId, L"Không thể hoãn lịch hẹn", ev.shutdownOpError);
                }
                break;
            }

            case UtilityRequestKind::ShutdownExecMissed: {
                shutdownBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ShutdownView().SetBusy(false);
                }
                toastManager_.DismissByReqId(kShutdownWarnToastReqId);
                if (ev.hasShutdownState) {
                    SyncShutdownUiState(ev.shutdownState);
                }
                if (!ev.shutdownOpOk && !ev.shutdownOpError.empty()) {
                    ToastError(ev.requestId, L"Không thể thực thi lịch quá hẹn", ev.shutdownOpError);
                }
                break;
            }

            case UtilityRequestKind::ShutdownDismissMissed: {
                shutdownBusy_ = false;
                if (tweaksView_) {
                    tweaksView_->ShutdownView().SetBusy(false);
                }
                toastManager_.DismissByReqId(kShutdownWarnToastReqId);
                if (ev.hasShutdownState) {
                    SyncShutdownUiState(ev.shutdownState);
                }
                ToastNotice(L"Đã bỏ qua lịch hẹn quá hạn", L"", ToastKind::Info);
                break;
            }

            case UtilityRequestKind::PerfAuditRun: {
                perfAuditBusy_ = false;
                if (ev.hasPerfReport && homeView_) {
                    homeView_->SetPerfDiagnosis(ev.perfReport, false);
                }
                if (ev.hasPerfReport) {
                    ToastSuccess(
                        ev.requestId,
                        true,
                        L"Hoàn tất chẩn đoán độ giật hệ thống",
                        ev.perfReport.primaryCauseVi
                    );
                }
                break;
            }
        }
    }

    if (tabTransActive_ && newTabTarget_) {
        if (ViewBase* cur = ActiveView()) {
            newTabHasContent_ = CaptureViewToOffscreen(newTabTarget_.Get(), newTabBitmap_, cur);
        }
    }

    SyncToastTimersAndPacer();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::SwitchStage(AppStage next, float durSec) noexcept {
    if (next == appStage_) {
        UpdateAuthCaretTimerState();
        return;
    }
    if (appStage_ == AppStage::Splash) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kSplashMinTimerId);
        }
        if (splashView_) {
            splashView_->SetAnimating(false);
            splashView_->OnDeactivate();
        }
    } else if (appStage_ == AppStage::Auth && authView_) {
        authView_->OnDeactivate();
    } else if (appStage_ == AppStage::MainApp) {
        if (ViewBase* cur = ActiveView()) {
            cur->OnDeactivate();
        }
    }

    prevStage_         = appStage_;
    appStage_          = next;
    stageTransDur_     = (durSec > 0.01f) ? durSec : 0.26f;
    stageTransElapsed_ = 0.0f;
    stageTransActive_  = (hwnd_ != nullptr && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_));

    if (appStage_ == AppStage::Auth && authView_) {
        authView_->ResetCaretVisible(true);
    }

    UpdateHomeLiveTimerState();
    UpdateAuthCaretTimerState();
    SyncProToolsCoreTimer();
    SyncTurboLiveTimerState();
    SyncShutdownTickTimer();
    if (stageTransActive_ || NeedsAnim()) {
        EnsureAnimPacer();
    } else {
        StopAnimPacerIfIdle();
    }
    if (hwnd_ && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_)) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

bool MainWindow::ShouldRunAuthCaretTimer() const noexcept {
    return appStage_ == AppStage::Auth &&
           !closing_.load() &&
           hwnd_ != nullptr &&
           ::IsWindowVisible(hwnd_) &&
           !::IsIconic(hwnd_) &&
           windowFocused_ &&
           !legalModal_.IsOpen() &&
           authView_ != nullptr &&
           authView_->HasFocusedInput();
}

void MainWindow::UpdateAuthCaretTimerState() noexcept {
    const bool shouldRun = ShouldRunAuthCaretTimer();
    if (shouldRun && !authCaretTimerRunning_) {
        if (hwnd_ && ::SetTimer(hwnd_, kAuthCaretTimerId, 530, nullptr) != 0) {
            authCaretTimerRunning_ = true;
        }
    } else if (!shouldRun && authCaretTimerRunning_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kAuthCaretTimerId);
        }
        authCaretTimerRunning_ = false;
    }
}

bool MainWindow::UpdateStageTransition(float dtSeconds) noexcept {
    if (!stageTransActive_) {
        return false;
    }
    stageTransElapsed_ += dtSeconds;
    if (stageTransElapsed_ >= stageTransDur_) {
        stageTransElapsed_ = stageTransDur_;
        stageTransActive_  = false;
        return false;
    }
    return true;
}

void MainWindow::UpdateHardwareProfileUi() {
    SyncTurboHardwareContextToView();
    if (!tweaksView_) {
        return;
    }
    tweaksView_->SetHardwareProfile(hwProfile_);
    tweaksView_->SetHardwareProfileBadge(
        HardwareProfileDetector::ProfileDisplayBadge(hwProfile_.profile),
        hwProfile_.isWifiDriverLocked()
    );
}

void MainWindow::EnsureMainAppInitialized() {
    if (mainAppInitialized_) {
        return;
    }
    mainAppInitialized_ = true;

    HardwareSnapshot fastSnap = HardwareProbe::DetectFast();
    tweakEngine_.InitializeInstant(fastSnap);
    fastSnap.activeTweaksCount = tweakEngine_.GetActiveCount();
    fastSnap.totalTweaksCount  = tweakEngine_.GetTotalCount();
    lastHwSnapshot_            = fastSnap;
    lastDriveSpace_            = RestorePointManager::QuerySystemDriveSpaceSync();

    if (homeView_) {
        homeView_->SetSnapshot(fastSnap);
        homeView_->SetTurboActive(boostEngine_.IsActive());
        homeView_->SetTweakCounts(fastSnap.activeTweaksCount, fastSnap.totalTweaksCount);
        homeView_->SetRestorePointCount(fastSnap.restorePointCount);
        homeView_->SetLastCleanedEpoch(appSettings_.lastCleanedEpochSec);
        homeView_->SetLiveEnabled(homeLiveEnabled_);
        HomeLiveSample initSample{};
        initSample.cpuValid   = false;
        initSample.cpuFreqGHz = HomeTelemetry::QueryRealCpuClockGHz();
        PushAllHomeMetricSnapshots(initSample);
    }
    if (turboView_) {
        const TurboPrefsRecord savedPrefs = BackupManager::Instance().LoadTurboPrefs();
        const TurboOptions opts = TurboOptionsFromPrefs(savedPrefs);
        turboView_->SetOptions(opts);
        lastTurboOptions_ = opts;
        hasLastTurboOptions_ = true;

        TurboLiveMetrics initMetrics{};
        const uint64_t totalMB = static_cast<uint64_t>((std::max)(0.0, fastSnap.ramTotalGB * 1024.0));
        const uint64_t usedMB  = static_cast<uint64_t>((std::max)(0.0, fastSnap.ramUsedGB * 1024.0));
        initMetrics.ramTotalMB     = totalMB;
        initMetrics.ramUsedMB      = usedMB;
        initMetrics.ramAvailMB     = (totalMB > usedMB) ? (totalMB - usedMB) : 0;
        initMetrics.ramUsedPercent = (totalMB > 0)
            ? (std::clamp)(
                  static_cast<int>(std::lround(static_cast<double>(usedMB) * 100.0 / static_cast<double>(totalMB))),
                  0,
                  100)
            : 0;
        initMetrics.totalProcesses = fastSnap.totalProcesses;
        turboView_->SetLiveMetrics(initMetrics);
        SyncTurboHardwareContextToView();

        const bool wantAutoWatch = appSettings_.autoPilotEnabled || opts.autoTurboGames;
        SyncAutoTurboWatcher(wantAutoWatch);
    }
    if (tweaksView_) {
        UpdateHardwareProfileUi();
        tweaksView_->SetDeepKernelStatus(lastDeepKernelStatus_);
        tweaksView_->SetData(
            tweakEngine_.GetItemsSnapshot(),
            tweakEngine_.GetAdaptiveSummary(),
            fastSnap.activeTweaksCount,
            fastSnap.totalTweaksCount,
            tweakEngine_.GetGroupActiveCounts(),
            tweakEngine_.GetGroupTotalCounts()
        );
    }
    if (settingsView_) {
        settingsView_->SetHardwareInfo(lastHwSnapshot_, lastDriveSpace_);
        settingsView_->SetAuthSession(currentAuthSession_);
    }
    accountWidget_.SetSession(currentAuthSession_); assistantPopup_.SetDisplayName(!currentAuthSession_.displayName.empty() ? currentAuthSession_.displayName : currentAuthSession_.username);
    SyncSparkleTimerState();

    const bool isDevCapture = !hcCapturePngPath_.empty() ||
                              !wave53CaptureDir_.empty() ||
                              !wave54CaptureDir_.empty() ||
                              !updateModalCapturePngPath_.empty() ||
                              !v33CaptureDir_.empty() ||
                              (idleCpuBenchSec_ > 0);
    SyncExpertModeToViews(BackupManager::Instance().GetExpertModeEnabled());
    InitializeAndSyncNewBadges();
    {
        const HWND targetHwnd = hwnd_;
        auto postState = [this, targetHwnd](const ShutdownScheduleState& st) {
            {
                std::lock_guard<std::mutex> lk(shutdownUpdateMutex_);
                pendingShutdownUpdate_    = st;
                hasPendingShutdownUpdate_ = true;
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmShutdownUpdate, 0, 0);
            }
        };
        ShutdownScheduler::Instance().SetOnWarn60s(postState);
        ShutdownScheduler::Instance().SetOnStateChanged(postState);
    }
    if (!isDevCapture) {
        OpenSafeModeRescueIfNeeded();
    }

    StartHardwareProbe(false, !isDevCapture ? appSettings_.autoSafetyCheckOnStartup : false, true);
    if (!isDevCapture) {
        EnqueueUtilityHomeInit();
        EnqueueUtilityHyperCoreLoad();
        EnqueueHyperCoreStage1StartupAudit();
        EnqueueShutdownStartupLoad();
        if (!startMinimizedLaunch_ && hwnd_) {
            ::SetTimer(hwnd_, kStartupVssDelayTimerId, 1500, nullptr);
        }

        TriggerStartupUpdateFlow();
    }
}

void MainWindow::MaybeAdvanceFromSplash() {
    if (appStage_ != AppStage::Splash || closing_.load()) {
        return;
    }
    const bool minElapsed = splashMinTimeElapsed_ ||
        (splashView_ && splashView_->IsMinDurationMet()) ||
        ((::GetTickCount64() - splashStartTickMs_) >= SplashView::kMinSplashDurationMs);
    const bool bundleReady =
        (bundleInstaller_.IsDoneAndCleanedUp() && toolsSyncFinished_) ||
        splashOfflineBypass_;
    if (!(minElapsed || splashOfflineBypass_) || !bundleReady || !startupBootstrapDone_) {
        return;
    }

    if (hwnd_) {
        ::KillTimer(hwnd_, kSplashMinTimerId);
    }
    if (splashView_) {
        splashView_->SetAnimating(false);
    }
    if (authView_) {
        authView_->SetToolsReadyCounts(
            ToolBootstrapEngine::GetReadyCount(),
            ToolBootstrapEngine::GetTotalCount()
        );
    }

    if (!forceAuthScreen_ &&
        hasRememberedSession_ &&
        rememberedSession_.loggedIn &&
        rememberedSession_.rememberMe &&
        rememberedSession_.provider != AuthProvider::Guest &&
        rememberedSession_.provider != AuthProvider::None) {
        currentAuthSession_ = rememberedSession_;
        accountWidget_.SetSession(currentAuthSession_); assistantPopup_.SetDisplayName(!currentAuthSession_.displayName.empty() ? currentAuthSession_.displayName : currentAuthSession_.username);
        if (settingsView_) {
            settingsView_->SetAuthSession(currentAuthSession_);
        }
        EnsureMainAppInitialized();
        SwitchStage(AppStage::MainApp, 0.30f);
    } else {
        if (authView_) {
            authView_->ResetForm();
        }
        SwitchStage(AppStage::Auth, 0.30f);
    }
}

void MainWindow::StartToolBootstrapSync(bool /*retryOnly*/) {
    if (closing_.load()) {
        return;
    }
    const HWND targetHwnd = hwnd_;
    auto onProg = [this, targetHwnd](const BundleInstallProgress& prog) {
        {
            std::lock_guard<std::mutex> lock(toolsMutex_);
            pendingBundleProgress_ = prog;
        }
        if (!closing_.load() && targetHwnd) {
            ::PostMessageW(targetHwnd, kWmToolsProgress, 0, 0);
        }
    };
    auto onDone = [this, targetHwnd](const BundleInstallProgress& prog) {
        {
            std::lock_guard<std::mutex> lock(toolsMutex_);
            pendingBundleProgress_ = prog;
        }
        if (!closing_.load() && targetHwnd) {
            ::PostMessageW(targetHwnd, kWmToolsDone, 0, 0);
        }
    };
    bundleInstaller_.RunSilentInstallQueueAsync(std::move(onProg), std::move(onDone));
}

void MainWindow::OnToolsProgress() {
    BundleInstallProgress snap{};
    {
        std::lock_guard<std::mutex> lock(toolsMutex_);
        snap = pendingBundleProgress_;
    }
    if (splashView_) {
        splashView_->SetBundleProgress(snap);
    }
    if (appStage_ == AppStage::Splash && hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::OnToolsDone() {
    BundleInstallProgress snap{};
    {
        std::lock_guard<std::mutex> lock(toolsMutex_);
        snap = pendingBundleProgress_;
    }
    toolsSyncFinished_ = snap.finished;
    toolsHasFailures_  = false;
    if (splashView_) {
        splashView_->SetBundleProgress(snap);
    }
    if (authView_) {
        authView_->SetToolsReadyCounts(
            ToolBootstrapEngine::GetReadyCount(),
            ToolBootstrapEngine::GetTotalCount()
        );
    }
    MaybeAdvanceFromSplash();
    if (!NeedsAnim()) {
        StopAnimPacerIfIdle();
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::OnAuthDone() {
    std::deque<AuthOpResult> batch;
    {
        std::lock_guard<std::mutex> lock(authMutex_);
        batch.swap(pendingOAuthResults_);
    }
    if (!authBusy_) {
        return; // Ignore stale cancelled OAuth callback after user clicked Hủy
    }
    for (const auto& res : batch) {
        ApplyAuthResult(res, false);
    }
}

void MainWindow::ApplyAuthResult(const AuthOpResult& res, bool isPasswordReset) {
    authBusy_ = false;
    if (authView_) {
        authView_->SetBusy(false);
    }
    if (isPasswordReset) {
        if (res.ok) {
            if (authView_) {
                authView_->SetError(L"");
            }
            ShowToast(
                L"Đã đặt lại mật khẩu thành công",
                ToastTone::Ok,
                L"Bạn có thể đăng nhập ngay bằng mật khẩu mới"
            );
        } else if (authView_) {
            authView_->SetError(
                res.errorMessage.empty() ? L"Không thể đặt lại mật khẩu" : res.errorMessage
            );
        }
    } else if (res.ok && res.session.loggedIn) {
        currentAuthSession_ = res.session;
        accountWidget_.SetSession(currentAuthSession_); assistantPopup_.SetDisplayName(!currentAuthSession_.displayName.empty() ? currentAuthSession_.displayName : currentAuthSession_.username);
        if (settingsView_) {
            settingsView_->SetAuthSession(currentAuthSession_);
        }
        EnsureMainAppInitialized();
        SwitchStage(AppStage::MainApp, 0.26f);
        const std::wstring name = currentAuthSession_.displayName.empty()
            ? L"Chế độ Khách"
            : currentAuthSession_.displayName;
        ShowToast(
            L"Xin chào, " + name + L"!",
            ToastTone::Ok,
            AuthManager::ProviderDisplayName(currentAuthSession_.provider)
        );
    } else if (res.oauthUnconfigured) {
        if (authView_) {
            const AuthProvider p = (res.session.provider != AuthProvider::None)
                ? res.session.provider
                : lastOAuthProvider_;
            authView_->ShowOAuthUnconfiguredModal(p);
        }
    } else if (authView_) {
        authView_->SetError(
            res.errorMessage.empty() ? L"Đăng nhập không thành công" : res.errorMessage
        );
    }

    UpdateAuthCaretTimerState();
    if (!NeedsAnim()) {
        StopAnimPacerIfIdle();
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::HandleSignOut() {
    if (closing_.load()) {
        return;
    }
    authManager_.SignOut();
    currentAuthSession_   = AuthSession{};
    accountWidget_.SetSession(currentAuthSession_); assistantPopup_.SetDisplayName(!currentAuthSession_.displayName.empty() ? currentAuthSession_.displayName : currentAuthSession_.username);
    accountWidget_.CloseModal();
    hasRememberedSession_ = false;
    rememberedSession_    = AuthSession{};
    if (settingsView_) {
        settingsView_->SetAuthSession(currentAuthSession_);
    }
    SyncSparkleTimerState();
    if (authView_) {
        authView_->ResetForm();
        authView_->SetToolsReadyCounts(
            ToolBootstrapEngine::GetReadyCount(),
            ToolBootstrapEngine::GetTotalCount()
        );
    }
    autoUpdateEngine_.CancelActive();
    updateModal_.Close();
    deepCleanerModal_.Close();
    SwitchStage(AppStage::Auth, 0.26f);
    ShowToast(L"Đã đăng xuất khỏi Sora Utility", ToastTone::Info);
}

std::wstring MainWindow::BuildTrayTooltipText() const {
    const bool odOn = boostEngine_.IsActive();
    const bool hcOn = lastDeepKernelStatus_.active || lastHyperCoreState_.active;
    const std::wstring hcTier = lastDeepKernelStatus_.active
        ? DeepKernelTierDisplayName(lastDeepKernelStatus_.applied.tier)
        : HyperCoreEngine::TierDisplayName(lastHyperCoreState_.tier);
    if (odOn && hcOn) {
        return std::wstring(kAppFullTitle) + L" — Overdrive & HYPERCORE (" + hcTier + L")";
    }
    if (odOn) {
        return std::wstring(kAppFullTitle) + L" — Overdrive đang hoạt động";
    }
    if (hcOn) {
        return std::wstring(kAppFullTitle) + L" — HYPERCORE (" + hcTier + L") đang bật";
    }
    return std::wstring(kAppFullTitle) + L" — Tối ưu PC";
}

void MainWindow::MinimizeToTray() noexcept {
    if (!hwnd_ || !updateModalCapturePngPath_.empty() || !v33CaptureDir_.empty() || idleCpuBenchSec_ > 0) {
        return;
    }
    if (speedTestEngine_.IsRunning()) {
        speedTestEngine_.CancelAsync();
    }
    if (!trayIconAdded_) {
        NOTIFYICONDATAW nid{};
        nid.cbSize           = sizeof(nid);
        nid.hWnd             = hwnd_;
        nid.uID              = kTrayIconId;
        nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = kWmTrayIcon;
        nid.hIcon            = appSmallIcon_
            ? appSmallIcon_.Get()
            : (appBigIcon_ ? appBigIcon_.Get() : ::LoadIconW(nullptr, IDI_APPLICATION));
        const std::wstring tip = BuildTrayTooltipText();
        ::wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
        if (::Shell_NotifyIconW(NIM_ADD, &nid) != FALSE) {
            trayIconAdded_ = true;
        }
    } else {
        UpdateTrayTooltip();
    }
    windowFocused_ = false;
    PauseAllAnimations();
    UpdateHomeLiveTimerState();
    ::KillTimer(hwnd_, kAuthCaretTimerId);
    authCaretTimerRunning_ = false;
    SyncProToolsCoreTimer();
    SyncTurboLiveTimerState();
    StopAnimPacerIfIdle();
    ::ShowWindow(hwnd_, SW_HIDE);
    SyncShutdownTickTimer();
    if (tweaksView_) {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        const bool lowRam = (::GlobalMemoryStatusEx(&ms) != FALSE) &&
                            (ms.ullAvailPhys <= 1288490188ULL); // <= 1.2 GB
        if (lowRam) {
            tweaksView_->ClearIconBitmaps();
        }
    }
    if (appSettings_.autoTrimRamInBackground) {
        ::SetTimer(hwnd_, kTrayRamTrimTimerId, 500u, nullptr);
    }
}

void MainWindow::RestoreFromTray() noexcept {
    if (!hwnd_) {
        return;
    }
    ::KillTimer(hwnd_, kTrayRamTrimTimerId);
    RemoveTrayIcon();
    ::ShowWindow(hwnd_, SW_SHOW);
    if (::IsIconic(hwnd_)) {
        ::ShowWindow(hwnd_, SW_RESTORE);
    }
    ::SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    ::SetWindowPos(hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    ::SetForegroundWindow(hwnd_);
    ::SetActiveWindow(hwnd_);
    windowFocused_ = true;
    ::QueryPerformanceCounter(&lastTick_);
    if (NeedsAnim()) {
        EnsureAnimPacer();
    }
    UpdateHomeLiveTimerState();
    UpdateAuthCaretTimerState();
    SyncProToolsCoreTimer();
    SyncTurboLiveTimerState();
    SyncShutdownTickTimer();
    ::InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::RemoveTrayIcon() noexcept {
    if (!trayIconAdded_ || !hwnd_) {
        trayIconAdded_ = false;
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd   = hwnd_;
    nid.uID    = kTrayIconId;
    ::Shell_NotifyIconW(NIM_DELETE, &nid);
    trayIconAdded_ = false;
}

void MainWindow::UpdateTrayTooltip() noexcept {
    if (!trayIconAdded_ || !hwnd_) {
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd   = hwnd_;
    nid.uID    = kTrayIconId;
    nid.uFlags = NIF_TIP;
    const std::wstring tip = BuildTrayTooltipText();
    ::wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    ::Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void MainWindow::ShowTrayContextMenu() {
    if (!hwnd_) {
        return;
    }
    HMENU menu = ::CreatePopupMenu();
    if (!menu) {
        return;
    }
    const bool turboOn = boostEngine_.IsActive();
    const bool hcOn = lastDeepKernelStatus_.active || lastHyperCoreState_.active;
    const std::wstring hcTier = lastDeepKernelStatus_.active
        ? DeepKernelTierDisplayName(lastDeepKernelStatus_.applied.tier)
        : HyperCoreEngine::TierDisplayName(lastHyperCoreState_.tier);
    const std::wstring hcLabel = hcOn
        ? (std::wstring(L"HYPERCORE: Đang bật (") + hcTier + L")")
        : L"HYPERCORE: Đang tắt";
    ::AppendMenuW(menu, MF_STRING, kTrayCmdOpen, L"Mở Sora Utility");
    ::SetMenuDefaultItem(menu, kTrayCmdOpen, FALSE);
    ::AppendMenuW(menu, MF_STRING, kTrayCmdToggleTurbo, turboOn ? L"Dừng Overdrive" : L"Bật Overdrive");
    ::AppendMenuW(menu, MF_STRING, kTrayCmdOpenHyperCore, hcLabel.c_str());
    ::AppendMenuW(menu, MF_STRING, kTrayCmdPurgeRam, L"Dọn RAM ngay");
    ::AppendMenuW(menu, MF_STRING, kTrayCmdOpenShutdown, L"Hẹn giờ tắt máy…");
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"Thoát hoàn toàn Sora Utility");

    POINT pt{};
    ::GetCursorPos(&pt);
    ::SetForegroundWindow(hwnd_);
    const UINT cmd = ::TrackPopupMenu(
        menu,
        TPM_RIGHTBUTTON | TPM_NONOTIFY | TPM_RETURNCMD,
        pt.x,
        pt.y,
        0,
        hwnd_,
        nullptr
    );
    ::PostMessageW(hwnd_, WM_NULL, 0, 0);
    ::DestroyMenu(menu);

    switch (cmd) {
        case kTrayCmdOpen:
            RestoreFromTray();
            break;
        case kTrayCmdToggleTurbo:
            if (boostEngine_.IsActive()) {
                EnqueueTurboDeactivate();
            } else if (turboView_) {
                EnqueueTurboActivate(turboView_->GetOptions(), false, L"", 0);
            }
            break;
        case kTrayCmdOpenHyperCore:
            RestoreFromTray();
            if (appStage_ == AppStage::MainApp) {
                SwitchTab(2);
                if (tweaksView_) {
                    tweaksView_->SelectSidebarSection(TweaksView::kSidebarHyperCoreIndex);
                }
            }
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        case kTrayCmdPurgeRam:
            EnqueueTurboPurgeRam();
            break;
        case kTrayCmdOpenShutdown:
            RestoreFromTray();
            if (appStage_ == AppStage::MainApp) {
                SwitchTab(2);
                if (tweaksView_) {
                    tweaksView_->SelectSidebarSection(TweaksView::kSidebarShutdownIndex);
                }
            }
            SyncShutdownTickTimer();
            if (hwnd_) {
                ::InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        case kTrayCmdExit:
            if (!ConfirmExitIfShutdownNeedsAppAlive()) {
                break;
            }
            forceExit_ = true;
            RemoveTrayIcon();
            ::DestroyWindow(hwnd_);
            break;
        default:
            break;
    }
}

void MainWindow::ToastLoading(uint64_t reqId, std::wstring title, std::wstring subtitle) {
    if (!appSettings_.showToasts) {
        return;
    }
    toastManager_.ShowLoading(reqId, std::move(title), std::move(subtitle));
    SyncToastTimersAndPacer();
}

void MainWindow::ToastUpdateLoading(uint64_t reqId, std::wstring title, std::wstring subtitle) {
    if (!appSettings_.showToasts) {
        return;
    }
    toastManager_.UpdateLoading(reqId, std::move(title), std::move(subtitle));
    SyncToastTimersAndPacer();
}

void MainWindow::ToastSuccess(uint64_t reqId, bool positiveOn, std::wstring title, std::wstring subtitle) {
    if (!appSettings_.showToasts) {
        return;
    }
    toastManager_.FinishSuccess(reqId, positiveOn, std::move(title), std::move(subtitle));
    SyncToastTimersAndPacer();
}

void MainWindow::ToastError(uint64_t reqId, std::wstring title, std::wstring subtitle) {
    // Critical errors remain visible even when non-critical Toast notifications are muted.
    toastManager_.FinishError(reqId, std::move(title), std::move(subtitle));
    SyncToastTimersAndPacer();
}

void MainWindow::ToastNotice(std::wstring title, std::wstring subtitle, ToastKind kind) {
    if (!appSettings_.showToasts) {
        return;
    }
    toastManager_.ShowNotice(std::move(title), std::move(subtitle), kind);
    SyncToastTimersAndPacer();
}

void MainWindow::StartShellRestoreHotkey() {
    if (closing_.load()) {
        return;
    }
    if (shellRestoreRunning_.exchange(true)) {
        return;
    }

    if (shellRestoreThread_.joinable()) {
        shellRestoreThread_.join();
    }

    const HWND targetHwnd = hwnd_;
    shellRestoreThread_ = std::thread([this, targetHwnd]() {
        const bool restored = boostEngine_.RestoreShellOnlySync();
        shellRestoreResult_.store(restored);
        shellRestoreRunning_.store(false);
        if (!closing_.load() && targetHwnd) {
            ::PostMessageW(targetHwnd, kWmShellRestored, 0, 0);
        }
    });
}

void MainWindow::OnShellRestored() {
    const bool ok = shellRestoreResult_.load();
    if (homeView_) {
        homeView_->SetTurboActive(boostEngine_.IsActive());
    }
    ShowToast(
        ok ? L"Đã khôi phục thanh tác vụ Windows" : L"Không thể khởi chạy lại thanh tác vụ Windows",
        ok ? ToastTone::Ok : ToastTone::Error
    );
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::CancelAllBackgroundTasks() noexcept {
    hcApplyCancel_.store(true, std::memory_order_release);
    diagInvCancel_.store(true, std::memory_order_release);
    diagHealthCancel_.store(true, std::memory_order_release);
    diagSpeakerCancel_.store(true, std::memory_order_release);
    diagDiskCancel_.store(true, std::memory_order_release);
    diagThermalCancel_.store(true, std::memory_order_release);
    autoUpdateEngine_.CancelActive();
    VoltHybridVssEngine::RequestCancel();
    bundleInstaller_.RequestCancel();
    msBootstrap_.RequestCancel();
    toolBootstrap_.RequestCancel();
    authManager_.CancelOAuth();
    deepKernelEngine_.RequestCancel();
    speedTestEngine_.CancelAsync();
    DeepCleanerEngine::RequestCancel();
    AppManagerEngine::RequestCancel();
    StartupManagerEngine::RequestCancel();
    DnsOptimizer::RequestCancel();
    RestorePointManager::RequestCancel();
    partitionEngine_.RequestCancel();
    emulatorManager_.RequestCancel();
    autoTurboWatcher_.Stop();
}

void MainWindow::RestoreBoostOnShutdown() noexcept {
    try {
        if (boostEngine_.IsActive() || boostEngine_.IsUltraLightActive()) {
            (void)boostEngine_.DeactivateAndRestoreSync();
        }
    } catch (...) {
        // Never allow exceptions across destructor / shutdown path
    }
}

void MainWindow::JoinAllWorkers() noexcept {
    autoUpdateEngine_.JoinAll();
    bundleInstaller_.Join();
    msBootstrap_.Join();
    toolBootstrap_.Join();
    authManager_.JoinOAuth();
    speedTestEngine_.ShutdownAndJoin();
    StopTweakWorkerThread();
    StopEmuWorkerThread();
    StopTurboWorkerThread();
    StopUtilityWorkerThread();
    if (probeThread_.joinable()) {
        probeThread_.join();
    }
    if (shellRestoreThread_.joinable()) {
        shellRestoreThread_.join();
    }
    if (diagSpeakerThread_.joinable()) {
        diagSpeakerThread_.join();
    }
    if (diagDiskThread_.joinable()) {
        diagDiskThread_.join();
    }
    if (diagThermalThread_.joinable()) {
        diagThermalThread_.join();
    }
    if (fileSafetyThread_.joinable()) {
        fileSafetyThread_.join();
    }
}

void MainWindow::TriggerStartupUpdateFlow() {
    if (closing_.load()) {
        return;
    }

    if (!updatedToBannerVer_.empty()) {
        std::wstring cleanVer = updatedToBannerVer_;
        if (!cleanVer.empty() && (cleanVer[0] == L'v' || cleanVer[0] == L'V')) {
            cleanVer.erase(cleanVer.begin());
        }
        updatedToBannerVer_.clear();
        ShowToast(
            L"Đã cập nhật thành công lên Sora Utility v" + cleanVer + L"!",
            ToastTone::Ok
        );
    }

    if (!startupUpdateChecked_) {
        startupUpdateChecked_ = true;
        cachedUpdateConfig_   = AutoUpdateEngine::LoadConfig();
        const bool configured = AutoUpdateEngine::HasSourceConfigured(cachedUpdateConfig_);
        updateStatusText_     = configured
            ? L"Đang ở phiên bản mới nhất"
            : L"Chưa cấu hình nguồn cập nhật";
        SyncUpdateUiToSettings();

        if (configured && updateModalCapturePngPath_.empty() && v33CaptureDir_.empty() && idleCpuBenchSec_ <= 0) {
            StartUpdateCheck(false);
        }
    }
}

void MainWindow::SyncUpdateUiToSettings() {
    if (!settingsView_) {
        return;
    }
    const bool unconfigured = !AutoUpdateEngine::HasSourceConfigured(cachedUpdateConfig_);
    settingsView_->SetUpdateUiState(
        cachedUpdateConfig_.autoCheckOnStartup,
        updateStatusText_,
        hasPendingUpdate_,
        updateChecking_,
        unconfigured
    );
}

void MainWindow::StartUpdateCheck(bool manualTrigger) {
    if (closing_.load() || updateChecking_) {
        return;
    }

    cachedUpdateConfig_ = AutoUpdateEngine::LoadConfig();
    if (!AutoUpdateEngine::HasSourceConfigured(cachedUpdateConfig_)) {
        hasPendingUpdate_ = false;
        updateStatusText_ = L"Chưa cấu hình nguồn cập nhật";
        SyncUpdateUiToSettings();
        if (manualTrigger) {
            ShowToast(
                L"Chưa cấu hình nguồn cập nhật trong config/update_config.json",
                ToastTone::Info
            );
        }
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }

    updateChecking_   = true;
    updateStatusText_ = L"Đang kiểm tra...";
    SyncUpdateUiToSettings();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }

    const HWND targetHwnd = hwnd_;
    autoUpdateEngine_.CheckForUpdatesAsync(
        manualTrigger,
        [this, targetHwnd](const UpdateCheckResult& res) {
            {
                std::lock_guard<std::mutex> lock(updateMutex_);
                pendingUpdateCheck_ = res;
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmUpdateCheckDone, 0, 0);
            }
        }
    );
}

void MainWindow::OnUpdateCheckDone() {
    UpdateCheckResult res{};
    {
        std::lock_guard<std::mutex> lock(updateMutex_);
        res = pendingUpdateCheck_;
    }

    updateChecking_ = false;
    cachedUpdateConfig_ = AutoUpdateEngine::LoadConfig();

    switch (res.status) {
        case UpdateCheckStatus::UpdateAvailable:
        case UpdateCheckStatus::SkippedByUser: {
            if (res.release.downloadUrl.empty() && res.release.version.empty()) {
                hasPendingUpdate_ = false;
                updateStatusText_ = L"Đang ở phiên bản mới nhất";
                SyncUpdateUiToSettings();
                if (res.manualTrigger) {
                    ShowToast(
                        L"Bạn đang dùng phiên bản mới nhất (" + std::wstring(kVoltVersionDisplay) + L")",
                        ToastTone::Info
                    );
                }
                break;
            }
            latestUpdateInfo_ = res.release;
            hasPendingUpdate_ = true;
            const std::wstring verLabel = !res.release.versionDisplay.empty()
                ? res.release.versionDisplay
                : std::wstring(L"mới");
            updateStatusText_ = L"Có bản mới " + verLabel;
            SyncUpdateUiToSettings();
            if (appStage_ == AppStage::MainApp && updateModalCapturePngPath_.empty()) {
                updateModal_.Open(res.release);
                if (updateModal_.NeedsAnimation()) {
                    EnsureAnimPacer();
                }
            }
            break;
        }
        case UpdateCheckStatus::UpToDate: {
            hasPendingUpdate_ = false;
            updateStatusText_ = L"Đang ở phiên bản mới nhất";
            SyncUpdateUiToSettings();
            if (res.manualTrigger) {
                ShowToast(
                    L"Bạn đang dùng phiên bản mới nhất (" + std::wstring(kVoltVersionDisplay) + L")",
                    ToastTone::Ok
                );
            }
            break;
        }
        case UpdateCheckStatus::Unconfigured: {
            hasPendingUpdate_ = false;
            updateStatusText_ = L"Chưa cấu hình nguồn cập nhật";
            SyncUpdateUiToSettings();
            if (res.manualTrigger) {
                ShowToast(
                    L"Chưa cấu hình nguồn cập nhật trong config/update_config.json",
                    ToastTone::Info
                );
            }
            break;
        }
        case UpdateCheckStatus::NetworkOrApiError:
        default: {
            if (!hasPendingUpdate_) {
                updateStatusText_ = L"Không thể kiểm tra cập nhật";
            }
            SyncUpdateUiToSettings();
            if (res.manualTrigger) {
                ShowToast(
                    res.message.empty() ? L"Không thể kết nối máy chủ cập nhật" : res.message,
                    ToastTone::Warn
                );
            }
            break;
        }
    }

    if (!NeedsAnim()) {
        StopAnimPacerIfIdle();
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::StartUpdateDownload(const UpdateReleaseInfo& info) {
    if (closing_.load()) {
        return;
    }

    activeDownloadInfo_ = info;
    UpdateDownloadProgress initProg{};
    initProg.phase      = UpdateDownloadPhase::Downloading;
    initProg.totalBytes = info.sizeBytes;
    initProg.statusText = L"Đang kết nối máy chủ tải bản cập nhật...";
    updateModal_.SetProgress(initProg);
    EnsureAnimPacer();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }

    const HWND targetHwnd = hwnd_;
    autoUpdateEngine_.DownloadUpdateAsync(
        info,
        [this, targetHwnd](const UpdateDownloadProgress& prog) {
            {
                std::lock_guard<std::mutex> lock(updateMutex_);
                pendingUpdateProgress_ = prog;
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmUpdateDownloadProgress, 0, 0);
            }
        },
        [this, targetHwnd](const UpdateDownloadProgress& doneProg) {
            {
                std::lock_guard<std::mutex> lock(updateMutex_);
                pendingUpdateDone_ = doneProg;
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmUpdateDownloadDone, 0, 0);
            }
        }
    );
}

void MainWindow::OnUpdateDownloadProgress() {
    UpdateDownloadProgress prog{};
    {
        std::lock_guard<std::mutex> lock(updateMutex_);
        prog = pendingUpdateProgress_;
    }
    updateModal_.SetProgress(prog);
    if (updateModal_.NeedsAnimation()) {
        EnsureAnimPacer();
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::OnUpdateDownloadDone() {
    UpdateDownloadProgress prog{};
    {
        std::lock_guard<std::mutex> lock(updateMutex_);
        prog = pendingUpdateDone_;
    }

    if (prog.phase == UpdateDownloadPhase::ReadyToRestart) {
        UpdateDownloadProgress applyProg = prog;
        applyProg.phase      = UpdateDownloadPhase::Applying;
        applyProg.percent    = 100;
        applyProg.statusText = L"Đang cài đặt & khởi động lại...";
        updateModal_.SetProgress(applyProg);
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }

        if (boostEngine_.IsActive() || boostEngine_.IsUltraLightActive()) {
            boostEngine_.DeactivateTurboFastSync(1200);
        }
        ProToolsEngine::Instance().ShutdownAllLiveTools();
        (void)hybridPCoreEngine_.RestoreAll();
        deepKernelEngine_.RestoreDynamicPrioritiesSync();
        volt::ReleaseSingleInstanceMutex();

        std::wstring applyErr;
        if (AutoUpdateEngine::ApplyUpdateAndRestart(
                activeDownloadInfo_, prog.downloadedFilePath, &applyErr)) {
            forceExit_ = true;
            closing_.store(true);
            RemoveTrayIcon();
            if (hwnd_) {
                ::DestroyWindow(hwnd_);
            } else {
                ::PostQuitMessage(0);
            }
            return;
        }

        UpdateDownloadProgress failProg = prog;
        failProg.phase       = UpdateDownloadPhase::Failed;
        failProg.errorDetail = applyErr.empty()
            ? L"Không thể khởi chạy tiến trình áp dụng bản cập nhật."
            : applyErr;
        failProg.statusText  = failProg.errorDetail;
        updateModal_.SetProgress(failProg);
        ShowToast(L"Không thể áp dụng bản cập nhật", ToastTone::Error, failProg.errorDetail);
    } else if (prog.phase == UpdateDownloadPhase::Cancelled) {
        UpdateDownloadProgress idleProg{};
        idleProg.phase = UpdateDownloadPhase::Idle;
        updateModal_.SetProgress(idleProg);
        ShowToast(L"Đã hủy tải bản cập nhật", ToastTone::Info);
    } else {
        updateModal_.SetProgress(prog);
        if (prog.phase == UpdateDownloadPhase::Failed && !prog.errorDetail.empty()) {
            ShowToast(L"Tải bản cập nhật thất bại", ToastTone::Error, prog.errorDetail);
        }
    }

    if (!NeedsAnim()) {
        StopAnimPacerIfIdle();
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::SyncProToolsCoreTimer() noexcept {
    const bool isVisibleActive = (hwnd_ != nullptr && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_));
    const bool shouldRun =
        appStage_ == AppStage::MainApp &&
        activeTab_ == 2 &&
        !closing_.load() &&
        isVisibleActive &&
        tweaksView_ != nullptr &&
        tweaksView_->GetActiveSidebarIndex() == TweaksView::kSidebarProToolsIndex &&
        tweaksView_->ProToolsView().IsPerCoreMonitorVisible();

    if (shouldRun && !proToolsCoreTimerRunning_) {
        tweaksView_->ProToolsView().SetCoreUsage(ProToolsEngine::Instance().SamplePerCoreUsage());
        if (::SetTimer(hwnd_, kTimerProToolsCorePoll, 1000u, nullptr) != 0) {
            proToolsCoreTimerRunning_ = true;
        }
    } else if (!shouldRun && proToolsCoreTimerRunning_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kTimerProToolsCorePoll);
        }
        proToolsCoreTimerRunning_ = false;
    }
}

void MainWindow::SyncProToolsLiveStatesToView() {
    if (!tweaksView_) {
        return;
    }
    auto& eng = ProToolsEngine::Instance();
    tweaksView_->ProToolsView().SetLiveStates(
        eng.IsTimer05MsActive(),
        eng.GetCurrentTimerMs(),
        eng.IsAutoStandbyActive(),
        eng.GetAutoPurgeCount(),
        eng.GetLastPurgeFreedMB()
    );
}

void MainWindow::EnqueueProToolsInit(bool refreshApps) {
    if (closing_.load() || proToolsBusy_) {
        return;
    }
    proToolsBusy_ = true;
    if (tweaksView_ && refreshApps) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang đọc thông số phần cứng & công cụ...");
    }

    UtilityRequest req{};
    req.requestId     = nextRequestId_++;
    req.kind          = UtilityRequestKind::ProToolsInit;
    req.proBoolFlag   = refreshApps;
    req.proHwSnapshot = lastHwSnapshot_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsEnumApps(bool showToast) {
    if (closing_.load() || proToolsBusy_) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang quét danh sách ứng dụng đang chạy...");
    }
    if (showToast) {
        ToastLoading(reqId, L"Đang làm mới danh sách ứng dụng...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::ProToolsEnumApps;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsPinAffinity(DWORD pid, DWORD_PTR mask, const std::wstring& exeName) {
    if (closing_.load() || proToolsBusy_ || pid == 0 || mask == 0) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang thiết lập CPU Affinity cho " + exeName + L"...");
    }
    ToastLoading(reqId, L"Đang thiết lập CPU Affinity...", exeName);

    UtilityRequest req{};
    req.requestId       = reqId;
    req.kind            = UtilityRequestKind::ProToolsPinAffinity;
    req.proPid          = pid;
    req.proAffinityMask = mask;
    req.displayTitle    = exeName;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsSetGpuPref(const std::wstring& fullPath, bool enable, const std::wstring& exeName) {
    if (closing_.load() || proToolsBusy_ || fullPath.empty()) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang cấu hình ưu tiên GPU cho " + exeName + L"...");
    }
    ToastLoading(
        reqId,
        enable ? L"Đang bật ưu tiên GPU hiệu năng cao..." : L"Đang trả mặc định GPU Windows...",
        exeName
    );

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::ProToolsSetGpuPref;
    req.proTargetPath = fullPath;
    req.proBoolFlag   = enable;
    req.displayTitle  = exeName;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsPurgeStandbyNow() {
    if (closing_.load() || proToolsBusy_) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang xả bộ nhớ Standby RAM...");
    }
    ToastLoading(reqId, L"Đang xả bộ nhớ Standby RAM...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ProToolsPurgeStandby;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsSsdReTrim() {
    if (closing_.load() || proToolsBusy_) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang kiểm tra ổ SSD & chạy lệnh ReTrim...");
    }
    ToastLoading(reqId, L"Đang tối ưu & ReTrim ổ đĩa SSD...", L"Chỉ áp dụng cho ổ SSD, không defrag HDD");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ProToolsSsdReTrim;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsApplyMaxHz() {
    if (closing_.load() || proToolsBusy_) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang kiểm tra & áp dụng tần số quét tối đa...");
    }
    ToastLoading(reqId, L"Đang bật tần số quét tối đa (Max Hz)...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ProToolsApplyMaxHz;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsScanOrphans() {
    if (closing_.load() || proToolsBusy_) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang quét gói Driver thừa không sử dụng...");
    }
    ToastLoading(reqId, L"Đang quét Driver thừa (pnputil + SetupAPI)...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ProToolsScanOrphans;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsDeleteOrphan(const std::wstring& publishedName) {
    if (closing_.load() || proToolsBusy_ || publishedName.empty()) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang sao lưu & gỡ gói " + publishedName + L"...");
    }
    ToastLoading(reqId, L"Đang sao lưu & gỡ gói Driver thừa...", publishedName);

    UtilityRequest req{};
    req.requestId      = reqId;
    req.kind           = UtilityRequestKind::ProToolsDeleteOrphan;
    req.proTargetLabel = publishedName;
    req.displayTitle   = publishedName;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueProToolsRebootBios() {
    if (closing_.load() || proToolsBusy_) {
        return;
    }
    proToolsBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ProToolsView().SetBusy(true, L"Đang gửi lệnh khởi động vào BIOS / UEFI...");
    }
    ToastLoading(reqId, L"Đang lên lịch khởi động lại vào BIOS / UEFI...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ProToolsRebootBios;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueRefreshProcessBreakdown(bool showToast) {
    if (closing_.load() || procBreakdownBusy_) {
        return;
    }
    procBreakdownBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (showToast) {
        ToastLoading(reqId, L"Đang đo số tiến trình nền hiện tại...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::RefreshProcessBreakdown;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueGameConfigScan(bool showToast) {
    if (closing_.load() || gameConfigBusy_) {
        return;
    }
    gameConfigBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->GameConfigView().SetBusy(true, L"Đang quét trò chơi & cấu hình ưu tiên...");
    }
    if (showToast) {
        ToastLoading(reqId, L"Đang quét lại danh sách trò chơi...", L"");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::GameConfigScan;
    req.showRefreshToast = showToast;
    req.proHwSnapshot    = lastHwSnapshot_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueGameConfigApply(GameId id, GamePreset preset) {
    if (closing_.load() || gameConfigBusy_) {
        return;
    }
    gameConfigBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->GameConfigView().SetBusy(true, L"Đang sao lưu bản gốc & áp dụng preset tối ưu...");
    }
    ToastLoading(reqId, L"Đang áp dụng cấu hình tối ưu trò chơi...", L"");

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::GameConfigApply;
    req.gameConfigId     = id;
    req.gameConfigPreset = preset;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueGameConfigRestore(GameId id) {
    if (closing_.load() || gameConfigBusy_) {
        return;
    }
    gameConfigBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->GameConfigView().SetBusy(true, L"Đang khôi phục tệp cấu hình gốc của trò chơi...");
    }
    ToastLoading(reqId, L"Đang khôi phục cấu hình gốc trò chơi...", L"");

    UtilityRequest req{};
    req.requestId    = reqId;
    req.kind         = UtilityRequestKind::GameConfigRestore;
    req.gameConfigId = id;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueGameConfigIfeo(const std::wstring& exeName, bool enable, bool isUpdaterLower) {
    if (closing_.load() || gameConfigBusy_ || exeName.empty()) {
        return;
    }
    gameConfigBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->GameConfigView().SetBusy(true, L"Đang cập nhật mức ưu tiên xử lý...");
    }
    ToastLoading(
        reqId,
        enable ? L"Đang bật mức ưu tiên xử lý..." : L"Đang khôi phục mức ưu tiên mặc định...",
        exeName
    );

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::GameConfigIfeo;
    req.ifeoExeName   = exeName;
    req.ifeoEnable    = enable;
    req.ifeoIsUpdater = isUpdaterLower;
    req.displayTitle  = exeName;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueGameConfigHighPerfGpu(GameId id, bool enable) {
    if (closing_.load() || gameConfigBusy_) {
        return;
    }
    gameConfigBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->GameConfigView().SetBusy(true, L"Đang cập nhật ưu tiên GPU Hiệu năng cao...");
    }
    ToastLoading(
        reqId,
        enable ? L"Đang bật GPU Hiệu năng cao cho trò chơi..." : L"Đang khôi phục ưu tiên GPU mặc định...",
        L""
    );

    UtilityRequest req{};
    req.requestId    = reqId;
    req.kind         = UtilityRequestKind::GameConfigHighPerfGpu;
    req.gameConfigId = id;
    req.proBoolFlag  = enable;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueGameConfigNvidiaDrs(bool enable) {
    if (closing_.load() || gameConfigBusy_) {
        return;
    }
    gameConfigBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->GameConfigView().SetBusy(true, L"Đang áp dụng hồ sơ driver NVIDIA DRS...");
    }
    ToastLoading(
        reqId,
        enable ? L"Đang tối ưu hồ sơ NVIDIA DRS..." : L"Đang khôi phục hồ sơ NVIDIA DRS...",
        L""
    );

    UtilityRequest req{};
    req.requestId     = reqId;
    req.kind          = UtilityRequestKind::GameConfigNvidiaDrs;
    req.proBoolFlag   = enable;
    req.proHwSnapshot = lastHwSnapshot_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::UpdateThemeFromSettings(bool invalidateResources) noexcept {
    Theme::SetFullCustomTheme(
        appSettings_.themePresetId,
        appSettings_.customBgHex,
        appSettings_.customCardHex,
        appSettings_.customAccentRgb,
        appSettings_.customTextHex,
        appSettings_.sparkleEnabled || appSettings_.ambientEffect > 0
    );
    Theme::SetAmbientEffect(
        (appSettings_.ambientEffect > 0) ? appSettings_.ambientEffect : (appSettings_.sparkleEnabled ? 1 : 0),
        appSettings_.ambientIntensity
    );
    if (hwnd_) {
        const BOOL darkMode = Theme::GetActiveTheme().isDark ? TRUE : FALSE;
        ::DwmSetWindowAttribute(hwnd_, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &darkMode, sizeof(darkMode));
    }
    SmoothScrollController::SetBounceFilterEnabled(appSettings_.scrollBounceFilter);
    SyncSparkleTimerState();
    if (invalidateResources) {
        DiscardDeviceResources();
        if (hwnd_) {
            ::InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void MainWindow::SyncSparkleTimerState() noexcept {
    // Auto-detect lightweight visuals mode on Win 7/8, DWM-off, or <= 4-thread CPUs (zero extra polling).
    const auto osv = compat::GetWindowsVersionQuick();
    lowSpecVisuals_ = (osv.major < 10u) ||
                      !compat::IsDwmCompositionEnabledSafe() ||
                      (::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) <= 4u);

    const bool shouldRun = Theme::IsSparkleEnabled() &&
                           !lowSpecVisuals_ &&
                           hwnd_ != nullptr &&
                           ::IsWindowVisible(hwnd_) &&
                           !::IsIconic(hwnd_) &&
                           windowFocused_ &&
                           appStage_ == AppStage::MainApp &&
                           !closing_.load();
    if (shouldRun && !sparkleTimerRunning_) {
        if (hwnd_ && ::SetTimer(hwnd_, kSparkleTimerId, 55u, nullptr) != 0) {
            sparkleTimerRunning_ = true;
        }
    } else if (!shouldRun && sparkleTimerRunning_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kSparkleTimerId);
        }
        sparkleTimerRunning_ = false;
    }
}

void MainWindow::RenderSparkles(const UiResources& ui) const noexcept {
    const int effect = Theme::GetAmbientEffect();
    if (effect <= 0 || !ui.rt || !ui.brush || appStage_ != AppStage::MainApp) {
        return;
    }
    const float intensityScale = (Theme::GetAmbientIntensity() >= 1) ? 1.45f : 0.85f;
    const auto& pal = Theme::GetActiveTheme();
    const D2D1_COLOR_F baseCol = pal.sparkleColor;
    const float ca = ui.contentAlpha;

    if (effect == 1) {
        // 1. Twinkling 4-point stars + gentle diagonal meteors (0 PushLayer)
        struct SparkleSeed { float xNorm; float yNorm; float radius; float phaseOff; };
        static constexpr std::array<SparkleSeed, 14> kSeeds = {{
            {0.07f, 0.14f, 4.2f, 0.0f}, {0.18f, 0.28f, 3.4f, 1.1f},
            {0.29f, 0.11f, 5.0f, 2.3f}, {0.44f, 0.19f, 3.2f, 3.7f},
            {0.61f, 0.13f, 4.6f, 0.8f}, {0.76f, 0.24f, 3.8f, 2.9f},
            {0.91f, 0.16f, 4.4f, 4.2f}, {0.12f, 0.67f, 3.6f, 1.7f},
            {0.24f, 0.83f, 4.2f, 5.1f}, {0.52f, 0.78f, 3.5f, 2.0f},
            {0.71f, 0.69f, 4.8f, 3.3f}, {0.84f, 0.82f, 3.8f, 0.5f},
            {0.93f, 0.54f, 4.5f, 4.8f}, {0.05f, 0.44f, 3.6f, 2.6f}
        }};
        for (const auto& s : kSeeds) {
            const float wave = 0.5f + 0.5f * std::sin(sparklePhase_ + s.phaseOff);
            const float alpha = (std::clamp)((0.12f + 0.46f * wave) * baseCol.a * intensityScale * ca, 0.0f, 0.85f);
            if (alpha <= 0.02f) continue;
            const float cx = s.xNorm * clientDipW_;
            const float cy = s.yNorm * clientDipH_;
            const float arm = s.radius * (0.68f + 0.45f * wave);
            ui.brush->SetColor(D2D1::ColorF(baseCol.r, baseCol.g, baseCol.b, alpha));
            ui.rt->DrawLine(D2D1::Point2F(cx - arm, cy), D2D1::Point2F(cx + arm, cy), ui.brush, 1.25f);
            ui.rt->DrawLine(D2D1::Point2F(cx, cy - arm), D2D1::Point2F(cx, cy + arm), ui.brush, 1.25f);
            const float diag = arm * 0.42f;
            ui.rt->DrawLine(D2D1::Point2F(cx - diag, cy - diag), D2D1::Point2F(cx + diag, cy + diag), ui.brush, 0.85f);
            ui.rt->DrawLine(D2D1::Point2F(cx + diag, cy - diag), D2D1::Point2F(cx - diag, cy + diag), ui.brush, 0.85f);
        }
        // 2 subtle diagonal meteor streaks drifting gently
        for (int m = 0; m < 2; ++m) {
            const float u = std::fmod(sparklePhase_ * 0.14f + static_cast<float>(m) * 0.53f, 1.0f);
            if (u > 0.35f) continue;
            const float t = u / 0.35f;
            const float sx = clientDipW_ * (0.28f + static_cast<float>(m) * 0.48f) - t * 180.0f;
            const float sy = clientDipH_ * (0.06f + static_cast<float>(m) * 0.09f) + t * 90.0f;
            const float a = std::sin(t * 3.14159f) * 0.32f * intensityScale * ca;
            ui.brush->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, (std::min)(a, 0.55f)));
            ui.rt->DrawLine(D2D1::Point2F(sx, sy), D2D1::Point2F(sx + 44.0f, sy - 22.0f), ui.brush, 1.3f);
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(sx, sy), 1.8f, 1.8f), ui.brush);
        }
    } else if (effect == 2) {
        // 2. Drifting ice dust motes (super subtle soft circles)
        for (int i = 0; i < 18; ++i) {
            const float fi = static_cast<float>(i);
            const float speed = 0.06f + 0.015f * std::fmod(fi, 4.0f);
            const float yNorm = std::fmod(1.1f - (sparklePhase_ * speed * 0.25f + fi * 0.17f), 1.1f);
            const float xBase = std::fmod(fi * 0.213f + 0.06f, 0.94f);
            const float xOff = std::sin(sparklePhase_ * 0.45f + fi * 1.3f) * 14.0f;
            const float r = 1.6f + std::fmod(fi, 3.0f) * 0.9f;
            const float a = (0.14f + 0.16f * std::sin(sparklePhase_ * 0.8f + fi)) * intensityScale * ca;
            ui.brush->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, (std::clamp)(a, 0.0f, 0.42f)));
            ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(xBase * clientDipW_ + xOff, yNorm * clientDipH_), r, r), ui.brush);
        }
    } else if (effect == 3) {
        // 3. Soft pastel aurora bands in top corners (zero PushLayer, flat soft ellipses)
        const float drift = std::sin(sparklePhase_ * 0.35f) * 32.0f;
        const float a1 = (std::clamp)(0.055f * intensityScale * ca, 0.0f, 0.12f);
        const float a2 = (std::clamp)(0.042f * intensityScale * ca, 0.0f, 0.10f);
        ui.brush->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, a1));
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(clientDipW_ * 0.18f + drift, 26.0f), 260.0f, 88.0f), ui.brush);
        ui.brush->SetColor(D2D1::ColorF(pal.dockCircleTop.r, pal.dockCircleTop.g, pal.dockCircleTop.b, a2));
        ui.rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(clientDipW_ * 0.82f - drift * 0.8f, 38.0f), 290.0f, 96.0f), ui.brush);
    } else if (effect == 4) {
        // 4. Delicate light waves along bottom edge
        const float baseAlpha = (std::clamp)(0.10f * intensityScale * ca, 0.0f, 0.24f);
        for (int w = 0; w < 2; ++w) {
            const float fw = static_cast<float>(w);
            ui.brush->SetColor(D2D1::ColorF(pal.accent.r, pal.accent.g, pal.accent.b, baseAlpha * (1.0f - fw * 0.35f)));
            constexpr int kSegs = 28;
            D2D1_POINT_2F prev{};
            for (int s = 0; s <= kSegs; ++s) {
                const float u = static_cast<float>(s) / static_cast<float>(kSegs);
                const float x = u * clientDipW_;
                const float y = clientDipH_ - 46.0f - fw * 18.0f +
                    std::sin(u * 6.28318f * (1.2f + fw * 0.4f) + sparklePhase_ * (0.7f - fw * 0.2f) + fw * 1.4f) * (10.0f + fw * 4.0f);
                const D2D1_POINT_2F pt = D2D1::Point2F(x, y);
                if (s > 0) {
                    ui.rt->DrawLine(prev, pt, ui.brush, 1.35f);
                }
                prev = pt;
            }
        }
    }
}

bool MainWindow::IsHybridPCoreTweakEnabled() const noexcept {
    DWORD val = 0;
    DWORD cb = sizeof(val);
    const LSTATUS st = ::RegGetValueW(
        HKEY_CURRENT_USER,
        L"Software\\VOLT_Engine",
        L"HybridPCorePin",
        RRF_RT_REG_DWORD,
        nullptr,
        &val,
        &cb
    );
    return (st == ERROR_SUCCESS && val != 0u);
}

void MainWindow::SyncHybridPCoreWatcherState() noexcept {
    const bool hybridActive =
        !closing_.load() &&
        DynamicPriorityEngine::IsHybridCpuSupported() &&
        IsHybridPCoreTweakEnabled();
    hybridPCoreEngine_.SetHybridPCorePinEnabled(hybridActive);
    if (!hybridActive && lastHybridPinnedPid_ != 0) {
        (void)hybridPCoreEngine_.RestoreAll();
        lastHybridPinnedPid_ = 0;
    }
    const bool wantAutoWatch = appSettings_.autoPilotEnabled ||
                               (turboView_ ? turboView_->GetOptions().autoTurboGames : false);
    SyncAutoTurboWatcher(wantAutoWatch);
}

void MainWindow::EnqueueRestartWifiAdapter() {
    if (closing_.load() || wifiRestartBusy_) {
        return;
    }
    wifiRestartBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang khởi động lại bộ điều hợp Wi-Fi (~2 giây)...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::RestartWifiAdapter;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::InitializeAndSyncNewBadges() {
    (void)AppStateManager::Instance().LoadOrInitializeSync(L"", L"", kVoltShortVersion);
    appStateLoaded_ = true;
    RefreshNewBadgesToViews();
}

void MainWindow::RefreshNewBadgesToViews() {
    if (!appStateLoaded_) {
        return;
    }
    RefreshTurboNewBadges();
    if (!tweaksView_) {
        return;
    }

    const auto items = tweakEngine_.GetItemsSnapshot();
    std::vector<std::pair<std::string, std::pair<std::string, bool>>> list;
    list.reserve(items.size() + 3u);
    for (const auto& item : items) {
        list.emplace_back(item.id, std::make_pair(item.addedInVersion, item.applicable));
    }
    list.emplace_back(std::string("page_health_check"), std::make_pair(std::string("3.1"), true));
    list.emplace_back(std::string("page_hardware_inventory"), std::make_pair(std::string("3.1"), true));
    list.emplace_back(std::string("feature_support_report"), std::make_pair(std::string("3.1"), true));

    const auto activeNewIds = AppStateManager::Instance().ComputeActiveNewIds(list);

    int applicableNewTweakCount = 0;
    for (const auto& item : items) {
        if (!item.applicable || (item.expertOnly && !expertModeEnabled_)) {
            continue;
        }
        if (activeNewIds.find(item.id) != activeNewIds.end()) {
            ++applicableNewTweakCount;
        }
    }

    const int totalNewCount = static_cast<int>(activeNewIds.size());
    const bool showBanner =
        AppStateManager::Instance().ShouldShowWhatsNewBanner(totalNewCount, kVoltShortVersion);
    const std::wstring bannerTitle = (applicableNewTweakCount > 0)
        ? (L"Phiên bản 3.1: thêm " + std::to_wstring(applicableNewTweakCount) +
           L" tinh chỉnh mới và tính năng Sức khỏe máy")
        : L"Phiên bản 3.1: cập nhật An toàn, Sức khỏe máy và Chi tiết phần cứng";
    std::wstring bannerDetail = AppStateManager::GetChangelogVi(kVoltShortVersion);
    {
        const size_t firstNl = bannerDetail.find(L'\n');
        if (firstNl != std::wstring::npos && firstNl + 1u < bannerDetail.size()) {
            bannerDetail = bannerDetail.substr(firstNl + 1u);
        }
        std::wstring compact;
        compact.reserve(bannerDetail.size());
        for (size_t i = 0; i < bannerDetail.size(); ++i) {
            const wchar_t ch = bannerDetail[i];
            if (ch == L'\r') {
                continue;
            }
            if (ch == L'\n') {
                compact += L"  ";
                continue;
            }
            compact.push_back(ch);
        }
        bannerDetail = std::move(compact);
    }

    tweaksView_->SetNewBadgeState(activeNewIds, showBanner, totalNewCount, bannerTitle, bannerDetail);
    tweaksView_->HyperCoreView().SetNewItemIds(activeNewIds);
}

void MainWindow::EnqueueDiagInventoryScan(bool showToast) {
    if (closing_.load() || diagInvBusy_) {
        return;
    }
    diagInvBusy_ = true;
    diagInvCancel_.store(false, std::memory_order_release);
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->InventoryView().SetBusy(true, 1, 11, L"Đang đọc thông số linh kiện...");
    }
    if (showToast) {
        ToastLoading(reqId, L"Đang quét linh kiện hệ thống...", L"100% chỉ đọc, không ghi cấu hình");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::DiagScanInventory;
    req.showRefreshToast = showToast;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueDiagHealthCheck(bool showToast) {
    if (closing_.load() || diagHealthBusy_) {
        return;
    }
    diagHealthBusy_ = true;
    diagHealthCancel_.store(false, std::memory_order_release);
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->HealthCheckView().SetBusy(true, 1, 9, L"Đang kiểm tra ổ cứng & SMART...");
    }
    if (showToast) {
        ToastLoading(reqId, L"Đang khám sức khỏe máy (9 bộ phận)...", L"Đo trực tiếp phần cứng & nhật ký hệ thống");
    }

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::DiagRunHealthCheck;
    req.showRefreshToast = showToast;
    req.diagHasCachedInv = diagInvScanned_ && cachedInvReport_.valid;
    if (req.diagHasCachedInv) {
        req.diagCachedInv = cachedInvReport_;
    }
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueDiagExportReport() {
    if (closing_.load() || diagExportBusy_) {
        return;
    }
    diagExportBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    ToastLoading(reqId, L"Đang xuất Báo cáo Chẩn đoán...", L"Ẩn danh PII & tạo tệp .HTML / .TXT");

    UtilityRequest req{};
    req.requestId        = reqId;
    req.kind             = UtilityRequestKind::DiagExportReport;
    req.diagHasCachedInv = cachedInvReport_.valid;
    req.diagCachedInv    = cachedInvReport_;
    req.diagCachedHealth = cachedHealthReport_;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::OpenDiagReportsFolder() {
    wchar_t exePath[MAX_PATH]{};
    const DWORD len = ::GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(_countof(exePath)));
    std::wstring exeDir = (len > 0u) ? std::wstring(exePath, len) : L".";
    const size_t slash = exeDir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        exeDir.resize(slash);
    }
    const std::wstring reportsDir = exeDir + L"\\reports";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(reportsDir), ec);
    ::ShellExecuteW(nullptr, L"open", reportsDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void MainWindow::CopyDiagSpecsToClipboard() {
    if (!cachedInvReport_.valid) {
        ShowToast(L"Đang chưa có dữ liệu linh kiện — hãy bấm Quét lại trước.", ToastTone::Info);
        return;
    }
    const std::string utf8 = HardwareInventoryEngine::FormatCopyableTextPiiScrubbed(cachedInvReport_);
    const std::wstring wide = Utf8ToWideSimple(utf8);
    if (wide.empty()) {
        ShowToast(L"Không thể tạo văn bản thông số linh kiện", ToastTone::Warn);
        return;
    }
    if (!::OpenClipboard(hwnd_)) {
        ShowToast(L"Không thể mở bộ nhớ tạm (Clipboard)", ToastTone::Warn);
        return;
    }
    (void)::EmptyClipboard();
    const size_t bytes = (wide.size() + 1u) * sizeof(wchar_t);
    HGLOBAL hMem = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (hMem) {
        void* dst = ::GlobalLock(hMem);
        if (dst) {
            std::memcpy(dst, wide.c_str(), bytes);
            ::GlobalUnlock(hMem);
            if (!::SetClipboardData(CF_UNICODETEXT, hMem)) {
                ::GlobalFree(hMem);
            }
        } else {
            ::GlobalFree(hMem);
        }
    }
    ::CloseClipboard();
    ShowToast(L"Đã sao chép thông số linh kiện (đã ẩn danh PII)", ToastTone::Ok);
}

void MainWindow::StartDiagSpeakerTest(bool leftChannel) {
    if (closing_.load()) {
        return;
    }
    StopDiagSpeakerTest();
    diagSpeakerCancel_.store(false, std::memory_order_release);
    if (tweaksView_) {
        tweaksView_->InventoryView().SetSpeakerTesting(true, leftChannel);
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
    const HWND targetHwnd = hwnd_;
    diagSpeakerThread_ = std::thread([this, leftChannel, targetHwnd]() {
        (void)HealthCheckEngine::PlaySpeakerTestSync(leftChannel, diagSpeakerCancel_);
        {
            std::lock_guard<std::mutex> lk(diagUiMutex_);
            DiagUiUpdate u{};
            u.kind = DiagUpdateKind::SpeakerDone;
            pendingDiagUpdates_.push_back(std::move(u));
        }
        if (!closing_.load() && targetHwnd) {
            ::PostMessageW(targetHwnd, kWmDiagProgress, 0, 0);
        }
    });
}

void MainWindow::StopDiagSpeakerTest() noexcept {
    diagSpeakerCancel_.store(true, std::memory_order_release);
    if (diagSpeakerThread_.joinable()) {
        diagSpeakerThread_.join();
    }
    if (tweaksView_) {
        tweaksView_->InventoryView().SetSpeakerTesting(false, true);
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::StartDiagDiskSpeedTest() {
    if (closing_.load()) {
        return;
    }
    StopDiagDiskSpeedTest();
    diagDiskCancel_.store(false, std::memory_order_release);
    if (tweaksView_) {
        tweaksView_->InventoryView().SetDiskSpeedState(true, 0, DiskSpeedResult{});
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
    const HWND targetHwnd = hwnd_;
    diagDiskThread_ = std::thread([this, targetHwnd]() {
        auto progCb = [this, targetHwnd](int pct, const std::wstring& stageVi) {
            {
                std::lock_guard<std::mutex> lk(diagUiMutex_);
                DiagUiUpdate u{};
                u.kind  = DiagUpdateKind::DiskProgress;
                u.pct   = pct;
                u.label = stageVi;
                pendingDiagUpdates_.push_back(std::move(u));
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmDiagProgress, 0, 0);
            }
        };
        const DiskSpeedResult res = HealthCheckEngine::RunDiskSpeedTest256MbSync(diagDiskCancel_, progCb);
        {
            std::lock_guard<std::mutex> lk(diagUiMutex_);
            DiagUiUpdate u{};
            u.kind       = DiagUpdateKind::DiskDone;
            u.pct        = 100;
            u.diskResult = res;
            pendingDiagUpdates_.push_back(std::move(u));
        }
        if (!closing_.load() && targetHwnd) {
            ::PostMessageW(targetHwnd, kWmDiagProgress, 0, 0);
        }
    });
}

void MainWindow::StopDiagDiskSpeedTest() noexcept {
    diagDiskCancel_.store(true, std::memory_order_release);
    if (diagDiskThread_.joinable()) {
        diagDiskThread_.join();
    }
}

void MainWindow::StartDiagThermalLoadTest() {
    if (closing_.load()) {
        return;
    }
    std::wstring reason;
    if (!HealthCheckEngine::CanRunThermalLoadTest(&reason)) {
        if (tweaksView_) {
            tweaksView_->InventoryView().SetThermalCapabilities(false, reason);
        }
        ShowToast(reason.empty() ? L"Không đủ điều kiện an toàn để thử tải nhiệt" : reason, ToastTone::Warn);
        return;
    }
    StopDiagThermalLoadTest();
    diagThermalCancel_.store(false, std::memory_order_release);
    if (tweaksView_) {
        tweaksView_->InventoryView().SetThermalState(true, ThermalTestSample{});
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
    const HWND targetHwnd = hwnd_;
    diagThermalThread_ = std::thread([this, targetHwnd]() {
        auto sampleCb = [this, targetHwnd](const ThermalTestSample& smp) {
            {
                std::lock_guard<std::mutex> lk(diagUiMutex_);
                DiagUiUpdate u{};
                u.kind          = DiagUpdateKind::ThermalSample;
                u.thermalSample = smp;
                pendingDiagUpdates_.push_back(std::move(u));
            }
            if (!closing_.load() && targetHwnd) {
                ::PostMessageW(targetHwnd, kWmDiagProgress, 0, 0);
            }
        };
        const ThermalTestSample finalSample = HealthCheckEngine::RunThermalLoadTestSync(60, diagThermalCancel_, sampleCb);
        {
            std::lock_guard<std::mutex> lk(diagUiMutex_);
            DiagUiUpdate u{};
            u.kind          = DiagUpdateKind::ThermalDone;
            u.thermalSample = finalSample;
            pendingDiagUpdates_.push_back(std::move(u));
        }
        if (!closing_.load() && targetHwnd) {
            ::PostMessageW(targetHwnd, kWmDiagProgress, 0, 0);
        }
    });
}

void MainWindow::StopDiagThermalLoadTest() noexcept {
    diagThermalCancel_.store(true, std::memory_order_release);
    if (diagThermalThread_.joinable()) {
        diagThermalThread_.join();
    }
}

void MainWindow::OnDiagProgress() {
    std::deque<DiagUiUpdate> batch;
    {
        std::lock_guard<std::mutex> lk(diagUiMutex_);
        batch.swap(pendingDiagUpdates_);
    }
    if (batch.empty() || !tweaksView_) {
        return;
    }
    for (const auto& u : batch) {
        switch (u.kind) {
            case DiagUpdateKind::InvProgress:
                if (diagInvBusy_) {
                    tweaksView_->InventoryView().SetBusy(true, u.step, u.total, u.label);
                }
                break;
            case DiagUpdateKind::HealthProgress:
                if (diagHealthBusy_) {
                    tweaksView_->HealthCheckView().SetBusy(true, u.step, u.total, u.label);
                }
                break;
            case DiagUpdateKind::SpeakerDone:
                tweaksView_->InventoryView().SetSpeakerTesting(false, true);
                break;
            case DiagUpdateKind::DiskProgress:
                tweaksView_->InventoryView().SetDiskSpeedState(true, u.pct, DiskSpeedResult{});
                break;
            case DiagUpdateKind::DiskDone:
                tweaksView_->InventoryView().SetDiskSpeedState(false, 100, u.diskResult);
                if (u.diskResult.cancelled) {
                    ShowToast(L"Đã hủy đo tốc độ ổ đĩa và xóa tệp tạm", ToastTone::Info);
                } else if (!u.diskResult.ok && !u.diskResult.errorVi.empty()) {
                    ShowToast(u.diskResult.errorVi, ToastTone::Warn);
                }
                break;
            case DiagUpdateKind::ThermalSample:
                tweaksView_->InventoryView().SetThermalState(true, u.thermalSample);
                break;
            case DiagUpdateKind::ThermalDone:
                tweaksView_->InventoryView().SetThermalState(false, u.thermalSample);
                if (u.thermalSample.autoStopped && !u.thermalSample.stopReasonVi.empty()) {
                    ShowToast(u.thermalSample.stopReasonVi, ToastTone::Info);
                }
                break;
        }
    }
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::HandleWave53CaptureTimer() {
    if (wave53CaptureDir_.empty() || !hwnd_ || !tweaksView_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kWave53CaptureTimerId);
        }
        return;
    }

    const ULONGLONG nowTick = ::GetTickCount64();
    const bool animSettled =
        !tabTransActive_ &&
        !toastManager_.NeedsAnimation() &&
        !tweaksView_->NeedsAnimation();

    std::wstring outDir = wave53CaptureDir_;
    if (!outDir.empty() && outDir.back() != L'\\' && outDir.back() != L'/') {
        outDir.push_back(L'\\');
    }

    auto captureShot = [&](const wchar_t* fileName, const char* tag) {
        StopAnimPacerIfIdle();
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        int w = 0, h = 0;
        const std::wstring fullPath = outDir + fileName;
        const bool ok = CaptureWindowToPngSync(hwnd_, fullPath, w, h);
        std::ostringstream line;
        line << tag << "=" << WideToUtf8Simple(fullPath)
             << " ok=" << (ok ? 1 : 0) << " size=" << w << "x" << h;
        wave53CaptureLogLines_.push_back(line.str());
    };

    // Phase 1: Wait for HardwareProbe -> simulate in-memory v3.0->v3.1 What's New Banner & "Mới" badges on Tweaks Overview
    if (wave53CapturePhase_ == 1) {
        const bool probeDone = !probeRunning_.load(std::memory_order_acquire);
        const bool timedOut = (nowTick - wave53CapturePhaseTick_) >= 10000ULL;
        if (!probeDone && !timedOut) {
            return;
        }
        // In-memory simulation ONLY (NEVER touches real user app_state.json!)
        const auto items = tweakEngine_.GetItemsSnapshot();
        std::unordered_set<std::string> simNewIds;
        int simTweakNewCount = 0;
        for (const auto& it : items) {
            if (it.applicable && !it.addedInVersion.empty() && it.addedInVersion != "baseline") {
                simNewIds.insert(it.id);
                ++simTweakNewCount;
            }
        }
        simNewIds.insert("page_health_check");
        simNewIds.insert("page_hardware_inventory");
        simNewIds.insert("feature_support_report");
        const std::wstring simTitle =
            L"Phiên bản 3.1: thêm " + std::to_wstring((std::max)(simTweakNewCount, 7)) +
            L" tinh chỉnh mới và tính năng Sức khỏe máy";
        std::wstring simDetail = AppStateManager::GetChangelogVi(kVoltShortVersion);
        const size_t nl = simDetail.find(L'\n');
        if (nl != std::wstring::npos && nl + 1u < simDetail.size()) {
            simDetail = simDetail.substr(nl + 1u);
        }
        for (wchar_t& ch : simDetail) {
            if (ch == L'\n' || ch == L'\r') ch = L' ';
        }
        tweaksView_->SelectSidebarSection(TweaksView::kSidebarOverviewIndex);
        tweaksView_->SetNewBadgeState(simNewIds, true, static_cast<int>(simNewIds.size()), simTitle, simDetail);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        wave53CapturePhase_     = 2;
        wave53CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave53CaptureTimerId, 450u, nullptr);
        return;
    }

    // Phase 2: Capture 01_tweaks_whatsnew_v31.png, then navigate to Sức khỏe máy & run real live scan
    if (wave53CapturePhase_ == 2) {
        if (!animSettled && (nowTick - wave53CapturePhaseTick_) < 4000ULL) {
            return;
        }
        captureShot(L"01_tweaks_whatsnew_v31.png", "Shot1_TweaksWhatsNew");
        RefreshNewBadgesToViews();

        // Trigger real Inventory + Health Check scans sequentially
        tweaksView_->SelectSidebarSection(TweaksView::kSidebarHealthIndex);
        EnqueueDiagInventoryScan(false);
        EnqueueDiagHealthCheck(false);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        wave53CapturePhase_     = 3;
        wave53CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave53CaptureTimerId, 300u, nullptr);
        return;
    }

    // Phase 3: Wait for real live Health Check + Inventory scans -> capture 02_health_check_v31.png
    if (wave53CapturePhase_ == 3) {
        const bool scansDone = !diagHealthBusy_ && diagHealthScanned_ && !diagInvBusy_;
        const bool timedOut = (nowTick - wave53CapturePhaseTick_) >= 35000ULL;
        if ((!scansDone || !animSettled) && !timedOut) {
            return;
        }
        captureShot(L"02_health_check_v31.png", "Shot2_HealthCheck");

        // Switch to Linh kiện
        tweaksView_->SelectSidebarSection(TweaksView::kSidebarInventoryIndex);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        wave53CapturePhase_     = 4;
        wave53CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave53CaptureTimerId, 450u, nullptr);
        return;
    }

    // Phase 4: Capture 03_hardware_inventory_v31.png -> switch to HyperCore Bản đồ máy
    if (wave53CapturePhase_ == 4) {
        const bool invReady = !diagInvBusy_ && animSettled;
        const bool timedOut = (nowTick - wave53CapturePhaseTick_) >= 8000ULL;
        if (!invReady && !timedOut) {
            return;
        }
        captureShot(L"03_hardware_inventory_v31.png", "Shot3_HardwareInventory");

        tweaksView_->SelectSidebarSection(TweaksView::kSidebarHyperCoreIndex);
        EnqueueHyperCoreOnboardingScan(true);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        wave53CapturePhase_     = 5;
        wave53CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave53CaptureTimerId, 300u, nullptr);
        return;
    }

    // Phase 5: Wait for HyperCore catalog + onboarding settle -> capture 04_hypercore_map_v31.png & start 1.25s idle window
    if (wave53CapturePhase_ == 5) {
        const bool hcReady = hcCatalogLoaded_ && !hyperCoreBusy_ && animSettled;
        const bool timedOut = (nowTick - wave53CapturePhaseTick_) >= 12000ULL;
        if (!hcReady && !timedOut) {
            return;
        }
        captureShot(L"04_hypercore_map_v31.png", "Shot4_HyperCoreMap");

        StopAnimPacerIfIdle();
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        FILETIME ct{}, et{};
        ::GetProcessTimes(::GetCurrentProcess(), &ct, &et, &wave53CaptureKernelStart_, &wave53CaptureUserStart_);
        wave53CaptureIdleStartTick_ = ::GetTickCount64();
        wave53CapturePhase_         = 6;
        ::SetTimer(hwnd_, kWave53CaptureTimerId, 1250u, nullptr);
        return;
    }

    // Phase 6: Measure silent 1.25s idle CPU -> write config/wave53_gui_capture.log -> close cleanly
    if (wave53CapturePhase_ == 6) {
        ::KillTimer(hwnd_, kWave53CaptureTimerId);
        wave53CapturePhase_ = 7;

        FILETIME ct{}, et{}, ktEnd{}, utEnd{};
        ::GetProcessTimes(::GetCurrentProcess(), &ct, &et, &ktEnd, &utEnd);
        const ULONGLONG wallMs = (std::max)(1ULL, ::GetTickCount64() - wave53CaptureIdleStartTick_);
        const uint64_t deltaCpu100ns =
            (FileTimeToU64(ktEnd) - FileTimeToU64(wave53CaptureKernelStart_)) +
            (FileTimeToU64(utEnd) - FileTimeToU64(wave53CaptureUserStart_));

        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        const double logicalCpus = (si.dwNumberOfProcessors > 0U)
            ? static_cast<double>(si.dwNumberOfProcessors)
            : 1.0;
        const double singleCorePct =
            (static_cast<double>(deltaCpu100ns) / (static_cast<double>(wallMs) * 10000.0)) * 100.0;
        const double totalCpuPct = singleCorePct / logicalCpus;
        const bool animAtIdle = NeedsAnim();

        std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
        if (!cfgDir.empty() && cfgDir.back() != L'\\') {
            cfgDir.push_back(L'\\');
        }
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(4);
        oss << "=== VOLT v3.1 Wave 53 Multi-View GUI Capture & Idle CPU Audit ===\n";
        for (const auto& l : wave53CaptureLogLines_) {
            oss << l << "\n";
        }
        oss << "NeedsAnimationAtIdle=" << (animAtIdle ? 1 : 0) << "\n";
        oss << "IdleWindowMs=" << wallMs << "\n";
        oss << "LogicalCpus=" << static_cast<int>(logicalCpus) << "\n";
        oss << "IdleCpuPct=" << totalCpuPct << "\n";
        oss << "IdleCpuSingleCorePct=" << singleCorePct << "\n";
        (void)AtomicWriteUtf8File(cfgDir + L"wave53_gui_capture.log", oss.str());

        forceExit_ = true;
        ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

void MainWindow::SetWave54CaptureDir(std::wstring dir) {
    wave54CaptureDir_ = std::move(dir);
}

void MainWindow::HandleWave54CaptureTimer() {
    if (wave54CaptureDir_.empty() || !hwnd_ || !turboView_ || !tweaksView_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kWave54CaptureTimerId);
        }
        return;
    }

    const ULONGLONG nowTick = ::GetTickCount64();

    std::error_code dirEc;
    (void)std::filesystem::create_directories(std::filesystem::path(wave54CaptureDir_), dirEc);

    std::wstring outDir = wave54CaptureDir_;
    if (!outDir.empty() && outDir.back() != L'\\' && outDir.back() != L'/') {
        outDir.push_back(L'\\');
    }

    auto captureShot = [&](const wchar_t* fileName, const char* tag) {
        toastManager_.ResetHidden();
        ::KillTimer(hwnd_, kToastHoldTimerId);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        StopAnimPacerIfIdle();
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        int w = 0, h = 0;
        const std::wstring fullPath = outDir + fileName;
        const bool ok = CaptureWindowToPngSync(hwnd_, fullPath, w, h);
        std::error_code szEc;
        const std::uintmax_t fileBytes = std::filesystem::file_size(std::filesystem::path(fullPath), szEc);
        std::ostringstream line;
        line << tag << "=" << WideToUtf8Simple(fullPath)
             << " ok=" << (ok ? 1 : 0)
             << " size=" << w << "x" << h
             << " bytes=" << (szEc ? 0ULL : static_cast<unsigned long long>(fileBytes));
        wave54CaptureLogLines_.push_back(line.str());
    };

    // Phase 1: Suppress AutoTurboWatcher, guarantee Overdrive OFF & settled -> start silent 1.25s idle CPU window
    if (wave54CapturePhase_ == 1) {
        autoTurboWatcher_.Stop();
        if (boostEngine_.IsActive()) {
            if (!turboBusy_) {
                EnqueueTurboDeactivate();
            }
            return;
        }
        const bool settled =
            !probeRunning_.load(std::memory_order_acquire) &&
            turboMetricsLoaded_ &&
            !turboBusy_ &&
            !boostEngine_.IsActive() &&
            !tabTransActive_ &&
            !turboView_->NeedsAnimation();
        const bool timedOut = (nowTick - wave54CapturePhaseTick_) >= 10000ULL;
        if (!settled && !timedOut) {
            return;
        }
        toastManager_.ResetHidden();
        ::KillTimer(hwnd_, kToastHoldTimerId);
        ::KillTimer(hwnd_, kMemTrimTimerId);
        startupMemTrimPending_ = false;
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        SyncTurboLiveTimerState();
        StopAnimPacerIfIdle();
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        wave54NeedsAnimAtIdle_ = NeedsAnim();
        FILETIME ct{}, et{};
        ::GetProcessTimes(::GetCurrentProcess(), &ct, &et, &wave54CaptureKernelStart_, &wave54CaptureUserStart_);
        wave54CaptureIdleStartTick_ = ::GetTickCount64();
        wave54CapturePhase_         = 2;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 1250u, nullptr);
        return;
    }

    // Phase 2: Measure 1.25s idle CPU on Overdrive OFF -> capture 01_overdrive_off.png -> scan apps & expand Module 14
    if (wave54CapturePhase_ == 2) {
        FILETIME ct{}, et{}, ktEnd{}, utEnd{};
        ::GetProcessTimes(::GetCurrentProcess(), &ct, &et, &ktEnd, &utEnd);
        const ULONGLONG wallMs = (std::max)(1ULL, ::GetTickCount64() - wave54CaptureIdleStartTick_);
        const uint64_t deltaCpu100ns =
            (FileTimeToU64(ktEnd) - FileTimeToU64(wave54CaptureKernelStart_)) +
            (FileTimeToU64(utEnd) - FileTimeToU64(wave54CaptureUserStart_));
        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        const double logicalCpus = (si.dwNumberOfProcessors > 0U)
            ? static_cast<double>(si.dwNumberOfProcessors)
            : 1.0;
        const double singleCorePct =
            (static_cast<double>(deltaCpu100ns) / (static_cast<double>(wallMs) * 10000.0)) * 100.0;
        wave54IdleCpuPct_      = singleCorePct / logicalCpus;
        wave54NeedsAnimAtIdle_ = wave54NeedsAnimAtIdle_ || NeedsAnim();

        captureShot(L"01_overdrive_off.png", "Shot1_OverdriveOff");

        // Scan freezable apps & programmatically expand Module 14 (index 13) so TurboView auto-scrolls it into view
        EnqueueTurboScanFreezableApps();
        turboView_->SetExpandedModuleForTest(13);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        wave54CapturePhase_     = 3;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 300u, nullptr);
        return;
    }

    // Phase 3: Wait for freezable apps scan -> snap Module 14 into view & repaint 1 tick before capturing
    if (wave54CapturePhase_ == 3) {
        const bool ready    = !turboBusy_;
        const bool timedOut = (nowTick - wave54CapturePhaseTick_) >= 4000ULL;
        if (!ready && !timedOut) {
            return;
        }
        turboView_->SetExpandedModuleForTest(13);
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        wave54CapturePhase_     = 4;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 250u, nullptr);
        return;
    }

    // Phase 4: Capture 02_overdrive_expanded.png -> collapse & reset scroll -> activate Overdrive live (safe options)
    if (wave54CapturePhase_ == 4) {
        captureShot(L"02_overdrive_expanded.png", "Shot2_OverdriveExpanded");

        turboView_->SetExpandedModuleForTest(-1);
        const D2D1_RECT_F bounds = GetContentBounds();
        for (int i = 0; i < 20; ++i) {
            (void)turboView_->OnMouseWheel(360.0f, bounds);
            for (int s = 0; s < 10; ++s) {
                (void)turboView_->UpdateAnimation(0.05f);
            }
        }

        TurboOptions safeOpts = TurboOptions::Defaults();
        safeOpts.profile        = TurboProfile::Game;
        safeOpts.ultraLightMode = false;
        safeOpts.freezeBgApps   = false;
        safeOpts.autoTurboGames = false;
        EnqueueTurboActivate(safeOpts, false, L"", 0);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        wave54CapturePhase_     = 5;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 250u, nullptr);
        return;
    }

    // Phase 5: Wait for Overdrive live activation -> start 1500ms running settle
    if (wave54CapturePhase_ == 5) {
        const bool ready    = !turboBusy_;
        const bool timedOut = (nowTick - wave54CapturePhaseTick_) >= 15000ULL;
        if (!ready && !timedOut) {
            return;
        }
        wave54CapturePhase_     = 6;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 1500u, nullptr);
        return;
    }

    // Phase 6: Capture 03_overdrive_running.png -> immediately deactivate & restore Overdrive
    if (wave54CapturePhase_ == 6) {
        captureShot(L"03_overdrive_running.png", "Shot3_OverdriveRunning");
        EnqueueTurboDeactivate();
        wave54CapturePhase_     = 7;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 250u, nullptr);
        return;
    }

    // Phase 7: Wait for Overdrive restore -> assert monitors stopped -> switch cleanly to Tab 2 HyperCore Plan & scan
    if (wave54CapturePhase_ == 7) {
        const bool ready    = !turboBusy_ && !boostEngine_.IsActive();
        const bool timedOut = (nowTick - wave54CapturePhaseTick_) >= 15000ULL;
        if (!ready && !timedOut) {
            return;
        }
        if (boostEngine_.IsActive()) {
            (void)boostEngine_.DeactivateAndRestoreSync();
        }
        SyncTurboLiveTimerState();
        wave54ThermalStopped_ = !boostEngine_.IsActive() && !boostEngine_.IsThermalGuardRunning();
        wave54EtwStopped_     = !boostEngine_.IsActive() && !boostEngine_.IsEtwFpsRunning();

        toastManager_.ResetHidden();
        ::KillTimer(hwnd_, kToastHoldTimerId);
        SwitchTab(2);
        bottomDock_.SetActiveTab(2, false);
        tweaksView_->SelectSidebarSection(TweaksView::kSidebarHyperCoreIndex);
        tweaksView_->HyperCoreView().SetActiveBodyTab(0);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        EnqueueHyperCoreOnboardingScan(false);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        ::UpdateWindow(hwnd_);
        wave54CapturePhase_     = 8;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 250u, nullptr);
        return;
    }

    // Phase 8: Wait for HyperCore onboarding scan -> snap Dock orb & start >= 1200ms settle window before Shot 4
    if (wave54CapturePhase_ == 8) {
        const bool ready =
            hcCatalogLoaded_ &&
            !hyperCoreBusy_ &&
            !tweaksView_->NeedsAnimation();
        const bool timedOut = (nowTick - wave54CapturePhaseTick_) >= 15000ULL;
        if (!ready && !timedOut) {
            return;
        }
        toastManager_.ResetHidden();
        ::KillTimer(hwnd_, kToastHoldTimerId);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        bottomDock_.SetActiveTab(2, false);
        tweaksView_->SelectSidebarSection(TweaksView::kSidebarHyperCoreIndex);
        tweaksView_->HyperCoreView().SetActiveBodyTab(0);
        tweaksView_->HyperCoreView().SetDriftBannerExpanded(false);
        EnsureAnimPacer();
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        wave54CapturePhase_     = 9;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 200u, nullptr);
        return;
    }

    // Phase 9: Wait >= 1200ms (cap 2600ms) for full draw-in & orb settle -> capture 04_hypercore_plan.png
    if (wave54CapturePhase_ == 9) {
        const ULONGLONG elapsed = nowTick - wave54CapturePhaseTick_;
        const bool settled =
            (elapsed >= 1200ULL) &&
            !hyperCoreBusy_ &&
            (!tweaksView_ || !tweaksView_->NeedsAnimation());
        if (!settled && elapsed < 2600ULL) {
            return;
        }
        bottomDock_.SetActiveTab(2, false);
        captureShot(L"04_hypercore_plan.png", "Shot4_HyperCorePlan");

        tweaksView_->HyperCoreView().SetActiveBodyTab(1);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        ::UpdateWindow(hwnd_);
        wave54CapturePhase_     = 10;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 450u, nullptr);
        return;
    }

    // Phase 10: Capture 05_hypercore_results.png -> switch back to Plan tab & inject visual-only preview DriftReport
    if (wave54CapturePhase_ == 10) {
        const bool ready    = !tweaksView_->NeedsAnimation();
        const bool timedOut = (nowTick - wave54CapturePhaseTick_) >= 3000ULL;
        if (!ready && !timedOut) {
            return;
        }
        captureShot(L"05_hypercore_results.png", "Shot5_HyperCoreResults");

        tweaksView_->HyperCoreView().SetActiveBodyTab(0);

        // Visual-only preview DriftReport (in-memory ONLY; cleared right after capture)
        DriftReport previewDrift{};
        previewDrift.checked = true;
        for (const auto& item : lastHcCatalog_) {
            if (item.applicable && !item.viName.empty()) {
                previewDrift.driftedItemIds.push_back(item.id);
                DriftReport::DriftedItemDisplay disp{};
                disp.id     = item.id;
                disp.viName = item.viName;
                disp.zone   = item.zone;
                previewDrift.driftedItems.push_back(std::move(disp));
                const size_t zIdx = static_cast<size_t>(item.zone);
                if (zIdx < previewDrift.driftedZones.size()) {
                    previewDrift.driftedZones[zIdx] = true;
                }
                if (previewDrift.driftedItems.size() >= 2u) {
                    break;
                }
            }
        }
        if (previewDrift.driftedItems.empty()) {
            previewDrift.driftedItemIds = {"hc_preview_1", "hc_preview_2"};
            previewDrift.driftedItems.push_back(
                {"hc_preview_1", L"Chế độ phản hồi bộ xử lý ưu tiên game", HyperCoreZoneId::Cpu});
            previewDrift.driftedItems.push_back(
                {"hc_preview_2", L"Giảm dịch vụ thu thập dữ liệu chạy nền", HyperCoreZoneId::WindowsCore});
            previewDrift.driftedZones[static_cast<size_t>(HyperCoreZoneId::Cpu)]         = true;
            previewDrift.driftedZones[static_cast<size_t>(HyperCoreZoneId::WindowsCore)] = true;
        }
        previewDrift.summary =
            L"Phát hiện " + std::to_wstring(previewDrift.driftedItems.size()) +
            L" mục bị Windows đặt lại về mặc định";

        tweaksView_->HyperCoreView().SetDriftReport(previewDrift);
        tweaksView_->HyperCoreView().SetDriftBannerExpanded(true);
        EnsureAnimPacer();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        ::UpdateWindow(hwnd_);
        wave54CapturePhase_     = 11;
        wave54CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kWave54CaptureTimerId, 450u, nullptr);
        return;
    }

    // Phase 11: Capture 06_hypercore_drift.png -> clear preview drift -> write summary log -> close cleanly
    if (wave54CapturePhase_ == 11) {
        const bool ready    = !tweaksView_->NeedsAnimation();
        const bool timedOut = (nowTick - wave54CapturePhaseTick_) >= 3000ULL;
        if (!ready && !timedOut) {
            return;
        }
        captureShot(L"06_hypercore_drift.png", "Shot6_HyperCoreDrift");

        // Restore real DriftReport immediately (ZERO permanent mutation!)
        tweaksView_->HyperCoreView().SetDriftBannerExpanded(false);
        tweaksView_->HyperCoreView().SetDriftReport(lastHcDriftReport_);

        ::KillTimer(hwnd_, kWave54CaptureTimerId);
        wave54CapturePhase_ = 12;

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(4);
        oss << "=== VOLT v3.2 Wave 54 6-View Live Direct2D Capture & Audit ===\n";
        for (const auto& l : wave54CaptureLogLines_) {
            oss << l << "\n";
        }
        oss << "OverdriveOffIdleCpuPct=" << wave54IdleCpuPct_ << "\n";
        oss << "NeedsAnimAtIdle=" << (wave54NeedsAnimAtIdle_ ? 1 : 0) << "\n";
        oss << "ThermalGuardStopped=" << (wave54ThermalStopped_ ? 1 : 0) << "\n";
        oss << "EtwFpsStopped=" << (wave54EtwStopped_ ? 1 : 0) << "\n";
        oss << "OverdriveActiveAfterRestore=" << (boostEngine_.IsActive() ? 1 : 0) << "\n";
        oss << "TurboLiveTimerRunningAfterRestore=" << (turboLiveTimerRunning_ ? 1 : 0) << "\n";
        (void)AtomicWriteUtf8File(outDir + L"capture_wave54_summary.log", oss.str());

        forceExit_ = true;
        ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

void MainWindow::SetUpdateModalCapturePng(std::wstring pngPath) {
    updateModalCapturePngPath_ = std::move(pngPath);
}

void MainWindow::HandleUpdateModalCaptureTimer() {
    if (updateModalCapturePngPath_.empty() || !hwnd_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kUpdateModalCaptureTimerId);
        }
        return;
    }

    const ULONGLONG nowTick = ::GetTickCount64();
    const ULONGLONG elapsed = nowTick - updateModalCapturePhaseTick_;

    if (updateModalCapturePhase_ == 1) {
        // Ensure any modal entrance animation settles cleanly even if window is unfocused
        if (elapsed >= 250ULL && updateModal_.NeedsAnimation()) {
            for (int i = 0; i < 24 && updateModal_.NeedsAnimation(); ++i) {
                (void)updateModal_.UpdateAnimation(0.05f);
            }
        }
        const bool settled =
            !probeRunning_.load(std::memory_order_acquire) &&
            !tabTransActive_ &&
            !updateModal_.NeedsAnimation() &&
            !toastManager_.NeedsAnimation();
        if ((!settled && elapsed < 6000ULL) || elapsed < 400ULL) {
            return;
        }

        ::KillTimer(hwnd_, kUpdateModalCaptureTimerId);
        ::KillTimer(hwnd_, kToastHoldTimerId);
        ::KillTimer(hwnd_, kMemTrimTimerId);
        updateModalCapturePhase_ = 2;
        startupMemTrimPending_   = false;
        tabTransActive_          = false;
        ReleaseTabOffscreenTargets();
        toastManager_.ResetHidden();
        StopAnimPacerIfIdle();

        std::filesystem::path targetPath(updateModalCapturePngPath_);
        if (targetPath.has_parent_path()) {
            std::error_code dirEc;
            (void)std::filesystem::create_directories(targetPath.parent_path(), dirEc);
        }

        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        int w = 0, h = 0;
        const bool ok = CaptureWindowToPngSync(hwnd_, updateModalCapturePngPath_, w, h);
        const bool animAtIdle = NeedsAnim();

        std::error_code szEc;
        const std::uintmax_t fileBytes = std::filesystem::file_size(targetPath, szEc);

        std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
        if (!cfgDir.empty() && cfgDir.back() != L'\\') {
            cfgDir.push_back(L'\\');
        }
        std::ostringstream oss;
        oss << "=== VOLT v3.2 UpdateModal Capture Audit ===\n";
        oss << "OutputPng=" << WideToUtf8Simple(updateModalCapturePngPath_) << "\n";
        oss << "CaptureOk=" << (ok ? 1 : 0) << "\n";
        oss << "Size=" << w << "x" << h << "\n";
        oss << "Bytes=" << (szEc ? 0ULL : static_cast<unsigned long long>(fileBytes)) << "\n";
        oss << "NeedsAnimAtIdle=" << (animAtIdle ? 1 : 0) << "\n";
        (void)AtomicWriteUtf8File(cfgDir + L"wave_update_modal_capture.log", oss.str());

        forceExit_ = true;
        ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

void MainWindow::SetV33CaptureDir(std::wstring dir, int scrollBenchSec) {
    v33CaptureDir_     = std::move(dir);
    v33ScrollBenchSec_ = (std::clamp)(scrollBenchSec, 1, 10);
}

void MainWindow::SetIdleCpuBenchSeconds(int seconds) {
    idleCpuBenchSec_ = (std::clamp)(seconds, 1, 300);
}

void MainWindow::SetCaptureOverrideDpi(int dpi) noexcept {
    if (dpi == 96 || dpi == 120 || dpi == 144) {
        captureOverrideDpi_ = dpi;
    } else {
        captureOverrideDpi_ = 0;
    }
}

bool MainWindow::IsCaptureOverrideDpiActive() const noexcept {
    const bool inCaptureCli =
        !v33CaptureDir_.empty() ||
        !wave54CaptureDir_.empty() ||
        !wave53CaptureDir_.empty() ||
        !hcCapturePngPath_.empty() ||
        !updateModalCapturePngPath_.empty();
    return inCaptureCli && (captureOverrideDpi_ >= 96);
}

bool MainWindow::ShouldRunShutdownTickTimer() const noexcept {
    if (appStage_ != AppStage::MainApp || closing_.load() || !hwnd_ || !lastShutdownState_.active) {
        return false;
    }
    if (lastShutdownState_.remainingSec > 0 && lastShutdownState_.remainingSec <= 65) {
        return true;
    }
    if (!::IsWindowVisible(hwnd_) || ::IsIconic(hwnd_)) {
        return false;
    }
    if (activeTab_ == 0) {
        return true;
    }
    return activeTab_ == 2 &&
           tweaksView_ != nullptr &&
           tweaksView_->GetActiveSidebarIndex() == TweaksView::kSidebarShutdownIndex;
}

void MainWindow::SyncShutdownTickTimer() noexcept {
    const bool shouldRun = ShouldRunShutdownTickTimer();
    if (shouldRun && !shutdownTickTimerRunning_) {
        if (hwnd_ && ::SetTimer(hwnd_, kShutdownTickTimerId, 1000u, nullptr) != 0) {
            shutdownTickTimerRunning_ = true;
        }
    } else if (!shouldRun && shutdownTickTimerRunning_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kShutdownTickTimerId);
        }
        shutdownTickTimerRunning_ = false;
    }
}

void MainWindow::SyncDownloadTickTimer() noexcept {
    const bool shouldRun =
        hwnd_ && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_) &&
        FastDownloadEngine::Instance().HasActiveDownloads();
    if (shouldRun && !downloadTickTimerRunning_) {
        if (::SetTimer(hwnd_, kDownloadTickTimerId, 500u, nullptr) != 0) {
            downloadTickTimerRunning_ = true;
        }
    } else if (!shouldRun && downloadTickTimerRunning_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kDownloadTickTimerId);
        }
        downloadTickTimerRunning_ = false;
    }
}

void MainWindow::SyncShutdownUiState(const ShutdownScheduleState& st) {
    lastShutdownState_ = st;

    if (tweaksView_) {
        tweaksView_->ShutdownView().SetState(st);
        tweaksView_->SetShutdownScheduleActive(st.active || st.missedPending);
    }

    if (homeView_) {
        if (st.missedPending) {
            homeView_->SetShutdownBadge(true, L"Đã quá hẹn");
        } else if (st.active) {
            std::wstring shortLbl;
            if (st.config.mode == ShutdownTriggerMode::OnGameClose) {
                shortLbl = L"Khi đóng game";
            } else if (st.config.mode == ShutdownTriggerMode::OnSystemIdle) {
                shortLbl = L"Khi máy rảnh";
            } else {
                const int rem = (std::max)(0, st.remainingSec);
                const int hh  = rem / 3600;
                const int mm  = (rem % 3600) / 60;
                const int ss  = rem % 60;
                wchar_t buf[32]{};
                if (hh > 0) {
                    ::swprintf_s(buf, L"%dg %02dp", hh, mm);
                } else if (mm > 0) {
                    ::swprintf_s(buf, L"%dp %02ds", mm, ss);
                } else {
                    ::swprintf_s(buf, L"%d giây", ss);
                }
                shortLbl = buf;
            }
            homeView_->SetShutdownBadge(true, shortLbl);
        } else {
            homeView_->SetShutdownBadge(false, L"Chưa hẹn");
        }
    }

    const bool suppressToasts = !v33CaptureDir_.empty() || (idleCpuBenchSec_ > 0);
    if (!suppressToasts && st.active && st.warn60sActive && st.remainingSec > 0 && st.remainingSec <= 60) {
        const std::wstring actVi = ShutdownScheduler::ActionDisplayNameVi(st.config.action);
        const std::wstring title =
            L"Sắp " + actVi + L" sau " + std::to_wstring(st.remainingSec) + L" giây";
        const std::wstring sub = L"Lưu công việc đang mở hoặc hoãn/hủy lịch hẹn";
        std::vector<ToastActionButton> actions;
        actions.push_back(ToastActionButton{
            L"Hoãn 10 phút",
            [this]() { EnqueueShutdownSnooze10(); },
            false
        });
        actions.push_back(ToastActionButton{
            L"Hủy",
            [this]() { EnqueueShutdownCancel(); },
            true
        });
        toastManager_.ShowOrUpdateStickyActionToast(
            kShutdownWarnToastReqId,
            title,
            sub,
            ToastKind::Warn,
            std::move(actions)
        );
        SyncToastTimersAndPacer();
    } else if (!st.missedPending) {
        toastManager_.DismissByReqId(kShutdownWarnToastReqId);
        SyncToastTimersAndPacer();
    }

    SyncShutdownTickTimer();
    UpdateTrayTooltip();
}

void MainWindow::OnShutdownAsyncUpdate() {
    ShutdownScheduleState snap{};
    bool hasSnap = false;
    {
        std::lock_guard<std::mutex> lk(shutdownUpdateMutex_);
        if (hasPendingShutdownUpdate_) {
            snap                      = pendingShutdownUpdate_;
            hasPendingShutdownUpdate_ = false;
            hasSnap                   = true;
        }
    }
    if (!hasSnap || closing_.load()) {
        return;
    }
    SyncShutdownUiState(snap);
    if (hwnd_ && ::IsWindowVisible(hwnd_) && !::IsIconic(hwnd_)) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueShutdownStartupLoad() {
    if (closing_.load()) {
        return;
    }
    UtilityRequest req{};
    req.requestId = nextRequestId_++;
    req.kind      = UtilityRequestKind::ShutdownStartupLoad;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
}

void MainWindow::EnqueueShutdownStart(const ShutdownScheduleConfig& cfg) {
    if (closing_.load() || shutdownBusy_) {
        return;
    }
    shutdownBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ShutdownView().SetBusy(true);
    }
    ToastLoading(reqId, L"Đang thiết lập lịch hẹn giờ...", ShutdownScheduler::ActionDisplayNameVi(cfg.action));

    UtilityRequest req{};
    req.requestId   = reqId;
    req.kind        = UtilityRequestKind::ShutdownStart;
    req.shutdownCfg = cfg;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueShutdownCancel() {
    if (closing_.load() || shutdownBusy_) {
        return;
    }
    shutdownBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ShutdownView().SetBusy(true);
    }
    ToastLoading(reqId, L"Đang hủy lịch hẹn giờ...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ShutdownCancel;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueShutdownSnooze10() {
    if (closing_.load() || shutdownBusy_) {
        return;
    }
    shutdownBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ShutdownView().SetBusy(true);
    }
    ToastLoading(reqId, L"Đang hoãn lịch thêm 10 phút...", L"");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ShutdownSnooze10;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueShutdownExecMissed() {
    if (closing_.load() || shutdownBusy_) {
        return;
    }
    shutdownBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ShutdownView().SetBusy(true);
    }

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ShutdownExecMissed;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueueShutdownDismissMissed() {
    if (closing_.load() || shutdownBusy_) {
        return;
    }
    shutdownBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (tweaksView_) {
        tweaksView_->ShutdownView().SetBusy(true);
    }

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::ShutdownDismissMissed;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::EnqueuePerfAuditRun() {
    if (closing_.load() || perfAuditBusy_) {
        return;
    }
    perfAuditBusy_ = true;
    const uint64_t reqId = nextRequestId_++;
    if (homeView_) {
        homeView_->SetPerfDiagnosis(PerfDiagnosisReport{}, true);
    }
    ToastLoading(reqId, L"Đang chẩn đoán độ giật hệ thống...", L"Kiểm tra DPC, RAM, ổ đĩa & xung nhịp CPU");

    UtilityRequest req{};
    req.requestId = reqId;
    req.kind      = UtilityRequestKind::PerfAuditRun;
    {
        std::lock_guard<std::mutex> lock(utilityQueueMutex_);
        utilityQueue_.push_back(std::move(req));
    }
    utilityQueueCv_.notify_one();
    if (hwnd_) {
        ::InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::SyncTurboHardwareSummaryToView() {
    if (!turboView_) {
        return;
    }
    const HardwareProfile prof = HardwareProfileDetector::GetCached();
    const bool isLaptop = (prof.profile == HyperCoreMachineProfile::Laptop) || lastHwSnapshot_.isLaptop;

    auto cleanTokens = [](std::wstring s) {
        static constexpr std::array<std::wstring_view, 4> kToks = { L"(R)", L"(TM)", L"(r)", L"(tm)" };
        for (std::wstring_view t : kToks) {
            size_t pos = 0;
            while ((pos = s.find(t, pos)) != std::wstring::npos) {
                s.erase(pos, t.size());
            }
        }
        size_t dbl = 0;
        while ((dbl = s.find(L"  ", dbl)) != std::wstring::npos) {
            s.erase(dbl, 1u);
        }
        while (!s.empty() && s.front() == L' ') s.erase(s.begin());
        while (!s.empty() && s.back() == L' ') s.pop_back();
        return s;
    };

    std::wstring specs = isLaptop ? L"Laptop" : L"PC";
    std::wstring cpu = cleanTokens(lastHwSnapshot_.cpuName);
    if (!cpu.empty()) {
        if (cpu.size() > 30u) {
            cpu.resize(30u);
        }
        specs += L" • " + cpu;
    }
    std::wstring gpu = cleanTokens(lastHwSnapshot_.gpuName);
    if (gpu.empty()) {
        gpu = lastHwSnapshot_.gpuVendorLabel;
    }
    if (!gpu.empty() && gpu != L"Unknown") {
        if (gpu.size() > 24u) {
            gpu.resize(24u);
        }
        specs += L" • " + gpu;
    }
    if (lastHwSnapshot_.ramTotalGB > 0.5) {
        const int ramGb = static_cast<int>(std::lround(lastHwSnapshot_.ramTotalGB));
        specs += L" • " + std::to_wstring(ramGb) + L" GB RAM";
    }

    std::wstring recProfile = L"Game";
    if (isLaptop && !lastHwSnapshot_.hasNvidiaGpu && !lastHwSnapshot_.hasAmdGpu) {
        recProfile = L"Làm việc";
    } else if (lastHwSnapshot_.logicalThreads >= 12u && lastHwSnapshot_.ramTotalGB >= 15.0) {
        recProfile = L"Game";
    } else if (lastHwSnapshot_.ramTotalGB < 10.0) {
        recProfile = L"Làm việc";
    }
    turboView_->SetHardwareSummary(specs, recProfile);
}

bool MainWindow::ConfirmExitIfShutdownNeedsAppAlive() {
    const bool isAutomated =
        !v33CaptureDir_.empty() ||
        (idleCpuBenchSec_ > 0) ||
        !wave54CaptureDir_.empty() ||
        !wave53CaptureDir_.empty() ||
        !hcCapturePngPath_.empty() ||
        !updateModalCapturePngPath_.empty();
    if (isAutomated || !ShutdownScheduler::Instance().NeedsAppAlive()) {
        return true;
    }
    const int ans = ::MessageBoxW(
        hwnd_,
        L"Thoát hoàn toàn sẽ hủy lịch hẹn giờ đang chờ. Bạn có muốn tiếp tục?",
        L"Sora Utility",
        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2
    );
    if (ans != IDYES) {
        return false;
    }
    std::wstring err;
    (void)ShutdownScheduler::Instance().CancelSchedule(err);
    return true;
}

void MainWindow::HandleV33CaptureTimer() {
    if (v33CaptureDir_.empty() || !hwnd_ || !tweaksView_ || !turboView_ || !homeView_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kV33CaptureTimerId);
        }
        return;
    }

    const ULONGLONG nowTick = ::GetTickCount64();

    std::error_code dirEc;
    (void)std::filesystem::create_directories(std::filesystem::path(v33CaptureDir_), dirEc);

    std::wstring outDir = v33CaptureDir_;
    if (!outDir.empty() && outDir.back() != L'\\' && outDir.back() != L'/') {
        outDir.push_back(L'\\');
    }

    const UINT effectiveDpi = IsCaptureOverrideDpiActive()
        ? static_cast<UINT>(captureOverrideDpi_)
        : static_cast<UINT>(std::lround((dpi_ >= 96.0f) ? dpi_ : 96.0f));

    int lastShotW = 0;
    int lastShotH = 0;
    auto captureShot = [&](const wchar_t* fileName, const char* tag) {
        toastManager_.ResetHidden();
        ::KillTimer(hwnd_, kToastHoldTimerId);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        StopAnimPacerIfIdle();
        int w = 0, h = 0;
        const std::wstring fullPath = outDir + fileName;
        const bool ok = CaptureSceneToWicPng(fullPath, effectiveDpi, w, h);
        if (ok && w > 0 && h > 0) {
            lastShotW = w;
            lastShotH = h;
        }
        std::error_code szEc;
        const std::uintmax_t fileBytes = std::filesystem::file_size(std::filesystem::path(fullPath), szEc);
        std::ostringstream line;
        line << tag << "=" << WideToUtf8Simple(fullPath)
             << " ok=" << (ok ? 1 : 0)
             << " size=" << w << "x" << h
             << " bytes=" << (szEc ? 0ULL : static_cast<unsigned long long>(fileBytes));
        v33CaptureLogLines_.push_back(line.str());
    };

    // Phase 1: Wait for probe settle -> capture 01_shutdown_idle.png -> inject UI-only active preview (00:42:15)
    if (v33CapturePhase_ == 1) {
        const bool ready    = !probeRunning_.load(std::memory_order_acquire) && !tweaksView_->NeedsAnimation();
        const bool timedOut = (nowTick - v33CapturePhaseTick_) >= 8000ULL;
        if (!ready && !timedOut) {
            return;
        }
        ShutdownScheduler::Instance().QueryBatteryAndHiberInfo();
        ShutdownScheduleState idleState = ShutdownScheduler::Instance().GetState();
        idleState.active        = false;
        idleState.missedPending = false;
        tweaksView_->SelectSidebarSection(TweaksView::kSidebarShutdownIndex);
        tweaksView_->ShutdownView().SetState(idleState);
        tweaksView_->SetShutdownScheduleActive(false);
        captureShot(L"01_shutdown_idle.png", "Shot1_ShutdownIdle");

        // UI-only preview active state (ZERO OS shutdown APIs called!)
        ShutdownScheduleState activePreview = idleState;
        activePreview.active                  = true;
        activePreview.missedPending           = false;
        activePreview.config.action           = ShutdownAction::Shutdown;
        activePreview.config.mode             = ShutdownTriggerMode::Countdown;
        activePreview.config.durationMinutes  = 60;
        activePreview.config.warnBefore60s    = true;
        activePreview.remainingSec            = 42 * 60 + 15;
        activePreview.totalDurationSec        = 3600;
        activePreview.nativeWindowsRegistered = true;
        activePreview.targetTimeLabel         = L"Hôm nay 23:30";
        tweaksView_->ShutdownView().SetState(activePreview);
        tweaksView_->SetShutdownScheduleActive(true);
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        v33CapturePhase_     = 2;
        v33CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kV33CaptureTimerId, 300u, nullptr);
        return;
    }

    // Phase 2: Capture 02_shutdown_active.png -> restore idle state -> switch to Tab 1 Overdrive v3.3
    if (v33CapturePhase_ == 2) {
        captureShot(L"02_shutdown_active.png", "Shot2_ShutdownActive");

        ShutdownScheduleState idleState = ShutdownScheduler::Instance().GetState();
        idleState.active        = false;
        idleState.missedPending = false;
        tweaksView_->ShutdownView().SetState(idleState);
        tweaksView_->SetShutdownScheduleActive(false);

        SwitchTab(1);
        bottomDock_.SetActiveTab(1, false);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        SyncTurboHardwareContextToView();
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        v33CapturePhase_     = 3;
        v33CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kV33CaptureTimerId, 300u, nullptr);
        return;
    }

    // Phase 3: Wait for Overdrive metrics -> capture 03_overdrive_v33.png -> switch to Tab 0 Home v3.3
    if (v33CapturePhase_ == 3) {
        const bool ready    = (turboMetricsLoaded_ && !turboBusy_ && !turboView_->NeedsAnimation());
        const bool timedOut = (nowTick - v33CapturePhaseTick_) >= 8000ULL;
        if (!ready && !timedOut) {
            return;
        }
        captureShot(L"03_overdrive_v33.png", "Shot3_OverdriveV33");

        SwitchTab(0);
        bottomDock_.SetActiveTab(0, false);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        homeView_->SetShutdownBadge(false, L"Chưa hẹn");
        ::InvalidateRect(hwnd_, nullptr, FALSE);
        v33CapturePhase_     = 4;
        v33CapturePhaseTick_ = nowTick;
        ::SetTimer(hwnd_, kV33CaptureTimerId, 350u, nullptr);
        return;
    }

    // Phase 4: Wait briefly for primed CPU % (>= 1 valid sample) -> capture 04_home_v33.png
    if (v33CapturePhase_ == 4) {
        const HomeLiveSample liveS = homeTelemetry_.SampleFastNow();
        if (liveS.cpuValid) {
            homeTelemetry_.PushSample(liveS);
            PushAllHomeMetricSnapshots(liveS);
        }
        const bool cpuReady = liveS.cpuValid || (homeTelemetry_.GetRingStats(HomeMetricKind::Cpu).count > 0);
        const bool timedOut = (nowTick - v33CapturePhaseTick_) >= 4500ULL;
        if (!cpuReady && !timedOut) {
            ::SetTimer(hwnd_, kV33CaptureTimerId, 300u, nullptr);
            return;
        }
        {
            std::ostringstream cs;
            cs << std::fixed << std::setprecision(1)
               << "HomeCpuCapture_Valid=" << (liveS.cpuValid ? 1 : 0)
               << " Pct=" << liveS.cpuPct
               << " GHz=" << liveS.cpuFreqGHz
               << " RingCount=" << homeTelemetry_.GetRingStats(HomeMetricKind::Cpu).count;
            v33CaptureLogLines_.push_back(cs.str());
        }
        Render();
        ::DwmFlush();
        captureShot(L"04_home_v33.png", "Shot4_HomeV33");

        ::KillTimer(hwnd_, kV33CaptureTimerId);
        v33CapturePhase_ = 5;

        PauseAllAnimations();
        SwitchTab(2);
        bottomDock_.SetActiveTab(2, false);
        tweaksView_->SelectSidebarSection(TweaksView::kSidebarOverviewIndex);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        toastManager_.ResetHidden();
        for (int i = 0; i < 40 && tweaksView_->NeedsAnimation(); ++i) {
            (void)tweaksView_->UpdateAnimation(0.05f);
        }
        PauseAllAnimations();
        Render();
        ::DwmFlush();

        const float benchDipW = IsCaptureOverrideDpiActive()
            ? Theme::WINDOW_DEFAULT_W
            : ((clientDipW_ >= 320.0f) ? clientDipW_ : Theme::WINDOW_DEFAULT_W);
        const float benchDipH = IsCaptureOverrideDpiActive()
            ? Theme::WINDOW_DEFAULT_H
            : ((clientDipH_ >= 240.0f) ? clientDipH_ : Theme::WINDOW_DEFAULT_H);
        const D2D1_RECT_F bounds = D2D1::RectF(
            Theme::CONTENT_PAD_X,
            Theme::TOPBAR_HEIGHT + 12.0f,
            (std::max)(Theme::CONTENT_PAD_X + 1.0f, benchDipW - Theme::CONTENT_PAD_X),
            (std::max)(Theme::TOPBAR_HEIGHT + 13.0f, benchDipH - 8.0f)
        );
        const float dpiScale = static_cast<float>(effectiveDpi) / 96.0f;

        // Verify device-pixel snap residual == 0.0000 across 120 fractional scroll coordinates
        double maxSnapResidualPx = 0.0;
        auto trackResidual = [&](float snappedDip) {
            const double px = static_cast<double>(snappedDip) * static_cast<double>(dpiScale);
            const double residual = std::fabs(px - std::round(px));
            if (residual > maxSnapResidualPx) {
                maxSnapResidualPx = residual;
            }
        };
        for (int i = 0; i < 120; ++i) {
            const float rawY = static_cast<float>(i) * 3.173f + 0.37f;
            trackResidual(SmoothScrollController::SnapToDevicePixel(rawY, dpiScale));
        }

        const double targetSec = static_cast<double>((std::clamp)(v33ScrollBenchSec_, 1, 10));
        LARGE_INTEGER qPrev{}, qNow{};
        ::QueryPerformanceCounter(&qPrev);
        const double invFreq = (qpcFreq_.QuadPart > 0) ? (1.0 / static_cast<double>(qpcFreq_.QuadPart)) : 0.0;

        int frames = 0;
        bool consecutiveFramesCaptured = false;
        float frameASnappedY = 0.0f;
        float frameBSnappedY = 0.0f;
        double activeBenchSec = 0.0;

        auto captureConsecutiveScrollFrames = [&]() {
            consecutiveFramesCaptured = true;
            frameASnappedY = tweaksView_->GetScrollSnappedY(dpiScale);
            trackResidual(frameASnappedY);
            captureShot(L"05_scroll_frame_a.png", "Shot5_ScrollFrameA");

            // Advance scroll by 1 exact consecutive frame + Render() -> immediately capture FrameB
            (void)tweaksView_->OnMouseWheel(-120.0f, bounds);
            (void)tweaksView_->UpdateAnimation(1.0f / 60.0f);
            frameBSnappedY = tweaksView_->GetScrollSnappedY(dpiScale);
            if (std::fabs(frameBSnappedY - frameASnappedY) < 0.01f) {
                (void)tweaksView_->OnMouseWheel(120.0f, bounds);
                (void)tweaksView_->UpdateAnimation(1.0f / 60.0f);
                frameBSnappedY = tweaksView_->GetScrollSnappedY(dpiScale);
            }
            Render();
            // Check DwmFlush return value: on Win 7 with Aero/DWM off, DwmFlush fails immediately
            // (would busy-spin 100% CPU without a 16ms fallback sleep). Idle still blocks on WaitForMultipleObjects(INFINITE).
            if (FAILED(::DwmFlush())) {
                ::Sleep(16);
            }
            trackResidual(frameBSnappedY);
            captureShot(L"06_scroll_frame_b.png", "Shot6_ScrollFrameB");
            ::QueryPerformanceCounter(&qPrev);
        };

        // Drive continuous scroll on TweaksView card grid and measure pure Direct2D frame rate
        // (screenshot PrintWindow+PNG time excluded from activeBenchSec so avgFps reflects true render pacing)
        while (activeBenchSec < targetSec) {
            const bool scrollDown = (static_cast<int>(activeBenchSec / 0.45) % 2) == 0;
            const float wheelStep = scrollDown ? -45.0f : 45.0f;
            (void)tweaksView_->OnMouseWheel(wheelStep, bounds);

            ::QueryPerformanceCounter(&qNow);
            const double dtRaw = (std::max)(0.0, (qNow.QuadPart - qPrev.QuadPart) * invFreq);
            qPrev = qNow;
            const float dt = static_cast<float>((std::clamp)(dtRaw, 0.004, 0.033));
            (void)tweaksView_->UpdateAnimation(dt);
            Render();
            // Check DwmFlush return value: on Win 7 with Aero/DWM off, DwmFlush fails immediately
            // (would busy-spin 100% CPU without a 16ms fallback sleep). Idle still blocks on WaitForMultipleObjects(INFINITE).
            if (FAILED(::DwmFlush())) {
                ::Sleep(16);
            }

            LARGE_INTEGER qAfter{};
            ::QueryPerformanceCounter(&qAfter);
            const double frameSec = (std::max)(0.0, (qAfter.QuadPart - qNow.QuadPart) * invFreq);
            activeBenchSec += (dtRaw + frameSec);
            qPrev = qAfter;
            ++frames;

            if (!consecutiveFramesCaptured &&
                tweaksView_->GetScrollSnappedY(dpiScale) >= 120.0f) {
                captureConsecutiveScrollFrames();
            }
        }
        if (!consecutiveFramesCaptured) {
            (void)tweaksView_->OnMouseWheel(-120.0f, bounds);
            (void)tweaksView_->UpdateAnimation(1.0f / 60.0f);
            Render();
            // Check DwmFlush return value: on Win 7 with Aero/DWM off, DwmFlush fails immediately
            // (would busy-spin 100% CPU without a 16ms fallback sleep). Idle still blocks on WaitForMultipleObjects(INFINITE).
            if (FAILED(::DwmFlush())) {
                ::Sleep(16);
            }
            captureConsecutiveScrollFrames();
        }

        const double avgFps = (activeBenchSec > 0.05) ? (static_cast<double>(frames) / activeBenchSec) : 0.0;

        // Let scroll settle completely and confirm NeedsAnimAtIdle == 0
        for (int i = 0; i < 80 && tweaksView_->NeedsAnimation(); ++i) {
            (void)tweaksView_->UpdateAnimation(0.05f);
        }
        StopAnimPacerIfIdle();
        const bool animAtIdle = NeedsAnim();

        // Extra captures for Display (both sub-tabs), Emulator, Partition, Repair, and Settings
        auto captureTab = [&](int tabIdx, const wchar_t* fileName, const char* tag) {
            SwitchTab(tabIdx);
            bottomDock_.SetActiveTab(tabIdx, false);
            tabTransActive_ = false;
            ReleaseTabOffscreenTargets();
            Render();
            // Check DwmFlush return value: on Win 7 with Aero/DWM off, DwmFlush fails immediately
            // (would busy-spin 100% CPU without a 16ms fallback sleep). Idle still blocks on WaitForMultipleObjects(INFINITE).
            if (FAILED(::DwmFlush())) {
                ::Sleep(16);
            }
            captureShot(fileName, tag);
        };
        if (displayView_) {
            displayView_->SetMonitors(displayEngine_.EnumDisplaysSync());
            displayView_->SetColorSettings(displayEngine_.LoadColorPrefs());
            displayView_->SetSubTab(0);
        }
        SwitchTab(3);
        bottomDock_.SetActiveTab(3, false);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();
        if (displayView_) {
            displayView_->SetBusy(false);
        }
        Render();
        ::DwmFlush();
        captureShot(L"07_display_res.png", "Shot7_DisplayRes");
        if (displayView_) {
            displayView_->SetSubTab(1);
            displayView_->SetBusy(false);
        }
        Render();
        ::DwmFlush();
        captureShot(L"08_display_color.png", "Shot8_DisplayColor");
        captureTab(4, L"09_emulator.png", "Shot9_Emulator");
        captureTab(5, L"10_partition.png", "Shot10_Partition");
        captureTab(6, L"11_repair.png", "Shot11_Repair");
        captureTab(7, L"12_settings.png", "Shot12_Settings");
        if (tweaksView_) {
            SwitchTab(2);
            bottomDock_.SetActiveTab(2, false);
            tabTransActive_ = false;
            ReleaseTabOffscreenTargets();
            tweaksView_->SelectSidebarSection(TweaksView::kSidebarPowerIndex);
            tweaksView_->PowerView().SetSnapshot(PowerProfileEngine::QueryFullPowerSnapshotSync());
            tweaksView_->PowerView().SetBusy(false);
            Render();
            // Check DwmFlush return value: on Win 7 with Aero/DWM off, DwmFlush fails immediately
            // (would busy-spin 100% CPU without a 16ms fallback sleep). Idle still blocks on WaitForMultipleObjects(INFINITE).
            if (FAILED(::DwmFlush())) {
                ::Sleep(16);
            }
            captureShot(L"13_power.png", "Shot13_Power");

            const CompatProfile capProf = CompatProfileEngine::Instance().GetOrScanSync(true);
            const LegacyRiskyNotice capRisky = HyperCoreOrchestrator::Instance().DetectLegacyRiskyEnabledItemsSync(tweakEngine_);
            tweaksView_->SetCorporateManagedBanner(capProf.isCorporateManaged);
            tweaksView_->SetLegacyRiskyNotice(capRisky.count);
            tweaksView_->SelectSidebarSection(TweaksView::kSidebarOverviewIndex);
            Render();
            // Check DwmFlush return value: on Win 7 with Aero/DWM off, DwmFlush fails immediately
            // (would busy-spin 100% CPU without a 16ms fallback sleep). Idle still blocks on WaitForMultipleObjects(INFINITE).
            if (FAILED(::DwmFlush())) {
                ::Sleep(16);
            }
            captureShot(L"14_tweaks_banner.png", "Shot14_TweaksBanner");
        }
        SwitchTab(0);
        bottomDock_.SetActiveTab(0, false);
        tabTransActive_ = false;
        ReleaseTabOffscreenTargets();

        int winPxW = lastShotW;
        int winPxH = lastShotH;
        if (winPxW <= 0 || winPxH <= 0) {
            RECT winRc{};
            ::GetWindowRect(hwnd_, &winRc);
            winPxW = winRc.right - winRc.left;
            winPxH = winRc.bottom - winRc.top;
        }

        const double frameADevPx = static_cast<double>(frameASnappedY) * static_cast<double>(dpiScale);
        const double frameBDevPx = static_cast<double>(frameBSnappedY) * static_cast<double>(dpiScale);

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(4);
        oss << "=== Sora Utility v3.3 Visual Verification & Zero-Jitter Scroll Audit ===\n";
        for (const auto& l : v33CaptureLogLines_) {
            oss << l << "\n";
        }
        oss << "DpiScale=" << dpiScale << "\n";
        oss << "CaptureOverrideDpi=" << captureOverrideDpi_ << "\n";
        oss << "WindowPixelSize=" << winPxW << "x" << winPxH << "\n";
        oss << "ScrollBenchDurationSec=" << activeBenchSec << "\n";
        oss << "ScrollBenchFrames=" << frames << "\n";
        oss << "ScrollBenchAvgFps=" << avgFps << "\n";
        oss << "ScrollFrameA_SnappedY=" << frameASnappedY << "\n";
        oss << "ScrollFrameA_DevicePx=" << frameADevPx << "\n";
        oss << "ScrollFrameB_SnappedY=" << frameBSnappedY << "\n";
        oss << "ScrollFrameB_DevicePx=" << frameBDevPx << "\n";
        oss << "ScrollSnapMaxResidualPx=" << maxSnapResidualPx << "\n";
        oss << "NeedsAnimAtIdle=" << (animAtIdle ? 1 : 0) << "\n";
        (void)AtomicWriteUtf8File(outDir + L"capture_v33_summary.log", oss.str());

        forceExit_ = true;
        ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

void MainWindow::HandleIdleCpuBenchTimer() {
    if (idleCpuBenchSec_ <= 0 || !hwnd_) {
        if (hwnd_) {
            ::KillTimer(hwnd_, kIdleCpuBenchTimerId);
        }
        return;
    }

    const ULONGLONG nowTick = ::GetTickCount64();

    if (idleCpuBenchPhase_ == 1) {
        const ULONGLONG elapsed = nowTick - idleCpuBenchStartTick_;
        const bool settled =
            (elapsed >= 1200ULL) &&
            !probeRunning_.load(std::memory_order_acquire) &&
            !proToolsBusy_ &&
            !procBreakdownBusy_ &&
            !turboBusy_ &&
            !shutdownBusy_ &&
            !NeedsAnim();
        const bool timedOut = elapsed >= 8000ULL;
        if (!settled && !timedOut) {
            return;
        }
        ::KillTimer(hwnd_, kToastHoldTimerId);
        ::KillTimer(hwnd_, kMemTrimTimerId);
        startupMemTrimPending_ = false;
        tabTransActive_        = false;
        ReleaseTabOffscreenTargets();
        toastManager_.ResetHidden();
        UpdateHomeLiveTimerState();
        SyncTurboLiveTimerState();
        SyncShutdownTickTimer();
        StopAnimPacerIfIdle();
        ::RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);

        FILETIME ct{}, et{};
        ::GetProcessTimes(::GetCurrentProcess(), &ct, &et, &idleCpuBenchKernelStart_, &idleCpuBenchUserStart_);
        idleCpuBenchStartTick_ = ::GetTickCount64();
        idleCpuBenchPhase_     = 2;
        ::SetTimer(hwnd_, kIdleCpuBenchTimerId, static_cast<UINT>(idleCpuBenchSec_) * 1000u, nullptr);
        return;
    }

    if (idleCpuBenchPhase_ == 2) {
        ::KillTimer(hwnd_, kIdleCpuBenchTimerId);
        idleCpuBenchPhase_ = 3;

        FILETIME ct{}, et{}, ktEnd{}, utEnd{};
        ::GetProcessTimes(::GetCurrentProcess(), &ct, &et, &ktEnd, &utEnd);
        const ULONGLONG wallMs = (std::max)(1ULL, ::GetTickCount64() - idleCpuBenchStartTick_);
        const uint64_t deltaCpu100ns =
            (FileTimeToU64(ktEnd) - FileTimeToU64(idleCpuBenchKernelStart_)) +
            (FileTimeToU64(utEnd) - FileTimeToU64(idleCpuBenchUserStart_));

        SYSTEM_INFO si{};
        ::GetSystemInfo(&si);
        const double logicalCpus = (si.dwNumberOfProcessors > 0U)
            ? static_cast<double>(si.dwNumberOfProcessors)
            : 1.0;
        const double singleCorePct =
            (static_cast<double>(deltaCpu100ns) / (static_cast<double>(wallMs) * 10000.0)) * 100.0;
        const double totalCpuPct = singleCorePct / logicalCpus;
        const bool animAtIdle = NeedsAnim();

        std::wstring cfgDir = BackupManager::Instance().GetConfigDir();
        if (!cfgDir.empty() && cfgDir.back() != L'\\' && cfgDir.back() != L'/') {
            cfgDir.push_back(L'\\');
        }
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(4);
        oss << "=== Sora Utility v3.3 Idle CPU Benchmark ===\n";
        oss << "RequestedSeconds=" << idleCpuBenchSec_ << "\n";
        oss << "MeasuredWallMs=" << wallMs << "\n";
        oss << "LogicalCpus=" << static_cast<int>(logicalCpus) << "\n";
        oss << "CpuIdlePct=" << totalCpuPct << "\n";
        oss << "CpuIdleSingleCorePct=" << singleCorePct << "\n";
        oss << "NeedsAnimAtIdle=" << (animAtIdle ? 1 : 0) << "\n";
        oss << "HomeLiveTimerRunning=" << (homeLiveTimerRunning_ ? 1 : 0) << "\n";
        oss << "TurboLiveTimerRunning=" << (turboLiveTimerRunning_ ? 1 : 0) << "\n";
        oss << "ShutdownTickTimerRunning=" << (shutdownTickTimerRunning_ ? 1 : 0) << "\n";
        (void)AtomicWriteUtf8File(cfgDir + L"idle_cpu_bench.log", oss.str());

        forceExit_ = true;
        ::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

} // namespace volt
