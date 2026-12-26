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

TweakAction MakeRegQword(HKEY hive,
                         const wchar_t* subKey,
                         const wchar_t* valueName,
                         uint64_t applyVal,
                         uint64_t revertVal = 0,
                         bool hasDefaultRevert = false) {
    TweakAction a{};
    a.kind = ActionKind::RegQword;
    a.hive = hive;
    a.subKey = subKey;
    a.valueName = valueName;
    a.qwordApply = applyVal;
    a.qwordDefaultRevert = revertVal;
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

TweakAction MakeRegMultiSz(HKEY hive,
                           const wchar_t* subKey,
                           const wchar_t* valueName,
                           const wchar_t* applyVal,
                           const wchar_t* revertVal = L"",
                           bool hasDefaultRevert = false) {
    TweakAction a{};
    a.kind = ActionKind::RegMultiSz;
    a.hive = hive;
    a.subKey = subKey;
    a.valueName = valueName;
    a.strApply = applyVal;
    a.strDefaultRevert = revertVal;
    a.hasDefaultRevert = hasDefaultRevert;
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

TweakAction MakeNicMsiMode() {
    TweakAction a{};
    a.kind = ActionKind::NicMsiMode;
    return a;
}

TweakAction MakeGpuInterruptAffinity() {
    TweakAction a{};
    a.kind = ActionKind::GpuInterruptAffinity;
    return a;
}

TweakAction MakeIfeoGamePerfPreset() {
    TweakAction a{};
    a.kind = ActionKind::IfeoGamePerfPreset;
    return a;
}

TweakAction MakeModernStandbyS3Off() {
    TweakAction a{};
    a.kind = ActionKind::ModernStandbyS3Off;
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

TweakAction MakeTaskDisable(const wchar_t* taskPath) {
    TweakAction a{};
    a.kind = ActionKind::ScheduledTaskDisable;
    a.taskPath = taskPath;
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

TweakAction MakeBcdedit(const wchar_t* cmdApply,
                        const wchar_t* cmdRevert,
                        const wchar_t* queryToken) {
    TweakAction a{};
    a.kind = ActionKind::BcdeditCommand;
    a.commandApply = cmdApply;
    a.commandRevert = cmdRevert;
    a.queryToken = queryToken;
    return a;
}

void AddTweak(std::vector<TweakDef>& list,
              const char* id,
              const wchar_t* title,
              const wchar_t* description,
              TweakRisk risk,
              bool requiresReboot,
              bool optInOnly,
              IconType icon,
              std::vector<TweakAction> actions,
              int minRamGbForAuto = 0) {
    TweakDef d{};
    d.id = id;
    d.title = title;
    d.description = description;
    d.mainGroup = TweakMainGroup::Advanced;
    d.subGroup = TweakSubGroup::None;
    d.risk = risk;
    d.requiresReboot = requiresReboot;
    d.optInOnly = optInOnly;
    d.minRamGbForAuto = minRamGbForAuto;
    d.gpuFilter = GpuVendorFilter::Any;
    d.icon = icon;
    d.actions = std::move(actions);
    list.push_back(std::move(d));
}

} // namespace

std::vector<TweakDef> BuildAdvancedTweaks() {
    std::vector<TweakDef> list;
    list.reserve(73);

    constexpr const wchar_t* kSubSleep     = L"238c9fa8-0aad-41ed-83f4-97be242c8f20";
    constexpr const wchar_t* kSubProcessor = L"54533251-82be-4824-96c1-47b60b740d00";
    constexpr const wchar_t* kSubPciExp    = L"501a4d13-42af-4429-9fd1-a8218c268e20";
    constexpr const wchar_t* kSubDisk      = L"0012ee47-9041-4b5d-9b77-535fba8b1442";
    constexpr const wchar_t* kSubUsb       = L"2a737441-1930-4402-8d77-b2bebba308a3";
    constexpr const wchar_t* kMemMgmtKey =
        L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management";
    constexpr const wchar_t* kKernelKey =
        L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel";

    // =========================================================================
    // Advanced (71 tweaks: 26 core + 20 extreme + 8 Wave 44 + 16 Wave 49 + 1 Wave 51 tweak)
    // =========================================================================

    // 126. adv_end_task
    AddTweak(list,
        "adv_end_task",
        L"Bật nút đóng nhanh ứng dụng trên thanh tác vụ",
        L"Thêm tùy chọn buộc dừng ngay phần mềm bị treo khi nhấp chuột phải vào biểu tượng thanh tác vụ.",
        TweakRisk::Safe, false, false, IconType::Layout,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\TaskbarDeveloperSettings", L"TaskbarEndTask", 1, 0, true),
        });

    // 127. adv_fast_startup
    AddTweak(list,
        "adv_fast_startup",
        L"Tắt khởi động nhanh để làm mới hệ thống sạch",
        L"Tắt hẳn nhân hệ điều hành mỗi lần tắt máy giúp tránh tích tụ lỗi trình điều khiển và rò RAM.",
        TweakRisk::Safe, false, false, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"HiberbootEnabled", 0, 1, true),
        });

    // 128. adv_device_meta
    AddTweak(list,
        "adv_device_meta",
        L"Tắt tải tự động siêu dữ liệu thiết bị",
        L"Ngăn Windows tự kết nối mạng tải biểu tượng và thông tin mô tả thiết bị ngoại vi chạy nền.",
        TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Device Metadata", L"PreventDeviceMetadataFromNetwork", 1, 0, true),
        });

    // 129. adv_maint_wake
    AddTweak(list,
        "adv_maint_wake",
        L"Chặn bảo trì tự động đánh thức máy tính",
        L"Ngăn hệ thống tự mở máy lúc đang ngủ để chạy kiểm tra bảo trì định kỳ ngoài ý muốn.",
        TweakRisk::Caution, false, false, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Schedule\\Maintenance", L"MaintenanceDisabled", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate\\AU", L"AUPowerManagement", 0, 1, false),
        });

    // 130. adv_crash_dump
    AddTweak(list,
        "adv_crash_dump",
        L"Tắt ghi tệp nhật ký sự cố dung lượng lớn",
        L"Ngừng tạo tệp sao lưu bộ nhớ khổng lồ khi gặp màn hình xanh để tiết kiệm dung lượng ổ đĩa.",
        TweakRisk::Safe, false, false, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\CrashControl", L"CrashDumpEnabled", 0, 7, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\CrashControl", L"LogEvent", 0, 1, true),
        });

    // 131. adv_wu_drivers
    AddTweak(list,
        "adv_wu_drivers",
        L"Chặn Windows Update tự ghi đè trình điều khiển",
        L"Giữ nguyên phiên bản trình điều khiển đồ họa và phần cứng bạn đã cài đặt ổn định.",
        TweakRisk::Caution, false, false, IconType::Wrench,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate", L"ExcludeWUDriversInQualityUpdate", 1, 0, false),
        });

    // 132. adv_wu_no_reboot
    AddTweak(list,
        "adv_wu_no_reboot",
        L"Chặn tự khởi động lại khi đang đăng nhập",
        L"Ngăn bản cập nhật Windows tự khởi động lại máy bất ngờ khi bạn đang làm việc hoặc chơi game.",
        TweakRisk::Caution, false, false, IconType::BellOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate\\AU", L"NoAutoRebootWithLoggedOnUsers", 1, 0, false),
        });

    // 133. adv_sensors
    AddTweak(list,
        "adv_sensors",
        L"Tắt dịch vụ cảm biến xoay và ánh sáng nền",
        L"Dừng các dịch vụ theo dõi cảm biến không cần thiết trên máy tính để bàn và laptop thông thường.",
        TweakRisk::Safe, false, false, IconType::Sliders,
        {
            MakeService(L"SensrSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"SensorService", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"SensorDataService", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 134. adv_insider_lock
    AddTweak(list,
        "adv_insider_lock",
        L"Khóa kênh thử nghiệm bản dựng Windows",
        L"Ngăn hệ thống tự tham gia chương trình thử nghiệm bản dựng sớm gây kém ổn định.",
        TweakRisk::Safe, false, false, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\PreviewBuilds", L"AllowBuildPreview", 0, 1, false),
        });

    // 135. adv_wer_reg
    AddTweak(list,
        "adv_wer_reg",
        L"Tắt cơ chế ghi nhận báo cáo lỗi hệ thống",
        L"Ngừng thu thập và lưu trữ hồ sơ lỗi ứng dụng tự động nhằm giảm tải ghi ổ đĩa nền.",
        TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Windows Error Reporting", L"Disabled", 1, 0, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Error Reporting", L"Disabled", 1, 0, false),
        });

    // 136. adv_telemetry_tasks (6 exact Windows telemetry scheduled tasks)
    AddTweak(list,
        "adv_telemetry_tasks",
        L"Tắt 6 tác vụ nền thu thập dữ liệu định kỳ",
        L"Vô hiệu hóa các lịch chạy ngầm thống kê tương thích, cải tiến trải nghiệm và gửi lỗi.",
        TweakRisk::Safe, false, false, IconType::Layers,
        {
            MakeTaskDisable(L"\\Microsoft\\Windows\\Application Experience\\Microsoft Compatibility Appraiser"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Application Experience\\ProgramDataUpdater"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Customer Experience Improvement Program\\Consolidator"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Customer Experience Improvement Program\\UsbCeip"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Maps\\MapsToastTask"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Windows Error Reporting\\QueueReporting"),
        });

    // 137. adv_appcompat
    AddTweak(list,
        "adv_appcompat",
        L"Tắt bộ thu thập dữ liệu tương thích ứng dụng",
        L"Ngừng quét lập danh sách phần mềm nền của bộ kiểm tra tương thích ứng dụng Windows.",
        TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\AppCompat", L"AITEnable", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\AppCompat", L"DisableInventory", 1, 0, false),
        });

    // 138. adv_cloud_clipboard
    AddTweak(list,
        "adv_cloud_clipboard",
        L"Tắt đồng bộ lịch sử sao chép lên đám mây",
        L"Giữ dữ liệu sao chép chỉ lưu cục bộ trên máy, tránh đồng bộ văn bản nhạy cảm ra ngoài.",
        TweakRisk::Safe, false, false, IconType::Keyboard,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"AllowCrossDeviceClipboard", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"AllowClipboardHistory", 0, 1, false),
        });

    // 139. adv_remote_assist
    AddTweak(list,
        "adv_remote_assist",
        L"Tắt tính năng hỗ trợ điều khiển từ xa",
        L"Đóng cổng mời trợ giúp từ xa mặc định của Windows để tăng cường an toàn cho máy cá nhân.",
        TweakRisk::Safe, false, false, IconType::Wifi,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Remote Assistance", L"fAllowToGetHelp", 0, 1, true),
        });

    // 140. adv_autologger_diag
    AddTweak(list,
        "adv_autologger_diag",
        L"Tắt trình tự ghi nhật ký chẩn đoán khởi động",
        L"Ngừng phiên ghi nhật ký sự kiện tự động lúc khởi động để giảm thao tác ghi nền.",
        TweakRisk::Safe, true, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\AutoLogger-Diagtrack-Listener", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\SQMLogger", L"Start", 0, 1, true),
        });

    // 141. adv_cloud_content
    AddTweak(list,
        "adv_cloud_content",
        L"Chặn tính năng quảng bá nội dung đám mây",
        L"Tắt nhóm chính sách tải nội dung tiêu dùng và đề xuất ứng dụng từ đám mây của Windows.",
        TweakRisk::Safe, false, false, IconType::Sparkles,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\CloudContent", L"DisableWindowsConsumerFeatures", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\CloudContent", L"DisableSoftLanding", 1, 0, false),
        });

    // 142. adv_logon_acrylic
    AddTweak(list,
        "adv_logon_acrylic",
        L"Tắt hiệu ứng làm mờ màn hình đăng nhập",
        L"Giúp màn hình đăng nhập hiển thị sắc nét và phản hồi nhanh hơn ngay sau khi mở máy.",
        TweakRisk::Safe, false, false, IconType::Monitor,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"DisableAcrylicBackgroundOnLogon", 1, 0, false),
        });

    // 143. adv_kill_svc_timeout
    AddTweak(list,
        "adv_kill_svc_timeout",
        L"Rút ngắn thời gian chờ dừng dịch vụ khi tắt máy",
        L"Giảm giới hạn chờ dịch vụ nền phản hồi để quá trình tắt máy hoặc khởi động lại diễn ra nhanh.",
        TweakRisk::Safe, false, false, IconType::Clock,
        {
            MakeRegString(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control", L"WaitToKillServiceTimeout", L"2000", L"5000", true),
        });

    // 144. adv_verbose_boot
    AddTweak(list,
        "adv_verbose_boot",
        L"Hiển thị chi tiết trạng thái khi khởi động",
        L"Hiện rõ từng bước tải dịch vụ lúc bật và tắt máy để dễ theo dõi nếu hệ thống chậm.",
        TweakRisk::Safe, false, false, IconType::Wrench,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"VerboseStatus", 1, 0, true),
        });

    // 145. adv_low_disk_warn
    AddTweak(list,
        "adv_low_disk_warn",
        L"Tắt thông báo cảnh báo dung lượng ổ đĩa thấp",
        L"Ẩn thông báo nhắc liên tục khi một phân vùng ổ đĩa còn ít dung lượng trống.",
        TweakRisk::Safe, false, false, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoLowDiskSpaceChecks", 1, 0, false),
        });

    // 146. adv_biometric
    AddTweak(list,
        "adv_biometric",
        L"Tắt dịch vụ đăng nhập sinh trắc học nền",
        L"Chỉ nên bật nếu máy tính không sử dụng cảm biến vân tay hay nhận diện khuôn mặt.",
        TweakRisk::Caution, false, true, IconType::Shield,
        {
            MakeService(L"WbioSrvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 147. adv_rtc_wake
    AddTweak(list,
        "adv_rtc_wake",
        L"Tắt bộ hẹn giờ tự đánh thức khi cắm điện",
        L"Ngăn tác vụ nền tự đánh thức máy khỏi chế độ ngủ khi đang cắm nguồn điện lưới.",
        TweakRisk::Safe, false, false, IconType::Gauge,
        {
            MakePowerCfgAc(kSubSleep, L"bd3b718a-0680-4d9d-8ab2-e1d2b4ac806d", 0, 1),
        });

    // 148. adv_uwp_away_delay
    AddTweak(list,
        "adv_uwp_away_delay",
        L"Tắt độ trễ khởi chạy ứng dụng lúc đăng nhập",
        L"Bỏ khoảng trễ chờ mặc định khi nạp ứng dụng và tiến trình lúc vừa vào màn hình chính.",
        TweakRisk::Safe, false, false, IconType::Cpu,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Serialize", L"StartupDelayInMSec", 0, 10000, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Serialize", L"WaitForIdleState", 0, 1, false),
        });

    // 149. adv_hyperv_off (Opt-in ONLY, default OFF — RULE/03 & Wave 50 PHẦN 2.4 compliant!)
    AddTweak(list,
        "adv_hyperv_off",
        L"Tắt nền tảng ảo hóa Hyper-V khi chơi game",
        L"Tắt lớp ảo hóa nền khi chơi game; cảnh báo có thể làm WSL2, Docker và giả lập BlueStacks/MSI chạy Hyper-V không khởi chạy được.",
        TweakRisk::Advanced, true, true, IconType::Layers,
        {
            MakeBcdedit(L"/set hypervisorlaunchtype off", L"/set hypervisorlaunchtype auto", L"hypervisorlaunchtype=off"),
        });

    // 150. adv_vbs_hvci consolidated into canonical adv_sec_vbs_hvci_off (#180) to eliminate duplicate registry overlap!

    // 151. adv_spectre_mitigation (Verified Microsoft KB4073119 bitmask: 0x3 disables Spectre v2 + Meltdown only)
    AddTweak(list,
        "adv_spectre_mitigation",
        L"Tắt lớp giảm thiểu lỗ hổng suy đoán CPU (Spectre v2 & Meltdown)",
        L"Ghi bitmask chính thức 3/3 (KB4073119) để thu hồi hiệu năng trên CPU đời cũ; cảnh báo: giảm bảo mật phần cứng và cần khởi động lại (không hỗ trợ tắt MDS/L1TF/SSB vì chưa có bitmask tắt chính thức).",
        TweakRisk::Advanced, true, true, IconType::Cpu,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"FeatureSettingsOverride", 3, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"FeatureSettingsOverrideMask", 3, 0, false),
        });

    // =========================================================================
    // Phase 26 Extreme Opt-In Tweaks (+20 tweaks: #152 - #171, all optInOnly)
    // =========================================================================

    // 152. adv_cfg_sehop_off
    AddTweak(list,
        "adv_cfg_sehop_off",
        L"Tắt kiểm tra luồng và bảo vệ chuỗi ngoại lệ nhân",
        L"Loại bỏ bước kiểm duyệt luồng thực thi ở tầng nhân giúp giảm trễ CPU; làm giảm mức bảo mật hệ thống.",
        TweakRisk::Advanced, true, true, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kKernelKey, L"DisableExceptionChainValidation", 1, 0, false),
            MakeRegQword(HKEY_LOCAL_MACHINE, kKernelKey, L"MitigationOptions", 0x0000000000000200ULL, 0ULL, false),
        });

    // 153. adv_smartscreen_off
    AddTweak(list,
        "adv_smartscreen_off",
        L"Tắt bộ lọc kiểm tra tệp và liên kết trực tuyến",
        L"Bỏ bước gửi kiểm tra tệp tải về và liên kết web qua máy chủ đám mây giúp mở ứng dụng tức thì hơn.",
        TweakRisk::Advanced, false, true, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableSmartScreen", 0, 1, false),
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"ShellSmartScreenLevel", L"Off", L"Warn", false),
            MakeRegDword(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AppHost", L"EnableWebContentEvaluation", 0, 1, true),
        });

    // 154. adv_uac_minimal (keeps EnableLUA=1 so Store apps never break)
    AddTweak(list,
        "adv_uac_minimal",
        L"Hạ mức xác nhận tài khoản quản trị về tối thiểu",
        L"Tự động chấp thuận quyền quản trị không làm tối màn hình nhưng vẫn giữ ứng dụng Store hoạt động.",
        TweakRisk::Advanced, false, true, IconType::Sliders,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"ConsentPromptBehaviorAdmin", 0, 5, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"PromptOnSecureDesktop", 0, 1, true),
        });

    // 157. adv_credential_guard_off
    AddTweak(list,
        "adv_credential_guard_off",
        L"Tắt cách ly bảo mật thông tin đăng nhập phần cứng",
        L"Vô hiệu hóa lớp cô lập tiến trình xác thực nền giúp giảm tiêu hao CPU ảo hóa trên máy chơi game.",
        TweakRisk::Advanced, true, true, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Lsa", L"LsaCfgFlags", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Lsa", L"RunAsPPL", 0, 1, false),
        });

    // 158. adv_dma_guard_off
    AddTweak(list,
        "adv_dma_guard_off",
        L"Tắt lớp kiểm duyệt truy cập bộ nhớ thiết bị ngoài",
        L"Bỏ bước kiểm soát truy cập bộ nhớ trực tiếp của cổng ngoại vi để giảm trễ truyền dữ liệu phần cứng.",
        TweakRisk::Advanced, true, true, IconType::Wrench,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Kernel DMA Protection", L"DeviceEnumerationPolicy", 2, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard", L"Locked", 0, 1, false),
        });

    // 159. adv_pagefile_disable
    AddTweak(list,
        "adv_pagefile_disable",
        L"Tắt hoàn toàn tệp hoán đổi bộ nhớ ảo trên ổ đĩa",
        L"Ép hệ thống xử lý hoàn toàn trên RAM vật lý để tránh trễ ổ cứng; chỉ nên bật khi máy dư nhiều RAM.",
        TweakRisk::Advanced, true, true, IconType::HardDrive,
        {
            MakeRegMultiSz(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"PagingFiles", L"", L"?:\\pagefile.sys", true),
        },
        16);

    // 160. adv_mmagent_all_off
    AddTweak(list,
        "adv_mmagent_all_off",
        L"Tắt đồng thời nén bộ nhớ và gộp trang nền",
        L"Vô hiệu hóa cả hai tác vụ nén và so khớp trang RAM chạy nền giúp giảm tải CPU trên máy từ 16 GB RAM.",
        TweakRisk::Caution, true, true, IconType::MemoryStick,
        {
            MakePowerShell(L"Disable-MMAgent -MemoryCompression -PageCombining",
                           L"Enable-MMAgent -MemoryCompression -PageCombining",
                           L"mmagent_all"),
        },
        16);

    // 161. adv_kernel_pool_opt
    AddTweak(list,
        "adv_kernel_pool_opt",
        L"Tối ưu phân bổ vùng nhớ đệm nhân hệ điều hành",
        L"Cân chỉnh ngưỡng cấp phát vùng nhớ đệm lõi để hệ thống phản hồi ổn định khi mở nhiều ứng dụng nặng.",
        TweakRisk::Caution, true, true, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"FeatureSettings", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"PoolUsageMaximum", 60, 80, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"SessionPoolSize", 48, 4, false),
        });

    // 162. adv_worker_threads_opt (ZERO key overlap with ov_svc_svchost)
    AddTweak(list,
        "adv_worker_threads_opt",
        L"Mở rộng luồng xử lý nền khẩn cấp của nhân",
        L"Tăng số luồng thực thi ưu tiên của hệ điều hành giúp giải quyết hàng đợi tác vụ nhanh hơn khi tải cao.",
        TweakRisk::Caution, true, true, IconType::Cpu,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Executive", L"AdditionalCriticalWorkerThreads", 16, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Executive", L"AdditionalDelayedWorkerThreads", 16, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kMemMgmtKey, L"NonPagedPoolSize", 0, 0, true),
        });

    // 163. adv_bcd_tsc_enhanced
    AddTweak(list,
        "adv_bcd_tsc_enhanced",
        L"Đồng bộ bộ đếm xung nhịp CPU độ trễ thấp nhất",
        L"Dùng cơ chế đồng bộ bộ đếm thời gian trực tiếp phần cứng và bỏ đồng hồ nền gây trễ khi chơi game.",
        TweakRisk::Advanced, true, true, IconType::Clock,
        {
            MakeBcdedit(L"/set tscsyncpolicy Enhanced", L"/deletevalue tscsyncpolicy", L"tscsyncpolicy=enhanced"),
            MakeBcdedit(L"/deletevalue useplatformclock", L"", L"useplatformclock"),
        });

    // 164. adv_cpu_cstates_off (Wave 53 A2.1: honest title/desc, real PERFEPP ...6863, PROCTHROTTLEMIN=100 desktop-only via TweakEngine!)
    AddTweak(list,
        "adv_cpu_cstates_off",
        L"Tối ưu phản hồi xung CPU và tăng tốc khi cắm sạc",
        L"Ưu tiên phản hồi xung nhịp, mở khóa nhân và tăng tốc chủ động khi cắm nguồn; máy bàn giữ xung tối thiểu cao.",
        TweakRisk::Advanced, false, true, IconType::Gauge,
        {
            MakePowerCfgAc(kSubProcessor, L"5d76a2ca-e8c0-402f-a133-2158492d58ad", 0, 0),
            MakePowerCfgAc(kSubProcessor, L"36687f9e-e3a5-4dbf-b1dc-15eb381c6863", 0, 33),
            MakePowerCfgAc(kSubProcessor, L"893dee8e-2bef-41e0-89c6-b55d0929964c", 100, 5),
            MakePowerCfgAc(kSubProcessor, L"0cc5b647-c1df-4637-891a-dec35c318583", 100, 5),
            MakePowerCfgAc(kSubProcessor, L"be337238-0d82-4146-a960-4f3749d470c7", 2, 1),
        });

    // 165. adv_nic_msi_mode (Network PCI adapters ONLY — strictly protects Audio/MEDIA)
    AddTweak(list,
        "adv_nic_msi_mode",
        L"Bật chế độ ngắt trực tiếp cho card mạng PCI",
        L"Giảm độ trễ truyền gói tin trên bộ điều khiển mạng vật lý, luôn bảo vệ tuyệt đối thiết bị âm thanh.",
        TweakRisk::Advanced, true, true, IconType::Wifi,
        {
            MakeNicMsiMode(),
        });

    // 166. adv_dpc_distribute_timers
    AddTweak(list,
        "adv_dpc_distribute_timers",
        L"Phân bổ đều bộ định thời và ngắt giữa các nhân",
        L"Trải đều tác vụ định thời hệ thống sang nhiều nhân CPU thay vì dồn vào nhân đầu tiên gây khựng.",
        TweakRisk::Caution, true, true, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kKernelKey, L"DistributeTimers", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kKernelKey, L"DisableTsx", 0, 1, false),
        });

    // 167. adv_win32_prio_extreme
    AddTweak(list,
        "adv_win32_prio_extreme",
        L"Khóa chu kỳ ưu tiên ngắn tối đa cho trò chơi",
        L"Nâng mức ưu tiên đồng hồ hệ thống và cửa sổ đang mở giúp phản hồi thao tác mượt khi chơi toàn màn hình.",
        TweakRisk::Caution, false, true, IconType::Cpu,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"Win32PrioritySeparation", 0x26u, 2u, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"IRQ8Priority", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"IRQ0Priority", 1, 0, false),
        });

    // 168. adv_mmcss_net_unthrottle (NEVER touches Tasks\Audio!)
    AddTweak(list,
        "adv_mmcss_net_unthrottle",
        L"Gỡ giới hạn băng thông đa phương tiện nền",
        L"Tắt chế độ giảm tốc truyền mạng khi chạy ứng dụng nền mà không tác động tới cấu hình âm thanh.",
        TweakRisk::Caution, false, true, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"NetworkThrottlingIndex", 0xFFFFFFFFu, 10u, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"NoLazyMode", 1, 0, false),
        });

    // 169. adv_gpu_preemption_global (Wave 44 scrubbed: ZERO DisablePreemption=1 / EnablePreemption=0; safe WDDM low-latency scheduler!)
    AddTweak(list,
        "adv_gpu_preemption_global",
        L"Tối ưu bộ lập lịch đồ họa độ trễ thấp an toàn",
        L"Giữ ổn định cơ chế chuyển tác vụ đồ họa chuẩn đồng thời bỏ độ trễ chuyển trạng thái nghỉ GPU.",
        TweakRisk::Caution, true, true, IconType::Monitor,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Scheduler", L"EnablePreemption", 1, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Scheduler", L"VsyncIdleTimeout", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Power", L"DefaultD3TransitionLatencyActivelyUsed", 0, 1, false),
        });

    // 170. adv_dwm_flip_latency
    AddTweak(list,
        "adv_dwm_flip_latency",
        L"Giảm tối đa hàng đợi khung hình kết xuất cửa sổ",
        L"Thu gọn độ trễ hàng đợi dựng hình và tắt lớp phủ tăng tốc phần cứng để khung hình phản hồi tức thì.",
        TweakRisk::Advanced, true, true, IconType::Layout,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\DWM", L"MaxQueuedPolls", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\DWM", L"OverlayMinFPS", 0, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"DisableOverlays", 1, 0, false),
        });

    // 171. adv_nvme_extreme_io
    AddTweak(list,
        "adv_nvme_extreme_io",
        L"Tối ưu hàng đợi đọc ghi tốc độ cao cho ổ SSD",
        L"Tắt ngủ nguồn điều khiển ổ đĩa tốc độ cao, tăng kích thước khối liên tiếp và tắt mã hóa hệ thống tệp.",
        TweakRisk::Caution, true, true, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\stornvme\\Parameters\\Device", L"IdlePowerMode", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"ContigFileAllocSize", 1536, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"NtfsDisableEncryption", 1, 0, true),
        });

    // =========================================================================
    // Wave 44 Ultra-Deep Tweaks (+8 tweaks: #172 - #179)
    // =========================================================================

    // 172. adv_timer_coalesce_off (Complements ov_lat_timer GlobalTimerResolutionRequests=1 with ZERO key overlap)
    AddTweak(list,
        "adv_timer_coalesce_off",
        L"Tắt gom nhịp bộ định thời nhân hệ điều hành",
        L"Ngăn hệ thống trì hoãn và gộp các nhịp hẹn giờ nền giúp nhịp khung hình đều hơn khi chơi game.",
        TweakRisk::Caution, true, false, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"CoalescingTimerInterval", 0, 32, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kKernelKey, L"SerializeTimerExpiration", 0, 1, false),
        });

    // 173. adv_etw_autologger_deep (9 safe ETW Autologgers; NEVER EventLog-System/Application/WiFiSession!)
    AddTweak(list,
        "adv_etw_autologger_deep",
        L"Tắt sâu 9 trình tự ghi nhật ký chẩn đoán nền",
        L"Vô hiệu hóa các phiên ghi nhật ký đo đạc thừa trong khi bảo vệ tuyệt đối nhật ký hệ thống và Wi-Fi.",
        TweakRisk::Safe, true, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\DiagLog", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\ReadyBoot", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\CloudExperienceHostOobe", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\FaceRecoTel", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\FaceUnlock", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\LwtNetLog", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\NtfsLog", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\UBPM", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\Circular Kernel Context Logger", L"Start", 0, 1, true),
        });

    // 174. adv_sched_tasks_ultra (12 distinct verified safe bloat Scheduled Tasks — ZERO overlap with adv_telemetry_tasks)
    AddTweak(list,
        "adv_sched_tasks_ultra",
        L"Tắt sâu 12 tác vụ lên lịch chạy ngầm dư thừa",
        L"Dừng các lịch tự thu thập chẩn đoán ổ đĩa, phản hồi, bản đồ, giọng nói và đồng bộ thư mục nền.",
        TweakRisk::Safe, false, false, IconType::Layers,
        {
            MakeTaskDisable(L"\\Microsoft\\Windows\\DiskDiagnostic\\Microsoft-Windows-DiskDiagnosticDataCollector"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Feedback\\Siuf\\DmClient"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Feedback\\Siuf\\DmClientOnScenarioDownload"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Application Experience\\StartupAppTask"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Application Experience\\PcaPatchDbTask"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Autochk\\Proxy"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Maps\\MapsUpdateTask"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Speech\\SpeechModelDownloadTask"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Power Efficiency Diagnostics\\AnalyzeSystem"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Flighting\\OneSettings\\RefreshCache"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Work Folders\\Work Folders Logon Synchronization"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Work Folders\\Work Folders Maintenance Work"),
        });

    // 175. adv_aux_drivers_start4 (Safe non-boot/non-audio/non-network/non-USB aux drivers Start=4; ZERO .sys deletion!)
    AddTweak(list,
        "adv_aux_drivers_start4",
        L"Tắt nhóm trình điều khiển phụ trợ không cần thiết",
        L"Chặn tải các trình điều khiển đo điện năng, báo âm bo mạch và bộ nhớ phụ khi khởi động lại máy.",
        TweakRisk::Caution, true, true, IconType::Wrench,
        {
            MakeService(L"Beep", SERVICE_DISABLED, SERVICE_SYSTEM_START, false),
            MakeService(L"GpuEnergyDrv", SERVICE_DISABLED, SERVICE_SYSTEM_START, false),
            MakeService(L"Telemetry", SERVICE_DISABLED, SERVICE_BOOT_START, false),
            MakeService(L"rdpbus", SERVICE_DISABLED, SERVICE_DEMAND_START, false),
            MakeService(L"rdyboost", SERVICE_DISABLED, SERVICE_BOOT_START, false),
        });

    // 176. adv_usb_hub_ac_lan_only (HARD-LOCKED on Laptop & DesktopWifi; enabled ONLY on DesktopLan!)
    AddTweak(list,
        "adv_usb_hub_ac_lan_only",
        L"Tắt chờ ngủ sâu bộ chia cổng USB cho chuột phím",
        L"Giữ bộ chia cổng USB luôn phản hồi tức thì trên máy bàn cắm dây LAN; khóa cứng trên Laptop và Wi-Fi.",
        TweakRisk::Caution, true, true, IconType::Sliders,
        {
            MakePowerCfgAc(kSubUsb, L"0853a681-27c8-4100-a2fd-82013e970683", 0, 2000),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\USB", L"DisableSelectiveSuspend", 1, 0, false),
        });

    // 177. adv_dwm_compose_lowlat (Distinct DWM composition overhead reduction — ZERO overlap with hw_gpu_mpo/adv_dwm_flip_latency)
    AddTweak(list,
        "adv_dwm_compose_lowlat",
        L"Giảm tải bộ kết xuất cửa sổ và ảnh thu nhỏ nền",
        L"Tắt lưu ảnh xem trước cửa sổ ẩn và hiệu ứng chuyển động dư thừa của trình quản lý màn hình.",
        TweakRisk::Safe, false, false, IconType::Monitor,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AlwaysHibernateThumbnails", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\DWM", L"AnimationAttributionEnabled", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\DWM", L"ForceEffectMode", 0, 2, false),
        });

    // 178. adv_csrss_input_resp (Distinct instant foreground focus & input hook timeout — ZERO overlap with ov_lat_kill_timeout)
    AddTweak(list,
        "adv_csrss_input_resp",
        L"Tăng tốc phản hồi chuyển cửa sổ và tín hiệu nhập",
        L"Loại bỏ độ trễ khóa chuyển cửa sổ tiền cảnh, rút ngắn chờ móc tín hiệu và phản hồi di chuột tức thì.",
        TweakRisk::Safe, false, false, IconType::Mouse,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"ForegroundLockTimeout", 0, 200000, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"ForegroundFlashCount", 1, 7, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"LowLevelHooksTimeout", 1000, 5000, false),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseHoverTime", L"10", L"400", true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"ExtendedUIHoverTime", 1, 400, false),
        });

    // 179. adv_bcd_lowlat_clean (Clean fast boot BCD; strictly ZERO useplatformclock true!)
    AddTweak(list,
        "adv_bcd_lowlat_clean",
        L"Tối giản đồ họa khởi động hệ điều hành sạch",
        L"Bỏ hoạt ảnh đồ họa và menu khởi động rườm rà giúp rút ngắn thời gian bật máy; không bật đồng hồ HPET.",
        TweakRisk::Caution, true, true, IconType::Gauge,
        {
            MakeBcdedit(L"/set bootux disabled", L"/set bootux Standard", L"bootux=disabled"),
            MakeBcdedit(L"/set quietboot yes", L"/deletevalue quietboot", L"quietboot=yes"),
            MakeBcdedit(L"/set bootmenupolicy Legacy", L"/set bootmenupolicy Standard", L"bootmenupolicy=legacy"),
        });

    // =========================================================================
    // Wave 49 Security Opt-In & Reference Tweaks (+6 tweaks: #180 - #185)
    // =========================================================================

    // 180. adv_sec_vbs_hvci_off (High-risk opt-in, default OFF; disables Core Isolation & kernel memory virtualization)
    AddTweak(list,
        "adv_sec_vbs_hvci_off",
        L"Tắt cách ly lõi và bảo mật ảo hóa bộ nhớ",
        L"Thu hồi hiệu năng CPU và FPS bị giảm bởi lớp ảo hóa bảo vệ lõi; giảm mức bảo vệ nhân hệ thống.",
        TweakRisk::Advanced, true, true, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard", L"EnableVirtualizationBasedSecurity", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard", L"RequirePlatformSecurityFeatures", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity", L"Enabled", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity", L"HVCIMATRequired", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\SystemGuard", L"Enabled", 0, 1, false),
        });

    // 182. adv_sec_wu_services_off (High-risk opt-in, default OFF; disables Windows Update background services)
    AddTweak(list,
        "adv_sec_wu_services_off",
        L"Tắt nhóm dịch vụ cập nhật Windows chạy nền",
        L"Dừng kiểm tra và tải bản cập nhật tự động gây chiếm băng thông; máy sẽ ngừng nhận bản vá bảo mật.",
        TweakRisk::Advanced, true, true, IconType::BellOff,
        {
            MakeService(L"wuauserv", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"UsoSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"WaaSMedicSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, false),
        });

    // 183. adv_sec_firewall_off (High-risk opt-in, default OFF; policy toggle ONLY — NEVER disables MpsSvc/BFE!)
    AddTweak(list,
        "adv_sec_firewall_off",
        L"Tắt tạm tường lửa Windows qua chính sách mạng",
        L"Tắt lọc kết nối trên 3 hồ sơ mạng để giảm trễ gói tin mà vẫn giữ nguyên dịch vụ lõi an toàn.",
        TweakRisk::Advanced, false, true, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\DomainProfile", L"EnableFirewall", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\StandardProfile", L"EnableFirewall", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\PublicProfile", L"EnableFirewall", 0, 1, false),
        });

    // 184. adv_gpu_interrupt_affinity (High-risk opt-in; pins GPU IRQ to last logical core via SetupAPI)
    AddTweak(list,
        "adv_gpu_interrupt_affinity",
        L"Ghim định tuyến ngắt riêng biệt cho card đồ họa",
        L"Chuyển tín hiệu ngắt đồ họa sang nhân xử lý cuối cùng để tránh tranh chấp nhân đầu tiên khi chơi game.",
        TweakRisk::Advanced, true, true, IconType::Monitor,
        {
            MakeGpuInterruptAffinity(),
        });

    // 185. adv_startup_delay_zero (Safe; zeroes Explorer startup serialization delay)
    AddTweak(list,
        "adv_startup_delay_zero",
        L"Xóa hoàn toàn độ trễ khởi động ứng dụng Windows",
        L"Loại bỏ thời gian chờ mặc định lúc vào màn hình chính giúp ứng dụng khởi chạy tức thì hơn.",
        TweakRisk::Safe, false, false, IconType::Clock,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Serialize", L"StartupDelayInMSec", 0, 10000, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Serialize", L"WaitForIdleState", 0, 1, false),
        });

    // =========================================================================
    // Wave 49 AI Self-Discovered Extra Deep Tweaks (+10 tweaks: #186 - #195)
    // =========================================================================

    // 186. adv_ai_process_strip_deep (8 safe non-network/non-audio/non-VSS/non-IME background services)
    AddTweak(list,
        "adv_ai_process_strip_deep",
        L"Cắt sâu 8 dịch vụ nền dư thừa ít sử dụng",
        L"Dừng dịch vụ theo dõi liên kết tệp, ví điện tử, thử nghiệm và chia sẻ media giúp giảm tiến trình ẩn.",
        TweakRisk::Caution, false, false, IconType::Layers,
        {
            MakeService(L"TrkWks", SERVICE_DISABLED, SERVICE_AUTO_START, true),
            MakeService(L"WpcMonSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"WalletService", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"PhoneSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"wisvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"TroubleshootingSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"WMPNetworkSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"SEMgrSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 187. adv_ai_etw_trace_ultra (8 safe ETW Autologgers — NEVER EventLog-System/Application/WiFiSession!)
    AddTweak(list,
        "adv_ai_etw_trace_ultra",
        L"Tắt sâu 8 phiên ghi dấu chẩn đoán nền hệ thống",
        L"Giảm ghi nhật ký đo đạc thừa trong nhân trong khi bảo vệ tuyệt đối nhật ký hệ thống và Wi-Fi.",
        TweakRisk::Caution, true, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\AppModel", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\AutoLogger-Diagtrack-Listener", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\FaceRecoTel", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\FaceUnlock", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\ReadyBoot", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\SpoolerLogger", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\UBPM", L"Start", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\WMI\\Autologger\\WdiContextLog", L"Start", 0, 1, true),
        });

    // 188. adv_ai_cpu_throttling_hidden (AC-only hidden CPU boost ramp parameters — ZERO IDLEDISABLE=1!)
    AddTweak(list,
        "adv_ai_cpu_throttling_hidden",
        L"Mở khóa tham số tăng xung ẩn tức thì CPU",
        L"Đẩy biên độ tăng tốc và độ nhạy tín hiệu tương tác lên tối đa khi cắm điện mà không báo tải giả.",
        TweakRisk::Caution, false, false, IconType::Cpu,
        {
            MakePowerCfgAc(kSubProcessor, L"45bcc044-d885-43e2-8605-ee0ec6e96b59", 100, 60),
            MakePowerCfgAc(kSubProcessor, L"465e1f50-b610-473a-ab58-00d1077dc418", 2, 0),
            MakePowerCfgAc(kSubProcessor, L"40fbefc7-2e9d-4d25-a185-0cfd8574bac6", 1, 0),
            MakePowerCfgAc(kSubProcessor, L"619b7505-003b-4e82-b7a6-4dd29c300971", 100, 50),
        });

    // 189. adv_ai_dxg_sched_lowlat (Prevent GPU D3 sleep transitions causing 1% Low FPS drops; ZERO DisablePreemption=1!)
    AddTweak(list,
        "adv_ai_dxg_sched_lowlat",
        L"Ngăn GPU ngủ sâu D3 gây tụt 1% Low FPS",
        L"Đưa toàn bộ ngưỡng chờ chuyển trạng thái nghỉ đồ họa về 0 giúp giữ nhịp khung hình mượt liên tục.",
        TweakRisk::Advanced, true, true, IconType::Monitor,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Power", L"DefaultD3TransitionLatencyActivelyUsed", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Power", L"DefaultD3TransitionLatencyIdleLongTime", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Power", L"DefaultD3TransitionLatencyIdleMonitorOff", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Power", L"DefaultD3TransitionLatencyIdleNoContext", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Power", L"DefaultD3TransitionLatencyIdleShortTime", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers\\Power", L"DefaultD3TransitionLatencyIdleVeryLongTime", 0, 1, false),
        });

    // 190. adv_ai_mmcss_games_ultra (Maximum MMCSS Games scheduling priority — NEVER touches Tasks\Audio!)
    AddTweak(list,
        "adv_ai_mmcss_games_ultra",
        L"Ép mức ưu tiên lập lịch GPU cực đại cho game",
        L"Đẩy ưu tiên đồ họa, I/O và độ nhạy trễ cho tác vụ trò chơi lên mức cao nhất, giữ nguyên âm thanh.",
        TweakRisk::Caution, false, false, IconType::Sparkles,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"GPU Priority", 8, 8, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Priority", 6, 2, true),
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Scheduling Category", L"High", L"Medium", true),
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"SFIO Priority", L"High", L"Normal", true),
            MakeRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games", L"Latency Sensitive", L"True", L"False", false),
        });

    // 191. adv_ai_nvme_pcie_ac_deep (Full PCIe ASPM + Primary/Secondary NVMe sleep power off on AC)
    AddTweak(list,
        "adv_ai_nvme_pcie_ac_deep",
        L"Tắt toàn bộ ngủ nguồn sâu khe PCIe và ổ NVMe",
        L"Giữ khe cắm mở rộng và cả ổ NVMe chính lẫn phụ luôn ở trạng thái sẵn sàng tức thì khi cắm sạc.",
        TweakRisk::Caution, false, false, IconType::HardDrive,
        {
            MakePowerCfgAc(kSubPciExp, L"ee12f906-d277-404b-b6da-e5fa1a576df5", 0, 1),
            MakePowerCfgAc(kSubDisk, L"fc7372b6-ab2d-43ee-8797-15e9841f2cca", 0, 1),
            MakePowerCfgAc(kSubDisk, L"d639518a-e56d-4345-8af2-b9f32fb26109", 0, 100),
            MakePowerCfgAc(kSubDisk, L"d3d55efd-c1ff-424e-9dc3-441be7833010", 0, 4000),
        });

    // 192. adv_ai_kernel_io_fast (Disable kernel I/O operation counting + NTFS encryption/compression overhead)
    AddTweak(list,
        "adv_ai_kernel_io_fast",
        L"Giảm chi phí đếm I/O nhân và tắt nén mã hóa ổ",
        L"Bỏ bước thống kê lượt đọc ghi ở tầng nhân và tắt nén, mã hóa tệp nền giúp truy xuất đĩa nhanh hơn.",
        TweakRisk::Caution, true, false, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\I/O System", L"CountOperations", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"NtfsDisableEncryption", 1, 0, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"NtfsDisableCompression", 1, 0, true),
        });

    // 194. adv_ai_aux_drivers_deep_start4 (4 safe non-critical aux drivers Start=4; ZERO .sys deletion, 100% revert!)
    AddTweak(list,
        "adv_ai_aux_drivers_deep_start4",
        L"Vô hiệu hóa 4 trình điều khiển phụ không thiết yếu",
        L"Ngăn tải trình điều khiển đo điện năng, báo lỗi bo mạch và gỡ lỗi nhân khi khởi động; không xóa tệp.",
        TweakRisk::Advanced, true, true, IconType::Wrench,
        {
            MakeService(L"GpuEnergyDrv", SERVICE_DISABLED, SERVICE_SYSTEM_START, false),
            MakeService(L"Telemetry", SERVICE_DISABLED, SERVICE_BOOT_START, false),
            MakeService(L"Beep", SERVICE_DISABLED, SERVICE_SYSTEM_START, false),
            MakeService(L"kdnic", SERVICE_DISABLED, SERVICE_DEMAND_START, false),
        });

    // 195. adv_ai_prelaunch_search_strip (Block UWP/Edge prelaunch, dynamic search & activity feed to trim boot processes)
    AddTweak(list,
        "adv_ai_prelaunch_search_strip",
        L"Chặn nạp sẵn ứng dụng nền và tìm kiếm động",
        L"Ngăn nạp trước trình duyệt, thẻ ẩn, hộp tìm kiếm động và dòng hoạt động để giảm tiến trình khởi động.",
        TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\MicrosoftEdge\\Main", L"AllowPrelaunch", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\MicrosoftEdge\\TabPreloader", L"AllowTabPreloading", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\SearchSettings", L"IsDynamicSearchBoxEnabled", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableActivityFeed", 0, 1, false),
        });

    // 196. adv_ifeo_game_prio (Wave 51 Stage 1 — Safe IFEO PerfOptions CPU/IO priority for popular games)
    AddTweak(list,
        "adv_ifeo_game_prio",
        L"Ưu tiên xử lý và đọc ghi cao cố định cho trò chơi",
        L"Ghi cấu hình ưu tiên CPU và đọc ghi cao cho danh sách trò chơi phổ biến; không can thiệp chống gian lận hay tệp lõi.",
        TweakRisk::Caution, false, true, IconType::Cpu,
        {
            MakeIfeoGamePerfPreset(),
        });

    // =========================================================================
    // Wave 51 Stage 4 Deep Windows Tweaks (+2 tweaks, ALL optInOnly = true)
    // =========================================================================

    // 197. adv_fth_off (Disable Fault Tolerant Heap slowdown shim after app crashes)
    AddTweak(list,
        "adv_fth_off",
        L"Tắt chế độ chạy chậm bộ nhớ sau sự cố ứng dụng",
        L"Ngăn hệ thống tự đưa trò chơi từng bị thoát đột ngột vào lớp đệm tương thích gây tụt khung hình.",
        TweakRisk::Safe, false, true, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\FTH", L"Enabled", 0, 1, true),
        });

    // 198. adv_modern_standby_off (RED RISK — Switch Modern Standby S0 -> S3 ONLY when hardware supports S3!)
    AddTweak(list,
        "adv_modern_standby_off",
        L"Tắt chế độ ngủ chờ hiện đại để dùng ngủ sâu S3",
        L"Hạn chế hệ thống tự đánh thức chạy nền khi gập máy; chỉ bật được khi phần cứng hỗ trợ ngủ sâu S3 và cần khởi động lại.",
        TweakRisk::Advanced, true, true, IconType::Cpu,
        {
            MakeModernStandbyS3Off(),
        });

    // 199. adv_away_mode_off (Opt-in Caution: prevent silent half-awake Away Mode state)
    AddTweak(list,
        "adv_away_mode_off",
        L"Tắt trạng thái chờ nửa thức Away Mode",
        L"Ngăn hệ thống giữ máy chạy nền ở chế độ tắt màn hình giả khi ra lệnh ngủ; giúp tiết kiệm điện và mát máy hơn.",
        TweakRisk::Caution, false, true, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"AwayModeEnabled", 0, 1, false),
        });

    // 200. adv_desktop_cursor_blink_off (Opt-in Caution: eliminate periodic caret redraw wakeups)
    AddTweak(list,
        "adv_desktop_cursor_blink_off",
        L"Tắt nhấp nháy con trỏ soạn thảo để giảm vẽ lại",
        L"Giữ con trỏ văn bản hiển thị cố định nhằm giảm các nhịp đánh thức giao diện nhỏ không cần thiết.",
        TweakRisk::Caution, false, true, IconType::Monitor,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"CursorBlinkRate", L"-1", L"530", true),
        });

    // 201. adv_compat_pca_off (Opt-in Caution: disable Program Compatibility Assistant shim engine via policy)
    AddTweak(list,
        "adv_compat_pca_off",
        L"Tắt bộ trợ lý kiểm tra tương thích ứng dụng",
        L"Ngừng gắn lớp đệm giám sát tương thích khi mở trò chơi và phần mềm cũ; có thể khôi phục nguyên trạng bất cứ lúc nào.",
        TweakRisk::Caution, true, true, IconType::Wrench,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\AppCompat", L"DisablePCA", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\AppCompat", L"DisableEngine", 1, 0, false),
        });

    // 202. adv_crash_auto_reboot_off (Opt-in Caution: stop automatic reboot/alert broadcast on BSOD)
    AddTweak(list,
        "adv_crash_auto_reboot_off",
        L"Tắt tự khởi động lại và gửi cảnh báo khi gặp lỗi",
        L"Giữ màn hình mã lỗi để dễ chẩn đoán nguyên nhân thay vì tự khởi động lại đột ngột hoặc phát thông báo quản trị.",
        TweakRisk::Caution, false, true, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\CrashControl", L"AutoReboot", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\CrashControl", L"SendAlert", 0, 1, true),
        });

    // 203. adv_hung_app_timeout_fast (Faster closing of hung background apps without force-killing active work)
    AddTweak(list,
        "adv_hung_app_timeout_fast",
        L"Rút ngắn thời gian chờ đóng ứng dụng bị treo",
        L"Giảm thời gian chờ phản hồi khi thoát phần mềm treo hoặc tắt máy, tránh đứng chờ lâu ở màn hình nền.",
        TweakRisk::Safe, false, false, IconType::Clock,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"HungAppTimeout", L"2000", L"5000", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"WaitToKillAppTimeout", L"3000", L"20000", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"MenuShowDelay", L"0", L"400", true),
        });

    // 204. adv_dwm_peek_thumbnail_off (Disable DWM Aero Peek live thumbnail caching)
    AddTweak(list,
        "adv_dwm_peek_thumbnail_off",
        L"Tắt lưu ảnh xem trước cửa sổ của trình hiển thị",
        L"Giảm nhẹ bộ nhớ đồ họa và chi phí vẽ lại nền khi mở cùng lúc nhiều cửa sổ trình duyệt và trò chơi.",
        TweakRisk::Safe, false, false, IconType::Monitor,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"EnableAeroPeek", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AlwaysHibernateThumbnails", 0, 1, false),
        });

    // 205. adv_mouse_accel_off_raw (Disable Windows Enhance Pointer Precision for pure 1:1 mouse aim)
    AddTweak(list,
        "adv_mouse_accel_off_raw",
        L"Tắt gia tốc chuột tự động của Windows (1:1 thuần)",
        L"Giữ khoảng cách di chuyển con trỏ khớp chính xác với tay, giúp luyện cảm giác chuột ổn định hơn khi chơi game.",
        TweakRisk::Safe, false, false, IconType::Mouse,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseSpeed", L"0", L"1", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold1", L"0", L"6", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"MouseThreshold2", L"0", L"10", true),
        });

    // 206. adv_auto_maintenance_defer (Defer Windows automatic background maintenance tasks)
    AddTweak(list,
        "adv_auto_maintenance_defer",
        L"Tạm hoãn bảo trì tự động chạy ngầm khi đang dùng máy",
        L"Ngăn hệ thống bất ngờ quét dọn đĩa và tối ưu ngầm giữa lúc đang chơi game hoặc làm việc nặng.",
        TweakRisk::Caution, true, false, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Schedule\\Maintenance", L"MaintenanceDisabled", 1, 0, false),
        });

    // 207. adv_wer_no_ui_dumps (Disable Windows Error Reporting UI & background dump queues)
    AddTweak(list,
        "adv_wer_no_ui_dumps",
        L"Tắt hộp thoại gửi báo cáo lỗi và hàng đợi dump nền",
        L"Tránh chiếm dung lượng ổ cứng và băng thông khi ứng dụng cũ thoát lỗi mà không ảnh hưởng nhật ký lõi.",
        TweakRisk::Safe, false, false, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Error Reporting", L"Disabled", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Error Reporting", L"DontShowUI", 1, 0, false),
        });

    // 208. adv_win_tips_lockscreen_off (Disable lockscreen tips, spotlight suggestions and welcome apps)
    AddTweak(list,
        "adv_win_tips_lockscreen_off",
        L"Tắt nội dung gợi ý và tải ảnh quảng cáo màn hình khóa",
        L"Ngăn Windows tự tải ảnh nền và nội dung khuyến nghị mỗi khi khóa hoặc mở màn hình.",
        TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"RotatingLockScreenOverlayEnabled", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-338389Enabled", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\CloudContent", L"DisableWindowsConsumerFeatures", 1, 0, false),
        });

    // 209. adv_remote_assistance_off (Disable Remote Assistance listening & solicitation)
    AddTweak(list,
        "adv_remote_assistance_off",
        L"Tắt trợ giúp điều khiển máy từ xa khi không cần",
        L"Giảm bề mặt dịch vụ mạng thừa và tiết kiệm tài nguyên nền trên máy tính cá nhân.",
        TweakRisk::Caution, true, false, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Remote Assistance", L"fAllowToGetHelp", 0, 1, true),
        });

    // 210. adv_print_notif_off (Suppress Print notification popups without disabling Spooler)
    AddTweak(list,
        "adv_print_notif_off",
        L"Tắt thông báo trạng thái máy in bật lên màn hình",
        L"Ẩn các thông báo in ấn phụ mà vẫn giữ nguyên dịch vụ máy in sẵn sàng khi bạn cần in tài liệu.",
        TweakRisk::Safe, false, false, IconType::BellOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Print\\Providers", L"EventLog", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Print", L"BeepEnabled", 0, 1, false),
        });

    // 211. adv_diagnostic_policy_manual (Switch unnecessary diagnostic logging policy to minimum level 1)
    AddTweak(list,
        "adv_diagnostic_policy_manual",
        L"Giới hạn mức thu thập chẩn đoán hệ thống ở tối thiểu",
        L"Hạ lượng dữ liệu chẩn đoán gửi nền mà vẫn bảo toàn nguyên vẹn dịch vụ khôi phục và nhật ký lỗi lõi.",
        TweakRisk::Caution, true, false, IconType::Sliders,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowTelemetry", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\DataCollection", L"MaxTelemetryAllowed", 0, 1, false),
        });

    // 212. adv_svchost_watchdog_timer_off (Disable redundant Explorer background auto-tray cache check)
    AddTweak(list,
        "adv_svchost_watchdog_timer_off",
        L"Tắt quét tự động thư mục trống và cập nhật bản đồ nền",
        L"Giảm hoạt động đĩa nền khi Windows tự kiểm tra bản đồ ngoại tuyến và tự động sửa liên kết nội bộ.",
        TweakRisk::Safe, false, false, IconType::Wrench,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\Maps", L"AutoUpdateEnabled", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"NoLowDiskSpaceChecks", 1, 0, false),
        });

    // 213. adv_dwm_max_queued_buffers (Reduce DWM queued present frames for lower input/display latency)
    AddTweak(list,
        "adv_dwm_max_queued_buffers",
        L"Giảm hàng đợi khung hình DWM xuống mức tối thiểu",
        L"Giảm độ trễ hiển thị và cảm giác nặng chuột khi chơi game chế độ cửa sổ không viền.",
        TweakRisk::Caution, true, false, IconType::Monitor,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\Dwm", L"MaxQueuedPresentBuffers", 1, 3, false),
        });

    // 214. adv_d3d_flip_no_vsync (Allow immediate Direct3D flip presentation without extra buffering)
    AddTweak(list,
        "adv_d3d_flip_no_vsync",
        L"Giảm độ trễ xuất khung hình Direct3D khi chơi game",
        L"Ưu tiên xuất khung hình ngay khi sẵn sàng để hạn chế drop 1% Low và khựng nhẹ.",
        TweakRisk::Caution, true, false, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Direct3D", L"FlipNoVsync", 1, 0, false),
        });

    // 215. adv_ntfs_no_encrypt_pagefile (Prevent CPU/IO overhead from encrypting pagefile on low-RAM PCs)
    AddTweak(list,
        "adv_ntfs_no_encrypt_pagefile",
        L"Tắt mã hóa tệp bộ nhớ ảo để giảm tải CPU và ổ đĩa",
        L"Hạn chế khựng ổ khi RAM 8 GB gần đầy phải hoán đổi trang nhớ liên tục trong game.",
        TweakRisk::Safe, false, false, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\FileSystem", L"NtfsEncryptPagingFile", 0, 0, false),
        });

    // 216. adv_foreground_no_flash_focus (Stop background apps flashing taskbar & stealing micro focus)
    AddTweak(list,
        "adv_foreground_no_flash_focus",
        L"Chặn ứng dụng nền nháy thanh tác vụ gây gián đoạn game",
        L"Giữ ổn định tiêu điểm cửa sổ chính khi đang chơi game hoặc làm việc tập trung.",
        TweakRisk::Safe, false, false, IconType::Sliders,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"ForegroundFlashCount", 0, 7, false),
        });

    // 217. adv_svc_extra_bloat_cut (9 safe auxiliary services not covered anywhere else; zero network/audio/VSS impact)
    AddTweak(list,
        "adv_svc_extra_bloat_cut",
        L"Cắt thêm 9 dịch vụ phụ trợ hiếm dùng (giảm tiến trình)",
        L"Tắt AllJoyn, quản lý doanh nghiệp, hồng ngoại, SNMP, WIA, LLTD, BranchCache và SMS Router. Mặc định tắt, sao lưu gốc đầy đủ.",
        TweakRisk::Caution, true, true, IconType::Layers,
        {
            MakeService(L"AJRouter", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"EntAppSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"irmon", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"SNMPTRAP", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"WarpJITSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"WiaRpc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"lltdsvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"PeerDistSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"SmsRouter", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 218. adv_tasks_extra_oem_cut (8 non-duplicate background Scheduled Tasks)
    AddTweak(list,
        "adv_tasks_extra_oem_cut",
        L"Tắt thêm 8 tác vụ định kỳ dư thừa chưa lọc",
        L"Dừng lịch đánh giá WinSAT, CEIP nhân, BthSQM, AitAgent, chẩn đoán nền và quét PushToInstall.",
        TweakRisk::Safe, false, false, IconType::Clock,
        {
            MakeTaskDisable(L"\\Microsoft\\Windows\\Customer Experience Improvement Program\\BthSQM"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Customer Experience Improvement Program\\KernelCeipTask"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Maintenance\\WinSAT"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Diagnosis\\Scheduled"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Application Experience\\AitAgent"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Location\\Notifications"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\PushToInstall\\LoginCheck"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\InstallService\\ScanForUpdates"),
        });

    auto addAdvLegacy = [&](const char* id, const wchar_t* title, const wchar_t* desc,
                            TweakRisk risk, bool reboot, bool optIn,
                            uint32_t minB, uint32_t maxB, bool lowRec,
                            IconType ico, std::vector<TweakAction> acts) {
        AddTweak(list, id, title, desc, risk, reboot, optIn, ico, std::move(acts));
        list.back().minOsBuild = minB;
        list.back().maxOsBuild = maxB;
        list.back().lowSpecRecommended = lowRec;
    };

    addAdvLegacy("adv_legacy_p2p_svcs_off",
        L"Tắt nhóm dịch vụ P2P/PNRP cũ (Win 7/8)",
        L"Tắt PNRPsvc, p2psvc và p2pimsvc không còn dùng tới giúp giảm nhẹ RAM nền trên Windows 7/8.",
        TweakRisk::Safe, false, false, 0u, 9600u, true, IconType::Globe,
        {
            MakeService(L"PNRPsvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"p2psvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"p2pimsvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    addAdvLegacy("adv_legacy_aelookup_off",
        L"Tắt dịch vụ Application Experience cũ (Win 7/8)",
        L"Tắt AeLookupSvc theo dõi tương thích ứng dụng cũ khi không chạy phần mềm thời XP/Vista.",
        TweakRisk::Caution, false, true, 0u, 9600u, false, IconType::Layers,
        {
            MakeService(L"AeLookupSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    addAdvLegacy("adv_legacy_tablet_input_off",
        L"Tắt bàn phím cảm ứng/viết tay (máy không cảm ứng)",
        L"Tắt TabletInputService trên máy PC/Laptop không có màn hình cảm ứng (tự khóa nếu có cảm ứng).",
        TweakRisk::Caution, false, true, 0u, 0u, false, IconType::Keyboard,
        {
            MakeService(L"TabletInputService", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    addAdvLegacy("adv_legacy_reserved_storage_off",
        L"Tắt dung lượng dự trữ cập nhật (Win 10/11)",
        L"Giải phóng khoảng 4–7 GB ổ C bị giữ cho bản cập nhật Windows bằng cờ ReserveManager chính chủ.",
        TweakRisk::Caution, true, true, 18362u, 0u, false, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\ReserveManager", L"ShippedWithReserves", 0, 1, false),
        });

    addAdvLegacy("adv_legacy_wait_kill_5000",
        L"Cân chỉnh thời gian đóng dịch vụ an toàn (5 giây)",
        L"Đặt WaitToKillServiceTimeout ở mức 5000ms an toàn giúp máy cũ tắt nhanh hơn mà không mất dữ liệu.",
        TweakRisk::Safe, false, false, 0u, 0u, true, IconType::Clock,
        {
            MakeRegString(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control", L"WaitToKillServiceTimeout", L"5000", L"12000", false),
        });

    addAdvLegacy("adv_legacy_ceip_tasks_off",
        L"Tắt tác vụ CEIP thu thập dữ liệu (Win 7/8)",
        L"Tắt lịch chạy Consolidator và UsbCeip nếu tồn tại trên Windows 7/8/8.1.",
        TweakRisk::Safe, false, false, 0u, 9600u, true, IconType::EyeOff,
        {
            MakeTaskDisable(L"\\Microsoft\\Windows\\Customer Experience Improvement Program\\Consolidator"),
            MakeTaskDisable(L"\\Microsoft\\Windows\\Customer Experience Improvement Program\\UsbCeip"),
        });

    // Security Opt-In Advanced tweaks (default OFF, NEVER auto-enabled!)
    AddTweak(list,
        "adv_sec_vuln_driver_blocklist_off",
        L"Tắt danh sách chặn driver nhân có lỗ hổng (22H2+)",
        L"Tắt VulnerableDriverBlocklist để tránh kẹt driver phần cứng cũ. Cảnh báo nghiêm trọng: tăng nguy cơ tấn công kernel và xung đột anti-cheat; cần khởi động lại.",
        TweakRisk::Advanced, true, true, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\CI\\Config", L"VulnerableDriverBlocklistEnable", 0, 1, false),
        });
    list.back().minOsBuild = 22621u;
    list.back().expertOnly = true;

    {
        TweakAction audAct{};
        audAct.kind = ActionKind::AuditPolicyMin;
        AddTweak(list,
            "adv_sec_audit_overhead_min",
            L"Giảm tải ghi nhận kiểm toán bảo mật nền (AuditPol)",
            L"Giảm logging kiểm toán dư thừa (giữ nguyên Event Log hệ thống để dò BSOD). Cảnh báo: giảm khả năng truy vết đăng nhập/bảo mật.",
            TweakRisk::Advanced, false, true, IconType::Layers,
            {audAct});
        list.back().minOsBuild = 7601u;
        list.back().expertOnly = true;
    }

    AddTweak(list,
        "adv_sec_fw_private_notify_log_off",
        L"Tắt thông báo & ghi log tường lửa mạng riêng/miền",
        L"Giảm ghi log và popup Firewall chỉ trên hồ sơ mạng Private/Domain (giữ nguyên PublicProfile). Cảnh báo: tránh dùng nếu hay kết nối Wi-Fi công cộng.",
        TweakRisk::Advanced, false, true, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\StandardProfile", L"DisableNotifications", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\StandardProfile\\Logging", L"LogDroppedPackets", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\StandardProfile\\Logging", L"LogSuccessfulConnections", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\DomainProfile", L"DisableNotifications", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\DomainProfile\\Logging", L"LogDroppedPackets", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsFirewall\\DomainProfile\\Logging", L"LogSuccessfulConnections", 0, 1, false),
        });
    list.back().minOsBuild = 7601u;
    list.back().expertOnly = true;

    ApplyWave53ClassificationToList(list);
    return list;
}

} // namespace volt
