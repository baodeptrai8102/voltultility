#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace volt {

enum class DisplayScalingMode : int {
    Stretched = 0,
    AspectRatio = 1,
    NoScaling = 2
};

enum class AspectFilter : int {
    All = 0,
    Ratio16_9 = 1,
    Ratio4_3 = 2,
    Ratio16_10 = 3,
    Other = 4
};

struct DisplayModeEntry {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t refreshHz = 60;
};

struct DisplayResolutionGroup {
    uint32_t width = 0;
    uint32_t height = 0;
    AspectFilter aspect = AspectFilter::Other;
    std::vector<uint32_t> refreshRates; // Sorted ascending (min -> max), NTSC 1 Hz pairs collapsed
    uint32_t maxHz = 60;                // Highest supported refresh rate (refreshRates.back())
};

struct DisplayMonitorInfo {
    std::wstring deviceName;
    std::wstring friendlyName;
    std::wstring gpuName;
    bool isPrimary = false;
    uint32_t currentW = 0;
    uint32_t currentH = 0;
    uint32_t currentHz = 60;
    uint32_t nativeW = 0;
    uint32_t nativeH = 0;
    uint32_t nativeMaxHz = 60;
    DisplayScalingMode currentScaling = DisplayScalingMode::NoScaling;
    std::vector<DisplayResolutionGroup> resolutions;
};

struct DisplayColorSettings {
    float gamma = 1.0f;      // 0.60 .. 1.60
    float brightness = 0.0f; // -30.0 .. +30.0
    float contrast = 0.0f;   // -30.0 .. +30.0
    float colorTemp = 0.0f;  // -40.0 .. +20.0
    int presetIndex = 0;     // 0=Mặc định chuẩn, 1=Game FPS, 2=Bảo vệ mắt, 3=Phim & Ảnh (-1=Tùy chỉnh)
};

struct DisplayOpResult {
    bool success = false;
    std::wstring message;
    bool needsRollbackConfirm = false;
};

class DisplayEngine {
public:
    DisplayEngine() = default;
    ~DisplayEngine() = default;

    DisplayEngine(const DisplayEngine&) = delete;
    DisplayEngine& operator=(const DisplayEngine&) = delete;
    DisplayEngine(DisplayEngine&&) = delete;
    DisplayEngine& operator=(DisplayEngine&&) = delete;

    // Enumerates active displays via EnumDisplayDevicesW + QueryDisplayConfig (CCD EDID friendly names)
    // + EnumDisplaySettingsExW (32bpp, >= 800x600), and captures each display's original 256x3 gamma ramp once.
    std::vector<DisplayMonitorInfo> EnumDisplaysSync();

    // Tests (CDS_TEST) and applies (CDS_UPDATEREGISTRY) resolution, refresh rate, and scaling mode.
    // Saves previous DEVMODEW for mandatory 15-second rollback confirmation.
    DisplayOpResult ApplyDisplayModeSync(const std::wstring& devName,
                                         uint32_t width,
                                         uint32_t height,
                                         uint32_t hz,
                                         DisplayScalingMode scaling);

    // Restores previously saved DEVMODEW and clears pending rollback state.
    DisplayOpResult RevertDisplayModeSync();

    bool HasPendingRollback() const noexcept;
    void ConfirmKeepDisplayMode() noexcept;

    // Computes real 256x3 16-bit LUT ramp (gamma + brightness + contrast + colorTemp)
    // with anti-blackout safety floor/ceiling and applies via SetDeviceGammaRamp.
    bool ApplyColorSettingsSync(const std::wstring& devName, const DisplayColorSettings& cfg);

    // Restores the originally captured 256x3 gamma ramp (or linear identity ramp if capture failed).
    bool ResetOriginalGammaSync(const std::wstring& devName);

    static DisplayColorSettings GetPreset(int presetIndex) noexcept;
    static const wchar_t* GetPresetName(int presetIndex) noexcept;
    static AspectFilter ClassifyAspectRatio(uint32_t width, uint32_t height) noexcept;
    static DisplayColorSettings ClampColorSettings(const DisplayColorSettings& cfg) noexcept;

    // Persists display color preferences in config/display_prefs.json using atomic write + MoveFileExW.
    DisplayColorSettings LoadColorPrefs() const;
    bool SaveColorPrefsAtomic(const DisplayColorSettings& cfg) const;

private:
    using GammaRampArray = std::array<std::array<WORD, 256>, 3>;
    static_assert(sizeof(GammaRampArray) == sizeof(WORD) * 3 * 256,
                  "GammaRampArray must match Win32 WORD[3][256] memory layout");

    void CaptureOriginalGammaOnce(const std::wstring& devName);

    mutable std::mutex mutex_;
    std::unordered_map<std::wstring, GammaRampArray> originalGammaRamps_;

    std::atomic<bool> hasPendingRollback_{false};
    std::wstring prevDevName_;
    DEVMODEW prevMode_{};
};

} // namespace volt
