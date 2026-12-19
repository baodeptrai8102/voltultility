# 03_PC_OPTIMIZATION_RULES.md — TỐI ƯU THẬT 100%, ZERO STUB & KHÓA BẢO VỆ AN TOÀN

## 1. Chính sách Zero Stub (Cấm tuyệt đối tinh chỉnh ảo)
- MỌI tinh chỉnh trong `TweakEngine` bắt buộc gắn ít nhất 1 hành động Win32 thật (`RegDword`, `RegQword`, `RegString`, `RegBinary`, `RegDeleteValue`, `ServiceConfig`, `ScheduledTask`, `PowerCfg`, `SystemParam`, `ShellCommand`).
- **TUYỆT ĐỐI CẤM** viết hàm chỉ `return true;` hoặc chỉ ghi trạng thái vào file JSON mà không tác động xuống Windows. Nếu một mục không có lệnh Win32 thực tế -> xóa khỏi danh sách.

## 2. Cơ chế Ghi thật – Kiểm chứng thật – Báo lỗi rõ (Fail-Loud)
- **Registry:** Bắt buộc mở/tạo bằng `RegCreateKeyExW` (KHÔNG dùng `RegOpenKeyExW` khi ghi để tránh lỗi 2 ở nhánh `Policies` chưa tồn tại) kèm cờ `KEY_SET_VALUE | KEY_QUERY_VALUE | KEY_WOW64_64KEY`. Đọc ngược lại giá trị ngay sau khi ghi để xác nhận.
- **Services:** Dùng Win32 SCM (`OpenSCManagerW`, `ChangeServiceConfigW`, `ControlService`). Chỉ bỏ qua êm khi mã lỗi là `ERROR_SERVICE_DOES_NOT_EXIST (1060)`.
- **Command Runner:** Mọi lệnh ngoài (`powercfg`, `bcdedit`, `schtasks`, `netsh`, `powershell`, `adb`) chạy với `CREATE_NO_WINDOW`, có timeout, bắt `exitCode` và `stderr`.
- **Fail-Loud:** Nếu ghi thất bại hoặc `exitCode != 0` -> trả `false`, **GIỮ NGUYÊN trạng thái cũ của nút gạt** (không bật xanh giả), ghi `[TweakID | API | ErrorCode | Stderr]` vào `config/errors.log` và hiện Toast báo lỗi cụ thể.
- **Đọc trạng thái thật (`QueryTweakRealState`):** Khi mở app và sau khi áp dụng, đọc trực tiếp từ Windows thật (Registry / SCM / Task / PowerCfg) để hiển thị đúng trạng thái công tắc, không chỉ tin vào file JSON lưu cục bộ.

## 3. Sao lưu gốc & Hoàn tác 100% (`BackupManager`)
- Trước khi sửa bất kỳ khóa Registry, Service hoặc tệp cấu hình giả lập nào lần đầu tiên, BẮT BUỘC lưu giá trị gốc vào `config/backups/orig_state.json` (KHÔNG bao giờ ghi đè bản gốc ở các lần sửa sau).
- Với khóa Registry chưa từng tồn tại trước khi sửa -> đánh dấu `existed = false` để khi hoàn tác thì xóa sạch bằng `RegDeleteValueW`.
- Ghi đầy đủ mọi thay đổi vào `ChangeHistory` để người dùng có thể hoàn tác từng dòng hoặc khôi phục toàn bộ gốc 1-click.

## 4. Khóa cứng bảo vệ ở tầng lõi (`SafetyWhitelist` — Cấm vượt qua)
Mọi thao tác Service / Registry / Process / Appx / MSI Mode đều phải đi qua kiểm duyệt của `SafetyWhitelist`:
- **BẢO VỆ ÂM THANH TUYỆT ĐỐI (Chống lỗi mất loa):**
  - CẤM dừng, tắt, xóa, đổi cấu trúc hoặc bật MSI Mode cho: `Audiosrv`, `AudioEndpointBuilder`, `MMCSS`, `PlugPlay`, `RpcSs`, `DcomLaunch`, `audiodg.exe`, nhóm phần cứng `MEDIA`, và mọi dịch vụ/tiến trình/gói Appx chứa chữ `Audio`, `Sound`, `Realtek`, `Rtk`, `IntelAudio`, `IntcSST`, `Waves`, `Dolby`, `DTS`, `Nahimic`.
  - Khi tối ưu `Multimedia\SystemProfile`, chỉ sửa duy nhất `SystemResponsiveness`, tuyệt đối không đụng nhánh `Tasks\Audio`.
- **BẢO VỆ MẠNG LÕI & HỆ ĐIỀU HÀNH:**
  - CẤM dừng/tắt: `WlanSvc`, `Dhcp`, `Dnscache`, `NlaSvc`, `Nsi`, `Netman`, `netprofm`, `WcmSvc`, `BFE`, `mpssvc`, `SgrmBroker`.
  - CẤM tắt tiến trình lõi: `csrss.exe`, `lsass.exe`, `winlogon.exe`, `dwm.exe`, `services.exe`, `smss.exe`, `MsMpEng.exe`, `NisSrv.exe`, `SecurityHealthService.exe`.
  - CẤM tắt `TextInputHost.exe` (tránh lỗi bộ gõ tiếng Việt) và `msedgewebview2.exe` (tránh lỗi giả lập).
- **BẢO VỆ PHẦN CỨNG & ANTI-CHEAT:**
  - CẤM tiêm DLL, `OpenProcess` chỉnh bộ nhớ game, cài driver kernel không chữ ký, OC/Undervolt GPU.
  - CẤM tự động tắt `Hyper-V` (chỉ để dạng công tắc tùy chọn mặc định TẮT, có xác nhận rõ).
  - CẤM hồ sơ tự động tắt `Memory Compression` trên máy có `RAM <= 8 GB`.
- **BẢO VỆ MÀN HÌNH & EXPLORER:**
  - Chỉ riêng module `Màn hình (Hz)` mới được gọi `ChangeDisplaySettingsExW` với duy nhất cờ `DM_DISPLAYFREQUENCY` (giữ nguyên độ phân giải gốc), BẮT BUỘC có đồng hồ tự hoàn tác 15 giây + `DisplayWatchdog` event-driven (0% CPU) + phím nóng cứu hộ `Ctrl + Alt + Shift + R`.
  - Khi bật `Chế độ Siêu nhẹ` (tạm tắt `explorer.exe`), BẮT BUỘC gắn phím nóng `Ctrl + Shift + T` và tự khởi chạy lại `explorer.exe` + dịch vụ đã dừng khi tắt Tăng tốc, đóng app hoặc nhận `WM_QUERYENDSESSION`.

## 5. ZERO-WIFI-LOSS & HARDWARE-AWARE POLICY (Cấm gây mất Wi-Fi & Tự nhận diện phần cứng)
- **KHÓA PHẦN CỨNG MẠNG TRÊN LAPTOP / WI-FI:** Tự động nhận diện `Laptop` vs `DesktopPC` và kết nối Ethernet/Wi-Fi thực (`HardwareProfileDetector`). Trên mọi máy `Laptop` hoặc máy không có Ethernet vật lý đang hoạt động (`isNetworkDriverLocked() == true`), KHÓA CỨNG không được sửa `{4d36e972-e325-11ce-bfc1-08002be10318}`, không bật/tắt NIC MSI Mode, không can thiệp `Tcpip\Parameters\Interfaces` trên adapter Wi-Fi, và không sửa quản lý nguồn USB Hub / Root Hub.
- **CẤM TUYỆT ĐỐI TẮT DỊCH VỤ WI-FI, KHAY MẠNG & `Ndu` TRÊN MỌI MÁY:** Vĩnh viễn khóa cứng ở tầng lõi (`SafetyWhitelist`): `WlanSvc`, `RmSvc`, `Wcmsvc`, `netprofm`, `NlaSvc`, `NcbService`, `nsi`, `Dhcp`, `Dnscache`, `Netman`, `BFE`, `MpsSvc`, `iphlpsvc`, `WinHttpAutoProxySvc`, `dot3svc`, `icssvc`, `WwanSvc`, `NetSetupSvc`, `Ndu`, `EventSystem`, `Tcpip`, `Tcpip6`, `AFD`, `NetBT`, `Ndis`, `vwifibus`, `vwififlt`, `vwifimp`, `NativeWifiP`, `NetAdapterCx`, `WdiWiFi`, và cấm khóa `AFD\Parameters\DoNotHoldNicBuffers`.
- **KIỂM CHỨNG DNS TRỰC TIẾP 2000ms & TỰ HOÀN TÁC DHCP:** Sau mỗi lần áp dụng cấu hình DNS, bắt buộc kiểm tra phân giải DNS sống trong tối đa `2000ms`; nếu mất kết nối hoặc timeout -> lập tức hoàn tác về DHCP tự động và báo rõ cho người dùng.

## 6. SYSTEM-RESTORE-VSS-PROTECTION POLICY (Bảo vệ Volume Shadow Copy & Khôi phục hệ thống)
- **CẤM TẮT DỊCH VỤ KHÔI PHỤC HỆ THỐNG:** Vĩnh viễn cấm tắt hoặc vô hiệu hóa `VSS`, `swprv`, `SDRSVC`, `wbengine`, `volsnap` ở mọi profile và mọi chế độ tối ưu (tự động hồi phục khi phát hiện trạng thái `SERVICE_DISABLED`).
- **DUY TRÌ KHẢ NĂNG TẠO ĐIỂM KHÔI PHỤC:** Luôn duy trì `SystemRestorePointCreationFrequency = 0` và đảm bảo hạn mức Shadow Storage tối thiểu `10%` trên ổ hệ thống `C:` để người dùng luôn có thể tạo và khôi phục Restore Point bất cứ lúc nào.

## 7. ZERO-DRIVER-FILE-DELETION & ZERO-IDLEDISABLE-1 POLICY (Cấm xóa tệp `.sys` & Cấm `IDLEDISABLE = 1`)
- **KHÔNG BAO GIỜ XÓA TỆP DRIVER `.sys`:** Tuyệt đối cấm xóa, đổi tên hoặc phá hủy bất kỳ tệp `.sys` nào trong `System32\drivers`. Mọi tinh chỉnh tắt driver phụ trợ (nằm ngoài danh sách bảo vệ) chỉ được phép dùng Registry `Start = 4` kèm sao lưu trạng thái gốc 100% trong `BackupManager` để hoàn tác nguyên trạng.
- **CẤM VĨNH VIỄN `IDLEDISABLE = 1`:** Tuyệt đối không bao giờ ghi giá trị `IDLEDISABLE = 1` (tắt CPU C-states/idle) trong bất kỳ gói nguồn, hồ sơ Overdrive/HYPERCORE hay tinh chỉnh nào nhằm tránh quá nhiệt CPU, hao pin và giảm tuổi thọ phần cứng.

## 8. CHUẨN 3-PROFILE PHẦN CỨNG (`Laptop` / `DesktopLan` / `DesktopWifi`) & 8 LỆNH CẤM VĨNH VIỄN
- **TỰ ĐỘNG PHÂN LOẠI 3 HỒ SƠ (`HardwareProfileDetector`):**
  1. **`Laptop`:** Bảo vệ nhiệt độ, giữ nguyên cấu hình tiết kiệm pin DC (không ép 100% khi dùng pin), và khóa cứng toàn bộ tinh chỉnh driver mạng / Wi-Fi (`isWifiDriverLocked() == true`).
  2. **`DesktopLan`:** PC Desktop cắm dây Ethernet vật lý (`hasActiveEthernet && !hasActiveWifi`): mở khóa toàn bộ điện năng PC (`isDesktopPowerProfile() == true`) và cho phép tối ưu LAN dây có kiểm soát trên đúng danh sách `activeEthernetGuids`.
  3. **`DesktopWifi`:** PC Desktop dùng card/USB Wi-Fi (hoặc không có LAN dây thuần): mở khóa toàn bộ điện năng PC (`isDesktopPowerProfile() == true`) nhưng khóa cứng Wi-Fi/Driver mạng nghiêm ngặt như Laptop (`isWifiDriverLocked() == true`).
- **8 LỆNH CẤM VĨNH VIỄN TRONG TOÀN BỘ MÃ NGUỒN VOLT ENGINE:**
  1. **Cấm `IDLEDISABLE = 1`:** Luôn giữ `5d76a2ca-e8c0-402f-a133-2158492d58ad = 0` trên cả AC và DC để tránh báo tải CPU 100% ảo và quá nhiệt.
  2. **Cấm `bcdedit /set useplatformclock true`:** Tuyệt đối không bật HPET cưỡng bức gây tăng trễ hệ thống và giật khung hình.
  3. **Chính xác `Win32PrioritySeparation = 0x26` (38 thập phân):** Không bao giờ ghi nhầm số thập phân `26` (`0x1A`).
  4. **Cấm `LargeSystemCache = 1`, `PagedPoolSize`, `SystemPages`:** Tuyệt đối không ghi các khóa lỗi thời gây tràn bộ nhớ nhân và màn hình xanh trên Windows 10/11.
  5. **Bảo vệ cứng Dịch vụ & Nhật ký lõi:** Cấm tắt `TextInputManagementService`, `seclogon`, `Ndu`, và cấm vô hiệu hóa `WMI\Autologger\EventLog-System`, `WMI\Autologger\EventLog-Application`, `WMI\Autologger\WiFiSession`.
  6. **Tối ưu GPU theo hãng (`MatchingDeviceId`), cấm hardcode `\0000` & cấm `DisablePreemption = 1`:** Mọi tinh chỉnh GPU phải duyệt động theo `ven_8086` / `ven_10de` / `ven_1002` dưới nhánh `{4d36e968-e325-11ce-bfc1-08002be10318}` và cấm ghi `GraphicsDrivers\DisablePreemption`.
  7. **Mặc định TẮT (Opt-in) cho Ảo hóa & Windows Update:** Tự nhận diện Hyper-V / WSL / Docker (`hasHyperVOrWslOrDocker`); không tự động chạy `hypervisorlaunchtype off` hay tắt Windows Update nếu người dùng không chủ động chọn.
  8. **Thuần Win32 `powrprof.lib`:** Cấm dùng các chuỗi alias không tồn tại như `CPMINPERF` hay `UTILIZATION`.

## 9. NGUYÊN TẮC ĐÁNH ĐỔI NGUỒN ĐIỆN LẤY HIỆU NĂNG TỐI ĐA & KHÓA KÉP AN TOÀN (ĐỢT 44)
- **ĐÁNH ĐỔI NGUỒN ĐIỆN (AC / DESKTOP) LẤY FPS TỐI ĐA & CHỐNG STUTTER 1% LOW:**
  - Trên máy cắm nguồn `AC` (`Laptop` cắm sạc) và toàn bộ `DesktopLan` / `DesktopWifi`, cho phép mở khóa điện năng sâu (Core Parking 0%, phản hồi tăng xung tức thì, NVMe/AHCI không ngủ đông, lập lịch P-Core/MMCSS tốc độ cao, nhịp Timer 0.5ms toàn cục Windows 11) nhằm ưu tiên tuyệt đối **FPS tối đa**, **độ mượt 1% Low / chống drop frame**, và **giảm sâu số tiến trình nền**:
    - **Sau khi khởi động lại (HYPERCORE + Tinh chỉnh bền vững):** Giảm sâu **45–65 tiến trình** nền dư thừa một cách an toàn và có thể hoàn tác nguyên trạng 100%.
    - **Tức thì không cần khởi động lại (Chế độ Overdrive 12 mô-đun):** Tạm ngưng dịch vụ nền, các tiến trình Per-User `_xxxxx` không thiết yếu và dọn tiến trình rác không cửa sổ để cắt giảm tạm thời **`>= 30` tiến trình**, tự khôi phục 100% khi tắt Overdrive hoặc đóng ứng dụng (`Ctrl+Shift+T`).
  - Trên `Laptop` khi rút sạc (`DC`), BẮT BUỘC giữ nguyên cấu hình tiết kiệm pin / nhiệt độ an toàn để không gây chai pin hay quá nhiệt.
- **KHÓA KÉP AN TOÀN BẮT BUỘC (UI + ENGINE — KHÔNG BAO GIỜ BỎ QUA):**
  - Mọi tinh chỉnh đánh đổi nguồn điện / chiều sâu hệ thống BẮT BUỘC đi kèm đồng thời **4 lớp bảo vệ cứng**:
    1. **Khóa kép Wi-Fi & Driver mạng (`Laptop` & `DesktopWifi`):** Khóa cả trên giao diện (`TweaksView` / `HyperCoreSubView`) lẫn tầng thực thi (`TweakEngine` / `BoostEngine` / `DeepSystemKernelEngine`) khi `HardwareProfileDetector::Instance().IsWifiDriverLocked() == true` — tuyệt đối không sửa `{4d36e972...}`, NIC MSI Mode, adapter Wi-Fi hay USB Selective Suspend trên máy dùng Wi-Fi.
    2. **Kiểm duyệt `SafetyWhitelist` ở tầng lõi:** Tuyệt đối bảo vệ Âm thanh, Mạng lõi, Bộ gõ tiếng Việt (`TextInputHost.exe`, `UniKey*`, `EVKey*`), WebView2/Giả lập, Game, Anti-Cheat, Defender và Dịch vụ khôi phục (`VSS`, `swprv`, `SDRSVC`, `wbengine`, `volsnap`).
    3. **Sao lưu gốc lần chạm đầu (`First-Touch Backup` -> `config/backups/orig_state.json`):** Mọi mục tối ưu mới và hiện có đều lưu trạng thái gốc bất biến, cho phép hoàn tác 100% từng mục hoặc toàn bộ.
    4. **Tuân thủ tuyệt đối 8 lệnh cấm vĩnh viễn:** Không `IDLEDISABLE = 1`, không `bcdedit /set useplatformclock true`, đúng `Win32PrioritySeparation = 0x26`, không `LargeSystemCache = 1` / `PagedPoolSize` / `SystemPages`, không tắt `EventLog-System`/`EventLog-Application`/`WiFiSession`/`Ndu`/`seclogon`/`TextInputManagementService`, không hardcode GPU `\0000` hay `DisablePreemption = 1`, không tự tắt Hyper-V/Windows Update, không `RAMMap -Ew` và không xóa tệp `.sys`.

## 10. CHUẨN KHÔI PHỤC LAI VOLT + VSS HYBRID RESTORE & TỰ KHỞI ĐỘNG LẠI 10 GIÂY (ĐỢT 45)
- **KIẾN TRÚC KHÔI PHỤC LAI 2 TẦNG (`VoltHybridVssEngine`):**
  - **Tầng 1 — `VOLT App VSS` (Hoạt động 100% độc lập trên mọi Windows kể cả bản Lite/Ghost bị lược bỏ VSS):** Sao lưu nguyên tử đồng bộ **8 phân hệ cốt lõi** (`01_registry`, `02_services`, `03_scheduled_tasks`, `04_power_plan`, `05_bcd_boot`, `06_network_dns`, `07_gpu_hardware`, `08_kernel_misc`), băm kiểm toàn vẹn SHA-256 trực tiếp bằng Win32 `bcrypt.lib` và lưu trữ nguyên tử trong `%ProgramData%\VOLT_Engine\vss_vault\`. Tự động khởi tạo và bảo vệ bất biến mốc **`Factory Baseline`** (cấm xóa hàng loạt) ngay trước khi tối ưu để luôn bảo đảm quay về trạng thái nguyên bản 100%.
  - **Tầng 2 — Song song Windows VSS (`SRSetRestorePointW`):** Tự động gỡ giới hạn tạo điểm 24 giờ (`SystemRestorePointCreationFrequency = 0`), kích hoạt System Protection với hạn mức tối thiểu `5%` trên ổ hệ thống `C:` và tạo song song điểm Shadow Copy Windows. Khi hệ điều hành bị lược bỏ hoặc vô hiệu hóa dịch vụ VSS (Windows Lite/Ghost), hệ thống tự động hạ cấp êm sang `VOLT App` mà không chặn quy trình sao lưu.
- **CHUẨN 3 NHÃN BẢO VỆ THỐNG NHẤT & 3 CHẾ ĐỘ KHÔI PHỤC:**
  - Hiển thị thống nhất 3 nhãn phân loại bảo vệ bằng bộ màu chuẩn `Theme::VSS45_PILL_*` (cấm hardcode hex): **`VOLT + VSS`** (Xanh lá — bảo vệ kép VOLT Vault + Windows VSS), **`VOLT App`** (Xanh dương — kho VOLT Vault xác thực SHA-256), và **`Windows VSS`** (Cam — điểm Shadow Copy gốc của Windows).
  - Hộp thoại khôi phục cung cấp đầy đủ 3 chế độ tường minh:
    1. **`Khôi phục nhanh VOLT`:** Áp dụng trực tiếp bản sao lưu 8 phân hệ từ VOLT Vault, không bắt buộc khởi động lại ngay.
    2. **`Khôi phục & Khởi động lại`:** Khôi phục đầy đủ 100% 8 phân hệ, đồng bộ lại trạng thái tinh chỉnh/HYPERCORE và kích hoạt đếm ngược khởi động lại 10 giây gốc Windows.
    3. **`Trình khôi phục Windows`:** Gọi trực tiếp trình `rstrui.exe` gốc hệ điều hành cho các mốc Shadow Copy cấp đĩa.
- **CHUẨN THANH BANNER XANH KHỞI ĐỘNG LẠI 10 GIÂY GỐC WINDOWS:**
  - Nâng đặc quyền tiến trình `SE_SHUTDOWN_NAME` và gọi trực tiếp Win32 `InitiateSystemShutdownExW` (thời gian chờ `10` giây, thông điệp thương hiệu `VOLT Engine v3.0`) để kích hoạt thanh thông báo khởi động lại màu xanh gốc của Windows; dự phòng tự động bằng `shutdown.exe` chạy ẩn cửa sổ.
  - Cung cấp khả năng hủy lịch khởi động lại tức thì bằng `AbortSystemShutdownW` ngay trên thanh trạng thái ứng dụng trong thời gian đếm ngược.
- **KỶ LUẬT ẨN CỬA SỔ & KIỂM CHỨNG SAU KHÔI PHỤC (`Post-Restore Verification`):**
  - Mọi lệnh hệ thống con (`vssadmin`, `powercfg`, `bcdedit`, `reg`, `netsh`, `schtasks`, `shutdown.exe`) BẮT BUỘC thực thi với `CREATE_NO_WINDOW` kết hợp `STARTF_USESHOWWINDOW` + `SW_HIDE` (tuyệt đối không nháy cửa sổ CMD/PowerShell).
  - Sau mỗi phiên khôi phục VOLT, BẮT BUỘC chạy bước **`Post-Restore Verification`** để kiểm chứng và xác nhận các dịch vụ lõi (`WlanSvc`, `VSS`, `TextInputManagementService`) hoạt động bình thường và duy trì tuyệt đối **`IDLEDISABLE == 0`**.

## 11. CHUẨN 3 CẤP ĐỘ RỦI RO, 3 LẰN RANH ĐỎ & CÔNG CỤ PRO TOOLS ĐỢT 49
- **PHÂN CẤP 3 BIỂU TƯỢNG RỦI RO TRỰC QUAN (3-TIER RISK ICONS):**
  1. **An toàn (`TweakRisk::Safe` — Xanh lá `#059669`):** Áp dụng trực tiếp không cản trở; luôn sao lưu bản gốc lần chạm đầu (`BackupManager`) và đọc lại xác minh thật.
  2. **Lưu ý / Cân nhắc (`TweakRisk::Caution` — Hổ phách `#D97706`):** Ảnh hưởng hành vi hệ thống hoặc mức tiêu thụ điện (AC/Desktop); hiển thị nhãn cảnh báo trực quan và hỗ trợ hoàn tác 100%.
  3. **Rủi ro cao & Tắt lớp bảo mật (`TweakRisk::Advanced` — Đỏ `#DC2626`, mặc định TẮT `optInOnly = true`):** Bắt buộc qua hộp thoại xác nhận **`RiskConfirmModal`** nêu rõ **Lợi ích** vs. **Rủi ro đánh đổi** kèm ô chọn tạo điểm khôi phục mặc định bật **`[✓] Tạo điểm khôi phục VOLT + VSS trước khi áp dụng`** để đảm bảo luôn có đường quay lại tức thì.
- **3 LẰN RANH ĐỎ TUYỆT ĐỐI (KHÔNG BAO GIỜ VI PHẠM):**
  1. **Lằn ranh 1 — ZERO Mất Mạng / Wi-Fi:** Mọi tinh chỉnh NIC/EEE/InterruptModeration/FlowControl/USB-WiFi BẮT BUỘC khóa cứng khi `HardwareProfileDetector::Instance().IsWifiDriverLocked() == true` (chỉ hoạt động trên đúng GUID dây Ethernet đang kết nối của `DesktopLan`). Bảo vệ vĩnh viễn `WlanSvc`, `RmSvc`, `Wcmsvc`, `netprofm`, `NlaSvc`, `Dhcp`, `Dnscache`, `Ndu`, `EventSystem`, `BFE`, `MpsSvc`.
  2. **Lằn ranh 2 — ZERO BSOD / Hỏng Boot / Xóa `.sys`:** Tuyệt đối cấm xóa tệp `System32\drivers\*.sys`. Bộ dọn driver dư (`ProToolsEngine::ScanOrphanDriversSync` / `DeleteOrphanDriverWithBackupSync`) BẮT BUỘC lọc bỏ toàn bộ INF đang gắn với thiết bị hiện hữu (`SetupDiGetClassDevsW` + `DEVPKEY_Device_DriverInfPath` + `InfPath`) và mọi nhóm thiết bị lõi (`System`, `DiskDrive`, `SCSIAdapter`, `HDC`, `Volume`, `Storage`, `Display`, `Net`, `Bluetooth`, `USB`, `HIDClass`, `Keyboard`, `Mouse`, `MEDIA`, `AudioEndpoint`, `Processor`, `Firmware`, `SecurityDevices`, `Battery`, `Monitor` cùng các gói `nvme`/`storahci`/`wlan`/`wifi`/`realtek`/`intel`/`amd`/`nvidia`), sao lưu trước bằng `pnputil /export-driver` vào `%ProgramData%\VOLT_Engine\driver_backups\` rồi mới gỡ bằng `pnputil /delete-driver` (KHÔNG `/force` trên thiết bị đang dùng). Cấm `IDLEDISABLE = 1`, `LargeSystemCache = 1`, `bcdedit /set useplatformclock true`, `DisablePreemption = 1`, và bảo vệ tuyệt đối `VSS`/`swprv`/`SDRSVC`/`wbengine`/`volsnap`.
  3. **Lằn ranh 3 — ZERO Lỗi Ổ Đĩa:** SSD ReTrim (`defrag.exe C: /L`), Pagefile cố định và tối ưu NVMe BẮT BUỘC kiểm tra đúng loại ổ thực tế (`isSystemSsd`) và dung lượng trống tối thiểu trước khi chạy (từ chối chống phân mảnh/ReTrim sai loại ổ cơ HDD) kèm hoàn tác 100%.
- **TÁCH BẠCH BIOS / CÔNG CỤ NGOÀI / TRỢ LÝ GAME (ZERO FAKE TOGGLES):**
  - Mọi hạng mục thuộc phần cứng BIOS/UEFI (XMP/EXPO, Resizable BAR, Above 4G Decoding, C-States/SVM), bộ công cụ chuyên sâu bên ngoài (10 công cụ thực: `LatencyMon`, `Process Lasso`, `ISLC`, `MSI Afterburner / RTSS`, `ThrottleStop`, `AMD Ryzen Master`, `CapFrameX`, `Intel PresentMon`, `DDU`, `NVCleanstall / Radeon Software Slimmer`) và khuyến nghị trong game (`recommendedFrameCap = round(maxHz * 0.95)`, Single/Dual-Channel RAM thực từ `Win32_PhysicalMemory`) BẮT BUỘC trình bày dưới dạng thẻ hành động thật (`Vào BIOS UEFI`, `Mở công cụ` / `Tải chính chủ HTTPS`, `Ghim nhân CPU`, `Đặt GPU Hiệu năng cao`, `0.5ms Timer`, `Auto Standby List Purge` thuần `NtSetSystemInformation` không `-Ew`, `Per-Core Monitor` chỉ lấy mẫu khi tab hiển thị — `0.0%` CPU khi nhàn rỗi). **TUYỆT ĐỐI CẤM** tạo nút gạt giả cho các tính năng BIOS hoặc phần mềm ngoài.



