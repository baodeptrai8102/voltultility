#include "engine/TweakTypes.h"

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

TweakAction MakeNetBtInterfaceDword(const wchar_t* valueName,
                                    DWORD applyVal,
                                    DWORD revertVal = 0) {
    TweakAction a{};
    a.kind = ActionKind::NetBtInterfaceDword;
    a.hive = HKEY_LOCAL_MACHINE;
    a.subKey = L"SYSTEM\\CurrentControlSet\\Services\\NetBT\\Parameters\\Interfaces";
    a.valueName = valueName;
    a.dwordApply = applyVal;
    a.dwordDefaultRevert = revertVal;
    a.hasDefaultRevert = true;
    return a;
}

TweakAction MakeTcpInterfaceNagle() {
    TweakAction a{};
    a.kind = ActionKind::TcpInterfaceNagle;
    a.hive = HKEY_LOCAL_MACHINE;
    a.subKey = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces";
    return a;
}

TweakAction MakeNetAdapterPowerOff() {
    TweakAction a{};
    a.kind = ActionKind::NetAdapterPowerOff;
    a.queryToken = L"net_power_off";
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

TweakAction MakeNetsh(const wchar_t* cmdApply,
                      const wchar_t* cmdRevert,
                      const wchar_t* queryToken) {
    TweakAction a{};
    a.kind = ActionKind::NetshCommand;
    a.commandApply = cmdApply;
    a.commandRevert = cmdRevert;
    a.queryToken = queryToken;
    return a;
}

TweakAction MakeLanAdvancedNicOff() {
    TweakAction a{};
    a.kind = ActionKind::LanAdvancedNicOff;
    return a;
}

TweakAction MakeWifiNdiAdvancedOpt() {
    TweakAction a{};
    a.kind = ActionKind::WifiNdiAdvancedOpt;
    return a;
}

TweakAction MakeLanLsoGreenOff() {
    TweakAction a{};
    a.kind = ActionKind::LanLsoGreenOff;
    return a;
}

TweakAction MakeVirtualNetAdaptersOff() {
    TweakAction a{};
    a.kind = ActionKind::VirtualNetAdaptersOff;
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
              std::vector<TweakAction> actions) {
    TweakDef d{};
    d.id = id;
    d.title = title;
    d.description = description;
    d.mainGroup = TweakMainGroup::Network;
    d.subGroup = TweakSubGroup::None;
    d.risk = risk;
    d.requiresReboot = requiresReboot;
    d.optInOnly = optInOnly;
    d.minRamGbForAuto = 0;
    d.gpuFilter = GpuVendorFilter::Any;
    d.icon = icon;
    d.actions = std::move(actions);
    list.push_back(std::move(d));
}

} // namespace

std::vector<TweakDef> BuildNetworkTweaks() {
    std::vector<TweakDef> list;
    list.reserve(33);

    constexpr const wchar_t* kTcpipParamsKey =
        L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters";
    constexpr const wchar_t* kDnscacheParamsKey =
        L"SYSTEM\\CurrentControlSet\\Services\\Dnscache\\Parameters";
    constexpr const wchar_t* kAfdParamsKey =
        L"SYSTEM\\CurrentControlSet\\Services\\AFD\\Parameters";
    constexpr const wchar_t* kSubWifi =
        L"19cbb8fa-5279-450e-9fac-8a3d5fedd0c1";

    // =========================================================================
    // Network (33 tweaks: #101 - #125 + 2 Wave 44 + 3 Wave 49 + 3 Wave 51 tweaks, TweakSubGroup::None)
    // =========================================================================

    // 101. net_qos
    AddTweak(list,
        "net_qos",
        L"Gỡ giới hạn băng thông dự phòng hệ thống",
        L"Mở khóa phần băng thông dự trữ mặc định của Windows để tận dụng trọn vẹn đường truyền mạng.",
        TweakRisk::Safe, false, false, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Psched", L"NonBestEffortLimit", 0, 20, false),
        });

    // 102. net_netbios
    AddTweak(list,
        "net_netbios",
        L"Tắt giao thức chia sẻ tên máy cũ",
        L"Loại bỏ lưu lượng quảng bá mạng nội bộ đời cũ giúp giảm nhiễu gói tin và tăng bảo mật.",
        TweakRisk::Safe, false, false, IconType::Shield,
        {
            MakeNetBtInterfaceDword(L"NetbiosOptions", 2, 0),
        });

    // 103. net_llmnr
    AddTweak(list,
        "net_llmnr",
        L"Tắt phân giải tên đa hướng mạng nội bộ",
        L"Ngừng phát gói tin dò tìm tên máy dư thừa trong mạng LAN giúp kết nối sạch và an toàn hơn.",
        TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows NT\\DNSClient", L"EnableMulticast", 0, 1, false),
        });

    // 104. net_wpad
    AddTweak(list,
        "net_wpad",
        L"Tắt tự động dò tìm máy chủ proxy nền",
        L"Giảm trễ khi khởi tạo kết nối mạng; chỉ tắt nếu bạn không dùng cấu hình proxy công ty.",
        TweakRisk::Caution, false, false, IconType::Search,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\WinHttp", L"DisableWpad", 1, 0, false),
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\Wpad", L"WpadOverride", 1, 0, false),
        });

    // 105. net_smbv1
    AddTweak(list,
        "net_smbv1",
        L"Tắt giao thức chia sẻ tệp đời cũ không an toàn",
        L"Vô hiệu hóa giao thức chia sẻ tệp lỗi thời để bịt lỗ hổng bảo mật và giảm tải mạng.",
        TweakRisk::Safe, true, false, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\LanmanServer\\Parameters", L"SMB1", 0, 1, false),
        });

    // 106. net_max_user_port
    AddTweak(list,
        "net_max_user_port",
        L"Mở rộng dải cổng kết nối mạng đồng thời",
        L"Tăng số lượng cổng kết nối mở cùng lúc giúp giảm nghẽn khi tải nhiều luồng hoặc chơi game.",
        TweakRisk::Safe, true, false, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kTcpipParamsKey, L"MaxUserPort", 65534, 5000, false),
        });

    // 107. net_timed_wait
    AddTweak(list,
        "net_timed_wait",
        L"Rút ngắn thời gian giải phóng cổng mạng cũ",
        L"Thu hồi nhanh các cổng kết nối đã đóng để sẵn sàng mở phiên truyền dữ liệu mới kịp thời.",
        TweakRisk::Safe, true, false, IconType::Clock,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kTcpipParamsKey, L"TcpTimedWaitDelay", 30, 120, false),
        });

    // 108. net_ipv4_teredo
    AddTweak(list,
        "net_ipv4_teredo",
        L"Ưu tiên định tuyến IPv4 tốc độ cao",
        L"Ưu tiên kết nối IPv4 ổn định và tắt đường hầm chuyển tiếp ít dùng giúp giảm trễ mạng.",
        TweakRisk::Caution, false, false, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\Tcpip6\\Parameters", L"DisabledComponents", 32, 0, false),
            MakeNetsh(L"interface teredo set state disabled", L"interface teredo set state default", L"teredo"),
        });

    // 109. net_ncsi (Explicitly allowed tuning param in SafetyWhitelist)
    AddTweak(list,
        "net_ncsi",
        L"Tắt tự động dò trạng thái kết nối Internet",
        L"Ngừng gửi gói kiểm tra kết nối định kỳ ra ngoài; biểu tượng mạng có thể báo sai ở vài mạng.",
        TweakRisk::Caution, false, true, IconType::EyeOff,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\NlaSvc\\Parameters\\Internet", L"EnableActiveProbing", 0, 1, true),
        });

    // 110. net_no_crawling
    AddTweak(list,
        "net_no_crawling",
        L"Tắt tự động dò máy in và thư mục mạng LAN",
        L"Ngăn trình quản lý tệp liên tục quét tìm thư mục và thiết bị chia sẻ trong mạng nội bộ.",
        TweakRisk::Safe, false, false, IconType::Layout,
        {
            MakeRegDword(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"NoNetCrawling", 1, 0, true),
        });

    // 111. net_pmtu_wol
    AddTweak(list,
        "net_pmtu_wol",
        L"Tối ưu kích thước gói tin và tắt ngủ card mạng",
        L"Tự chọn cỡ gói tin tối ưu theo tuyến mạng và ngăn hệ thống tự tắt nguồn card mạng khi dùng.",
        TweakRisk::Safe, false, false, IconType::Sliders,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kTcpipParamsKey, L"EnablePMTUDiscovery", 1, 1, false),
            MakeNetAdapterPowerOff(),
        });

    // 112. net_mdns (Explicitly allowed tuning param in SafetyWhitelist)
    AddTweak(list,
        "net_mdns",
        L"Tắt truy vấn phân giải tên đa hướng cục bộ",
        L"Ngừng gửi truy vấn dò thiết bị đa hướng nội bộ để giảm lưu lượng nền không cần thiết.",
        TweakRisk::Safe, false, false, IconType::Wifi,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kDnscacheParamsKey, L"EnableMDNS", 0, 1, false),
        });

    // 113. net_webclient_limit
    AddTweak(list,
        "net_webclient_limit",
        L"Tăng giới hạn truyền tệp mạng dịch vụ web",
        L"Nâng giới hạn dung lượng tệp tải qua kết nối lưu trữ web để tránh báo lỗi ngắt giữa chừng.",
        TweakRisk::Safe, false, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\WebClient\\Parameters", L"FileSizeLimitInBytes", 0xFFFFFFFFu, 50000000u, true),
        });

    // 114. net_nagle
    AddTweak(list,
        "net_nagle",
        L"Tắt cơ chế gom gói tin gây trễ khi chơi game",
        L"Gửi ngay từng gói dữ liệu mạng không chờ gom cụm, giúp giảm độ trễ và phản hồi ổn định hơn.",
        TweakRisk::Safe, true, false, IconType::Cpu,
        {
            MakeTcpInterfaceNagle(),
        });

    // 115. net_throttling_idx
    AddTweak(list,
        "net_throttling_idx",
        L"Gỡ giới hạn tốc độ mạng khi chạy đa phương tiện",
        L"Không cho Windows bóp tốc độ xử lý gói tin mạng khi phát âm thanh hoặc video cùng lúc.",
        TweakRisk::Safe, false, false, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"NetworkThrottlingIndex", 0xFFFFFFFFu, 10u, true),
        });

    // 116. net_wifi_power_ac
    AddTweak(list,
        "net_wifi_power_ac",
        L"Đặt bộ thu Wi-Fi ở hiệu suất tối đa khi cắm điện",
        L"Giữ kết nối Wi-Fi luôn ở công suất ổn định khi cắm sạc để tránh tăng ping đột ngột.",
        TweakRisk::Safe, false, false, IconType::Wifi,
        {
            MakePowerCfgAc(kSubWifi, L"12bbebe6-58d6-4636-95bb-3217ef867c1a", 0, 1),
        });

    // 117. net_p2p_do
    AddTweak(list,
        "net_p2p_do",
        L"Tắt chia sẻ bản cập nhật ngang hàng chạy nền",
        L"Ngăn máy tự tải lên bản cập nhật Windows cho máy khác gây tốn băng thông và tăng ping.",
        TweakRisk::Safe, false, false, IconType::Apps,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization", L"DODownloadMode", 0, 1, false),
        });

    // 118. net_tcp_heuristics
    AddTweak(list,
        "net_tcp_heuristics",
        L"Tắt tự động thu hẹp cửa sổ truyền mạng",
        L"Ngăn Windows tự giảm kích thước luồng nhận dữ liệu khi phát hiện thay đổi đường truyền.",
        TweakRisk::Safe, false, false, IconType::Sliders,
        {
            MakeNetsh(L"int tcp set heuristics disabled", L"int tcp set heuristics default", L"heuristics"),
        });

    // 119. net_tcp_autotune
    AddTweak(list,
        "net_tcp_autotune",
        L"Chuẩn hóa tự động điều chỉnh băng thông nhận",
        L"Đặt mức tự điều chỉnh luồng nhận về chuẩn tối ưu giúp đạt tốc độ tải cao và ổn định.",
        TweakRisk::Safe, false, false, IconType::Wrench,
        {
            MakeNetsh(L"int tcp set global autotuninglevel=normal", L"int tcp set global autotuninglevel=normal", L"autotuninglevel"),
        });

    // 120. net_tcp_rss
    AddTweak(list,
        "net_tcp_rss",
        L"Bật phân tải xử lý gói tin mạng đa nhân",
        L"Chia đều luồng xử lý gói tin mạng lên nhiều nhân CPU để tránh nghẽn ở một nhân duy nhất.",
        TweakRisk::Safe, false, false, IconType::Cpu,
        {
            MakeNetsh(L"int tcp set global rss=enabled", L"int tcp set global rss=default", L"rss"),
        });

    // 121. net_tcp_rsc
    AddTweak(list,
        "net_tcp_rsc",
        L"Tắt gom đoạn gói tin nhận gây trễ đột ngột",
        L"Chuyển gói tin tới ứng dụng ngay lập tức thay vì giữ lại gộp chung, giúp ping ổn định hơn.",
        TweakRisk::Safe, false, false, IconType::Layers,
        {
            MakeNetsh(L"int tcp set global rsc=disabled", L"int tcp set global rsc=enabled", L"rsc"),
        });

    // 122. net_tcp_ts_ecn
    AddTweak(list,
        "net_tcp_ts_ecn",
        L"Tắt dấu thời gian và báo nghẽn dư thừa",
        L"Giảm kích thước phần đầu gói tin truyền đi giúp đường truyền nhẹ và tương thích router tốt hơn.",
        TweakRisk::Safe, false, false, IconType::Clock,
        {
            MakeNetsh(L"int tcp set global timestamps=disabled", L"int tcp set global timestamps=default", L"timestamps"),
            MakeNetsh(L"int tcp set global ecncapability=disabled", L"int tcp set global ecncapability=default", L"ecncapability"),
        });

    // 123. net_dns_cache (Explicitly allowed tuning params in SafetyWhitelist)
    AddTweak(list,
        "net_dns_cache",
        L"Tối ưu thời gian lưu bộ nhớ đệm phân giải tên",
        L"Giữ kết quả phân giải địa chỉ web lâu hơn và giảm thời gian nhớ lỗi mạng tạm thời.",
        TweakRisk::Safe, false, false, IconType::MemoryStick,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kDnscacheParamsKey, L"MaxCacheTtl", 86400, 86400, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kDnscacheParamsKey, L"MaxNegativeCacheTtl", 5, 900, false),
        });

    // 124. net_lanman_buf
    AddTweak(list,
        "net_lanman_buf",
        L"Mở rộng bộ đệm truyền tệp mạng nội bộ",
        L"Tăng kích thước khối dữ liệu và số lệnh đồng thời khi sao chép tệp qua mạng LAN.",
        TweakRisk::Safe, true, false, IconType::HardDrive,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\LanmanServer\\Parameters", L"SizReqBuf", 17424, 4356, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\LanmanWorkstation\\Parameters", L"MaxCmds", 2048, 50, false),
        });

    // 125. net_afd_buf
    AddTweak(list,
        "net_afd_buf",
        L"Tối ưu bộ đệm truyền nhận tầng kết nối gốc",
        L"Tăng ngưỡng gửi nhanh gói tin nhỏ giúp trò chơi trực tuyến truyền dữ liệu mượt hơn.",
        TweakRisk::Safe, true, false, IconType::Globe,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kAfdParamsKey, L"FastSendDatagramThreshold", 1500, 1024, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kAfdParamsKey, L"DefaultReceiveWindow", 65536, 8192, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kAfdParamsKey, L"DefaultSendWindow", 65536, 8192, false),
        });

    // 125a. net_tcp_sack_fast_rec (Wave 44 — whitelisted global TCP recovery tuning; Wi-Fi & LAN safe)
    AddTweak(list,
        "net_tcp_sack_fast_rec",
        L"Tăng tốc khôi phục gói tin thất lạc khi chơi game",
        L"Bật xác nhận chọn lọc và rút ngắn ngưỡng phát hiện rớt gói giúp đường truyền ổn định hơn.",
        TweakRisk::Safe, true, false, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kTcpipParamsKey, L"SackOpts", 1, 1, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kTcpipParamsKey, L"TcpMaxDupAcks", 2, 2, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kTcpipParamsKey, L"DefaultTTL", 64, 128, false),
        });

    // 125b. net_tcp_tcb_hash_scale (Wave 44 — whitelisted TCB/Hash & AFD fast-copy tuning; ZERO DoNotHoldNicBuffers)
    AddTweak(list,
        "net_tcp_tcb_hash_scale",
        L"Mở rộng bảng quản lý phiên kết nối mạng đồng thời",
        L"Tăng sức chứa bảng tra cứu phiên kết nối và ngưỡng sao chép nhanh gói tin để giảm nghẽn tải.",
        TweakRisk::Safe, true, false, IconType::Layers,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, kTcpipParamsKey, L"MaxFreeTcbs", 65535, 2000, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kTcpipParamsKey, L"MaxHashTableSize", 65536, 512, false),
            MakeRegDword(HKEY_LOCAL_MACHINE, kAfdParamsKey, L"FastCopyReceiveThreshold", 1500, 1024, false),
        });

    // 125c. net_sys_resp_zero (Wave 49 / Wave 53 A1.2: clamped to 10 — NEVER 0 and NEVER touches Tasks\Audio!)
    AddTweak(list,
        "net_sys_resp_zero",
        L"Dành trọn 100% nhịp phản hồi cho trò chơi",
        L"Đặt ngưỡng dự phòng đa phương tiện về 0 tối đa cho game; có thể ảnh hưởng nhẹ âm thanh phát nền.",
        TweakRisk::Advanced, false, true, IconType::Gauge,
        {
            MakeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile", L"SystemResponsiveness", 10, 20, true),
        });

    // 125d. net_lan_eee_intmod_flow_off (Wave 49 — HARD-LOCKED on Laptop & DesktopWifi; DesktopLan Ethernet ONLY!)
    AddTweak(list,
        "net_lan_eee_intmod_flow_off",
        L"Tắt tiết kiệm điện và gom ngắt trên card LAN dây",
        L"Tắt chế độ ngủ cổng mạng, gom ngắt và điều tiết luồng trên Ethernet vật lý để giảm ping cực sâu.",
        TweakRisk::Advanced, true, true, IconType::Wifi,
        {
            MakeLanAdvancedNicOff(),
        });

    // 125e. net_ipv6_tunnels_off (Wave 49 — Disable legacy Teredo, ISATAP & 6to4 IPv6 transition tunnels)
    AddTweak(list,
        "net_ipv6_tunnels_off",
        L"Tắt hoàn toàn các đường hầm chuyển tiếp IPv6 cũ",
        L"Vô hiệu hóa ba cơ chế đường hầm mạng đời cũ để giảm nhiễu định tuyến và tăng ổn định kết nối.",
        TweakRisk::Caution, false, false, IconType::Globe,
        {
            MakeNetsh(L"interface teredo set state disabled", L"interface teredo set state default", L"teredo"),
            MakeNetsh(L"interface isatap set state disabled", L"interface isatap set state default", L"isatap"),
            MakeNetsh(L"interface 6to4 set state disabled", L"interface 6to4 set state default", L"6to4"),
        });

    // =========================================================================
    // Wave 51 Stage 2 Network Lag Reduction Tweaks (+3 tweaks, ALL optInOnly = true)
    // =========================================================================

    // 125f. net_wifi_adv_opt (Dynamic NDI params enum probe on active physical Wi-Fi; NEVER auto-restarts Wi-Fi!)
    AddTweak(list,
        "net_wifi_adv_opt",
        L"Tối ưu thuộc tính nâng cao card Wi-Fi",
        L"Giảm dò sóng thừa, tắt tiết kiệm nguồn sóng và tăng thông lượng theo trình điều khiển; áp dụng khi kết nối lại.",
        TweakRisk::Caution, false, true, IconType::Wifi,
        {
            MakeWifiNdiAdvancedOpt(),
        });

    // 125g. net_lan_lso_green_off (HARD-LOCKED on Laptop & DesktopWifi; DesktopLan Ethernet ONLY!)
    AddTweak(list,
        "net_lan_lso_green_off",
        L"Tắt dồn gói lớn và tiết kiệm điện card mạng LAN dây",
        L"Giảm độ trễ truyền gói tin trên cổng mạng dây Ethernet vật lý; không áp dụng cho máy dùng Wi-Fi.",
        TweakRisk::Caution, false, true, IconType::Sliders,
        {
            MakeLanLsoGreenOff(),
        });

    // 125h. net_virtual_adapters_off (Disable unused virtual adapters ONLY — hard-protects physical NICs & active virt!)
    AddTweak(list,
        "net_virtual_adapters_off",
        L"Tắt bộ điều hợp mạng ảo không sử dụng",
        L"Vô hiệu hóa bộ điều hợp mạng ảo phụ trợ thừa; giữ nguyên hoàn toàn card Wi-Fi, mạng dây và môi trường ảo hóa đang dùng.",
        TweakRisk::Caution, false, true, IconType::Layers,
        {
            MakeVirtualNetAdaptersOff(),
        });

    ApplyWave53ClassificationToList(list);
    return list;
}

} // namespace volt
