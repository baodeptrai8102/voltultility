#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace volt {

enum class MachineTier : int { Low = 0, Mid = 1, High = 2 };

enum class NavTab : int { Overview = 0, Boost = 1, Tweaks = 2, Games = 3, System = 4 };

struct DiagnosticItem {
    std::wstring title;
    std::wstring detail;
    std::wstring actionLabel;
    NavTab targetTab = NavTab::Tweaks;
    int severity = 1; // 0=ok, 1=warn, 2=critical
};

struct HardwareSnapshot {
    bool loaded = false;
    std::wstring computerName;
    std::wstring cpuName;
    uint32_t physicalCores = 0;
    uint32_t logicalThreads = 0;
    double ramUsedGB = 0.0;
    double ramTotalGB = 0.0;
    int ramChannelCount = 0;
    std::wstring ramChannelLabel;
    std::wstring gpuName;
    bool isDedicatedGpu = false;
    uint32_t displayWidth = 0;
    uint32_t displayHeight = 0;
    uint32_t displayHz = 0;
    uint32_t totalProcesses = 0;
    uint32_t svchostCount = 0;
    uint32_t svcHostSplitKB = 0;
    bool svcHostSplitFound = false;
    bool hyperVEnabled = false;
    bool hyperVKnown = false;
    MachineTier tier = MachineTier::Mid;
    std::wstring tierLabel;
    std::wstring windowsVersionLabel;
    bool isLaptop = false;
    int cpuLoadPct = 0;
    double cDriveFreeGB = 0.0;
    int restorePointCount = 0;
    int activeTweaksCount = 0;
    int totalTweaksCount = 0;
    std::wstring cpuVendor;        // L"Intel", L"AMD", or L"Khác"
    uint32_t gpuVendorId = 0;      // DXGI VendorId: 0x10DE NVIDIA, 0x1002 AMD, 0x8086 Intel
    std::wstring gpuVendorLabel;   // L"NVIDIA", L"AMD", L"Intel iGPU", L"Intel GPU", L"GPU"
    bool hasNvidiaGpu = false;
    bool hasAmdGpu = false;
    bool hasIntelGpu = false;
    bool isDualChannel = false;
    bool isSystemSsd = true;
    bool storageTypeKnown = false;
    std::wstring adaptiveSummary;  // e.g. L"Tự thích ứng: Laptop • Intel iGPU • 8GB RAM • SSD"
    std::vector<DiagnosticItem> diagnostics;
};

class HardwareProbe {
public:
    static HardwareSnapshot DetectFast();
    static HardwareSnapshot CaptureSync();
};

} // namespace volt
