#include "engine/TweakTypes.h"

#include <winsvc.h>

#include <utility>
#include <vector>

namespace volt {
namespace {

TweakAction MakeRegDword(HKEY hive,
                         const wchar_t* subKey,
                         const wchar_t* valueName,
                         DWORD applyVal,
                         DWORD revertVal = 0,
                         bool hasDefaultRevert = false) {
    TweakAction a{};
    a.kind = ActionKind::RegDword;
    a.hive = hive;
    a.subKey = subKey;
    a.valueName = valueName;
    a.dwordApply = applyVal;
    a.dwordDefaultRevert = revertVal;
    a.hasDefaultRevert = hasDefaultRevert;
    return a;
}

TweakAction MakeRegString(HKEY hive,
                          const wchar_t* subKey,
                          const wchar_t* valueName,
                          const wchar_t* applyVal,
                          const wchar_t* revertVal = L"",
                          bool hasDefaultRevert = false) {
    TweakAction a{};
    a.kind = ActionKind::RegString;
    a.hive = hive;
    a.subKey = subKey;
    a.valueName = valueName;
    a.strApply = applyVal;
    a.strDefaultRevert = revertVal;
    a.hasDefaultRevert = hasDefaultRevert;
    a.regStrType = REG_SZ;
    return a;
}

TweakAction MakeService(const wchar_t* svcName,
                        DWORD startMode,
                        DWORD defaultRevertMode = SERVICE_DEMAND_START,
                        bool stopSvc = true) {
    TweakAction a{};
    a.kind = ActionKind::ServiceStartMode;
    a.serviceName = svcName;
    a.dwordApply = startMode;
    a.dwordDefaultRevert = defaultRevertMode;
    a.hasDefaultRevert = true;
    a.stopService = stopSvc;
    return a;
}

TweakAction MakePowerCfgAc(const wchar_t* subgroupGuid,
                           const wchar_t* settingGuid,
                           DWORD applyVal,
                           DWORD defaultRevertVal,
                           bool hasDefaultRevert = true) {
    TweakAction a{};
    a.kind = ActionKind::PowerCfgAc;
    a.powerSubgroupGuid = subgroupGuid;
    a.powerSettingGuid = settingGuid;
    a.dwordApply = applyVal;
    a.dwordDefaultRevert = defaultRevertVal;
    a.hasDefaultRevert = hasDefaultRevert;
    return a;
}

TweakAction MakePowerCfgDc(const wchar_t* subgroupGuid,
                           const wchar_t* settingGuid,
                           DWORD applyVal,
                           DWORD defaultRevertVal,
                           bool hasDefaultRevert = true) {
    TweakAction a{};
    a.kind = ActionKind::PowerCfgDc;
    a.powerSubgroupGuid = subgroupGuid;
    a.powerSettingGuid = settingGuid;
    a.dwordApply = applyVal;
    a.dwordDefaultRevert = defaultRevertVal;
    a.hasDefaultRevert = hasDefaultRevert;
    return a;
}

TweakAction MakePowerCfgDuplicatePlan(const wchar_t* templateGuid,
                                      const wchar_t* queryToken) {
    TweakAction a{};
    a.kind = ActionKind::PowerCfgDuplicatePlan;
    a.powerSettingGuid = templateGuid;
    a.queryToken = queryToken;
    return a;
}

TweakAction MakePowerCfgHibernate(DWORD applyVal, DWORD revertVal) {
    TweakAction a{};
    a.kind = ActionKind::PowerCfgHibernate;
    a.hive = HKEY_LOCAL_MACHINE;
    a.subKey = L"SYSTEM\\CurrentControlSet\\Control\\Power";
    a.valueName = L"HibernateEnabled";
    a.dwordApply = applyVal;
    a.dwordDefaultRevert = revertVal;
    a.hasDefaultRevert = true;
    a.commandApply = (applyVal == 0) ? L"/hibernate off" : L"/hibernate on";
    a.commandRevert = (revertVal == 0) ? L"/hibernate off" : L"/hibernate on";
    return a;
}

TweakAction MakeGpuMsiMode() {
    TweakAction a{};
    a.kind = ActionKind::GpuMsiMode;
    return a;
}

TweakAction MakeStorageMsiMode() {
    TweakAction a{};
    a.kind = ActionKind::StorageMsiMode;
    return a;
}

TweakAction MakeFixedPagefileAuto() {
    TweakAction a{};
    a.kind = ActionKind::FixedPagefileAuto;
    return a;
}

TweakAction MakeUsbHidEpmOff() {
    TweakAction a{};
    a.kind = ActionKind::UsbHidEpmOff;
    return a;
}

TweakAction MakeHybridPCorePin() {
    TweakAction a{};
    a.kind = ActionKind::HybridPCorePin;
    return a;
}

TweakAction MakeCpuLatencyHintsVerified() {
    TweakAction a{};
    a.kind = ActionKind::CpuLatencyHintsVerified;
    return a;
}

TweakAction MakeDirectXGlobalMerge() {
    TweakAction a{};
    a.kind = ActionKind::DirectXGlobalMerge;
    return a;
}

TweakAction MakeNvidiaDrsProfile() {
    TweakAction a{};
    a.kind = ActionKind::NvidiaDrsProfile;
    return a;
}

TweakAction MakeStorPortIdlePowerOff() {
    TweakAction a{};
    a.kind = ActionKind::StorPortIdlePowerOff;
    return a;
}

TweakAction MakeDiskWriteCacheFlushOff() {
    TweakAction a{};
    a.kind = ActionKind::DiskWriteCacheFlushOff;
    return a;
}

TweakAction MakePowerOverlayAdaptive() {
    TweakAction a{};
    a.kind = ActionKind::PowerOverlayAdaptive;
    return a;
}

TweakAction MakeGpuClassDword(const wchar_t* vendorToken,
                              const wchar_t* valueName,
                              DWORD applyVal,
                              DWORD revertVal = 0,
                              bool hasDefaultRevert = false) {
    TweakAction a{};
    a.kind = ActionKind::GpuClassRegDword;
    a.queryToken = vendorToken;
    a.valueName = valueName;
    a.dwordApply = applyVal;
    a.dwordDefaultRevert = revertVal;
    a.hasDefaultRevert = hasDefaultRevert;
    return a;
}

TweakAction MakeGpuClassString(const wchar_t* vendorToken,
                               const wchar_t* valueName,
                               const wchar_t* applyVal,
                               const wchar_t* revertVal = L"",
                               bool hasDefaultRevert = false) {
    TweakAction a{};
    a.kind = ActionKind::GpuClassRegString;
    a.queryToken = vendorToken;
    a.valueName = valueName;
    a.strApply = applyVal;
    a.strDefaultRevert = revertVal;
    a.hasDefaultRevert = hasDefaultRevert;
    a.regStrType = REG_SZ;
    return a;
}

TweakAction MakeIoPageLockRamAuto() {
    TweakAction a{};
    a.kind = ActionKind::IoPageLockRamAuto;
    a.hive = HKEY_LOCAL_MACHINE;
    a.subKey = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
    a.valueName = L"IoPageLockLimit";
    return a;
}

TweakAction MakePowerShell(const wchar_t* cmdApply,
                           const wchar_t* cmdRevert,
                           const wchar_t* queryToken) {
    TweakAction a{};
    a.kind = ActionKind::PowerShellSafe;
    a.commandApply = cmdApply;
    a.commandRevert = cmdRevert;
    a.queryToken = queryToken;
    return a;
}

TweakAction MakeFsutil(const wchar_t* cmdApply,
                       const wchar_t* cmdRevert,
                       const wchar_t* subKey,
                       const wchar_t* valueName,
                       DWORD applyVal,
                       DWORD revertVal) {
    TweakAction a{};
    a.kind = ActionKind::FsutilCommand;
    a.hive = HKEY_LOCAL_MACHINE;
    a.subKey = subKey;
    a.valueName = valueName;
    a.dwordApply = applyVal;
    a.dwordDefaultRevert = revertVal;
    a.hasDefaultRevert = true;
    a.commandApply = cmdApply;
    a.commandRevert = cmdRevert;
    return a;
}

TweakAction MakeTaskDisable(const wchar_t* taskPath) {
    TweakAction a{};
    a.kind = ActionKind::ScheduledTaskDisable;
    a.taskPath = taskPath;
    return a;
}

void AddTweak(std::vector<TweakDef>& list,
              const char* id,
              const wchar_t* title,
              const wchar_t* description,
              TweakSubGroup subGroup,
              TweakRisk risk,
              bool requiresReboot,
              bool optInOnly,
              int minRamGbForAuto,
              GpuVendorFilter gpuFilter,
              IconType icon,
              std::vector<TweakAction> actions) {
    TweakDef d{};
    d.id = id;
    d.title = title;
    d.description = description;
    d.mainGroup = TweakMainGroup::Hardware;
    d.subGroup = subGroup;
    d.risk = risk;
    d.requiresReboot = requiresReboot;
    d.optInOnly = optInOnly;
    d.minRamGbForAuto = minRamGbForAuto;
    d.gpuFilter = gpuFilter;
    d.icon = icon;
    d.actions = std::move(actions);
    list.push_back(std::move(d));
}

} // namespace

std::vector<TweakDef> BuildHardwareTweaks() {
    std::vector<TweakDef> list;
    list.reserve(75);

    constexpr const wchar_t* kSubProcessor   = L"54533251-82be-4824-96c1-47b60b740d00";
    constexpr const wchar_t* kSubEnergySaver = L"de830923-a562-41af-a086-e3a2c6bad2da";
    constexpr const wchar_t* kSubIntSteer    = L"48672f38-7a9a-4bb2-8bf8-3d85be19de4e";
    constexpr const wchar_t* kSubPciExp      = L"501a4d13-42af-4429-9fd1-a8218c268e20";
    constexpr const wchar_t* kSubIntelGfx    = L"44f3beca-a7c0-460e-9df2-bb8b99e0cba6";
    constexpr const wchar_t* kSubUsb         = L"2a737441-1930-4402-8d77-b2bebba308a3";
    constexpr const wchar_t* kSubDisk        = L"0012ee47-9041-4b5d-9b77-535fba8b1442";
    constexpr const wchar_t* kMemMgmtKey =
        L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
    constexpr const wchar_t* kFileSystemKey =
        L"SYSTEM\\CurrentControlSet\\Control\\FileSystem";

    // =========================================================================
    // SubGroup: Cpu (23 tweaks: #56 - #69 + 3 Phase 38 + 4 Wave 44 + 2 Wave 51 tweaks)
    // =========================================================================

    // 56. hw_cpu_power_throttle
    AddTweak(list,
        "hw_cpu_power_throttle",
        L"Tắt cơ chế bóp xung tiết kiệm điện CPU",
        L"Ngăn hệ điều hành tự hạ hiệu năng tiến trình đang chạy khi cắm nguồn điện lưới.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\PowerThrottling", L"PowerThrottlingOff", 1, 0, false),
        });

    // 57. hw_cpu_unpark
    AddTweak(list,
        "hw_cpu_unpark",
        L"Mở khóa toàn bộ nhân CPU khi cắm nguồn",
        L"Giữ mọi nhân xử lý luôn sẵn sàng phản hồi tức thì khi cắm sạc, không ảnh hưởng pin.",
        TweakSubGroup::Cpu, TweakRisk::Caution, false, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakePowerCfgAc(kSubProcessor, L"0cc5b647-c1df-4637-891a-dec35c318583", 100, 5),
        });

    // 58. hw_cpu_boost_mode
    AddTweak(list,
        "hw_cpu_boost_mode",
        L"Bật tăng tốc xung nhịp CPU chủ động",
        L"Cho phép bộ xử lý đẩy xung nhịp tăng tốc nhanh nhất khi gặp tải nặng hoặc chơi game.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Sliders,
        {
            MakePowerCfgAc(kSubProcessor, L"be337238-0d82-4146-a960-4f3749d470c7", 2, 1),
        });

    // 59. hw_cpu_int_steer (Verified real Windows SUB_INTSTEER -> Interrupt Steering Mode = 1)
    AddTweak(list,
        "hw_cpu_int_steer",
        L"Tối ưu định tuyến ngắt xử lý đa nhân",
        L"Phân bổ tín hiệu ngắt phần cứng tới nhân ít tải nhất giúp giảm khựng đột ngột.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Layers,
        {
            MakePowerCfgAc(kSubIntSteer, L"2bfc24f9-5ea2-4801-8213-3dbae01aa39d", 1, 0),
        });

    // 60. hw_cpu_cooling_active
    AddTweak(list,
        "hw_cpu_cooling_active",
        L"Ưu tiên quạt làm mát trước khi hạ xung",
        L"Tăng tốc quạt tản nhiệt chủ động thay vì giảm hiệu năng bộ xử lý khi nhiệt độ tăng.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Wrench,
        {
            MakePowerCfgAc(kSubProcessor, L"94d3a615-a899-4ac5-ae2b-e4d8f634367f", 1, 0),
        });

    // 61. hw_cpu_min_throttle
    AddTweak(list,
        "hw_cpu_min_throttle",
        L"Giữ xung nhịp CPU tối thiểu ở mức cao",
        L"Duy trì hiệu năng CPU luôn tối đa khi cắm điện; nhiệt độ máy có thể ấm hơn bình thường.",
        TweakSubGroup::Cpu, TweakRisk::Caution, false, true, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakePowerCfgAc(kSubProcessor, L"893dee8e-2bef-41e0-89c6-b55d0929964c", 100, 5),
        });

    // 62. hw_cpu_perf_inc_dec
    AddTweak(list,
        "hw_cpu_perf_inc_dec",
        L"Tăng tốc độ phản ứng nâng xung CPU",
        L"Rút ngắn thời gian nâng xung khi có tải và giữ xung nhịp ổn định lâu hơn trước khi hạ.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Clock,
        {
            MakePowerCfgAc(kSubProcessor, L"984cf492-3bed-4488-a8f9-4286c97bf5aa", 1, 1),
            MakePowerCfgAc(kSubProcessor, L"d8edeb9b-95cf-4f95-a73c-b061973693c8", 10, 1),
        });

    // 63. hw_cpu_cp_inc_dec
    AddTweak(list,
        "hw_cpu_cp_inc_dec",
        L"Mở nhân CPU tức thì khi tăng tải",
        L"Kích hoạt nhân xử lý đang nghỉ ngay lập tức và trì hoãn đưa nhân về ngủ để tránh giật.",
        TweakSubGroup::Cpu, TweakRisk::Caution, false, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakePowerCfgAc(kSubProcessor, L"2ddd5a84-5a71-437e-912a-db0b8c788732", 1, 1),
            MakePowerCfgAc(kSubProcessor, L"dfd10d17-d5eb-45dd-877a-9a34ddd15c82", 10, 1),
        });

    // 64. hw_cpu_ultimate_plan
    AddTweak(list,
        "hw_cpu_ultimate_plan",
        L"Kích hoạt gói nguồn hiệu năng cực đại",
        L"Tạo và bật hồ sơ nguồn hiệu suất cao nhất của Windows, phù hợp máy bàn hoặc laptop cắm sạc.",
        TweakSubGroup::Cpu, TweakRisk::Caution, false, true, 0, GpuVendorFilter::Any, IconType::Sparkles,
        {
            MakePowerCfgDuplicatePlan(L"e9a42b02-d5df-448d-aa00-03f14749eb61", L"ultimate_plan"),
        });

    // 65. hw_cpu_games_mmcss (ONLY Tasks\Games — NEVER touch Tasks\Audio)
    AddTweak(list,
        "hw_cpu_games_mmcss",
        L"Ưu tiên lịch trình xử lý cho trò chơi",
        L"Nâng mức ưu tiên bộ xử lý và đồ họa cho tiến trình trò chơi mà không ảnh hưởng âm thanh.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Apps,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"GPU Priority", 8, 8, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Priority", 6, 2, true),
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Scheduling Category", L"High", L"Medium", true),
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"SFIO Priority", L"High", L"Normal", true),
        });

    // 66. hw_cpu_idle_check
    AddTweak(list,
        "hw_cpu_idle_check",
        L"Cân bằng trạng thái nghỉ và chu kỳ đo CPU",
        L"Giữ trạng thái tiết kiệm điện an toàn đồng thời tăng tần suất phản hồi hiệu năng khi cắm nguồn.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakePowerCfgAc(kSubProcessor, L"5d76a2ca-e8c0-402f-a133-2158492d58ad", 0, 0),
            MakePowerCfgAc(kSubProcessor, L"4d2b0152-7d5c-498b-88e2-34345392a2c5", 15, 30),
        });

    // 67. hw_cpu_boost_pol
    AddTweak(list,
        "hw_cpu_boost_pol",
        L"Mở toàn phần giới hạn tăng xung CPU",
        L"Cho phép bộ xử lý sử dụng 100% biên độ tăng tốc cho phép trong phạm vi nhiệt độ an toàn.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Wrench,
        {
            MakePowerCfgAc(kSubProcessor, L"45bcc044-d885-43e2-8605-ee0ec6e96b59", 100, 60),
        });

    // 68. hw_cpu_hetero_policy (Verified exact GUID bae08b81-...-13243356654b)
    AddTweak(list,
        "hw_cpu_hetero_policy",
        L"Ưu tiên nhân hiệu năng cao trên CPU lai",
        L"Hướng các luồng xử lý chính sang nhóm nhân mạnh nhất trên vi xử lý nhiều lớp nhân hiện đại.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakePowerCfgAc(kSubProcessor, L"93b8b6dc-0698-4d1c-9ee4-0644e900c85d", 4, 5),
            MakePowerCfgAc(kSubProcessor, L"bae08b81-2d5e-4688-ad6a-13243356654b", 4, 5),
        });

    // 69. hw_cpu_epp (Verified exact PERFEPP GUID 36687f9e-...-15eb381c6863)
    AddTweak(list,
        "hw_cpu_epp",
        L"Ưu tiên hiệu suất tối đa cho phần cứng CPU",
        L"Đặt chỉ số cân bằng năng lượng CPU về mức ưu tiên hiệu năng khi cắm nguồn điện lưới.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakePowerCfgAc(kSubProcessor, L"36687f9e-e3a5-4dbf-b1dc-15eb381c6863", 0, 33),
        });

    // 69a. hw_cpu_tstate_off (Phase 38: Allow Throttle States = Off on AC; hardware PROCHOT stays active)
    AddTweak(list,
        "hw_cpu_tstate_off",
        L"Tắt trạng thái bóp nhịp T-State",
        L"Tắt chế độ điều biến xung nhiệt tự động khi cắm nguồn để hạn chế sụt khung hình đột ngột.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakePowerCfgAc(kSubProcessor, L"3b04d4fd-1cc7-4f23-ab1c-d1337819c4bb", 0, 1),
        });

    // 69b. hw_cpu_load_threshold (Phase 38: Processor Performance Increase Threshold = 50% on AC)
    AddTweak(list,
        "hw_cpu_load_threshold",
        L"Hạ ngưỡng san tải nhân CPU sớm",
        L"Giảm ngưỡng quá tải đơn nhân từ 85% xuống 50% giúp Windows phân bổ tải sang nhân rảnh sớm hơn.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakePowerCfgAc(kSubProcessor, L"06cadf0e-64ed-448a-8927-ce7bf90eb35d", 50, 85),
        });

    // 69c. hw_cpu_battery_saver_30 (Phase 38: Energy Saver Battery Threshold = 30% on DC, Laptop-only)
    AddTweak(list,
        "hw_cpu_battery_saver_30",
        L"Tiết kiệm pin từ mức 30%",
        L"Khi dùng pin trên Laptop, tự bật chế độ tiết kiệm pin sớm từ mức 30% để giảm hoạt động chạy nền.",
        TweakSubGroup::Cpu, TweakRisk::Caution, false, true, 0, GpuVendorFilter::Any, IconType::Shield,
        {
            MakePowerCfgDc(kSubEnergySaver, L"e69653ca-cf7f-4f05-aa73-cb833fa90ad4", 30, 20),
        });

    // 69d. hw_cpu_energy_est_off (Wave 44: Disable Windows Energy Estimation Engine background logging)
    AddTweak(list,
        "hw_cpu_energy_est_off",
        L"Tắt bộ ghi ước lượng tiêu thụ điện năng nền",
        L"Ngừng ghi nhật ký đo đạc năng lượng theo từng ứng dụng giúp giảm chu kỳ thức tỉnh CPU.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\EnergyEstimation\\TaggedEnergy", L"DisableTaggedEnergyLogging", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\EnergyEstimation\\TaggedEnergy", L"TelemetryMaxApplication", 0, 250, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Power\\EnergyEstimation\\TaggedEnergy", L"TelemetryMaxTagPerApplication", 0, 50, false),
        });

    // 69e. hw_cpu_boost_policy_rocket (Wave 44: Rocket AC frequency ramp + gentle step-down)
    AddTweak(list,
        "hw_cpu_boost_policy_rocket",
        L"Đẩy xung nhịp tăng tốc tức thì khi cắm nguồn",
        L"Nâng thẳng mức xung cao nhất khi gặp tải nặng và giữ xung ổn định lâu hơn; máy có thể ấm hơn.",
        TweakSubGroup::Cpu, TweakRisk::Caution, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakePowerCfgAc(kSubProcessor, L"465e1f50-b610-473a-ab58-00d1077dc418", 2, 0),
            MakePowerCfgAc(kSubProcessor, L"40fbefc7-2e9d-4d25-a185-0cfd8574bac6", 1, 0),
            MakePowerCfgAc(kSubProcessor, L"12a0ab44-fe28-4fa9-b3bd-4b64f44960a6", 10, 40),
        });

    // 69f. hw_cpu_cp_concurrency_ac (Wave 44: 100% Max Cores & 0% Core Parking Concurrency on AC)
    AddTweak(list,
        "hw_cpu_cp_concurrency_ac",
        L"Khóa toàn bộ nhân hoạt động đồng thời khi cắm điện",
        L"Duy trì đủ 100% giới hạn nhân xử lý và hạ ngưỡng đồng thời về 0 trên nguồn điện lưới để tránh giật.",
        TweakSubGroup::Cpu, TweakRisk::Caution, false, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakePowerCfgAc(kSubProcessor, L"ea062031-0e34-4ff1-9b6d-eb1059334028", 100, 100),
            MakePowerCfgAc(kSubProcessor, L"2430ab6f-a520-44a2-9601-f7f23b5134b1", 0, 97),
            MakePowerCfgAc(kSubProcessor, L"bc5038f7-23e0-4960-96da-33abaf5935ec", 100, 100),
        });

    // 69g. hw_cpu_hetero_effect_ac (Wave 44: Hybrid P-Core policy & latency sensitivity hint AC)
    AddTweak(list,
        "hw_cpu_hetero_effect_ac",
        L"Tối ưu độ nhạy trễ và chính sách nhân hiệu năng",
        L"Đẩy phản hồi khi có tín hiệu tương tác lên tối đa và ưu tiên nhóm nhân mạnh trên nguồn điện lưới.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Sliders,
        {
            MakePowerCfgAc(kSubProcessor, L"7f2f5cfa-f10c-4823-b5e1-e93ae85f46b5", 4, 0),
            MakePowerCfgAc(kSubProcessor, L"619b7505-003b-4e82-b7a6-4dd29c300971", 100, 50),
        });

    // 69h. hw_cpu_hybrid_pcore (Wave 51 Stage 1 — Hybrid Intel Gen 12-14+ P-Core CPU Set pinning)
    AddTweak(list,
        "hw_cpu_hybrid_pcore",
        L"Ghim trò chơi lên nhân hiệu năng cao CPU lai",
        L"Chỉ định tiến trình trò chơi đang mở chạy trên cụm nhân hiệu năng cao để giảm khựng trên CPU lai thế hệ mới.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, true, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakeHybridPCorePin(),
        });

    // 69i. hw_cpu_latency_hints_deep (Wave 51 Stage 1 — Verified runtime hidden processor latency hints)
    AddTweak(list,
        "hw_cpu_latency_hints_deep",
        L"Mở khóa độ nhạy phản hồi trễ ẩn bộ xử lý",
        L"Kiểm tra tồn tại và tối ưu các tham số ẩn về độ nhạy phản hồi nhân xử lý trên gói nguồn đang dùng.",
        TweakSubGroup::Cpu, TweakRisk::Caution, false, true, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakeCpuLatencyHintsVerified(),
        });

    // 69j. hw_cpu_intel_speed_shift_ac (Wave 53 A5 v3.1 SafeSet — Intel-only live-probed PERFAUTONOMOUS & window on AC)
    AddTweak(list,
        "hw_cpu_intel_speed_shift_ac",
        L"Tối ưu chuyển xung tự động Intel khi cắm sạc",
        L"Rút ngắn cửa sổ phản hồi nâng xung tự động trên CPU Intel khi cắm điện mà vẫn giữ mát khi dùng pin.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakePowerCfgAc(kSubProcessor, L"8baa4a8a-14c6-4451-8e8b-14bdbd197537", 1, 1),
            MakePowerCfgAc(kSubProcessor, L"cfeda3d0-7697-4566-a922-a9086cd49dfa", 5000, 30000),
        });
    list.back().addedInVersion = "3.1";

    // 69k. hw_cpu_power_overlay_adaptive (Wave 53 A5 v3.1 SafeSet — Adaptive Best Performance AC / Balanced DC overlay)
    AddTweak(list,
        "hw_cpu_power_overlay_adaptive",
        L"Tự cân chỉnh mức hiệu năng nguồn theo sạc và pin",
        L"Bật ưu tiên hiệu năng cao khi cắm sạc và chuyển về cân bằng khi rút pin để tối ưu mượt mà lẫn thời lượng pin.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Sliders,
        {
            MakePowerOverlayAdaptive(),
        });
    list.back().addedInVersion = "3.1";

    // =========================================================================
    // SubGroup: Gpu (22 tweaks: #70 - #83 + 5 Wave 44 + 1 Wave 49 + 2 Wave 51 tweaks)
    // =========================================================================

    // 70. hw_gpu_hags
    AddTweak(list,
        "hw_gpu_hags",
        L"Bật lập lịch đồ họa trực tiếp trên GPU",
        L"Chuyển tác vụ sắp xếp khung hình trực tiếp về card đồ họa giúp giảm tải CPU và độ trễ.",
        TweakSubGroup::Gpu, TweakRisk::Safe, true, false, 0, GpuVendorFilter::Any, IconType::Monitor,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", 2, 1, true),
        });

    // 71. hw_gpu_mpo
    AddTweak(list,
        "hw_gpu_mpo",
        L"Tắt lớp phủ màn hình đa tầng gây giật",
        L"Khắc phục hiện tượng nhấp nháy, khựng khung hình khi chơi game cửa sổ hoặc chuyển tab.",
        TweakSubGroup::Gpu, TweakRisk::Advanced, true, false, 0, GpuVendorFilter::Any, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"OverlayTestMode", 5, 0, false),
        });

    // 72. hw_gpu_tdr
    AddTweak(list,
        "hw_gpu_tdr",
        L"Tăng độ ổn định khi tải đồ họa nặng",
        L"Kéo dài ngưỡng chờ phản hồi đồ họa giúp hạn chế lỗi văng game hoặc treo trình điều khiển.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::Any, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"TdrDelay", 8, 2, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"TdrDdiDelay", 8, 5, false),
        });

    // 73. hw_gpu_msi
    AddTweak(list,
        "hw_gpu_msi",
        L"Bật truyền tín hiệu ngắt trực tiếp cho GPU",
        L"Giảm độ trễ truyền lệnh tới card màn hình và tuyệt đối không chạm vào thiết bị âm thanh.",
        TweakSubGroup::Gpu, TweakRisk::Advanced, true, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakeGpuMsiMode(),
        });

    // 74. hw_gpu_pcie_aspm
    AddTweak(list,
        "hw_gpu_pcie_aspm",
        L"Tắt chế độ tiết kiệm điện khe cắm đồ họa",
        L"Giữ đường truyền dữ liệu tốc độ cao luôn mở khi cắm nguồn, tránh trễ đột ngột khi tải cảnh.",
        TweakSubGroup::Gpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakePowerCfgAc(kSubPciExp, L"ee12f906-d277-404b-b6da-e5fa1a576df5", 0, 1),
        });

    // 75. hw_gpu_intel_perf
    AddTweak(list,
        "hw_gpu_intel_perf",
        L"Đặt đồ họa tích hợp Intel ở hiệu năng cao",
        L"Giữ GPU tích hợp Intel chạy mức hiệu suất tối đa khi cắm nguồn để dựng hình mượt hơn.",
        TweakSubGroup::Gpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::IntelOnly, IconType::Monitor,
        {
            MakePowerCfgAc(kSubIntelGfx, L"3619c3f2-afb2-4afc-b0e9-e7fef372de36", 2, 1),
        });

    // 76. hw_gpu_nv_dpc (Wave 44 scrubbed: zero GraphicsDrivers\Scheduler\EnablePreemption=0!)
    AddTweak(list,
        "hw_gpu_nv_dpc",
        L"Giảm độ trễ xử lý tín hiệu card NVIDIA",
        L"Phân bổ xử lý đồ họa NVIDIA đều theo từng nhân CPU và tắt tiết kiệm màn hình nền gây khựng.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::NvidiaOnly, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\nvlddmkm\\Global\\NVTweak", L"RmGpsPsEnablePerCpuCoreDpc", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\nvlddmkm\\Global\\NVTweak", L"DisplayPowerSaving", 0, 1, false),
        });

    // 77. hw_gpu_nv_telemetry
    AddTweak(list,
        "hw_gpu_nv_telemetry",
        L"Tắt thu thập dữ liệu nền của NVIDIA",
        L"Tắt dịch vụ báo cáo thống kê chạy ngầm của trình điều khiển NVIDIA để tiết kiệm tài nguyên.",
        TweakSubGroup::Gpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::NvidiaOnly, IconType::EyeOff,
        {
            MakeService(L"NvTelemetryContainer", SERVICE_DISABLED, SERVICE_AUTO_START, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\NVIDIA Corporation\\NvControlPanel2\\Client", L"OptInOrOutPreference", 0, 1, true),
        });

    // 78. hw_gpu_nv_powermizer
    AddTweak(list,
        "hw_gpu_nv_powermizer",
        L"Ổn định mức năng lượng đồ họa NVIDIA",
        L"Ưu tiên duy trì mức xung nhịp ổn định khi cắm điện cho card rời NVIDIA lúc chơi game.",
        TweakSubGroup::Gpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::NvidiaOnly, IconType::Sliders,
        {
            MakeGpuClassDword(L"NVIDIA", L"PowerMizerEnable", 1, 0, false),
            MakeGpuClassDword(L"NVIDIA", L"PowerMizerLevel", 1, 0, false),
            MakeGpuClassDword(L"NVIDIA", L"PowerMizerLevelAC", 1, 0, false),
        });

    // 79. hw_gpu_nv_pstate
    AddTweak(list,
        "hw_gpu_nv_pstate",
        L"Khóa trạng thái xung nhịp cao card NVIDIA",
        L"Hạn chế card NVIDIA tự hạ xung đột ngột khi tải nhẹ; máy có thể tiêu thụ điện hơn khi nghỉ.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::NvidiaOnly, IconType::Monitor,
        {
            MakeGpuClassDword(L"NVIDIA", L"DisableDynamicPstate", 1, 0, false),
            MakeGpuClassDword(L"NVIDIA", L"RMHdcpKeyglobZero", 1, 0, false),
        });

    // 80. hw_gpu_amd_ulps
    AddTweak(list,
        "hw_gpu_amd_ulps",
        L"Tắt chế độ ngủ siêu sâu trên card AMD",
        L"Ngăn card đồ họa AMD rơi vào trạng thái ngủ sâu gây khựng hình khi vừa chuyển cảnh.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::AmdOnly, IconType::Cpu,
        {
            MakeGpuClassDword(L"AMD", L"EnableUlps", 0, 1, true),
            MakeGpuClassString(L"AMD", L"EnableUlps_NA", L"0", L"1", true),
        });

    // 81. hw_gpu_amd_deepsleep
    AddTweak(list,
        "hw_gpu_amd_deepsleep",
        L"Ổn định xung nhịp nhân đồ họa AMD",
        L"Hạn chế xung nhịp đồ họa AMD tụt sâu khi đang chạy trò chơi hoặc ứng dụng đồ họa.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::AmdOnly, IconType::Gauge,
        {
            MakeGpuClassDword(L"AMD", L"PP_SclkDeepSleepDisable", 1, 0, false),
            MakeGpuClassDword(L"AMD", L"PP_ThermalAutoThrottlingEnable", 0, 1, false),
        });

    // 82. hw_gpu_amd_stutter
    AddTweak(list,
        "hw_gpu_amd_stutter",
        L"Giảm hiện tượng khựng khung hình card AMD",
        L"Tối ưu cấp phát bộ nhớ lớn và tắt cơ chế nghỉ xen kẽ gây giật cục trên GPU AMD.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::AmdOnly, IconType::Sparkles,
        {
            MakeGpuClassDword(L"AMD", L"KMD_EnableInternalLargePage", 2, 0, false),
            MakeGpuClassDword(L"AMD", L"StutterMode", 0, 1, false),
        });

    // 83. hw_gpu_amd_telemetry
    AddTweak(list,
        "hw_gpu_amd_telemetry",
        L"Tắt dịch vụ báo lỗi và đo lường AMD",
        L"Tắt các dịch vụ gửi dữ liệu sử dụng chạy nền của trình điều khiển đồ họa AMD.",
        TweakSubGroup::Gpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::AmdOnly, IconType::EyeOff,
        {
            MakeService(L"AMD Crash Defender Service", SERVICE_DISABLED, SERVICE_AUTO_START, true),
            MakeService(L"AMDRyzenMasterSDK", SERVICE_DISABLED, SERVICE_AUTO_START, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\AMD\\CN", L"CollectUsageData", 0, 1, true),
        });

    // 83a. hw_gpu_mmcss_games_deep (Wave 44 — complements hw_cpu_games_mmcss, NEVER touches Tasks\Audio)
    AddTweak(list,
        "hw_gpu_mmcss_games_deep",
        L"Tối ưu nhịp lịch trình đồ họa trò chơi sâu",
        L"Cố định chu kỳ đồng hồ lịch trình trò chơi ở mức ưu tiên tiền cảnh mà không chạm vào âm thanh.",
        TweakSubGroup::Gpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Sparkles,
        {
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Background Only", L"False", L"False", true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Clock Rate", 10000, 10000, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Affinity", 0, 0, true),
        });

    // 83b. hw_gpu_dxgkrnl_lowlat (Wave 44 — DirectX kernel zero monitor latency tolerance)
    AddTweak(list,
        "hw_gpu_dxgkrnl_lowlat",
        L"Giảm độ trễ đồng bộ khung hình nhân đồ họa",
        L"Đưa biên độ trễ chờ màn hình và tần số quét của nhân đồ họa về mức thấp nhất khi chơi game.",
        TweakSubGroup::Gpu, TweakRisk::Safe, true, false, 0, GpuVendorFilter::Any, IconType::Monitor,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\DXGKrnl", L"MonitorLatencyTolerance", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\DXGKrnl", L"MonitorRefreshLatencyTolerance", 0, 1, false),
        });

    // 83c. hw_gpu_intel_psr_dpst (Wave 44 — Intel UHD/Iris dynamic ven_8086 PSR & DPST off)
    AddTweak(list,
        "hw_gpu_intel_psr_dpst",
        L"Tắt tự làm mới và hạ sáng tiết kiệm GPU Intel",
        L"Loại bỏ hiện tượng giật nhẹ và nhấp nháy độ tương phản trên đồ họa tích hợp Intel khi cắm nguồn.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::IntelOnly, IconType::Sliders,
        {
            MakeGpuClassDword(L"INTEL", L"FeatureTestControl", 0x9240u, 0x9200u, false),
        });

    // 83d. hw_gpu_nv_lowlat_deep (Wave 44 — NVIDIA dynamic ven_10de deep clock stability)
    AddTweak(list,
        "hw_gpu_nv_lowlat_deep",
        L"Tắt tự ngắt xung nhịp nền trên card NVIDIA",
        L"Giữ xung đồ họa NVIDIA mặc định ổn định và chặn cơ chế ngắt xung đột ngột gây tụt khung hình.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::NvidiaOnly, IconType::Gauge,
        {
            MakeGpuClassDword(L"NVIDIA", L"PowerMizerDefault", 1, 0, false),
            MakeGpuClassDword(L"NVIDIA", L"PowerMizerDefaultAC", 1, 0, false),
            MakeGpuClassDword(L"NVIDIA", L"RMEnableClkPowerOff", 0, 1, false),
        });

    // 83e. hw_gpu_amd_delag_deep (Wave 44 — AMD dynamic ven_1002 DeLag & MCLK deep sleep off)
    AddTweak(list,
        "hw_gpu_amd_delag_deep",
        L"Bật giảm trễ sâu và giữ xung VRAM card AMD",
        L"Kích hoạt cơ chế giảm độ trễ dựng hình và ngăn bộ nhớ đồ họa AMD ngủ sâu khi đang chơi game.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, false, 0, GpuVendorFilter::AmdOnly, IconType::Cpu,
        {
            MakeGpuClassDword(L"AMD", L"KMD_DeLagEnabled", 1, 0, false),
            MakeGpuClassDword(L"AMD", L"PP_MclkDeepSleepDisable", 1, 0, false),
            MakeGpuClassString(L"AMD", L"Main3D_DEF", L"1", L"0", false),
        });

    // 83f. hw_gpu_nv_shader_cache (Wave 49 — Unlimited NVIDIA Shader Cache + keep DirectX Shader Cache enabled)
    AddTweak(list,
        "hw_gpu_nv_shader_cache",
        L"Mở không giới hạn bộ nhớ đệm Shader NVIDIA",
        L"Gỡ giới hạn lưu đổ bóng đồ họa giúp giảm khựng khung hình khi nạp cảnh mới trong game nặng.",
        TweakSubGroup::Gpu, TweakRisk::Caution, false, false, 0, GpuVendorFilter::NvidiaOnly, IconType::Sparkles,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\NVIDIA Corporation\\Global\\NvCplApi\\Policies", L"ShaderCacheSize", 0xFFFFFFFFu, 0u, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\NVIDIA Corporation\\NvControlPanel2\\Client", L"ShaderDiskCache", 1, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\DirectX\\ShaderCache", L"EnableShaderCache", 1, 1, false),
        });

    // 83g. hw_gpu_dx_global_opt (Wave 51 Stage 1 — Safe merge of DirectXUserGlobalSettings)
    AddTweak(list,
        "hw_gpu_dx_global_opt",
        L"Tối ưu trao đổi khung hình và tần số quét toàn cục",
        L"Bật cơ chế tối ưu cửa sổ đồ họa và tần số quét biến thiên mà vẫn giữ nguyên các tùy chọn đồ họa sẵn có.",
        TweakSubGroup::Gpu, TweakRisk::Safe, false, true, 0, GpuVendorFilter::Any, IconType::Monitor,
        {
            MakeDirectXGlobalMerge(),
        });

    // 83h. hw_gpu_nv_drs_profile (Wave 51 Stage 1 — Dynamic nvapi64.dll NVIDIA DRS profile)
    AddTweak(list,
        "hw_gpu_nv_drs_profile",
        L"Hồ sơ hiệu năng tối đa trình điều khiển NVIDIA",
        L"Áp dụng cấu hình giảm trễ thấp nhất, nguồn tối đa, bộ nhớ đệm shader mở rộng và khóa khung hình theo màn hình.",
        TweakSubGroup::Gpu, TweakRisk::Caution, false, true, 0, GpuVendorFilter::NvidiaOnly, IconType::Gauge,
        {
            MakeNvidiaDrsProfile(),
        });

    // =========================================================================
    // SubGroup: Ram (12 tweaks: #84 - #92 + 2 Wave 44 + 1 Wave 49 tweak)
    // =========================================================================

    // 84. hw_ram_compression
    AddTweak(list,
        "hw_ram_compression",
        L"Tắt nén bộ nhớ RAM chạy nền",
        L"Giảm tải xử lý CPU khi nén dữ liệu bộ nhớ; chỉ khuyến nghị cho máy từ 12 GB RAM trở lên.",
        TweakSubGroup::Ram, TweakRisk::Caution, true, false, 12, GpuVendorFilter::Any, IconType::MemoryStick,
        {
            MakePowerShell(L"Disable-MMAgent -MemoryCompression", L"Enable-MMAgent -MemoryCompression", L"memcomp"),
        });
    list.back().minOsBuild = 10240u;

    // 85. hw_ram_paging_exec
    AddTweak(list,
        "hw_ram_paging_exec",
        L"Giữ lõi hệ điều hành trực tiếp trên RAM",
        L"Ngăn đẩy dữ liệu nhân hệ thống xuống ổ đĩa ảo giúp phản hồi nhanh hơn trên máy nhiều RAM.",
        TweakSubGroup::Ram, TweakRisk::Caution, true, false, 16, GpuVendorFilter::Any, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"DisablePagingExecutive", 1, 0, true),
        });

    // 86. hw_ram_large_cache
    AddTweak(list,
        "hw_ram_large_cache",
        L"Ưu tiên bộ nhớ RAM cho ứng dụng người dùng",
        L"Giữ dung lượng bộ nhớ đệm hệ thống gọn nhẹ để dành nhiều RAM trống hơn cho game và app.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Apps,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"LargeSystemCache", 0, 0, true),
        });

    // 87. hw_ram_clear_pagefile
    AddTweak(list,
        "hw_ram_clear_pagefile",
        L"Tắt xóa tệp hoán đổi bộ nhớ khi tắt máy",
        L"Không ghi đè xóa trắng tệp bộ nhớ ảo mỗi lần tắt nguồn giúp máy tắt nhanh hơn rõ rệt.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"ClearPageFileAtShutdown", 0, 0, true),
        });

    // 88. hw_ram_unload_dll
    AddTweak(list,
        "hw_ram_unload_dll",
        L"Giải phóng thư viện bộ nhớ sau khi đóng app",
        L"Tự động thu hồi bộ nhớ thư viện không còn sử dụng và để hệ thống nhận chuẩn bộ đệm CPU.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"SecondLevelDataCache", 0, 0, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer", L"AlwaysUnloadDLL", 1, 0, false),
        });

    // 89. hw_ram_prefetch
    AddTweak(list,
        "hw_ram_prefetch",
        L"Tắt bộ đệm nạp trước ứng dụng cũ",
        L"Giảm lượng bộ nhớ và lượt đọc ổ đĩa dùng cho cơ chế đoán trước ứng dụng trên máy dùng SSD.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters", L"EnablePrefetcher", 0, 3, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters", L"EnableSuperfetch", 0, 3, true),
        });

    // 90. hw_ram_io_lock
    AddTweak(list,
        "hw_ram_io_lock",
        L"Tối ưu dung lượng khóa bộ nhớ đọc ghi",
        L"Tự điều chỉnh vùng đệm truyền dữ liệu theo dung lượng RAM thực tế để đọc ghi ổn định hơn.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakeIoPageLockRamAuto(),
        });

    // 91. hw_ram_icon_cache
    AddTweak(list,
        "hw_ram_icon_cache",
        L"Mở rộng bộ nhớ đệm biểu tượng thư mục",
        L"Tăng dung lượng lưu biểu tượng giúp mở thư mục nhiều tệp hiển thị tức thì không phải nạp lại.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Layout,
        {
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer", L"Max Cached Icons", L"4096", L"500", false),
        });

    // 92. hw_ram_paging_combine
    AddTweak(list,
        "hw_ram_paging_combine",
        L"Tắt gộp trang bộ nhớ RAM chạy ngầm",
        L"Giảm công việc quét so khớp trang nhớ của CPU giúp giảm độ trễ nhỏ; hợp máy từ 16 GB RAM.",
        TweakSubGroup::Ram, TweakRisk::Caution, false, false, 16, GpuVendorFilter::Any, IconType::MemoryStick,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"DisablePagingCombining", 1, 0, false),
        });

    // 92a. hw_ram_mmcss_alwayson (Wave 44 — MMCSS AlwaysOn & short lazy timeout; NEVER touches Tasks\Audio)
    AddTweak(list,
        "hw_ram_mmcss_alwayson",
        L"Giữ bộ lập lịch đa phương tiện luôn sẵn sàng",
        L"Rút ngắn thời gian chờ kích hoạt ưu tiên tài nguyên giúp phản hồi mượt hơn khi mở game.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"AlwaysOn", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"LazyModeTimeout", 10000, 1000000, false),
        });

    // 92b. hw_ram_boottrace_ssd (Wave 44 — Cut BootTrace & ReadyBoot overhead on SSD)
    AddTweak(list,
        "hw_ram_boottrace_ssd",
        L"Tắt ghi dấu nạp trước khởi động cho ổ SSD",
        L"Ngừng ghi tệp theo dõi nạp ứng dụng lúc khởi động và ổn định ngưỡng ghi đệm bộ nhớ trên SSD.",
        TweakSubGroup::Ram, TweakRisk::Caution, true, false, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters", L"EnableBootTrace", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters", L"SfTracingState", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"SystemCacheDirtyPageThreshold", 0, 0, false),
        });

    // 92c. hw_ram_fixed_pagefile (Wave 49 — Fixed SSD Pagefile auto-sized with C: free space guard)
    AddTweak(list,
        "hw_ram_fixed_pagefile",
        L"Cố định kích thước tệp hoán đổi trên SSD",
        L"Tự cố định dung lượng tệp hoán đổi theo RAM sau khi kiểm tra SSD và dung lượng trống ổ C.",
        TweakSubGroup::Ram, TweakRisk::Caution, true, true, 0, GpuVendorFilter::Any, IconType::MemoryStick,
        {
            MakeFixedPagefileAuto(),
        });

    // =========================================================================
    // SubGroup: Disk (16 tweaks: #93 - #100 + 3 Wave 44 + 3 Wave 49 + 2 Wave 51 Stage 3)
    // =========================================================================

    // 93. hw_disk_lastaccess
    AddTweak(list,
        "hw_disk_lastaccess",
        L"Tắt ghi mốc thời gian truy cập tệp",
        L"Giảm số lần ghi thừa xuống ổ cứng mỗi khi đọc thư mục giúp tăng tuổi thọ và tốc độ SSD.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeFsutil(L"behavior set disablelastaccess 1", L"behavior set disablelastaccess 0", kFileSystemKey, L"NtfsDisableLastAccessUpdate", 1, 0),
        });

    // 94. hw_disk_8dot3
    AddTweak(list,
        "hw_disk_8dot3",
        L"Tắt tạo tên tệp ngắn kiểu cũ",
        L"Bỏ bước sinh tên tương thích DOS cho mọi tệp mới, tăng tốc độ liệt kê và sao chép thư mục.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Wrench,
        {
            MakeFsutil(L"behavior set disable8dot3 1", L"behavior set disable8dot3 0", kFileSystemKey, L"NtfsDisable8dot3NameCreation", 1, 2),
        });

    // 95. hw_disk_memusage
    AddTweak(list,
        "hw_disk_memusage",
        L"Mở rộng bộ đệm hệ thống tệp ổ đĩa",
        L"Tăng dung lượng bộ nhớ đệm quản lý tệp giúp truy xuất thư mục lớn nhanh và mượt hơn.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::MemoryStick,
        {
            MakeFsutil(L"behavior set memoryusage 2", L"behavior set memoryusage 1", kFileSystemKey, L"NtfsMemoryUsage", 2, 1),
        });

    // 96. hw_disk_hibernate
    AddTweak(list,
        "hw_disk_hibernate",
        L"Tắt chế độ ngủ đông để giải phóng ổ C",
        L"Xóa tệp lưu trạng thái ngủ đông giúp lấy lại nhiều gigabyte dung lượng trống trên ổ đĩa.",
        TweakSubGroup::Disk, TweakRisk::Caution, false, true, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakePowerCfgHibernate(0, 1),
        });

    // 97. hw_disk_wsearch
    AddTweak(list,
        "hw_disk_wsearch",
        L"Tắt lập chỉ mục tìm kiếm ổ đĩa nền",
        L"Dừng tiến trình quét lập chỉ mục liên tục gây chiếm ổ đĩa; tìm kiếm tệp sẽ chậm hơn một chút.",
        TweakSubGroup::Disk, TweakRisk::Caution, false, true, 0, GpuVendorFilter::Any, IconType::Search,
        {
            MakeService(L"WSearch", SERVICE_DISABLED, SERVICE_AUTO_START, true),
        });

    // 98. hw_disk_usb_suspend
    AddTweak(list,
        "hw_disk_usb_suspend",
        L"Tắt tự ngắt nguồn cổng USB khi cắm điện",
        L"Ngăn hệ thống tạm ngắt cổng USB làm gián đoạn chuột, bàn phím, tay cầm hay ổ cứng gắn ngoài.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Sliders,
        {
            MakePowerCfgAc(kSubUsb, L"48e6b7a6-50f5-4782-a5d4-53bb8f07e226", 0, 1),
        });

    // 99. hw_disk_idle_off
    AddTweak(list,
        "hw_disk_idle_off",
        L"Giữ ổ đĩa luôn sẵn sàng khi cắm nguồn",
        L"Tắt thời gian tự ngắt nguồn ổ đĩa khi nhàn rỗi để tránh khựng máy lúc mở tệp trở lại.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakePowerCfgAc(kSubDisk, L"6738e2c4-e8a5-4a42-b16a-e040e769756e", 0, 1200),
        });

    // 100. hw_disk_defrag_task
    AddTweak(list,
        "hw_disk_defrag_task",
        L"Tắt lịch tự động tối ưu ổ đĩa chạy nền",
        L"Ngăn tác vụ tự dồn phân mảnh chạy bất ngờ khi bạn đang chơi game hoặc làm việc nặng.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Clock,
        {
            MakeTaskDisable(L"\\Microsoft\\Windows\\Defrag\\ScheduledDefrag"),
        });

    // 100a. hw_disk_storage_msi (Wave 44 — SetupAPI PCIe NVMe/AHCI Storage Controller MSI Mode)
    AddTweak(list,
        "hw_disk_storage_msi",
        L"Bật truyền ngắt trực tiếp cho bộ điều khiển ổ cứng",
        L"Giảm độ trễ đọc ghi hàng đợi trên bộ điều khiển ổ cứng PCIe và bảo vệ tuyệt đối thiết bị âm thanh.",
        TweakSubGroup::Disk, TweakRisk::Caution, true, false, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeStorageMsiMode(),
        });

    // 100b. hw_disk_nvme_ahci_ac (Wave 44 — NVMe & AHCI zero idle/sleep power latency on AC)
    AddTweak(list,
        "hw_disk_nvme_ahci_ac",
        L"Tắt ngủ nguồn sâu ổ cứng SSD khi cắm điện",
        L"Giữ kết nối ổ đĩa tốc độ cao luôn sẵn sàng khi cắm sạc để tránh khựng hình lúc nạp bản đồ game.",
        TweakSubGroup::Disk, TweakRisk::Caution, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakePowerCfgAc(kSubDisk, L"0b2d69d7-a2a1-449c-9680-f91c70521c60", 0, 1),
            MakePowerCfgAc(kSubDisk, L"d639518a-e56d-4345-8af2-b9f32fb26109", 0, 100),
            MakePowerCfgAc(kSubDisk, L"fc7372b6-ab2d-43ee-8797-15e9841f2cca", 0, 1),
        });

    // 100c. hw_disk_ntfs_mft_nocomp (Wave 44 — MFT Zone expansion & disable NTFS compression overhead)
    AddTweak(list,
        "hw_disk_ntfs_mft_nocomp",
        L"Mở rộng vùng bảng tệp và tắt nén ổ đĩa nền",
        L"Giảm phân mảnh bảng quản lý tệp và bỏ gánh nặng nén dữ liệu tự động giúp đọc ghi nhanh hơn.",
        TweakSubGroup::Disk, TweakRisk::Safe, true, false, 0, GpuVendorFilter::Any, IconType::Layers,
        {
            MakeFsutil(L"behavior set mftzone 2", L"behavior set mftzone 1", kFileSystemKey, L"NtfsMftZoneReservation", 2, 1),
            MakeRegDword(HKEY_LOCAL_MACHINE, kFileSystemKey, L"NtfsDisableCompression", 1, 0, true),
        });

    // 100d. hw_disk_ssd_trim_on (Wave 49 — SSD TRIM verified on real SSD)
    AddTweak(list,
        "hw_disk_ssd_trim_on",
        L"Bật lệnh TRIM tối ưu tốc độ ghi cho SSD",
        L"Đảm bảo ổ đĩa thể rắn luôn tự dọn khối trống kịp thời để duy trì tốc độ đọc ghi bền bỉ lâu dài.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeFsutil(L"behavior set DisableDeleteNotify 0", L"behavior set DisableDeleteNotify 1", kFileSystemKey, L"NtfsDisableDeleteNotify", 0, 1),
        });

    // 100e. hw_disk_nvme_write_cache (Wave 49 — Safe NVMe volatile write cache & queue depth on SSD)
    AddTweak(list,
        "hw_disk_nvme_write_cache",
        L"Bật bộ đệm ghi tốc độ cao cho ổ cứng SSD",
        L"Tối ưu cơ chế bộ nhớ đệm ghi và độ sâu hàng đợi điều khiển ổ đĩa tốc độ cao để giảm trễ tải.",
        TweakSubGroup::Disk, TweakRisk::Caution, true, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\stornvme\\Parameters\\Device", L"ForcedUnitAccess", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\stornvme\\Parameters\\Device", L"IoQueueDepth", 64, 32, false),
        });

    // 100f. hw_usb_epm_off (Wave 49 — Disable USB Enhanced Power Management strictly for HID Mouse/Keyboard!)
    AddTweak(list,
        "hw_usb_epm_off",
        L"Tắt quản lý điện năng sâu USB cho chuột phím",
        L"Giữ thiết bị chuột và bàn phím USB phản hồi tức thì, tuyệt đối không chạm vào mạng hay âm thanh.",
        TweakSubGroup::Disk, TweakRisk::Caution, true, false, 0, GpuVendorFilter::Any, IconType::Mouse,
        {
            MakeUsbHidEpmOff(),
        });

    // =========================================================================
    // Wave 51 Stage 3 Disk Stutter Reduction Tweaks (+2 tweaks, ALL optInOnly = true)
    // =========================================================================

    // 100g. hw_disk_storport_idle_off (Fixed SSD/NVMe StorPort idle power off + verified SUB_DISK AC GUIDs)
    AddTweak(list,
        "hw_disk_storport_idle_off",
        L"Tắt chế độ ngủ sâu bộ điều khiển ổ cứng SSD",
        L"Ngăn ổ cứng thể rắn tự ngủ giữa các lần nạp tệp để giảm khựng khi tải màn chơi; hơi tốn pin hơn trên laptop.",
        TweakSubGroup::Disk, TweakRisk::Caution, true, true, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeStorPortIdlePowerOff(),
        });

    // 100h. hw_disk_write_cache_flush_off (RED RISK — Fixed disk write-cache buffer flushing off; battery/UPS only)
    AddTweak(list,
        "hw_disk_write_cache_flush_off",
        L"Tắt xả cưỡng bức bộ đệm ghi ổ cứng",
        L"Giảm độ trễ ghi dữ liệu tức thời cho ổ chính; có rủi ro mất dữ liệu nếu mất điện đột ngột, chỉ dùng trên laptop có pin hoặc PC có UPS.",
        TweakSubGroup::Disk, TweakRisk::Advanced, true, true, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeDiskWriteCacheFlushOff(),
        });

    // 100i. hw_disk_reserved_storage_off (Disable Windows Reserved Storage ~7GB claim on disk)
    AddTweak(list,
        "hw_disk_reserved_storage_off",
        L"Giải phóng dung lượng lưu trữ dự phòng hệ thống",
        L"Tắt cơ chế giữ trước khoảng trống ổ đĩa cho bản cập nhật Windows; có hiệu lực sau lần khởi động lại.",
        TweakSubGroup::Disk, TweakRisk::Caution, true, true, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\ReserveManager", L"ShippedWithReserves", 0, 1, true),
        });

    // 100j. hw_disk_reliability_ts_off (Stop periodic 5-minute disk heartbeat timestamp writes)
    AddTweak(list,
        "hw_disk_reliability_ts_off",
        L"Tắt ghi dấu thời gian định kỳ lên ổ đĩa SSD",
        L"Ngừng ghi nhật ký nhịp hoạt động mỗi vài phút giúp giảm hao mòn ghi nền không cần thiết trên ổ SSD.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Reliability", L"TimeStampInterval", 0, 1, true),
        });

    // 100k. hw_disk_quota_policy_off (Disable NTFS Disk Quota background tracking overhead)
    AddTweak(list,
        "hw_disk_quota_policy_off",
        L"Tắt theo dõi hạn mức dung lượng ổ đĩa nền",
        L"Giảm tải kiểm tra giới hạn dung lượng theo tài khoản trên máy cá nhân khi đọc ghi nhiều tệp nhỏ.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\DiskQuota", L"Enable", 0, 1, false),
        });

    // 100l. hw_disk_file_history_off (Disable Windows File History background disk indexing/writes)
    AddTweak(list,
        "hw_disk_file_history_off",
        L"Tắt sao lưu lịch sử tệp chạy nền của Windows",
        L"Ngừng theo dõi và ghi bản nháp tệp tự động nếu bạn không dùng tính năng File History tích hợp sẵn.",
        TweakSubGroup::Disk, TweakRisk::Caution, false, true, 0, GpuVendorFilter::Any, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\FileHistory", L"Disabled", 1, 0, false),
        });

    // 100m. hw_cpu_mmcss_net_games_prio (MMCSS Tasks\Games GPU & Scheduling Priority only — NEVER touches Tasks\Audio!)
    AddTweak(list,
        "hw_cpu_mmcss_net_games_prio",
        L"Đẩy ưu tiên luồng đồ họa và CPU cho tác vụ trò chơi",
        L"Tối ưu nhánh ưu tiên đa phương tiện riêng cho trò chơi, tuyệt đối không chạm vào tác vụ âm thanh.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Cpu,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"GPU Priority", 8, 8, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Priority", 6, 2, false),
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Scheduling Category", L"High", L"Medium", false),
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"SFIO Priority", L"High", L"Normal", false),
        });

    // 100n. hw_cpu_bg_services_prio_balance (Keep SystemResponsiveness=10 valid decimal for low game latency)
    AddTweak(list,
        "hw_cpu_bg_services_prio_balance",
        L"Cân bằng tỷ lệ CPU dành cho game và ứng dụng nền",
        L"Giảm phần CPU dự trữ cho dịch vụ phụ từ 20% xuống mức tối ưu 10% hợp lệ của Windows.",
        TweakSubGroup::Cpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"SystemResponsiveness", 10, 20, true),
        });

    // 100o. hw_gpu_shader_cache_unlimited_d3d (Enable DirectX Shader Cache retention)
    AddTweak(list,
        "hw_gpu_shader_cache_unlimited_d3d",
        L"Giữ ổn định bộ nhớ đệm đổ bóng DirectX",
        L"Giảm khựng khung hình do biên dịch lại hiệu ứng đồ họa mỗi khi mở lại trò chơi quen thuộc.",
        TweakSubGroup::Gpu, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Monitor,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Direct3D", L"DisableVidMemManager", 0, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Scheduler", L"EnablePreemption", 1, 1, false),
        });

    // 100p. hw_gpu_tdr_delay_safe (Raise TDR recovery window safely from 2s to 8s to avoid false driver resets)
    AddTweak(list,
        "hw_gpu_tdr_delay_safe",
        L"Mở rộng ngưỡng chờ phản hồi trình điều khiển đồ họa",
        L"Hạn chế lỗi văng game do card đồ họa bận xử lý cảnh nặng vượt mốc 2 giây mặc định của Windows.",
        TweakSubGroup::Gpu, TweakRisk::Caution, true, true, 0, GpuVendorFilter::Any, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"TdrDelay", 8, 2, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"TdrDdiDelay", 10, 5, false),
        });

    // 100q. hw_gpu_fullscreen_fso_opt (Disable GameBar/Fullscreen auto-nagging overlays globally)
    AddTweak(list,
        "hw_gpu_fullscreen_fso_opt",
        L"Tắt tối ưu cửa sổ toàn màn hình cũ của GameDVR",
        L"Giúp trò chơi DirectX giữ tốc độ quét trực tiếp ổn định hơn khi chuyển qua lại giữa các màn hình.",
        TweakSubGroup::Gpu, TweakRisk::Caution, false, false, 0, GpuVendorFilter::Any, IconType::Monitor,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_FSEBehaviorMode", 2, 0, true),
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_HonorUserFSEBehaviorMode", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_DXGIHonorFSEWindowsCompatible", 1, 0, false),
        });

    // 100r. hw_ram_prefetch_superfetch_ssd_opt (Optimize Prefetcher parameters for fast SSD game launches)
    AddTweak(list,
        "hw_ram_prefetch_superfetch_ssd_opt",
        L"Tối ưu bộ nạp trước chỉ dành cho khởi động máy",
        L"Giảm đọc ghi ngầm của Prefetch cho ứng dụng nền mà vẫn giữ tăng tốc khởi động hệ điều hành.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters", L"EnablePrefetcher", 2, 3, true),
        });

    // 100s. hw_ram_clear_pagefile_shutdown_off (Ensure ClearPageFileAtShutdown stays 0 for fast shutdown)
    AddTweak(list,
        "hw_ram_clear_pagefile_shutdown_off",
        L"Tắt xóa tệp hoán đổi bộ nhớ khi tắt máy",
        L"Giúp tắt và khởi động lại máy nhanh hơn rõ rệt bằng cách bỏ bước ghi đè toàn bộ tệp bộ nhớ ảo.",
        TweakSubGroup::Ram, TweakRisk::Safe, false, false, 0, GpuVendorFilter::Any, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management", L"ClearPageFileAtShutdown", 0, 0, true),
        });

    // 100t. hw_disk_ntfs_8dot3_off (Disable legacy 8.3 short filename creation on NTFS volumes)
    AddTweak(list,
        "hw_disk_ntfs_8dot3_off",
        L"Tắt tạo tên tệp ngắn 8.3 cũ trên ổ đĩa NTFS",
        L"Tăng tốc tạo và quét thư mục chứa hàng nghìn tệp trò chơi nhỏ mà không ảnh hưởng phần mềm hiện đại.",
        TweakSubGroup::Disk, TweakRisk::Safe, false, true, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"NtfsDisable8dot3NameCreation", 1, 2, true),
        });

    // 100u. hw_disk_ntfs_memory_usage_2 (Increase NTFS metadata paged cache safely for large game libraries)
    AddTweak(list,
        "hw_disk_ntfs_memory_usage_2",
        L"Mở rộng bộ nhớ đệm tra cứu thư mục ổ đĩa NTFS",
        L"Giúp duyệt tệp và nạp bản đồ có nhiều tài nguyên nhỏ nhanh hơn, an toàn trên cả RAM 8 GB trở lên.",
        TweakSubGroup::Disk, TweakRisk::Caution, true, true, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"NtfsMemoryUsage", 2, 1, false),
        });

    // 100v. hw_disk_nvme_coalescing_off (Reduce NVMe interrupt/power coalescing delay on desktop/AC)
    AddTweak(list,
        "hw_disk_nvme_coalescing_off",
        L"Tắt gom ngắt kiểm tra ổ cứng tiết kiệm điện",
        L"Giảm độ trễ truy xuất tức thời cho ổ SSD khi nạp màn chơi lớn; có hiệu lực sau khi khởi động lại.",
        TweakSubGroup::Disk, TweakRisk::Caution, true, true, 0, GpuVendorFilter::Any, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"CoalescingTimerInterval", 0, 1, false),
        });

    // Security Opt-In Hardware tweaks (default OFF, NEVER auto-enabled!)
    {
        TweakAction cfgAct{};
        cfgAct.kind = ActionKind::IfeoGameCfgOff;
        AddTweak(list,
            "hw_sec_game_cfg_off",
            L"Tắt kiểm tra luồng CFG riêng theo tệp game (.exe)",
            L"Giảm độ trễ gọi hàm DX12/CPU cho game đã cài qua IFEO. Cảnh báo: giảm bảo vệ bộ nhớ game và có thể xung đột anti-cheat (Vanguard/EAC/BattlEye).",
            TweakSubGroup::Cpu, TweakRisk::Advanced, false, true, 0, GpuVendorFilter::Any, IconType::Cpu,
            {cfgAct});
        list.back().minOsBuild = 10240u;
        list.back().expertOnly = true;
    }

    ApplyWave53ClassificationToList(list);
    return list;
}

} // namespace volt
