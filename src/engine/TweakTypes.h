#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace volt {

enum class TweakMainGroup : int {
    Overview = 0,
    Hardware = 1,
    Network  = 2,
    Advanced = 3,
};

enum class TweakSubGroup : int {
    Core     = 0,
    Privacy  = 1,
    Apps     = 2,
    Latency  = 3,
    Services = 4,
    Cpu      = 5,
    Gpu      = 6,
    Ram      = 7,
    Disk     = 8,
    None     = 9,
};

enum class TweakRisk : int {
    Safe     = 0,
    Caution  = 1,
    Advanced = 2,
};

enum class GpuVendorFilter : int {
    Any        = 0,
    NvidiaOnly = 1,
    AmdOnly    = 2,
    IntelOnly  = 3,
};

enum class IconType : int {
    Sparkles = 0,
    Sliders,
    Layout,
    Search,
    BellOff,
    Zap,
    Gauge,
    Shield,
    EyeOff,
    Apps,
    Clock,
    Mouse,
    Keyboard,
    Layers,
    Cpu,
    Monitor,
    MemoryStick,
    HardDrive,
    Wifi,
    Globe,
    Wrench,
};

enum class ActionKind : int {
    RegDword = 0,
    RegQword,
    RegString,
    RegBinary,
    RegDeleteOnApply,
    ServiceStartMode,
    ScheduledTaskDisable,
    PowerCfgAc,
    PowerCfgDc,
    PowerCfgDuplicatePlan,
    PowerCfgHibernate,
    NetshCommand,
    FsutilCommand,
    BcdeditCommand,
    SystemParamMouse,
    GpuMsiMode,
    GpuClassRegDword,
    GpuClassRegString,
    NetAdapterPowerOff,
    TcpInterfaceNagle,
    NetBtInterfaceDword,
    IoPageLockRamAuto,
    PowerShellSafe,
    SvcHostRamSplitAuto,
    RegMultiSz,
    NicMsiMode,
    StorageMsiMode,
    PerUserServiceDisable,
    FixedPagefileAuto,
    GpuInterruptAffinity,
    LanAdvancedNicOff,
    AppHwAccelOff,
    DefenderRealtimeOptIn,
    UsbHidEpmOff,
    AudioEnhancementsOff,
    OemBloatStrip,
    IntelShellBloatStrip,
    CrossDeviceStrip,
    ConditionalServiceDisable,
    HybridPCorePin,
    CpuLatencyHintsVerified,
    DirectXGlobalMerge,
    NvidiaDrsProfile,
    IfeoGamePerfPreset,
    WifiNdiAdvancedOpt,
    LanLsoGreenOff,
    VirtualNetAdaptersOff,
    StorPortIdlePowerOff,
    DiskWriteCacheFlushOff,
    ModernStandbyS3Off,
    BgUpdatersOff,
    SteamOverlayOff,
};

struct TweakAction {
    ActionKind kind = ActionKind::RegDword;
    HKEY hive = HKEY_LOCAL_MACHINE;
    std::wstring subKey;
    std::wstring valueName;
    DWORD dwordApply = 0;
    DWORD dwordDefaultRevert = 0;
    bool hasDefaultRevert = false;
    uint64_t qwordApply = 0;
    uint64_t qwordDefaultRevert = 0;
    std::wstring strApply;
    std::wstring strDefaultRevert;
    DWORD regStrType = REG_SZ;
    std::vector<uint8_t> binApply;
    std::wstring serviceName;
    bool stopService = true;
    std::wstring taskPath;
    std::wstring powerSubgroupGuid;
    std::wstring powerSettingGuid;
    std::wstring commandApply;
    std::wstring commandRevert;
    std::wstring queryToken;
};

struct TweakDef {
    std::string id;
    std::wstring title;
    std::wstring description;
    TweakMainGroup mainGroup = TweakMainGroup::Overview;
    TweakSubGroup subGroup = TweakSubGroup::None;
    TweakRisk risk = TweakRisk::Safe;
    bool requiresReboot = false;
    bool optInOnly = false;
    int minRamGbForAuto = 0;
    GpuVendorFilter gpuFilter = GpuVendorFilter::Any;
    IconType icon = IconType::Sliders;
    std::vector<TweakAction> actions;
};

struct TweakViewItem {
    std::string id;
    std::wstring title;
    std::wstring description;
    TweakMainGroup mainGroup = TweakMainGroup::Overview;
    TweakSubGroup subGroup = TweakSubGroup::None;
    TweakRisk risk = TweakRisk::Safe;
    bool requiresReboot = false;
    bool optInOnly = false;
    int minRamGbForAuto = 0;
    GpuVendorFilter gpuFilter = GpuVendorFilter::Any;
    IconType icon = IconType::Sliders;
    bool warnLowRam = false;
    bool applicable = true;
    bool lockedOnCurrentHardware = false;
    std::wstring hardwareLockBadge;
    std::wstring hardwareLockReason;
    std::wstring compatPill;
    std::wstring riskTooltip;
    std::wstring confirmPrompt;
    bool active = false;
    bool pendingReboot = false;
    int actionCount = 0;
};

struct TweakOpSummary {
    bool ok = false;
    bool requiresRestart = false;
    int succeededCount = 0;
    int failedCount = 0;
    int skippedCount = 0;
    int activeCount = 0;
    int totalCount = 0;
    std::wstring toastMessage;
};

std::vector<TweakDef> BuildOverviewTweaks(); // 88
std::vector<TweakDef> BuildHardwareTweaks(); // 73
std::vector<TweakDef> BuildNetworkTweaks();  // 33
std::vector<TweakDef> BuildAdvancedTweaks(); // 73

} // namespace volt
