#include "engine/DisplayEngine.h"

#include "core/AtomicFile.h"
#include "core/BackupManager.h"
#include "core/Win32Guards.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <set>
#include <string_view>
#include <utility>

namespace volt {
namespace {

ScopedDC OpenDisplayDC(const std::wstring& devName) noexcept {
    if (!devName.empty()) {
        return ScopedDC(::CreateDCW(L"DISPLAY", devName.c_str(), nullptr, nullptr));
    }
    return ScopedDC(::CreateDCW(L"DISPLAY", nullptr, nullptr, nullptr));
}

std::wstring TrimWide(std::wstring_view input) {
    size_t start = 0;
    while (start < input.size() &&
           (input[start] == L' ' || input[start] == L'\t' || input[start] == L'\r' || input[start] == L'\n')) {
        ++start;
    }
    size_t end = input.size();
    while (end > start &&
           (input[end - 1] == L' ' || input[end - 1] == L'\t' || input[end - 1] == L'\r' || input[end - 1] == L'\n')) {
        --end;
    }
    return std::wstring(input.substr(start, end - start));
}

std::wstring NormalizeDeviceKey(std::wstring_view devName) {
    std::wstring key = TrimWide(devName);
    for (wchar_t& ch : key) {
        if (ch >= L'a' && ch <= L'z') {
            ch = static_cast<wchar_t>(ch - L'a' + L'A');
        }
    }
    return key;
}

std::wstring ResolveTargetDeviceName(const std::wstring& devName) {
    if (!devName.empty()) {
        return devName;
    }
    for (DWORD idx = 0; ; ++idx) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesW(nullptr, idx, &dd, 0)) {
            break;
        }
        if ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0 &&
            (dd.StateFlags & DISPLAY_DEVICE_ACTIVE) != 0) {
            return std::wstring(dd.DeviceName);
        }
    }
    return {};
}

DWORD ScalingModeToWin32FixedOutput(DisplayScalingMode scaling) noexcept {
    switch (scaling) {
        case DisplayScalingMode::Stretched:
            return DMDFO_STRETCH;
        case DisplayScalingMode::AspectRatio:
            return DMDFO_DEFAULT;
        case DisplayScalingMode::NoScaling:
        default:
            return DMDFO_CENTER;
    }
}

DisplayScalingMode Win32FixedOutputToScalingMode(DWORD fixedOutput) noexcept {
    switch (fixedOutput) {
        case DMDFO_STRETCH:
            return DisplayScalingMode::Stretched;
        case DMDFO_DEFAULT:
            return DisplayScalingMode::AspectRatio;
        case DMDFO_CENTER:
        default:
            return DisplayScalingMode::NoScaling;
    }
}

std::wstring DescribeDispChangeError(LONG code) {
    switch (code) {
        case DISP_CHANGE_RESTART:
            return L"Windows yêu cầu khởi động lại để áp dụng chế độ hiển thị này.";
        case DISP_CHANGE_BADMODE:
            return L"Driver màn hình không hỗ trợ tổ hợp độ phân giải và tần số quét này.";
        case DISP_CHANGE_BADFLAGS:
        case DISP_CHANGE_BADPARAM:
            return L"Tham số cấu hình hiển thị không được driver chấp nhận.";
        case DISP_CHANGE_NOTUPDATED:
            return L"Không thể lưu cài đặt hiển thị vào Registry hệ thống.";
        case DISP_CHANGE_BADDUALVIEW:
            return L"Cấu hình không tương thích với chế độ đa màn hình hiện tại.";
        case DISP_CHANGE_FAILED:
        default:
            return L"Driver đồ họa từ chối chuyển đổi chế độ màn hình (mã lỗi " +
                   std::to_wstring(code) + L").";
    }
}

// Queries active CCD paths to map GDI device names (e.g. "\\.\DISPLAY1")
// to real EDID monitor friendly names (e.g. "ASUS VG249Q").
std::unordered_map<std::wstring, std::wstring> QueryCcdFriendlyNames() {
    std::unordered_map<std::wstring, std::wstring> result;

    UINT32 pathCount = 0;
    UINT32 modeCount = 0;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;

    LONG status = ERROR_GEN_FAILURE;
    for (int attempt = 0; attempt < 4; ++attempt) {
        status = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
        if (status != ERROR_SUCCESS || pathCount == 0) {
            return result;
        }

        paths.resize(pathCount);
        modes.resize(modeCount);
        status = QueryDisplayConfig(
            QDC_ONLY_ACTIVE_PATHS,
            &pathCount,
            paths.data(),
            &modeCount,
            modes.data(),
            nullptr);
        if (status == ERROR_SUCCESS) {
            paths.resize(pathCount);
            modes.resize(modeCount);
            break;
        }
        if (status != ERROR_INSUFFICIENT_BUFFER) {
            return result;
        }
    }

    if (status != ERROR_SUCCESS) {
        return result;
    }

    for (const auto& path : paths) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME sourceName{};
        sourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        sourceName.header.size = sizeof(sourceName);
        sourceName.header.adapterId = path.sourceInfo.adapterId;
        sourceName.header.id = path.sourceInfo.id;

        if (DisplayConfigGetDeviceInfo(&sourceName.header) != ERROR_SUCCESS) {
            continue;
        }

        const std::wstring devKey = NormalizeDeviceKey(sourceName.viewGdiDeviceName);
        if (devKey.empty()) {
            continue;
        }

        DISPLAYCONFIG_TARGET_DEVICE_NAME targetName{};
        targetName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        targetName.header.size = sizeof(targetName);
        targetName.header.adapterId = path.targetInfo.adapterId;
        targetName.header.id = path.targetInfo.id;

        if (DisplayConfigGetDeviceInfo(&targetName.header) != ERROR_SUCCESS) {
            continue;
        }

        const std::wstring friendly = TrimWide(targetName.monitorFriendlyDeviceName);
        if (!friendly.empty()) {
            result.try_emplace(devKey, friendly);
        }
    }

    return result;
}

std::wstring QueryLegacyMonitorDeviceString(const wchar_t* adapterDeviceName) {
    std::wstring firstFallback;
    for (DWORD monIdx = 0; ; ++monIdx) {
        DISPLAY_DEVICEW mon{};
        mon.cb = sizeof(mon);
        if (!EnumDisplayDevicesW(adapterDeviceName, monIdx, &mon, 0)) {
            break;
        }
        const std::wstring name = TrimWide(mon.DeviceString);
        if (name.empty()) {
            continue;
        }
        if ((mon.StateFlags & DISPLAY_DEVICE_ACTIVE) != 0) {
            return name;
        }
        if (firstFallback.empty()) {
            firstFallback = name;
        }
    }
    return firstFallback;
}

// Collapses 1 Hz NTSC fractional twins (e.g. 29/30 -> 30, 59/60 -> 60, 119/120 -> 120,
// 143/144 -> 144, 164/165 -> 165, 239/240 -> 240) while preserving all genuine distinct
// hardware rates (e.g. 48, 50, 60, 75, 120, 144, 165, 240) in ascending order (min -> max).
std::vector<uint32_t> DeduplicateAndSortRefreshRatesAsc(const std::set<uint32_t>& rawRates) {
    std::vector<uint32_t> out;
    out.reserve(rawRates.size());
    for (uint32_t hz : rawRates) {
        if (rawRates.find(hz + 1U) != rawRates.end()) {
            continue;
        }
        out.push_back(hz);
    }
    return out;
}

void CollectDisplayModesWithFlags(const wchar_t* deviceName,
                                  DWORD flags,
                                  std::map<std::pair<uint32_t, uint32_t>, std::set<uint32_t>>& outMap) {
    for (DWORD modeIdx = 0; ; ++modeIdx) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsExW(deviceName, modeIdx, &dm, flags) == FALSE) {
            break;
        }
        if (dm.dmBitsPerPel != 32) {
            continue;
        }
        if (dm.dmPelsWidth < 800 || dm.dmPelsHeight < 600) {
            continue;
        }
        if ((dm.dmFields & DM_DISPLAYFLAGS) != 0 && (dm.dmDisplayFlags & DM_INTERLACED) != 0) {
            continue;
        }
        if (dm.dmDisplayFrequency < 24 || dm.dmDisplayFrequency > 1000) {
            continue;
        }
        outMap[{dm.dmPelsWidth, dm.dmPelsHeight}].insert(dm.dmDisplayFrequency);
    }
}

bool ValidateModeWithCdsTest(const wchar_t* deviceName, uint32_t w, uint32_t h, uint32_t hz) noexcept {
    DEVMODEW testDm{};
    testDm.dmSize = sizeof(testDm);
    testDm.dmBitsPerPel = 32;
    testDm.dmPelsWidth = w;
    testDm.dmPelsHeight = h;
    testDm.dmDisplayFrequency = hz;
    testDm.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    return ChangeDisplaySettingsExW(deviceName, &testDm, nullptr, CDS_TEST, nullptr) == DISP_CHANGE_SUCCESSFUL;
}

// Locale-independent float formatter using std::to_chars (always uses '.' decimal).
std::string FormatFixedFloat(float value, int precision) {
    char buf[64] = {};
    const auto res = std::to_chars(
        buf,
        buf + sizeof(buf),
        static_cast<double>(value),
        std::chars_format::fixed,
        precision);
    if (res.ec != std::errc{}) {
        return "0.0";
    }
    return std::string(buf, static_cast<size_t>(res.ptr - buf));
}

// Minimal self-contained JSON reader for config/display_prefs.json.
class SimpleJsonCursor {
public:
    explicit SimpleJsonCursor(std::string_view text) noexcept : text_(text) {}

    void SkipWs() noexcept {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool AtEnd() noexcept {
        SkipWs();
        return pos_ >= text_.size();
    }

    bool Consume(char ch) noexcept {
        SkipWs();
        if (pos_ < text_.size() && text_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool ParseString(std::string& out) {
        out.clear();
        SkipWs();
        if (pos_ >= text_.size() || text_[pos_] != '"') {
            return false;
        }
        ++pos_;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= text_.size()) {
                    return false;
                }
                const char esc = text_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(esc); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseDouble(double& out) noexcept {
        SkipWs();
        if (pos_ >= text_.size()) {
            return false;
        }
        const char* begin = text_.data() + pos_;
        const char* end = text_.data() + text_.size();
        double val = 0.0;
        const auto res = std::from_chars(begin, end, val);
        if (res.ec != std::errc{} || !std::isfinite(val)) {
            return false;
        }
        pos_ = static_cast<size_t>(res.ptr - text_.data());
        out = val;
        return true;
    }

    bool ParseInt(int& out) noexcept {
        SkipWs();
        if (pos_ >= text_.size()) {
            return false;
        }
        const char* begin = text_.data() + pos_;
        const char* end = text_.data() + text_.size();
        int val = 0;
        const auto res = std::from_chars(begin, end, val);
        if (res.ec != std::errc{}) {
            return false;
        }
        pos_ = static_cast<size_t>(res.ptr - text_.data());
        out = val;
        return true;
    }

    bool SkipValue() {
        SkipWs();
        if (pos_ >= text_.size()) {
            return false;
        }
        const char c = text_[pos_];
        if (c == '"') {
            std::string dummy;
            return ParseString(dummy);
        }
        if (c == '{') {
            ++pos_;
            if (Consume('}')) {
                return true;
            }
            for (;;) {
                std::string k;
                if (!ParseString(k) || !Consume(':') || !SkipValue()) {
                    return false;
                }
                if (Consume(',')) {
                    continue;
                }
                return Consume('}');
            }
        }
        if (c == '[') {
            ++pos_;
            if (Consume(']')) {
                return true;
            }
            for (;;) {
                if (!SkipValue()) {
                    return false;
                }
                if (Consume(',')) {
                    continue;
                }
                return Consume(']');
            }
        }
        // Primitive token (number, true, false, null)
        const size_t start = pos_;
        while (pos_ < text_.size()) {
            const char ch = text_[pos_];
            if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                break;
            }
            ++pos_;
        }
        return pos_ > start;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;
};

} // namespace

AspectFilter DisplayEngine::ClassifyAspectRatio(uint32_t width, uint32_t height) noexcept {
    if (width == 0 || height == 0) {
        return AspectFilter::Other;
    }
    const double ratio = static_cast<double>(width) / static_cast<double>(height);
    constexpr double kTol = 0.035;
    if (std::fabs(ratio - (16.0 / 9.0)) <= kTol) {
        return AspectFilter::Ratio16_9;
    }
    if (std::fabs(ratio - (4.0 / 3.0)) <= kTol) {
        return AspectFilter::Ratio4_3;
    }
    if (std::fabs(ratio - (16.0 / 10.0)) <= kTol) {
        return AspectFilter::Ratio16_10;
    }
    return AspectFilter::Other;
}

DisplayColorSettings DisplayEngine::ClampColorSettings(const DisplayColorSettings& cfg) noexcept {
    DisplayColorSettings out = cfg;
    if (!std::isfinite(out.gamma)) {
        out.gamma = 1.0f;
    }
    if (!std::isfinite(out.brightness)) {
        out.brightness = 0.0f;
    }
    if (!std::isfinite(out.contrast)) {
        out.contrast = 0.0f;
    }
    if (!std::isfinite(out.colorTemp)) {
        out.colorTemp = 0.0f;
    }
    out.gamma = std::clamp(out.gamma, 0.60f, 1.60f);
    out.brightness = std::clamp(out.brightness, -30.0f, 30.0f);
    out.contrast = std::clamp(out.contrast, -30.0f, 30.0f);
    out.colorTemp = std::clamp(out.colorTemp, -40.0f, 20.0f);
    if (out.presetIndex < -1 || out.presetIndex > 3) {
        out.presetIndex = 0;
    }
    return out;
}

DisplayColorSettings DisplayEngine::GetPreset(int presetIndex) noexcept {
    DisplayColorSettings s{};
    switch (presetIndex) {
        case 1: // Game FPS: nâng gamma vùng tối + tăng tương phản sắc nét
            s.gamma = 1.22f;
            s.brightness = 4.0f;
            s.contrast = 12.0f;
            s.colorTemp = 6.0f;
            s.presetIndex = 1;
            break;
        case 2: // Bảo vệ mắt: giảm ánh sáng xanh ấm dịu, giảm chói nhẹ
            s.gamma = 0.96f;
            s.brightness = -4.0f;
            s.contrast = -4.0f;
            s.colorTemp = -32.0f;
            s.presetIndex = 2;
            break;
        case 3: // Phim & Ảnh: chiều sâu màu đậm, tương phản điện ảnh
            s.gamma = 0.92f;
            s.brightness = 0.0f;
            s.contrast = 10.0f;
            s.colorTemp = -4.0f;
            s.presetIndex = 3;
            break;
        case 0: // Mặc định chuẩn
        default:
            s.gamma = 1.0f;
            s.brightness = 0.0f;
            s.contrast = 0.0f;
            s.colorTemp = 0.0f;
            s.presetIndex = 0;
            break;
    }
    return s;
}

const wchar_t* DisplayEngine::GetPresetName(int presetIndex) noexcept {
    switch (presetIndex) {
        case 0: return L"Mặc định chuẩn";
        case 1: return L"Game FPS";
        case 2: return L"Bảo vệ mắt";
        case 3: return L"Phim & Ảnh";
        default: return L"Tùy chỉnh";
    }
}

void DisplayEngine::CaptureOriginalGammaOnce(const std::wstring& devName) {
    const std::wstring key = NormalizeDeviceKey(devName);
    if (key.empty()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (originalGammaRamps_.find(key) != originalGammaRamps_.end()) {
            return; // Never overwrite the originally captured gamma ramp!
        }
    }

    ScopedDC dc = OpenDisplayDC(devName);
    if (!dc) {
        return;
    }

    GammaRampArray captured{};
    if (GetDeviceGammaRamp(dc.Get(), captured.data()) == FALSE) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    originalGammaRamps_.try_emplace(key, captured);
}

std::vector<DisplayMonitorInfo> DisplayEngine::EnumDisplaysSync() {
    std::vector<DisplayMonitorInfo> monitors;
    const auto ccdNames = QueryCcdFriendlyNames();

    for (DWORD adapterIdx = 0; ; ++adapterIdx) {
        DISPLAY_DEVICEW adapter{};
        adapter.cb = sizeof(adapter);
        if (!EnumDisplayDevicesW(nullptr, adapterIdx, &adapter, 0)) {
            break;
        }

        if ((adapter.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER) != 0) {
            continue;
        }
        if ((adapter.StateFlags & DISPLAY_DEVICE_ACTIVE) == 0 &&
            (adapter.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) == 0) {
            continue;
        }

        DisplayMonitorInfo info{};
        info.deviceName = TrimWide(adapter.DeviceName);
        if (info.deviceName.empty()) {
            continue;
        }
        info.gpuName = TrimWide(adapter.DeviceString);
        info.isPrimary = (adapter.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0;

        // Resolve real monitor friendly name: CCD EDID target name -> monitor DeviceString -> adapter DeviceString
        const std::wstring devKey = NormalizeDeviceKey(info.deviceName);
        if (const auto it = ccdNames.find(devKey); it != ccdNames.end() && !it->second.empty()) {
            info.friendlyName = it->second;
        } else {
            info.friendlyName = QueryLegacyMonitorDeviceString(info.deviceName.c_str());
        }
        if (info.friendlyName.empty()) {
            info.friendlyName = !info.gpuName.empty() ? info.gpuName : info.deviceName;
        }

        // Query current display settings
        DEVMODEW curMode{};
        curMode.dmSize = sizeof(curMode);
        if (EnumDisplaySettingsExW(info.deviceName.c_str(), ENUM_CURRENT_SETTINGS, &curMode, 0) != FALSE) {
            info.currentW = curMode.dmPelsWidth;
            info.currentH = curMode.dmPelsHeight;
            info.currentHz = (curMode.dmDisplayFrequency >= 24 && curMode.dmDisplayFrequency <= 1000)
                                 ? curMode.dmDisplayFrequency
                                 : ((curMode.dmDisplayFrequency == 23) ? 24U : 60U);
            if ((curMode.dmFields & DM_DISPLAYFIXEDOUTPUT) != 0) {
                info.currentScaling = Win32FixedOutputToScalingMode(curMode.dmDisplayFixedOutput);
            } else {
                info.currentScaling = DisplayScalingMode::NoScaling;
            }
        }

        // Enumerate ALL real hardware non-interlaced 32bpp modes (>= 800x600, >= 24 Hz):
        // Start with EDID-validated modes (flags = 0), then cross-check EDS_RAWMODE for any
        // legitimate lower hardware refresh rates (e.g. 48 Hz / 50 Hz) that pass CDS_TEST.
        std::map<std::pair<uint32_t, uint32_t>, std::set<uint32_t>> modeMap;
        CollectDisplayModesWithFlags(info.deviceName.c_str(), 0, modeMap);

        std::map<std::pair<uint32_t, uint32_t>, std::set<uint32_t>> rawModeMap;
        CollectDisplayModesWithFlags(info.deviceName.c_str(), EDS_RAWMODE, rawModeMap);

        if (modeMap.empty()) {
            for (const auto& [resPair, rawHzSet] : rawModeMap) {
                for (uint32_t hz : rawHzSet) {
                    if (ValidateModeWithCdsTest(info.deviceName.c_str(), resPair.first, resPair.second, hz)) {
                        modeMap[resPair].insert(hz);
                    }
                }
            }
        } else {
            for (const auto& [resPair, rawHzSet] : rawModeMap) {
                const auto stdIt = modeMap.find(resPair);
                if (stdIt == modeMap.end() || stdIt->second.empty()) {
                    continue;
                }
                const uint32_t maxStdHz = *stdIt->second.rbegin();
                for (uint32_t hz : rawHzSet) {
                    if (hz < maxStdHz &&
                        stdIt->second.find(hz) == stdIt->second.end() &&
                        stdIt->second.find(hz + 1U) == stdIt->second.end() &&
                        ValidateModeWithCdsTest(info.deviceName.c_str(), resPair.first, resPair.second, hz)) {
                        stdIt->second.insert(hz);
                    }
                }
            }
        }

        // Ensure currently active mode is always represented before NTSC 1 Hz deduplication
        if (info.currentW >= 800 && info.currentH >= 600 && info.currentHz >= 24 && info.currentHz <= 1000) {
            modeMap[{info.currentW, info.currentH}].insert(info.currentHz);
        }

        info.resolutions.reserve(modeMap.size());
        for (const auto& [resPair, hzSet] : modeMap) {
            DisplayResolutionGroup group{};
            group.width = resPair.first;
            group.height = resPair.second;
            group.aspect = ClassifyAspectRatio(group.width, group.height);
            group.refreshRates = DeduplicateAndSortRefreshRatesAsc(hzSet); // Ascending: min -> max
            group.maxHz = !group.refreshRates.empty() ? group.refreshRates.back() : 60U;
            info.resolutions.push_back(std::move(group));
        }

        // Sort resolution groups descending by total pixel area, then width, then height
        std::sort(info.resolutions.begin(), info.resolutions.end(),
                  [](const DisplayResolutionGroup& a, const DisplayResolutionGroup& b) {
                      const uint64_t areaA = static_cast<uint64_t>(a.width) * static_cast<uint64_t>(a.height);
                      const uint64_t areaB = static_cast<uint64_t>(b.width) * static_cast<uint64_t>(b.height);
                      if (areaA != areaB) {
                          return areaA > areaB;
                      }
                      if (a.width != b.width) {
                          return a.width > b.width;
                      }
                      return a.height > b.height;
                  });

        // Normalize currentHz against the active resolution's deduplicated rates
        // (e.g. 59 -> 60 when 59/60 NTSC pair collapsed to 60) so active indicator matches exact pill.
        if (const auto curIt = std::find_if(
                info.resolutions.begin(),
                info.resolutions.end(),
                [&](const DisplayResolutionGroup& g) {
                    return g.width == info.currentW && g.height == info.currentH;
                });
            curIt != info.resolutions.end() && !curIt->refreshRates.empty()) {
            const auto& rates = curIt->refreshRates;
            if (std::find(rates.begin(), rates.end(), info.currentHz) == rates.end()) {
                if (std::find(rates.begin(), rates.end(), info.currentHz + 1U) != rates.end()) {
                    info.currentHz += 1U;
                } else if (info.currentHz > 1U &&
                           std::find(rates.begin(), rates.end(), info.currentHz - 1U) != rates.end()) {
                    info.currentHz -= 1U;
                }
            }
        }

        if (!info.resolutions.empty()) {
            info.nativeW = info.resolutions.front().width;
            info.nativeH = info.resolutions.front().height;
            info.nativeMaxHz = !info.resolutions.front().refreshRates.empty()
                                   ? info.resolutions.front().maxHz
                                   : info.currentHz;
        } else {
            info.nativeW = info.currentW;
            info.nativeH = info.currentH;
            info.nativeMaxHz = info.currentHz;
        }

        // Capture original 256x3 gamma ramp once per display (immutable after first capture)
        CaptureOriginalGammaOnce(info.deviceName);

        monitors.push_back(std::move(info));
    }

    // Place primary display first, then order deterministically by deviceName
    std::sort(monitors.begin(), monitors.end(),
              [](const DisplayMonitorInfo& a, const DisplayMonitorInfo& b) {
                  if (a.isPrimary != b.isPrimary) {
                      return a.isPrimary;
                  }
                  return a.deviceName < b.deviceName;
              });

    return monitors;
}

DisplayOpResult DisplayEngine::ApplyDisplayModeSync(const std::wstring& devName,
                                                    uint32_t width,
                                                    uint32_t height,
                                                    uint32_t hz,
                                                    DisplayScalingMode scaling) {
    DisplayOpResult result{};
    const std::wstring targetDev = ResolveTargetDeviceName(devName);
    if (targetDev.empty()) {
        result.message = L"Không tìm thấy thiết bị màn hình hợp lệ.";
        return result;
    }
    if (width < 800 || height < 600 || hz < 24 || hz > 1000) {
        result.message = L"Thông số độ phân giải hoặc tần số quét nằm ngoài phạm vi an toàn.";
        return result;
    }

    DEVMODEW currentMode{};
    currentMode.dmSize = sizeof(currentMode);
    if (EnumDisplaySettingsExW(targetDev.c_str(), ENUM_CURRENT_SETTINGS, &currentMode, 0) == FALSE) {
        const DWORD err = GetLastError();
        BackupManager::Instance().LogError(
            "display_apply_mode",
            "EnumDisplaySettingsExW(ENUM_CURRENT_SETTINGS)",
            err,
            WideToUtf8(targetDev));
        result.message = L"Không thể đọc cấu hình màn hình hiện tại để sao lưu hoàn tác.";
        return result;
    }

    DEVMODEW targetMode{};
    targetMode.dmSize = sizeof(targetMode);
    targetMode.dmPelsWidth = width;
    targetMode.dmPelsHeight = height;
    targetMode.dmDisplayFrequency = hz;
    targetMode.dmDisplayFixedOutput = ScalingModeToWin32FixedOutput(scaling);
    targetMode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_DISPLAYFIXEDOUTPUT;

    bool droppedFixedOutput = false;
    LONG testStatus = ChangeDisplaySettingsExW(targetDev.c_str(), &targetMode, nullptr, CDS_TEST, nullptr);
    if (testStatus != DISP_CHANGE_SUCCESSFUL) {
        // Many native/panel drivers reject DM_DISPLAYFIXEDOUTPUT when resolution matches native panel;
        // retry CDS_TEST without DM_DISPLAYFIXEDOUTPUT before failing.
        targetMode.dmFields &= ~DM_DISPLAYFIXEDOUTPUT;
        targetMode.dmDisplayFixedOutput = 0;
        droppedFixedOutput = true;
        testStatus = ChangeDisplaySettingsExW(targetDev.c_str(), &targetMode, nullptr, CDS_TEST, nullptr);
    }

    if (testStatus != DISP_CHANGE_SUCCESSFUL) {
        BackupManager::Instance().LogError(
            "display_apply_mode",
            "ChangeDisplaySettingsExW(CDS_TEST)",
            static_cast<DWORD>(testStatus),
            WideToUtf8(targetDev) + " " + std::to_string(width) + "x" +
                std::to_string(height) + "@" + std::to_string(hz) + "Hz");
        result.message = DescribeDispChangeError(testStatus);
        return result;
    }

    const LONG applyStatus = ChangeDisplaySettingsExW(
        targetDev.c_str(),
        &targetMode,
        nullptr,
        CDS_UPDATEREGISTRY,
        nullptr);
    if (applyStatus != DISP_CHANGE_SUCCESSFUL) {
        BackupManager::Instance().LogError(
            "display_apply_mode",
            "ChangeDisplaySettingsExW(CDS_UPDATEREGISTRY)",
            static_cast<DWORD>(applyStatus),
            WideToUtf8(targetDev) + " " + std::to_string(width) + "x" +
                std::to_string(height) + "@" + std::to_string(hz) + "Hz");
        result.message = DescribeDispChangeError(applyStatus);
        return result;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Preserve the last confirmed mode if a rollback is already pending on the same display
        if (!hasPendingRollback_.load(std::memory_order_acquire) ||
            NormalizeDeviceKey(prevDevName_) != NormalizeDeviceKey(targetDev)) {
            prevDevName_ = targetDev;
            prevMode_ = currentMode;
            prevMode_.dmSize = sizeof(DEVMODEW);
            prevMode_.dmDriverExtra = 0;
        }
        hasPendingRollback_.store(true, std::memory_order_release);
    }

    BackupManager::Instance().RecordChange(
        "display_apply_mode",
        "Display",
        WideToUtf8(targetDev) + " -> " + std::to_string(width) + "x" +
            std::to_string(height) + " @ " + std::to_string(hz) + "Hz",
        true);

    result.success = true;
    result.needsRollbackConfirm = true;
    result.message = L"Đã chuyển sang " + std::to_wstring(width) + L"×" +
                     std::to_wstring(height) + L" @ " + std::to_wstring(hz) + L" Hz.";
    if (droppedFixedOutput) {
        result.message += L" (Driver tấm nền giữ mặc định chế độ co giãn gốc.)";
    }
    return result;
}

DisplayOpResult DisplayEngine::RevertDisplayModeSync() {
    DisplayOpResult result{};
    std::wstring devName;
    DEVMODEW savedMode{};
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!hasPendingRollback_.load(std::memory_order_acquire) || prevDevName_.empty()) {
            result.message = L"Không có cài đặt màn hình trước đó để hoàn tác.";
            return result;
        }
        devName = prevDevName_;
        savedMode = prevMode_;
    }

    DEVMODEW restoreMode{};
    restoreMode.dmSize = sizeof(restoreMode);
    restoreMode.dmPelsWidth = savedMode.dmPelsWidth;
    restoreMode.dmPelsHeight = savedMode.dmPelsHeight;
    restoreMode.dmDisplayFrequency = savedMode.dmDisplayFrequency;
    restoreMode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY;
    if ((savedMode.dmFields & DM_DISPLAYFIXEDOUTPUT) != 0) {
        restoreMode.dmDisplayFixedOutput = savedMode.dmDisplayFixedOutput;
        restoreMode.dmFields |= DM_DISPLAYFIXEDOUTPUT;
    }

    LONG status = ChangeDisplaySettingsExW(
        devName.c_str(),
        &restoreMode,
        nullptr,
        CDS_UPDATEREGISTRY,
        nullptr);

    if (status != DISP_CHANGE_SUCCESSFUL && (restoreMode.dmFields & DM_DISPLAYFIXEDOUTPUT) != 0) {
        restoreMode.dmFields &= ~DM_DISPLAYFIXEDOUTPUT;
        restoreMode.dmDisplayFixedOutput = 0;
        status = ChangeDisplaySettingsExW(
            devName.c_str(),
            &restoreMode,
            nullptr,
            CDS_UPDATEREGISTRY,
            nullptr);
    }

    if (status != DISP_CHANGE_SUCCESSFUL) {
        // Emergency fallback: restore resolution letting driver pick its default refresh rate
        restoreMode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
        status = ChangeDisplaySettingsExW(
            devName.c_str(),
            &restoreMode,
            nullptr,
            CDS_UPDATEREGISTRY,
            nullptr);
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        hasPendingRollback_.store(false, std::memory_order_release);
        prevDevName_.clear();
        prevMode_ = {};
    }

    const bool ok = (status == DISP_CHANGE_SUCCESSFUL);
    BackupManager::Instance().RecordChange(
        "display_revert_mode",
        "Display",
        WideToUtf8(devName) + " -> " + std::to_string(savedMode.dmPelsWidth) + "x" +
            std::to_string(savedMode.dmPelsHeight) + " @ " + std::to_string(savedMode.dmDisplayFrequency) + "Hz",
        ok);

    if (!ok) {
        BackupManager::Instance().LogError(
            "display_revert_mode",
            "ChangeDisplaySettingsExW(CDS_UPDATEREGISTRY)",
            static_cast<DWORD>(status),
            WideToUtf8(devName));
        result.message = DescribeDispChangeError(status);
        return result;
    }

    result.success = true;
    result.needsRollbackConfirm = false;
    result.message = L"Đã hoàn tác về " + std::to_wstring(savedMode.dmPelsWidth) + L"×" +
                     std::to_wstring(savedMode.dmPelsHeight) + L" @ " +
                     std::to_wstring(savedMode.dmDisplayFrequency) + L" Hz.";
    return result;
}

bool DisplayEngine::HasPendingRollback() const noexcept {
    return hasPendingRollback_.load(std::memory_order_acquire);
}

void DisplayEngine::ConfirmKeepDisplayMode() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    hasPendingRollback_.store(false, std::memory_order_release);
    prevDevName_.clear();
    prevMode_ = {};
}

bool DisplayEngine::ApplyColorSettingsSync(const std::wstring& devName, const DisplayColorSettings& cfg) {
    const std::wstring targetDev = ResolveTargetDeviceName(devName);
    if (!targetDev.empty()) {
        // Guarantee original ramp is captured once before our first modification
        CaptureOriginalGammaOnce(targetDev);
    }

    const DisplayColorSettings c = ClampColorSettings(cfg);

    const double gammaInv = 1.0 / static_cast<double>(c.gamma);
    const double contrastScale = 1.0 + (static_cast<double>(c.contrast) / 100.0);       // [0.70 .. 1.30]
    const double brightnessShift = (static_cast<double>(c.brightness) / 100.0) * 0.65; // [-0.195 .. +0.195]

    double rMul = 1.0;
    double gMul = 1.0;
    double bMul = 1.0;
    if (c.colorTemp < 0.0f) {
        // Warm blue-light reduction: at -40 -> R*1.04, G*0.92, B*0.72
        const double t = static_cast<double>(-c.colorTemp) / 40.0;
        rMul = 1.0 + 0.04 * t;
        gMul = 1.0 - 0.08 * t;
        bMul = 1.0 - 0.28 * t;
    } else if (c.colorTemp > 0.0f) {
        // Cool crisp tint: at +20 -> R*0.94, G*1.00, B*1.06
        const double t = static_cast<double>(c.colorTemp) / 20.0;
        rMul = 1.0 - 0.06 * t;
        gMul = 1.0;
        bMul = 1.0 + 0.06 * t;
    }

    GammaRampArray ramp{};
    const double channelMuls[3] = {rMul, gMul, bMul};

    for (size_t i = 0; i < 256; ++i) {
        const double x = static_cast<double>(i) / 255.0;
        const double gammaMapped = (i == 0) ? 0.0 : std::pow(x, gammaInv);
        const double baseVal = (gammaMapped - 0.5) * contrastScale + 0.5 + brightnessShift;

        // Smooth anti-blackout floor & anti-whiteout ceiling:
        // Zero distortion across neutral/normal gamma curves, while guaranteeing
        // ramp[255] >= 15% and ramp[0] <= 85% so the display can never go completely black.
        const double safeFloor = 0.15 * x * x;
        const double safeCeil = 1.0 - 0.15 * (1.0 - x) * (1.0 - x);

        for (size_t ch = 0; ch < 3; ++ch) {
            const double scaled = std::clamp(baseVal * channelMuls[ch], safeFloor, safeCeil);
            const long rawWord = std::lround(std::clamp(scaled, 0.0, 1.0) * 65535.0);
            ramp[ch][i] = static_cast<WORD>(std::clamp(rawWord, 0L, 65535L));
        }
    }

    ScopedDC dc = OpenDisplayDC(targetDev);
    if (!dc) {
        const DWORD err = GetLastError();
        BackupManager::Instance().LogError(
            "display_apply_color",
            "CreateDCW",
            err,
            WideToUtf8(targetDev));
        return false;
    }

    if (SetDeviceGammaRamp(dc.Get(), ramp.data()) == FALSE) {
        const DWORD err = GetLastError();
        BackupManager::Instance().LogError(
            "display_apply_color",
            "SetDeviceGammaRamp",
            err,
            WideToUtf8(targetDev));
        return false;
    }

    return true;
}

bool DisplayEngine::ResetOriginalGammaSync(const std::wstring& devName) {
    const std::wstring targetDev = ResolveTargetDeviceName(devName);
    const std::wstring key = NormalizeDeviceKey(targetDev);

    GammaRampArray ramp{};
    bool hasCaptured = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (const auto it = originalGammaRamps_.find(key); it != originalGammaRamps_.end()) {
            ramp = it->second;
            hasCaptured = true;
        }
    }

    if (!hasCaptured) {
        // Fallback linear identity ramp [0 .. 65535]
        for (size_t i = 0; i < 256; ++i) {
            const WORD val = static_cast<WORD>(i * 257U);
            ramp[0][i] = val;
            ramp[1][i] = val;
            ramp[2][i] = val;
        }
    }

    ScopedDC dc = OpenDisplayDC(targetDev);
    if (!dc) {
        const DWORD err = GetLastError();
        BackupManager::Instance().LogError(
            "display_reset_gamma",
            "CreateDCW",
            err,
            WideToUtf8(targetDev));
        return false;
    }

    if (SetDeviceGammaRamp(dc.Get(), ramp.data()) == FALSE) {
        const DWORD err = GetLastError();
        BackupManager::Instance().LogError(
            "display_reset_gamma",
            "SetDeviceGammaRamp",
            err,
            WideToUtf8(targetDev));
        return false;
    }

    return true;
}

DisplayColorSettings DisplayEngine::LoadColorPrefs() const {
    DisplayColorSettings prefs{};
    const std::wstring path = BackupManager::Instance().GetConfigDir() + L"\\display_prefs.json";

    const auto contentOpt = ReadUtf8FileSafe(path);
    if (!contentOpt.has_value()) {
        return prefs; // File does not exist yet
    }
    const std::string& content = *contentOpt;

    auto quarantineAndDefault = [&](const char* reason) -> DisplayColorSettings {
        QuarantineCorruptFile(
            path,
            BackupManager::Instance().GetErrorsLogPath(),
            "DisplayEngine",
            reason);
        return DisplayColorSettings{};
    };

    if (content.empty()) {
        return quarantineAndDefault("Empty display_prefs.json");
    }

    SimpleJsonCursor cur(content);
    if (!cur.Consume('{')) {
        return quarantineAndDefault("Malformed display_prefs.json: expected '{'");
    }
    if (cur.Consume('}')) {
        if (!cur.AtEnd()) {
            return quarantineAndDefault("Malformed display_prefs.json: trailing data after '}'");
        }
        return prefs;
    }

    bool valid = false;
    for (;;) {
        std::string key;
        if (!cur.ParseString(key) || !cur.Consume(':')) {
            break;
        }

        if (key == "gamma") {
            double v = 1.0;
            if (!cur.ParseDouble(v)) {
                break;
            }
            prefs.gamma = static_cast<float>(v);
        } else if (key == "brightness") {
            double v = 0.0;
            if (!cur.ParseDouble(v)) {
                break;
            }
            prefs.brightness = static_cast<float>(v);
        } else if (key == "contrast") {
            double v = 0.0;
            if (!cur.ParseDouble(v)) {
                break;
            }
            prefs.contrast = static_cast<float>(v);
        } else if (key == "colorTemp") {
            double v = 0.0;
            if (!cur.ParseDouble(v)) {
                break;
            }
            prefs.colorTemp = static_cast<float>(v);
        } else if (key == "presetIndex") {
            int idx = 0;
            if (!cur.ParseInt(idx)) {
                break;
            }
            prefs.presetIndex = idx;
        } else {
            if (!cur.SkipValue()) {
                break;
            }
        }

        if (cur.Consume(',')) {
            continue;
        }
        if (cur.Consume('}') && cur.AtEnd()) {
            valid = true;
        }
        break;
    }

    if (!valid) {
        return quarantineAndDefault("Malformed display_prefs.json: syntax error");
    }

    return ClampColorSettings(prefs);
}

bool DisplayEngine::SaveColorPrefsAtomic(const DisplayColorSettings& cfg) const {
    const DisplayColorSettings c = ClampColorSettings(cfg);
    const std::wstring path = BackupManager::Instance().GetConfigDir() + L"\\display_prefs.json";

    std::string json;
    json.reserve(160);
    json.append("{\n  \"gamma\": ");
    json.append(FormatFixedFloat(c.gamma, 2));
    json.append(",\n  \"brightness\": ");
    json.append(FormatFixedFloat(c.brightness, 1));
    json.append(",\n  \"contrast\": ");
    json.append(FormatFixedFloat(c.contrast, 1));
    json.append(",\n  \"colorTemp\": ");
    json.append(FormatFixedFloat(c.colorTemp, 1));
    json.append(",\n  \"presetIndex\": ");
    json.append(std::to_string(c.presetIndex));
    json.append("\n}\n");

    std::wstring errMsg;
    const bool ok = AtomicWriteUtf8File(path, json, &errMsg);
    if (!ok) {
        BackupManager::Instance().LogError(
            "display_save_prefs",
            "AtomicWriteUtf8File",
            GetLastError(),
            WideToUtf8(path) + (errMsg.empty() ? "" : (" | " + WideToUtf8(errMsg))));
    }
    return ok;
}

} // namespace volt
