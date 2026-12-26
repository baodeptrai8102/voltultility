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

TweakAction MakeRegBinary(HKEY hive,
                          const wchar_t* subKey,
                          const wchar_t* valueName,
                          std::vector<uint8_t> applyBytes) {
    TweakAction a{};
    a.kind = ActionKind::RegBinary;
    a.hive = hive;
    a.subKey = subKey;
    a.valueName = valueName;
    a.binApply = std::move(applyBytes);
    return a;
}

TweakAction MakePerUserServiceDisable(const wchar_t* baseServiceName,
                                      DWORD defaultRevertMode = SERVICE_DEMAND_START,
                                      bool stopLiveInstances = true) {
    TweakAction a{};
    a.kind = ActionKind::PerUserServiceDisable;
    a.serviceName = baseServiceName;
    a.dwordApply = SERVICE_DISABLED;
    a.dwordDefaultRevert = defaultRevertMode;
    a.hasDefaultRevert = true;
    a.stopService = stopLiveInstances;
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

TweakAction MakeSystemParamMouse() {
    TweakAction a{};
    a.kind = ActionKind::SystemParamMouse;
    return a;
}

TweakAction MakeSvcHostRamSplitAuto() {
    TweakAction a{};
    a.kind = ActionKind::SvcHostRamSplitAuto;
    a.hive = HKEY_LOCAL_MACHINE;
    a.subKey = L"SYSTEM\\CurrentControlSet\\Control";
    a.valueName = L"SvcHostSplitThresholdInKB";
    a.dwordDefaultRevert = 380000u;
    a.hasDefaultRevert = true;
    return a;
}

TweakAction MakeAudioEnhancementsOff() {
    TweakAction a{};
    a.kind = ActionKind::AudioEnhancementsOff;
    return a;
}

TweakAction MakeAppHwAccelOff() {
    TweakAction a{};
    a.kind = ActionKind::AppHwAccelOff;
    return a;
}

TweakAction MakeOemBloatStrip(const wchar_t* vendorToken) {
    TweakAction a{};
    a.kind = ActionKind::OemBloatStrip;
    a.queryToken = vendorToken;
    return a;
}

TweakAction MakeIntelShellBloatStrip() {
    TweakAction a{};
    a.kind = ActionKind::IntelShellBloatStrip;
    return a;
}

TweakAction MakeCrossDeviceStrip() {
    TweakAction a{};
    a.kind = ActionKind::CrossDeviceStrip;
    return a;
}

TweakAction MakeBgUpdatersOff() {
    TweakAction a{};
    a.kind = ActionKind::BgUpdatersOff;
    return a;
}

TweakAction MakeSteamOverlayOff() {
    TweakAction a{};
    a.kind = ActionKind::SteamOverlayOff;
    return a;
}

TweakAction MakeServiceDelayedAutoStart(const wchar_t* svcName) {
    TweakAction a{};
    a.kind = ActionKind::ServiceDelayedAutoStart;
    a.serviceName = svcName;
    a.dwordApply = 1u;
    a.dwordDefaultRevert = 0u;
    a.hasDefaultRevert = true;
    a.stopService = false;
    return a;
}

TweakAction MakeAutoGameGpuPref() {
    TweakAction a{};
    a.kind = ActionKind::AutoGameGpuPref;
    return a;
}

TweakAction MakeIntelBloatServicesSafe() {
    TweakAction a{};
    a.kind = ActionKind::IntelBloatServicesSafe;
    return a;
}

TweakAction MakeBrowserMemorySaver() {
    TweakAction a{};
    a.kind = ActionKind::BrowserMemorySaver;
    return a;
}

TweakAction MakeConditionalService(const wchar_t* svcName,
                                   DWORD startMode,
                                   DWORD defaultRevertMode,
                                   bool stopSvc,
                                   const wchar_t* guardToken) {
    TweakAction a{};
    a.kind = ActionKind::ConditionalServiceDisable;
    a.serviceName = svcName;
    a.dwordApply = startMode;
    a.dwordDefaultRevert = defaultRevertMode;
    a.hasDefaultRevert = true;
    a.stopService = stopSvc;
    a.queryToken = guardToken;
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
              IconType icon,
              std::vector<TweakAction> actions,
              GpuVendorFilter gpuFilter = GpuVendorFilter::Any) {
    TweakDef d{};
    d.id = id;
    d.title = title;
    d.description = description;
    d.mainGroup = TweakMainGroup::Overview;
    d.subGroup = subGroup;
    d.risk = risk;
    d.requiresReboot = requiresReboot;
    d.optInOnly = optInOnly;
    d.minRamGbForAuto = 0;
    d.gpuFilter = gpuFilter;
    d.icon = icon;
    d.actions = std::move(actions);
    list.push_back(std::move(d));
}

} // namespace

std::vector<TweakDef> BuildOverviewTweaks() {
    std::vector<TweakDef> list;
    list.reserve(93);

    constexpr const wchar_t* kCdmKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager";
    constexpr const wchar_t* kExplorerAdvKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
    constexpr const wchar_t* kExplorerPolicyKey =
        L"Software\\Policies\\Microsoft\\Windows\\Explorer";

    // =========================================================================
    // SubGroup: Core (16 tweaks: #1 - #12 + 2 Wave 44 + 1 Wave 49 + 1 Wave 51 Stage 4)
    // =========================================================================

    // 1. ov_core_tips
    AddTweak(list,
        "ov_core_tips",
        L"Tắt mẹo vặt và màn hình chào",
        L"Ẩn gợi ý sử dụng và màn hình chào sau mỗi lần cập nhật để giao diện gọn gàng hơn.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Sparkles,
        {
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-338389Enabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-310093Enabled", 0, 1, true),
        });

    // 2. ov_core_start_rec
    AddTweak(list,
        "ov_core_start_rec",
        L"Ẩn mục đề xuất trên Start Menu",
        L"Loại bỏ gợi ý ứng dụng và tệp đề xuất trong bảng Start để mở ứng dụng nhanh hơn.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Layout,
        {
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SystemPaneSuggestionsEnabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"Start_IrisRecommendations", 0, 1, true),
        });

    // 3. ov_core_start_web
    AddTweak(list,
        "ov_core_start_web",
        L"Tắt gợi ý tìm kiếm web trong Start",
        L"Chỉ tìm tệp và ứng dụng trên máy, giảm trễ khi gõ tìm kiếm trong menu Start.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Search,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerPolicyKey, L"DisableSearchBoxSuggestions", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Search", L"BingSearchEnabled", 0, 1, true),
        });

    // 4. ov_core_notif_center
    AddTweak(list,
        "ov_core_notif_center",
        L"Tắt trung tâm thông báo nổi",
        L"Ẩn hoàn toàn bảng thông báo hệ thống ở góc phải để tránh bị làm phiền khi tập trung.",
        TweakSubGroup::Core, TweakRisk::Caution, false, true, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerPolicyKey, L"DisableNotificationCenter", 1, 0, false),
        });

    // 5. ov_core_win_anim
    AddTweak(list,
        "ov_core_win_anim",
        L"Tắt hiệu ứng chuyển cảnh cửa sổ",
        L"Loại bỏ hiệu ứng thu phóng cửa sổ và thanh tác vụ để chuyển đổi tức thì không trễ.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Gauge,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop\\WindowMetrics", L"MinAnimate", L"0", L"1", true),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"TaskbarAnimations", 0, 1, true),
        });

    // 6. ov_core_menu_delay
    AddTweak(list,
        "ov_core_menu_delay",
        L"Tăng tốc độ mở menu hệ thống",
        L"Loại bỏ độ trễ mặc định khi di chuột mở các menu chuột phải và danh sách con.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Clock,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"MenuShowDelay", L"0", L"400", true),
        });

    // 7. ov_core_taskbar_left
    AddTweak(list,
        "ov_core_taskbar_left",
        L"Căn trái biểu tượng thanh tác vụ",
        L"Đưa nút Start và biểu tượng ứng dụng về góc trái quen thuộc, dễ thao tác bằng chuột.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Layout,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"TaskbarAl", 0, 1, true),
        });

    // 8. ov_core_snap_assist
    AddTweak(list,
        "ov_core_snap_assist",
        L"Tắt gợi ý chia cửa sổ nhanh",
        L"Tắt bảng đề xuất ghép cửa sổ tự động khi kéo thả sang mép màn hình.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Sliders,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"SnapAssist", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"EnableSnapAssistFlyout", 0, 1, true),
        });

    // 9. ov_core_show_ext
    AddTweak(list,
        "ov_core_show_ext",
        L"Hiện đầy đủ phần mở rộng tệp",
        L"Hiển thị rõ đuôi tệp trong trình quản lý tệp để dễ nhận diện và tránh mở nhầm tệp lạ.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::HardDrive,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"HideFileExt", 0, 1, true),
        });

    // 10. ov_core_feeds
    AddTweak(list,
        "ov_core_feeds",
        L"Tắt tin tức và tiện ích thanh tác vụ",
        L"Tắt bảng tin thời tiết chạy nền trên thanh tác vụ để tiết kiệm RAM và băng thông mạng.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Feeds", L"ShellFeedsTaskbarViewMode", 2, 0, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Feeds", L"EnableFeeds", 0, 1, false),
        });

    // 11. ov_core_transparency
    AddTweak(list,
        "ov_core_transparency",
        L"Tắt hiệu ứng trong suốt giao diện",
        L"Bỏ lớp làm mờ bán trong suốt trên cửa sổ và thanh tác vụ để giảm tải cho đồ họa tích hợp.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Sparkles,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", 0, 1, true),
        });

    // 12. ov_core_autoplay
    AddTweak(list,
        "ov_core_autoplay",
        L"Tắt tự động phát khi cắm thiết bị ngoài",
        L"Ngăn Windows tự bật cửa sổ hoặc chạy tệp khi cắm ổ đĩa USB và thẻ nhớ ngoài.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Layers,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\AutoplayHandlers", L"DisableAutoplay", 1, 0, true),
        });

    // 12a. ov_core_game_mode (Wave 44)
    AddTweak(list,
        "ov_core_game_mode",
        L"Bật cưỡng bức Chế độ Chơi game Windows",
        L"Ưu tiên tài nguyên hệ thống cho trò chơi và ngăn thông báo cập nhật chen ngang khi đang chơi.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Sparkles,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled", 1, 0, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AllowAutoGameMode", 1, 0, true),
        });

    // 12b. ov_core_dwm_light (Wave 44 — distinct from ov_core_win_anim)
    AddTweak(list,
        "ov_core_dwm_light",
        L"Tối giản hiệu ứng kéo cửa sổ và bóng chữ",
        L"Tắt vẽ lại nội dung khi kéo cửa sổ và bóng đổ biểu tượng để giảm tải kết xuất đồ họa nền.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Layout,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"DragFullWindows", L"0", L"1", true),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"ListviewShadow", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"ListviewAlphaSelect", 0, 1, true),
        });

    // 12c. ov_audio_enhance_spatial_off (Wave 49 — Disables SysFx & Spatial Sound; NEVER touches Audiosrv/Tasks\Audio!)
    AddTweak(list,
        "ov_audio_enhance_spatial_off",
        L"Tắt hiệu ứng xử lý và âm thanh không gian",
        L"Giảm độ trễ xử lý âm thanh đầu ra mà không chạm vào dịch vụ âm thanh lõi của hệ thống.",
        TweakSubGroup::Core, TweakRisk::Caution, false, false, IconType::Sliders,
        {
            MakeAudioEnhancementsOff(),
        });

    // 12d. ov_audio_ducking_off (Wave 51 Stage 4 / Wave 53 A5.2 SafeSet — Disable Windows Communications auto-ducking; NEVER touches Audiosrv/Tasks\Audio!)
    AddTweak(list,
        "ov_audio_ducking_off",
        L"Tắt tự động hạ nhỏ âm lượng khi có cuộc gọi",
        L"Giữ nguyên âm lượng trò chơi và âm thanh hệ thống khi mở ứng dụng thoại hay họp trực tuyến.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Sliders,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Multimedia\\Audio", L"UserDuckingPreference", 3, 2, true),
        });

    // =========================================================================
    // SubGroup: Privacy (14 tweaks: #13 - #24 + 2 Wave 44 tweaks)
    // =========================================================================

    // 13. ov_priv_telemetry
    AddTweak(list,
        "ov_priv_telemetry",
        L"Tắt thu thập dữ liệu chẩn đoán",
        L"Ngừng gửi báo cáo thống kê sử dụng về máy chủ Microsoft để bảo vệ quyền riêng tư.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowTelemetry", 0, 1, false),
        });

    // 14. ov_priv_ad_id
    AddTweak(list,
        "ov_priv_ad_id",
        L"Tắt mã định danh quảng cáo cá nhân",
        L"Ngăn ứng dụng theo dõi hành vi sử dụng để hiển thị quảng cáo nhắm mục tiêu.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Shield,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo", L"Enabled", 0, 1, true),
        });

    // 15. ov_priv_activity
    AddTweak(list,
        "ov_priv_activity",
        L"Tắt lưu lịch sử hoạt động hệ thống",
        L"Không ghi lại và không tải lịch sử ứng dụng hay trang web đã mở lên đám mây.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableActivityFeed", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"PublishUserActivities", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"UploadUserActivities", 0, 1, false),
        });

    // 16. ov_priv_location
    AddTweak(list,
        "ov_priv_location",
        L"Tắt theo dõi vị trí hệ thống",
        L"Khóa quyền truy cập tọa độ định vị trên toàn hệ thống để giảm tác vụ nền.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\LocationAndSensors", L"DisableLocation", 1, 0, false),
        });

    // 17. ov_priv_typing
    AddTweak(list,
        "ov_priv_typing",
        L"Tắt ghi nhận thói quen gõ phím",
        L"Ngừng thu thập dữ liệu từ vựng cá nhân khi gõ bàn phím và viết tay trên máy.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Keyboard,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\InputPersonalization", L"RestrictImplicitTextCollection", 1, 0, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\InputPersonalization", L"RestrictImplicitInkCollection", 1, 0, true),
        });

    // 18. ov_priv_feedback
    AddTweak(list,
        "ov_priv_feedback",
        L"Tắt yêu cầu gửi phản hồi tự động",
        L"Ngăn hệ điều hành bật thông báo hỏi đánh giá trải nghiệm định kỳ.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Siuf\\Rules", L"NumberOfSIUFInPeriod", 0, 0, false),
        });

    // 19. ov_priv_settingsync
    AddTweak(list,
        "ov_priv_settingsync",
        L"Tắt đồng bộ cài đặt đám mây",
        L"Ngừng đồng bộ giao diện, mật khẩu và tùy chọn hệ thống qua tài khoản trực tuyến.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Sliders,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\SettingSync", L"DisableSettingSync", 2, 0, false),
        });

    // 20. ov_priv_lockscreen
    AddTweak(list,
        "ov_priv_lockscreen",
        L"Tắt đề xuất nội dung màn hình khóa",
        L"Ngừng tải ảnh nền trực tuyến và mẹo quảng cáo hiển thị trên màn hình khóa.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Monitor,
        {
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"RotatingLockScreenEnabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"RotatingLockScreenOverlayEnabled", 0, 1, true),
        });

    // 21. ov_priv_tailored
    AddTweak(list,
        "ov_priv_tailored",
        L"Tắt dữ liệu trải nghiệm phù hợp cá nhân",
        L"Không cho phép dùng dữ liệu chẩn đoán để tạo mẹo gợi ý và đề xuất cá nhân hóa.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Sparkles,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Privacy", L"TailoredExperiencesWithDiagnosticDataEnabled", 0, 1, true),
        });

    // 22. ov_priv_cloud_search
    AddTweak(list,
        "ov_priv_cloud_search",
        L"Tắt tìm kiếm kết quả đám mây",
        L"Tắt điểm nhấn tìm kiếm trực tuyến và không lưu lịch sử từ khóa tìm kiếm trên máy.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Search,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\SearchSettings", L"IsDynamicSearchBoxEnabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\SearchSettings", L"IsDeviceSearchHistoryEnabled", 0, 1, true),
        });

    // 23. ov_priv_track_progs
    AddTweak(list,
        "ov_priv_track_progs",
        L"Chặn theo dõi thói quen mở ứng dụng",
        L"Không ghi lại tần suất khởi chạy phần mềm để tạo danh sách gợi ý trên menu Start.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"Start_TrackProgs", 0, 1, true),
        });

    // 24. ov_priv_online_speech
    AddTweak(list,
        "ov_priv_online_speech",
        L"Tắt thu thập dữ liệu giọng nói trực tuyến",
        L"Ngừng gửi mẫu giọng nói nhận dạng lên máy chủ trực tuyến để giữ riêng tư.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Speech_OneCore\\Settings\\OnlineSpeechPrivacy", L"HasAccepted", 0, 1, false),
        });

    // 24a. ov_priv_copilot_recall_lock (Wave 44 — machine-wide Copilot & Windows Recall AI lock)
    AddTweak(list,
        "ov_priv_copilot_recall_lock",
        L"Khóa toàn diện trợ lý AI và chụp ảnh màn hình nền",
        L"Chặn tiến trình AI phân tích ảnh chụp màn hình và khóa chính sách trợ lý ảo trên toàn máy.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsCopilot", L"TurnOffWindowsCopilot", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableAIDataAnalysis", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableAIDataAnalysis", 1, 0, false),
        });

    // 24b. ov_priv_diag_policy_hard (Wave 44 — distinct deep telemetry policy lock)
    AddTweak(list,
        "ov_priv_diag_policy_hard",
        L"Khóa sâu chính sách gửi nhật ký chẩn đoán",
        L"Chặn tải cấu hình chẩn đoán ngầm, ẩn tên máy trong báo cáo và giới hạn thu thập nhật ký nền.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"DoNotShowFeedbackNotifications", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowCommercialDataPipeline", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowDeviceNameInDiagnosticData", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"LimitDiagnosticLogCollection", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"DisableOneSettingsDownloads", 1, 0, false),
        });

    // =========================================================================
    // SubGroup: Apps (16 tweaks: #25 - #34 + 2 Wave 44 + 2 Wave 49 + 2 Wave 52 tweaks)
    // =========================================================================

    // 25. ov_apps_bg
    AddTweak(list,
        "ov_apps_bg",
        L"Chặn ứng dụng Store chạy ngầm",
        L"Ngăn các ứng dụng cửa hàng tự hoạt động ẩn khi không mở để giải phóng RAM và CPU.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications", L"GlobalUserDisabled", 1, 0, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\AppPrivacy", L"LetAppsRunInBackground", 2, 0, false),
        });

    // 26. ov_apps_silent_install
    AddTweak(list,
        "ov_apps_silent_install",
        L"Tắt tự động cài ứng dụng quảng cáo",
        L"Chặn Windows âm thầm tải và cài đặt trò chơi hay ứng dụng khuyến nghị không cần thiết.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Shield,
        {
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SilentInstalledAppsEnabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"OemPreInstalledAppsEnabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"PreInstalledAppsEnabled", 0, 1, true),
        });

    // 27. ov_apps_gamedvr
    AddTweak(list,
        "ov_apps_gamedvr",
        L"Tắt thanh công cụ và ghi hình khi chơi game",
        L"Vô hiệu hóa trình quay màn hình và thanh nổi trò chơi chạy ngầm giúp khung hình mượt hơn.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Monitor,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_Enabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"AppCaptureEnabled", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR", L"AllowGameDVR", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"UseNexusForGameBarEnabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"ShowStartupPanel", 0, 1, true),
        });

    // 28. ov_apps_edge_startup
    AddTweak(list,
        "ov_apps_edge_startup",
        L"Tắt khởi chạy sẵn trình duyệt Edge",
        L"Ngăn trình duyệt Edge tự nạp tiến trình nền ngay lúc khởi động máy gây tốn RAM.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"StartupBoostEnabled", 0, 1, false),
        });

    // 29. ov_apps_edge_bg
    AddTweak(list,
        "ov_apps_edge_bg",
        L"Tắt chạy nền trình duyệt Edge khi đóng",
        L"Đóng hoàn toàn tiến trình trình duyệt Edge ngay khi bạn tắt cửa sổ làm việc.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"BackgroundModeEnabled", 0, 1, false),
        });

    // 30. ov_apps_onedrive
    AddTweak(list,
        "ov_apps_onedrive",
        L"Tắt đồng bộ OneDrive khi khởi động",
        L"Ngăn dịch vụ lưu trữ đám mây tự đồng bộ nền gây chiếm băng thông và ổ đĩa.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\OneDrive", L"DisableFileSyncNGSC", 1, 0, false),
        });

    // 31. ov_apps_scoobe
    AddTweak(list,
        "ov_apps_scoobe",
        L"Tắt thông báo mời dùng dịch vụ Microsoft",
        L"Ẩn màn hình nhắc hoàn tất thiết lập và mời đăng ký dịch vụ sau khi khởi động máy.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\UserProfileEngagement", L"ScoobeSystemSettingEnabled", 0, 1, true),
        });

    // 32. ov_apps_assistant
    AddTweak(list,
        "ov_apps_assistant",
        L"Tắt trợ lý ảo nền không sử dụng",
        L"Tắt các trợ lý ảo tích hợp chạy nền để tiết kiệm bộ nhớ và giữ thanh tác vụ gọn sạch.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Sparkles,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Search", L"AllowCortana", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\WindowsCopilot", L"TurnOffWindowsCopilot", 1, 0, false),
        });

    // 33. ov_apps_widgets
    AddTweak(list,
        "ov_apps_widgets",
        L"Tắt thanh tiện ích Widgets chạy nền",
        L"Vô hiệu hóa tiến trình bảng tiện ích tin tức giúp giảm số tiến trình Web chạy ẩn.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Layout,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Dsh", L"AllowNewsAndInterests", 0, 1, false),
        });

    // 34. ov_apps_settings_ads
    AddTweak(list,
        "ov_apps_settings_ads",
        L"Tắt nội dung đề xuất trong Cài đặt",
        L"Ẩn các thẻ gợi ý tính năng và quảng cáo dịch vụ xuất hiện trong ứng dụng Cài đặt.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-338393Enabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-353694Enabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-353696Enabled", 0, 1, true),
        });

    // 34a. ov_apps_store_auto_dl (Wave 44)
    AddTweak(list,
        "ov_apps_store_auto_dl",
        L"Chặn cửa hàng ứng dụng tự tải bản cập nhật nền",
        L"Ngăn cửa hàng tự tải và cài cập nhật ứng dụng khi đang chơi game gây giật mạng và chiếm ổ đĩa.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\WindowsStore", L"AutoDownload", 2, 4, false),
        });

    // 34b. ov_apps_browser_bg_off (Wave 44 — Chrome/Brave/Edge preload without touching Edge existing keys)
    AddTweak(list,
        "ov_apps_browser_bg_off",
        L"Tắt chạy nền trình duyệt Chrome và Brave",
        L"Đóng sạch tiến trình nền trình duyệt khi tắt cửa sổ và ngừng tải trước thẻ mới gây tốn RAM.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Google\\Chrome", L"BackgroundModeEnabled", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Google\\Chrome", L"MetricsReportingEnabled", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\BraveSoftware\\Brave", L"BackgroundModeEnabled", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"PreloadNewTabPage", 0, 1, false),
        });

    // 34c. ov_apps_hw_accel_off (Wave 49 — Edge/Chrome policy + Discord settings.json atomic toggle)
    AddTweak(list,
        "ov_apps_hw_accel_off",
        L"Tắt tăng tốc phần cứng nền Edge, Chrome và Discord",
        L"Giải phóng dung lượng VRAM và ngăn trình duyệt hay Discord tranh GPU khi đang chơi game.",
        TweakSubGroup::Apps, TweakRisk::Caution, false, false, IconType::Monitor,
        {
            MakeAppHwAccelOff(),
        });

    // 34d. ov_gpu_overlays_off (Wave 49 — Disable Game Bar, NVIDIA ShadowPlay & Discord overlays)
    AddTweak(list,
        "ov_gpu_overlays_off",
        L"Tắt toàn bộ lớp phủ đồ họa khi chơi game",
        L"Vô hiệu hóa lớp phủ Game Bar, ghi hình đồ họa và Discord giúp giảm giật khung hình nhỏ.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Layers,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_Enabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR", L"AppCaptureEnabled", 0, 1, true),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\GameDVR", L"AllowGameDVR", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\NVIDIA Corporation\\ShadowPlay", L"EnableShadowPlay", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Discord", L"OverlayEnabled", 0, 1, false),
        });

    // 34e. ov_apps_bg_updaters_off (Wave 52 — Dynamically disables installed Google/Edge/Adobe background updaters)
    AddTweak(list,
        "ov_apps_bg_updaters_off",
        L"Tắt dịch vụ cập nhật nền trình duyệt và ứng dụng",
        L"Tạm dừng trình cập nhật ngầm của Google, Edge và Adobe để giảm tiến trình nền; ứng dụng vẫn tự cập nhật khi bạn mở.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, true, IconType::Clock,
        {
            MakeBgUpdatersOff(),
        });

    // 34f. ov_apps_steam_overlay_off (Wave 52 — Disables Steam In-Game Overlay safely when Steam is closed)
    AddTweak(list,
        "ov_apps_steam_overlay_off",
        L"Tắt lớp phủ giao diện Steam khi chơi game",
        L"Tắt bảng lớp phủ Steam chạy chồng lên khung hình để giảm giật đồ họa; chỉ áp dụng khi đã cài và đã đóng Steam.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, true, IconType::Monitor,
        {
            MakeSteamOverlayOff(),
        });

    // =========================================================================
    // SubGroup: Latency (13 tweaks: #35 - #44 + 2 Wave 44 + 1 Wave 49 tweak)
    // =========================================================================

    // 35. ov_lat_timer
    AddTweak(list,
        "ov_lat_timer",
        L"Tối ưu nhịp thời gian độ phân giải cao",
        L"Đồng bộ độ chính xác bộ đếm thời gian hệ thống trên Windows 11 giúp giảm giật khung hình.",
        TweakSubGroup::Latency, TweakRisk::Safe, true, false, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel", L"GlobalTimerResolutionRequests", 1, 0, false),
        });

    // 36. ov_lat_dynamictick
    AddTweak(list,
        "ov_lat_dynamictick",
        L"Ổn định nhịp xung đồng hồ hệ thống",
        L"Giữ nhịp ngắt đồng hồ đều đặn, tránh dao động độ trễ đầu vào khi chơi game nhịp độ nhanh.",
        TweakSubGroup::Latency, TweakRisk::Safe, true, false, IconType::Gauge,
        {
            MakeBcdedit(L"/set disabledynamictick yes", L"/deletevalue disabledynamictick", L"disabledynamictick"),
        });

    // 37. ov_lat_mouse_accel
    AddTweak(list,
        "ov_lat_mouse_accel",
        L"Tắt gia tốc chuột tự động",
        L"Giữ tốc độ di chuyển con trỏ tuyến tính 1:1 theo tay để ngắm bắn và thao tác chuẩn xác.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Mouse,
        {
            MakeSystemParamMouse(),
        });

    // 38. ov_lat_mouse_queue
    AddTweak(list,
        "ov_lat_mouse_queue",
        L"Thu gọn bộ đệm tín hiệu chuột",
        L"Giảm hàng đợi gói tin chuột để tín hiệu di chuyển và nhấp chuột phản hồi nhanh hơn.",
        TweakSubGroup::Latency, TweakRisk::Safe, true, false, IconType::Cpu,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\mouclass\\Parameters", L"MouseDataQueueSize", 32, 100, true),
        });

    // 39. ov_lat_kbd_queue
    AddTweak(list,
        "ov_lat_kbd_queue",
        L"Thu gọn bộ đệm tín hiệu bàn phím",
        L"Giảm hàng đợi tín hiệu phím bấm giúp thao tác nhấn phím tức thời và ít trễ hơn.",
        TweakSubGroup::Latency, TweakRisk::Safe, true, false, IconType::Keyboard,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\kbdclass\\Parameters", L"KeyboardDataQueueSize", 32, 100, true),
        });

    // 40. ov_lat_accessibility
    AddTweak(list,
        "ov_lat_accessibility",
        L"Tắt phím dính và bộ lọc phím gây trễ",
        L"Ngăn cửa sổ bật lên khi nhấn phím Shift liên tục và loại bỏ bộ lọc làm chậm phím bấm.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Sliders,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Accessibility\\StickyKeys", L"Flags", L"506", L"510", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Accessibility\\ToggleKeys", L"Flags", L"58", L"62", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Accessibility\\Keyboard Response", L"Flags", L"122", L"126", true),
        });

    // 41. ov_lat_win32_prio
    AddTweak(list,
        "ov_lat_win32_prio",
        L"Ưu tiên tối đa ứng dụng đang mở",
        L"Phân bổ chu kỳ xử lý ngắn và ưu tiên cao nhất cho cửa sổ ứng dụng hoặc game hiện hành.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Cpu,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl", L"Win32PrioritySeparation", 0x26u, 2u, true),
        });

    // 42. ov_lat_sys_resp (Wave 53 A1.2/A5.2: SystemResponsiveness = 10, NEVER 0 and NEVER touch Tasks\Audio!)
    AddTweak(list,
        "ov_lat_sys_resp",
        L"Tối ưu phản hồi tác vụ đa phương tiện",
        L"Giảm phần tài nguyên giữ dự phòng cho tác vụ nền, giữ an toàn tuyệt đối cho âm thanh.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"SystemResponsiveness", 10, 20, true),
        });

    // 43. ov_lat_kill_timeout
    AddTweak(list,
        "ov_lat_kill_timeout",
        L"Giảm thời gian chờ đóng ứng dụng treo",
        L"Rút ngắn thời gian chờ khi tắt máy hoặc đóng nhanh phần mềm đang không phản hồi.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Clock,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"WaitToKillAppTimeout", L"2000", L"5000", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"HungAppTimeout", L"1000", L"5000", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"AutoEndTasks", L"1", L"0", true),
        });

    // 44. ov_lat_touchpad
    AddTweak(list,
        "ov_lat_touchpad",
        L"Tắt độ trễ phản hồi cảm ứng khi gõ",
        L"Loại bỏ độ trễ khóa bàn di chuột khi vừa gõ phím, giúp thao tác di chuyển tức thì.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Mouse,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad", L"AAPThreshold", 0, 2, true),
        });

    // 44a. ov_lat_fso_off (Wave 44 — Global Fullscreen Optimizations off)
    AddTweak(list,
        "ov_lat_fso_off",
        L"Tắt lớp tối ưu toàn màn hình gây trễ khung hình",
        L"Cho phép trò chơi toàn màn hình xuất khung trực tiếp tới màn hình với độ trễ thấp hơn.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Monitor,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_FSEBehaviorMode", 2, 0, true),
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_HonorUserFSEBehaviorMode", 1, 0, true),
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_DXGIHonorFSEWindowsCompatible", 1, 0, true),
            MakeRegDword(HKEY_CURRENT_USER, L"System\\GameConfigStore", L"GameDVR_FSEBehavior", 2, 0, false),
        });

    // 44b. ov_lat_raw_input_curve (Wave 44 — Linear 1:1 mouse curve & instant keyboard repeat)
    AddTweak(list,
        "ov_lat_raw_input_curve",
        L"Chuẩn hóa đường cong chuột 1:1 và phản hồi phím",
        L"Đặt đường cong chuột tuyến tính chính xác và đẩy tốc độ lặp phím lên mức nhanh nhất.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Keyboard,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Keyboard", L"KeyboardDelay", L"0", L"1", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Keyboard", L"KeyboardSpeed", L"31", L"31", true),
            MakeRegBinary(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"SmoothMouseXCurve", {
                0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                0xC0, 0xCC, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x80, 0x99, 0x19, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x40, 0x66, 0x26, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x33, 0x33, 0x00, 0x00, 0x00, 0x00, 0x00,
            }),
            MakeRegBinary(HKEY_CURRENT_USER, L"Control Panel\\Mouse", L"SmoothMouseYCurve", {
                0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x00, 0x38, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x00, 0xA8, 0x00, 0x00, 0x00, 0x00, 0x00,
                0x00, 0x00, 0xE0, 0x00, 0x00, 0x00, 0x00, 0x00,
            }),
        });

    // 44c. ov_lat_kbd_repeat_fast (Wave 49 — Instant keyboard repeat delay & rate)
    AddTweak(list,
        "ov_lat_kbd_repeat_fast",
        L"Tốc độ lặp bàn phím tức thì tối đa",
        L"Giảm độ trễ khởi phát và đẩy tốc độ lặp phím bấm lên mức nhanh nhất cho thao tác game.",
        TweakSubGroup::Latency, TweakRisk::Safe, false, false, IconType::Keyboard,
        {
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Keyboard", L"KeyboardDelay", L"0", L"1", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Keyboard", L"KeyboardSpeed", L"31", L"31", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Accessibility\\Keyboard Response", L"AutoRepeatDelay", L"200", L"1000", true),
            MakeRegString(HKEY_CURRENT_USER, L"Control Panel\\Accessibility\\Keyboard Response", L"AutoRepeatRate", L"6", L"500", true),
        });

    // =========================================================================
    // SubGroup: Services (29 tweaks: #45 - #57 + 2 Wave 44 + 1 Wave 49 + 13 Wave 50 tweaks)
    // =========================================================================

    // 45. ov_svc_svchost (Dynamic RAM-scaled threshold via ActionKind::SvcHostRamSplitAuto)
    AddTweak(list,
        "ov_svc_svchost",
        L"Gom nhóm tiến trình nền theo dung lượng RAM",
        L"Tự tính ngưỡng gom dịch vụ nền theo đúng dung lượng RAM thực tế để giảm mạnh số tiến trình.",
        TweakSubGroup::Services, TweakRisk::Caution, true, false, IconType::Layers,
        {
            MakeSvcHostRamSplitAuto(),
        });
    list.back().minOsBuild = 15063u;
    list.back().lowSpecRecommended = true;

    // 46. ov_svc_diag_wer
    AddTweak(list,
        "ov_svc_diag_wer",
        L"Tắt dịch vụ thu thập dữ liệu và báo lỗi",
        L"Vô hiệu hóa các dịch vụ ghi nhận chẩn đoán và gửi báo cáo lỗi chạy ngầm liên tục.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeService(L"DiagTrack", SERVICE_DISABLED, SERVICE_AUTO_START, true),
            MakeService(L"dmwappushservice", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"WerSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 47. ov_svc_sysmain
    AddTweak(list,
        "ov_svc_sysmain",
        L"Tắt dịch vụ nạp sẵn ứng dụng nền",
        L"Giảm hoạt động đọc ghi ổ đĩa nền không cần thiết, rất hiệu quả trên ổ cứng SSD.",
        TweakSubGroup::Services, TweakRisk::Caution, false, false, IconType::HardDrive,
        {
            MakeService(L"SysMain", SERVICE_DISABLED, SERVICE_AUTO_START, true),
        });

    // 48. ov_svc_vmware
    AddTweak(list,
        "ov_svc_vmware",
        L"Chuyển dịch vụ máy ảo VMware sang thủ công",
        L"Ngăn dịch vụ máy ảo tự chạy khi khởi động, chỉ kích hoạt khi bạn thực sự mở phần mềm.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, IconType::Cpu,
        {
            MakeService(L"VMAuthdService", SERVICE_DEMAND_START, SERVICE_AUTO_START, true),
            MakeService(L"VMnetDHCP", SERVICE_DEMAND_START, SERVICE_AUTO_START, true),
            MakeService(L"VMware NAT Service", SERVICE_DEMAND_START, SERVICE_AUTO_START, true),
            MakeService(L"VMUSBArbService", SERVICE_DEMAND_START, SERVICE_AUTO_START, true),
        });

    // 49. ov_svc_intel (Wave 53 A5/A6: igfxCUIService* protected — never touch Intel display CUI!)
    AddTweak(list,
        "ov_svc_intel",
        L"Chuyển dịch vụ phụ trợ Intel sang thủ công",
        L"Tạm dừng các dịch vụ quản lý phụ trợ Intel không cần thiết để giải phóng tiến trình nền.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, IconType::Wrench,
        {
            MakeService(L"jhi_service", SERVICE_DEMAND_START, SERVICE_AUTO_START, true),
            MakeService(L"LMS", SERVICE_DEMAND_START, SERVICE_AUTO_START, true),
        });

    // 50. ov_svc_maps_loc
    AddTweak(list,
        "ov_svc_maps_loc",
        L"Tắt dịch vụ bản đồ và định vị nền",
        L"Ngừng tải cập nhật bản đồ ngoại tuyến và quét vị trí địa lý chạy ẩn trên Windows.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeService(L"MapsBroker", SERVICE_DISABLED, SERVICE_AUTO_START, true),
            MakeService(L"lfsvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 51. ov_svc_fax_demo
    AddTweak(list,
        "ov_svc_fax_demo",
        L"Tắt dịch vụ máy fax và chế độ trưng bày",
        L"Vô hiệu hóa tính năng gửi nhận fax cũ và chế độ trưng bày cửa hàng không dùng tới.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, IconType::BellOff,
        {
            MakeService(L"Fax", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"RetailDemo", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 52. ov_svc_remote_media
    AddTweak(list,
        "ov_svc_remote_media",
        L"Tắt dịch vụ sổ đăng ký từ xa và chia sẻ media",
        L"Khóa truy cập cấu hình hệ thống từ xa và tắt chia sẻ phát đa phương tiện qua mạng nội bộ.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, IconType::Shield,
        {
            MakeService(L"RemoteRegistry", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"WMPNetworkSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"PhoneSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 53. ov_svc_pcasvc
    AddTweak(list,
        "ov_svc_pcasvc",
        L"Tắt dịch vụ theo dõi tương thích ứng dụng",
        L"Dừng tiến trình giám sát tương thích chương trình cũ chạy nền giúp giảm tải CPU khi mở app.",
        TweakSubGroup::Services, TweakRisk::Caution, false, false, IconType::Sliders,
        {
            MakeService(L"PcaSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 54. ov_svc_dps
    AddTweak(list,
        "ov_svc_dps",
        L"Tắt dịch vụ chẩn đoán sự cố nền hệ thống",
        L"Tắt tiến trình theo dõi lỗi nền tự động để giảm tiến trình ẩn; công cụ dò lỗi sẽ tạm tắt.",
        TweakSubGroup::Services, TweakRisk::Caution, false, false, IconType::Gauge,
        {
            MakeService(L"DPS", SERVICE_DISABLED, SERVICE_AUTO_START, true),
        });

    // 55. ov_svc_spooler (Wave 53 A6: Spooler is Office-protected — safe DelayedAutoStart only, NEVER disable/stop!)
    AddTweak(list,
        "ov_svc_spooler",
        L"Tắt dịch vụ máy in chạy nền",
        L"Giải phóng bộ nhớ nếu bạn không dùng máy in hoặc tính năng in tệp PDF trên máy này.",
        TweakSubGroup::Services, TweakRisk::Advanced, false, true, IconType::Layout,
        {
            MakeServiceDelayedAutoStart(L"Spooler"),
        });

    // 56. ov_svc_smartcard (Wave 53 A6: SCardSvr is Enterprise/Office-protected — safe DelayedAutoStart only, NEVER disable/stop!)
    AddTweak(list,
        "ov_svc_smartcard",
        L"Tắt dịch vụ đầu đọc thẻ thông minh nền",
        L"Dừng dịch vụ quản lý thẻ chip bảo mật chạy nền nếu máy tính không dùng đầu đọc thẻ vật lý.",
        TweakSubGroup::Services, TweakRisk::Caution, false, true, IconType::Shield,
        {
            MakeServiceDelayedAutoStart(L"SCardSvr"),
        });

    // 57. ov_svc_xbox
    AddTweak(list,
        "ov_svc_xbox",
        L"Tắt nhóm dịch vụ Xbox chạy nền",
        L"Tắt các dịch vụ đồng bộ và đăng nhập Xbox nếu bạn không dùng trò chơi từ cửa hàng này.",
        TweakSubGroup::Services, TweakRisk::Caution, false, true, IconType::Apps,
        {
            MakeService(L"XblAuthManager", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"XblGameSave", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"XboxGipSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"XboxNetApiSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 57a. ov_svc_peruser_lock (Wave 44 — Deep Per-User template + live _xxxxx instance lock)
    AddTweak(list,
        "ov_svc_peruser_lock",
        L"Khóa sâu nhóm dịch vụ đồng bộ theo người dùng",
        L"Ngăn tạo lại các tiến trình đồng bộ dữ liệu, ghi hình và thông báo ẩn sau mỗi lần đăng nhập.",
        TweakSubGroup::Services, TweakRisk::Caution, true, true, IconType::Layers,
        {
            MakePerUserServiceDisable(L"CDPUserSvc", SERVICE_AUTO_START, true),
            MakePerUserServiceDisable(L"OneSyncSvc", SERVICE_AUTO_START, true),
            MakePerUserServiceDisable(L"WpnUserService", SERVICE_AUTO_START, true),
            MakePerUserServiceDisable(L"cbdhsvc", SERVICE_DEMAND_START, true),
            MakePerUserServiceDisable(L"UnistoreSvc", SERVICE_DEMAND_START, true),
            MakePerUserServiceDisable(L"UserDataSvc", SERVICE_DEMAND_START, true),
            MakePerUserServiceDisable(L"PimIndexMaintenanceSvc", SERVICE_DEMAND_START, true),
            MakePerUserServiceDisable(L"CaptureService", SERVICE_DEMAND_START, true),
            MakePerUserServiceDisable(L"BcastDVRUserService", SERVICE_DEMAND_START, true),
            MakePerUserServiceDisable(L"UdkUserSvc", SERVICE_DEMAND_START, true),
        });

    // 57b. ov_svc_aux_bg_cut (Wave 44 / Wave 53 A6: RDP TermService/SessionEnv/UmRdpService protected & stripped!)
    AddTweak(list,
        "ov_svc_aux_bg_cut",
        L"Tắt nhóm dịch vụ phụ trợ nền không sử dụng",
        L"Dừng dịch vụ máy tính từ xa, ví điện tử, thử nghiệm và máy quét giúp giảm mạnh tiến trình ẩn.",
        TweakSubGroup::Services, TweakRisk::Caution, false, true, IconType::Wrench,
        {
            MakeService(L"WalletService", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"wisvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"TroubleshootingSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"SEMgrSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"WpcMonSvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"stisvc", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"diagnosticshub.standardcollector.service", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 57c. ov_svc_wsearch_off (Wave 49 — Windows Search Indexing service off)
    AddTweak(list,
        "ov_svc_wsearch_off",
        L"Tắt dịch vụ lập chỉ mục tìm kiếm Windows",
        L"Ngừng tiến trình quét lập chỉ mục ổ đĩa liên tục để giảm chiếm dụng CPU và băng thông SSD.",
        TweakSubGroup::Services, TweakRisk::Caution, false, true, IconType::Search,
        {
            MakeService(L"WSearch", SERVICE_DISABLED, SERVICE_AUTO_START, true),
        });

    // =========================================================================
    // Wave 50 Deep Process Reduction Tweaks (+13 tweaks, ALL optInOnly = true)
    // =========================================================================

    // 58. ov_oem_dell_bloat
    AddTweak(list,
        "ov_oem_dell_bloat",
        L"Tắt bộ dịch vụ hỗ trợ và đo đạc nền hãng Dell",
        L"Tắt các tác vụ cập nhật, phân tích và hỗ trợ chạy ngầm của hãng Dell; giữ nguyên quạt, nhiệt, pin và phím nóng.",
        TweakSubGroup::Services, TweakRisk::Safe, true, true, IconType::Layers,
        {
            MakeOemBloatStrip(L"dell"),
        });

    // 59. ov_oem_hp_bloat
    AddTweak(list,
        "ov_oem_hp_bloat",
        L"Tắt bộ dịch vụ hỗ trợ và đo đạc nền hãng HP",
        L"Tắt các dịch vụ phân tích, chẩn đoán và hỗ trợ nền của hãng HP; giữ nguyên phím nóng và điều khiển phần cứng.",
        TweakSubGroup::Services, TweakRisk::Safe, true, true, IconType::Layers,
        {
            MakeOemBloatStrip(L"hp"),
        });

    // 60. ov_oem_lenovo_bloat
    AddTweak(list,
        "ov_oem_lenovo_bloat",
        L"Tắt dịch vụ tiện ích và phân tích nền hãng Lenovo",
        L"Tắt dịch vụ quản lý và cập nhật chạy nền của hãng Lenovo; giữ nguyên phím nóng, hiển thị và nguồn pin.",
        TweakSubGroup::Services, TweakRisk::Safe, true, true, IconType::Layers,
        {
            MakeOemBloatStrip(L"lenovo"),
        });

    // 61. ov_oem_asus_bloat
    AddTweak(list,
        "ov_oem_asus_bloat",
        L"Tắt bộ dịch vụ quản lý và cập nhật nền hãng ASUS",
        L"Tắt các dịch vụ phân tích và phần mềm quản lý chạy nền hãng ASUS; giữ nguyên điều khiển quạt và phím nóng.",
        TweakSubGroup::Services, TweakRisk::Safe, true, true, IconType::Layers,
        {
            MakeOemBloatStrip(L"asus"),
        });

    // 62. ov_oem_other_bloat
    AddTweak(list,
        "ov_oem_other_bloat",
        L"Tắt dịch vụ cập nhật và phân tích nền hãng máy tính khác",
        L"Tắt các tác vụ chăm sóc và cập nhật chạy nền của hãng Acer, MSI, Gigabyte và Samsung; giữ nguyên quạt và phím nóng.",
        TweakSubGroup::Services, TweakRisk::Safe, true, true, IconType::Layers,
        {
            MakeOemBloatStrip(L"other_oem"),
        });

    // 63. ov_svc_inventory_off
    AddTweak(list,
        "ov_svc_inventory_off",
        L"Tắt dịch vụ kiểm kê ứng dụng chạy nền",
        L"Ngừng dịch vụ thống kê danh sách phần mềm định kỳ chạy ngầm để giảm số tiến trình nền.",
        TweakSubGroup::Services, TweakRisk::Safe, false, true, IconType::Apps,
        {
            MakeService(L"InventorySvc", SERVICE_DISABLED, SERVICE_AUTO_START, true),
        });

    // 64. ov_svc_whesvc_off
    AddTweak(list,
        "ov_svc_whesvc_off",
        L"Tắt dịch vụ chẩn đoán trải nghiệm hệ thống",
        L"Ngừng dịch vụ thu thập trạng thái sức khỏe và đề xuất tối ưu nền không cần thiết.",
        TweakSubGroup::Services, TweakRisk::Safe, false, true, IconType::Gauge,
        {
            MakeService(L"whesvc", SERVICE_DISABLED, SERVICE_AUTO_START, true),
        });

    // 65. ov_svc_ssdp_off
    AddTweak(list,
        "ov_svc_ssdp_off",
        L"Tắt dịch vụ tự dò thiết bị mạng nội bộ",
        L"Giảm tiến trình mạng nền; có thể ảnh hưởng một số máy in mạng hoặc chiếu màn hình qua mạng nội bộ.",
        TweakSubGroup::Services, TweakRisk::Caution, false, true, IconType::Wifi,
        {
            MakeService(L"SSDPSRV", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    // 66. ov_svc_smphost_off
    AddTweak(list,
        "ov_svc_smphost_off",
        L"Tắt dịch vụ quản lý nhóm ổ đĩa ảo dự phòng",
        L"Chỉ tắt khi máy không sử dụng nhóm gộp ổ đĩa ảo; giúp giảm tiến trình lưu trữ chạy nền.",
        TweakSubGroup::Services, TweakRisk::Caution, false, true, IconType::HardDrive,
        {
            MakeConditionalService(L"smphost", SERVICE_DISABLED, SERVICE_DEMAND_START, true, L"no_storage_spaces"),
        });

    // 67. ov_svc_nvagent_off
    AddTweak(list,
        "ov_svc_nvagent_off",
        L"Tắt dịch vụ ảo hóa mạng máy ảo nền",
        L"Chỉ tắt khi máy không sử dụng môi trường máy ảo hoặc vùng chứa chạy nền.",
        TweakSubGroup::Services, TweakRisk::Caution, false, true, IconType::Globe,
        {
            MakeConditionalService(L"nvagent", SERVICE_DISABLED, SERVICE_DEMAND_START, true, L"no_virt"),
        });

    // 68. ov_svc_install_manual (NEVER Disabled — Manual + Stop only)
    AddTweak(list,
        "ov_svc_install_manual",
        L"Chuyển dịch vụ cài đặt cửa hàng sang chạy thủ công",
        L"Dừng chạy nền liên tục nhưng vẫn tự bật lại khi cần để cài đặt ứng dụng từ cửa hàng bình thường.",
        TweakSubGroup::Services, TweakRisk::Safe, false, true, IconType::Apps,
        {
            MakeService(L"InstallService", SERVICE_DEMAND_START, SERVICE_DEMAND_START, true),
        });

    // 69. ov_oem_intel_gfx_app
    AddTweak(list,
        "ov_oem_intel_gfx_app",
        L"Tắt ứng dụng nền và đo đạc đồ họa Intel",
        L"Dừng tiến trình phụ và thống kê của bộ ứng dụng đồ họa Intel; hoàn toàn không đụng trình điều khiển hiển thị.",
        TweakSubGroup::Services, TweakRisk::Safe, false, true, IconType::Monitor,
        {
            MakeIntelShellBloatStrip(),
        },
        GpuVendorFilter::IntelOnly);

    // 70. ov_shell_crossdevice_off
    AddTweak(list,
        "ov_shell_crossdevice_off",
        L"Tắt tính năng đồng bộ tiếp nối đa thiết bị nền",
        L"Ngừng tiến trình liên kết điện thoại và tiếp nối đa thiết bị chạy nền; giữ nguyên Tìm kiếm, Start Menu và bộ gõ.",
        TweakSubGroup::Services, TweakRisk::Safe, false, true, IconType::Sliders,
        {
            MakeCrossDeviceStrip(),
        });

    // =========================================================================
    // Wave 53 Part A5 SafeSet v3.1 Tweaks (+5 tweaks -> 93 Overview tweaks)
    // =========================================================================

    // 71. ov_apps_game_gpu_pref_auto (v3.1 SafeSet: GpuPreference=2 for detected games)
    AddTweak(list,
        "ov_apps_game_gpu_pref_auto",
        L"Ưu tiên card đồ họa mạnh cho trò chơi cài sẵn",
        L"Tự gán ưu tiên đồ họa hiệu năng cao cho các trò chơi phát hiện trên máy, hữu ích trên laptop hai GPU.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Monitor,
        {
            MakeAutoGameGpuPref(),
        });
    list.back().addedInVersion = "3.1";

    // 72. ov_svc_intel_bloat_safe (v3.1 SafeSet: dynamic safe Intel updater/telemetry services ONLY)
    AddTweak(list,
        "ov_svc_intel_bloat_safe",
        L"Chuyển dịch vụ cập nhật nền Intel sang thủ công",
        L"Chỉ chuyển các dịch vụ hỗ trợ cập nhật Intel sang thủ công nếu có cài, giữ nguyên toàn bộ trình điều khiển.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, IconType::Wrench,
        {
            MakeIntelBloatServicesSafe(),
        });
    list.back().addedInVersion = "3.1";

    // 73. ov_svc_wsearch_delayed (v3.1 SafeSet: Office-safe Delayed Auto-Start for Windows Search)
    AddTweak(list,
        "ov_svc_wsearch_delayed",
        L"Khởi động trễ dịch vụ lập chỉ mục tìm kiếm",
        L"Giảm nghẽn ổ đĩa ngay lúc mới mở máy nhưng vẫn giữ nguyên tính năng tìm kiếm tệp và thư mục văn phòng.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, IconType::Search,
        {
            MakeServiceDelayedAutoStart(L"WSearch"),
        });
    list.back().addedInVersion = "3.1";

    // 74. ov_apps_office_perf_opt (v3.1 SafeSet: Office 16.0 HW accel & animations off, gated on Office presence)
    AddTweak(list,
        "ov_apps_office_perf_opt",
        L"Giảm hiệu ứng nặng trong bộ ứng dụng Office",
        L"Tắt hiệu ứng chuyển động thừa và tăng tốc đồ họa gây giật trên Word, Excel và PowerPoint khi mở nhiều tệp.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Office\\16.0\\Common\\Graphics", L"DisableHardwareAcceleration", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Office\\16.0\\Common\\Graphics", L"DisableAnimations", 1, 0, false),
        });
    list.back().addedInVersion = "3.1";

    // 75. ov_apps_browser_memory_saver (v3.1 SafeSet: Chrome HighEfficiencyMode + Edge SleepingTabs/EfficiencyMode)
    AddTweak(list,
        "ov_apps_browser_memory_saver",
        L"Bật tiết kiệm bộ nhớ thẻ ẩn cho trình duyệt",
        L"Tự đưa thẻ không dùng về chế độ tiết kiệm RAM trên Chrome và Edge giúp máy mượt hơn khi mở nhiều tab.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeBrowserMemorySaver(),
        });
    list.back().addedInVersion = "3.1";

    // 76. ov_core_shake_minimize_off (Disable Aero Shake minimize gesture)
    AddTweak(list,
        "ov_core_shake_minimize_off",
        L"Tắt cử chỉ lắc cửa sổ để thu nhỏ ứng dụng",
        L"Ngăn thao tác kéo nhanh cửa sổ vô tình thu nhỏ toàn bộ các ứng dụng khác đang mở.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Layout,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"DisallowShaking", 1, 0, true),
        });

    // 77. ov_core_shortcut_resolve_off (Disable slow shortcut tracking & network resolve)
    AddTweak(list,
        "ov_core_shortcut_resolve_off",
        L"Tắt dò tìm lối tắt cũ và đường dẫn mạng chậm",
        L"Giúp File Explorer mở thư mục chứa lối tắt nhanh hơn bằng cách bỏ kiểm tra đích mạng mất kết nối.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Search,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerPolicyKey, L"NoResolveTrack", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerPolicyKey, L"NoResolveSearch", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerPolicyKey, L"LinkResolveIgnoreLinkInfo", 1, 0, false),
        });

    // 78. ov_priv_settings_suggestions_off (Disable soft landing tips & extra Windows suggestions)
    AddTweak(list,
        "ov_priv_settings_suggestions_off",
        L"Tắt gợi ý tính năng mới và nhắc nhở cài đặt",
        L"Ẩn các thông báo gợi ý ứng dụng, mẹo làm quen và thẻ đề xuất định kỳ trong Cài đặt Windows.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-338387Enabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-338388Enabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SoftLandingEnabled", 0, 1, true),
        });

    // 79. ov_priv_recent_docs_off (Disable recent documents history tracking)
    AddTweak(list,
        "ov_priv_recent_docs_off",
        L"Tắt ghi lịch sử tệp tin đã mở gần đây",
        L"Giảm ghi nhật ký tệp cá nhân trên Explorer và menu Bắt đầu để giữ giao diện gọn và riêng tư.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerPolicyKey, L"NoRecentDocsHistory", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"Start_TrackDocs", 0, 1, true),
        });

    // 80. ov_core_taskbar_animations_off (Reduce taskbar button/peek redraw overhead)
    AddTweak(list,
        "ov_core_taskbar_animations_off",
        L"Tắt hoạt ảnh nút và xem trước trên thanh tác vụ",
        L"Loại bỏ độ trễ chuyển động nhỏ khi rê chuột hoặc thu phóng ứng dụng trên thanh tác vụ Windows.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Layout,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"TaskbarAnimations", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"ExtendedUIHoverTime", 10000, 400, true),
        });

    // 81. ov_core_web_search_bing_off (Disable Bing web search box queries in Start/Explorer)
    AddTweak(list,
        "ov_core_web_search_bing_off",
        L"Tắt tìm kiếm web từ thanh tìm kiếm Start",
        L"Chỉ tìm kiếm tệp và ứng dụng trên máy để tăng tốc mở menu Start và ngừng gửi truy vấn nền.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, IconType::Search,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\Explorer", L"DisableSearchBoxSuggestions", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Search", L"BingSearchEnabled", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Search", L"CortanaConsent", 0, 1, false),
        });

    // 82. ov_priv_tailored_exp_off (Disable Tailored Experiences diagnostic data ads)
    AddTweak(list,
        "ov_priv_tailored_exp_off",
        L"Tắt gợi ý cá nhân hóa dựa trên dữ liệu chẩn đoán",
        L"Ngăn Windows sử dụng lịch sử sử dụng để hiển thị quảng cáo, mẹo và khuyến nghị trong hệ thống.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::EyeOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Privacy", L"TailoredExperiencesWithDiagnosticDataEnabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\CloudContent", L"DisableTailoredExperiencesWithDiagnosticData", 1, 0, false),
        });

    // 83. ov_priv_activity_upload_off (Stop Windows Activity History cloud sync)
    AddTweak(list,
        "ov_priv_activity_upload_off",
        L"Tắt đồng bộ lịch sử hoạt động lên đám mây",
        L"Giảm lưu lượng nền và bảo vệ quyền riêng tư bằng cách ngừng tải lên hoạt động ứng dụng.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::Shield,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"PublishUserActivities", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"UploadUserActivities", 0, 1, false),
        });

    // 84. ov_priv_feedback_notif_off (Disable Windows Feedback Hub nag prompts)
    AddTweak(list,
        "ov_priv_feedback_notif_off",
        L"Tắt nhắc nhở gửi phản hồi định kỳ của Windows",
        L"Loại bỏ thông báo khảo sát đánh giá hệ thống không cần thiết trong lúc làm việc hoặc chơi game.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Siuf\\Rules", L"NumberOfSIUFInPeriod", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"DoNotShowFeedbackNotifications", 1, 0, false),
        });

    // 85. ov_apps_copilot_policy_off (Disable Windows Copilot taskbar & background host)
    AddTweak(list,
        "ov_apps_copilot_policy_off",
        L"Tắt trợ lý Copilot chạy ngầm trên Windows",
        L"Giải phóng RAM nền và tránh tải tiến trình web ẩn trên thanh tác vụ khi không sử dụng.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\WindowsCopilot", L"TurnOffWindowsCopilot", 1, 0, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsCopilot", L"TurnOffWindowsCopilot", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"ShowCopilotButton", 0, 1, false),
        });

    // 86. ov_apps_edge_bg_boost_off (Disable Edge Startup Boost & background apps)
    AddTweak(list,
        "ov_apps_edge_bg_boost_off",
        L"Tắt chế độ khởi động trước và chạy ngầm của Edge",
        L"Ngăn trình duyệt Edge giữ tiến trình chạy ẩn sau khi đóng cửa sổ để dành RAM cho game.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"StartupBoostEnabled", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"BackgroundModeEnabled", 0, 1, false),
        });

    // 87. ov_lat_mouse_queue_64 (Optimize mouse input queue size for low-latency responsiveness)
    AddTweak(list,
        "ov_lat_mouse_queue_64",
        L"Thu gọn hàng đợi dữ liệu chuột để phản hồi nhanh",
        L"Giảm số gói dữ liệu chuột xếp hàng chờ xử lý giúp thao tác kéo tâm tức thì hơn trong game.",
        TweakSubGroup::Latency, TweakRisk::Caution, true, true, IconType::Mouse,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\mouclass\\Parameters", L"MouseDataQueueSize", 64, 100, false),
        });

    // 88. ov_lat_kbd_queue_64 (Optimize keyboard input queue size)
    AddTweak(list,
        "ov_lat_kbd_queue_64",
        L"Thu gọn hàng đợi dữ liệu bàn phím giảm độ trễ",
        L"Giảm độ trễ đệm phím khi nhấn tổ hợp phím nhanh; có hiệu lực sau khi khởi động lại máy.",
        TweakSubGroup::Latency, TweakRisk::Caution, true, true, IconType::Sliders,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\kbdclass\\Parameters", L"KeyboardDataQueueSize", 64, 100, false),
        });

    // 89. ov_svc_connected_devices_manual (Set CDPSvc / CDPUserSvc unnecessary discovery to manual)
    AddTweak(list,
        "ov_svc_connected_devices_manual",
        L"Chuyển dịch vụ quảng bá thiết bị sang chạy khi cần",
        L"Giảm tiến trình dò thiết bị phụ trong mạng nội bộ khi không dùng chia sẻ gần; giữ nguyên Wi-Fi lõi.",
        TweakSubGroup::Services, TweakRisk::Caution, true, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\CDPSvc", L"Start", 3, 2, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableCdp", 0, 1, false),
        });

    // 90. ov_apps_start_web_exp_off (Disable Start Experiences / WebExperience background content delivery)
    AddTweak(list,
        "ov_apps_start_web_exp_off",
        L"Tắt nội dung đề xuất Start Experiences chạy ngầm",
        L"Ngăn Windows tự tải gợi ý nội dung, thẻ tiện ích và ứng dụng tài trợ trong Start Menu để giảm tiến trình nền.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"ContentDeliveryAllowed", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"PreInstalledAppsEverEnabled", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-338388Enabled", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, kCdmKey, L"SubscribedContent-353694Enabled", 0, 1, false),
        });

    // 91. ov_apps_meetnow_chat_off (Disable MeetNow & Teams Chat taskbar background host)
    AddTweak(list,
        "ov_apps_meetnow_chat_off",
        L"Tắt MeetNow và biểu tượng Chat chạy nền",
        L"Gỡ tiến trình nền họp trực tuyến MeetNow và Teams Chat trên thanh tác vụ khi không sử dụng.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, kExplorerAdvKey, L"TaskbarMn", 0, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"HideSCAMeetNow", 1, 0, false),
        });

    // 92. ov_apps_phonelink_bg_off (Opt-in: disable Phone Link / Cross-Device background sync)
    AddTweak(list,
        "ov_apps_phonelink_bg_off",
        L"Tắt tiến trình nền Liên kết điện thoại (Phone Link)",
        L"Ngăn Windows chạy nền dịch vụ đồng bộ điện thoại và thiết bị chéo (chỉ bật nếu không dùng Phone Link).",
        TweakSubGroup::Apps, TweakRisk::Caution, false, true, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableMmx", 0, 1, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Mobility", L"OptedIn", 0, 1, false),
        });

    // Legacy Windows 7 / 8 / 8.1 optimizations (auto-gated by minOsBuild/maxOsBuild in TweakEngine & CompatProfile)
    auto addLegacy = [&](const char* id, const wchar_t* title, const wchar_t* desc,
                         TweakSubGroup sg, TweakRisk risk, bool reboot, bool optIn,
                         uint32_t minB, uint32_t maxB, IconType ico, std::vector<TweakAction> acts) {
        AddTweak(list, id, title, desc, sg, risk, reboot, optIn, ico, std::move(acts));
        list.back().minOsBuild = minB;
        list.back().maxOsBuild = maxB;
        list.back().lowSpecRecommended = !optIn;
    };

    addLegacy("ov_legacy_aero_lite",
        L"Giao diện nhẹ Aero Lite (Win 7/8)",
        L"Tắt mờ kính Aero, Peek và cache ảnh thu nhỏ taskbar nặng giúp máy GPU yếu mượt hơn, giữ ClearType rõ nét.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, 0u, 9600u, IconType::Layers,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"ColorizationOpaqueBlend", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"EnableAeroPeek", 0, 1, true),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"AlwaysHibernateThumbnails", 0, 1, false),
        });

    addLegacy("ov_win7_sidebar_off",
        L"Tắt Windows Sidebar & Gadgets (Win 7)",
        L"Vô hiệu hóa thanh tiện ích Sidebar.exe cũ để giải phóng RAM và giảm tiến trình nền trên Windows 7.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, 0u, 7601u, IconType::Layout,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Windows\\Sidebar", L"TurnOffSidebar", 1, 0, false),
        });

    addLegacy("ov_win7_media_center_off",
        L"Tắt dịch vụ Windows Media Center nền (Win 7)",
        L"Dừng lịch thu phát và tiến trình nền ehRecvr/ehSched của Media Center khi không sử dụng.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, 0u, 7601u, IconType::Apps,
        {
            MakeService(L"ehRecvr", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"ehSched", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    addLegacy("ov_win8_charms_hints_off",
        L"Tắt gợi ý góc màn hình & Charms (Win 8/8.1)",
        L"Giảm pop-up và kiểm tra cạnh màn hình liên tục khi rê chuột chơi game trên Windows 8/8.1.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, 9200u, 9600u, IconType::Mouse,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ImmersiveShell\\EdgeUI", L"DisableCharmsHint", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ImmersiveShell\\EdgeUI", L"DisableTLCorner", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ImmersiveShell\\EdgeUI", L"DisableTRCorner", 1, 0, false),
        });

    addLegacy("ov_win8_tiles_anim_off",
        L"Tắt cập nhật Live Tiles nền (Win 8/8.1)",
        L"Ngăn các ô Live Tiles trên màn hình Start tự tải dữ liệu liên tục tốn RAM và băng thông.",
        TweakSubGroup::Apps, TweakRisk::Safe, false, false, 9200u, 9600u, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\CurrentVersion\\PushNotifications", L"NoTileApplicationNotification", 1, 0, false),
        });

    addLegacy("ov_win8_skydrive_off",
        L"Tắt đồng bộ SkyDrive/OneDrive nền (Win 8/8.1)",
        L"Chặn tiến trình đồng bộ đám mây mặc định trên Windows 8/8.1 (chỉ bật nếu không dùng SkyDrive).",
        TweakSubGroup::Apps, TweakRisk::Caution, false, true, 9200u, 9600u, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Skydrive", L"DisableFileSync", 1, 0, false),
        });

    addLegacy("ov_legacy_homegroup_off",
        L"Tắt dịch vụ HomeGroup chia sẻ cũ (Win 7/8)",
        L"Tắt HomeGroupListener và HomeGroupProvider dư thừa giúp giảm dịch vụ nền và RAM trên Windows 7/8.",
        TweakSubGroup::Services, TweakRisk::Safe, false, false, 0u, 16299u, IconType::Globe,
        {
            MakeService(L"HomeGroupListener", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
            MakeService(L"HomeGroupProvider", SERVICE_DISABLED, SERVICE_DEMAND_START, true),
        });

    addLegacy("ov_legacy_ceip_off",
        L"Tắt chương trình đo đạc CEIP (Win 7/8)",
        L"Vô hiệu hóa gửi báo cáo trải nghiệm người dùng nền về máy chủ trên Windows 7/8/8.1.",
        TweakSubGroup::Privacy, TweakRisk::Safe, false, false, 0u, 9600u, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\SQMClient\\Windows", L"CEIPEnable", 0, 1, false),
        });

    addLegacy("ov_legacy_action_center_msgs",
        L"Ẩn thông báo bảo trì Action Center cũ (Win 7/8)",
        L"Giảm biểu tượng và cảnh báo nhắc nhở bảo trì không cần thiết ở khay hệ thống Windows 7/8.",
        TweakSubGroup::Core, TweakRisk::Safe, false, false, 0u, 9600u, IconType::BellOff,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"HideSCAHealth", 1, 0, false),
        });

    // Security Opt-In Overview tweaks (default OFF, NEVER auto-enabled!)
    AddTweak(list,
        "ov_sec_zone_check_off",
        L"Tắt cảnh báo mở tệp tải về từ Internet",
        L"Tắt gắn cờ kiểm duyệt tệp tải về và hộp thoại hỏi trước khi mở bộ cài. Cảnh báo: tăng rủi ro mở nhầm tệp lạ/mã độc.",
        TweakSubGroup::Core, TweakRisk::Advanced, false, true, IconType::Shield,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Attachments", L"SaveZoneInformation", 1, 2, false),
            MakeRegDword(HKEY_CURRENT_USER, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Attachments", L"ScanWithAntiVirus", 1, 3, false),
        });
    list.back().minOsBuild = 7601u;
    list.back().expertOnly = true;

    ApplyWave53ClassificationToList(list);
    return list;
}

} // namespace volt
