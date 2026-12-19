# 04_ANTIGRAVITY_AI_RULES.md — KỶ LUẬT CODE & CHỐNG HỒI QUY CHO AI AGENT

## 1. Quy trình làm việc bắt buộc
- Đọc đủ 4 file luật trong thư mục `RULE/` (`01_COLOR_RULES.md`, `02_UI_UX_RULES.md`, `03_PC_OPTIMIZATION_RULES.md`, `04_ANTIGRAVITY_AI_RULES.md`) trước khi lên kế hoạch hoặc viết code.
- **Nền tảng cốt lõi:** Native C++20, Win32 API + Direct2D/DirectWrite (DPI-aware), liên kết tĩnh `/MT`, nhúng manifest `level="requireAdministrator"`. Không dùng Electron, WebView2 hay Qt.
- **Tái thiết kế sạch:** Chỉ giữ lại duy nhất bộ **Menu Animation** từ giao diện cũ. Toàn bộ lõi thực thi, bảng màu (Trắng – Xanh nhạt) và bố cục UX đều xây mới hoàn toàn.
- Trước khi viết code, liệt kê ngắn gọn danh sách các file sẽ **thêm mới** hoặc **chỉnh sửa** và mục đích của từng file.
- Làm đúng phạm vi yêu cầu của đợt hiện tại; không tự ý mở rộng tính năng thừa hoặc viết tính năng nửa vời (TODO/placeholder).

## 2. Chống phá hỏng tính năng đang chạy ổn (No Regressions)
- Không xóa, rút gọn hay làm hỏng các module đã hoàn thành ở đợt trước (như `MenuAnimator`, `SafetyWhitelist`, `BackupManager`, `HardwareProbe`).
- Mọi tính năng chỉnh sửa tệp cấu hình bên ngoài (`bluestacks.conf`, `leidian*.config`, JSON sao lưu) phải dùng cơ chế **ghi nguyên tử** (ghi tệp tạm -> `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)`).

## 3. Tiêu chuẩn hiệu năng & tài nguyên
- **CPU Idle = 0.0%:** Cấm tạo vòng lặp `while` / `SetTimer` quét liên tục khi người dùng không tương tác. Mọi sự kiện theo dõi nền (Watchdog màn hình, phím nóng) phải dùng cơ chế Event-driven (`EvtSubscribe`, `WM_DISPLAYCHANGE`, `RegisterHotKey`, `WaitForSingleObject`).
- Quản lý tài nguyên Win32/Direct2D sạch sẽ (dùng RAII / `ComPtr` / smart handle, không rò rỉ `HKEY`, `SC_HANDLE`, `HANDLE`, `ID2D1Brush`).

## 4. Tiêu chuẩn biên dịch & bàn giao
- Luôn biên dịch bản **Release liên kết tĩnh (`/MT`)**, link đủ các thư viện Win32 cần thiết và sửa sạch **100% lỗi biên dịch / linker** trước khi báo hoàn thành.
- Tuyệt đối trung thực khi báo cáo: nếu có mục nào không thể thực hiện hoặc cần lưu ý kỹ thuật, báo thẳng cho người dùng thay vì lách bằng code giả.

## 5. CHUẨN GOLD MASTER v3.0 — 2 NHỊ PHÂN ĐỘC LẬP /MT (VOLT.exe & VOLT_Setup.exe)
- **2 NHỊ PHÂN RELEASE x64 ĐỘC LẬP HOÀN TOÀN (`VOLT.exe` & `VOLT_Setup.exe`):**
  - Cả `VOLT` và `VOLT_Setup` đều biên dịch bằng MSVC C++20 liên kết tĩnh hoàn toàn (`/MT`, `MultiThreaded` + `/O2 /Oi /Ot /GL /Gy /Gw /LTCG /OPT:REF /OPT:ICF`), **0 DLL CRT bên ngoài** (không phụ thuộc `vcruntime140.dll`, `msvcp140.dll`, `msvcp140_1.dll`).
  - Bắt buộc bật đầy đủ cờ bảo mật bộ nhớ linker: **`/NXCOMPAT`** (DEP), **`/DYNAMICBASE`** (ASLR), và **`/HIGHENTROPYVA`** (64-bit High-Entropy ASLR).
  - Bắt buộc nhúng tài nguyên **`VERSIONINFO 3.0.0.0`** (`ProductName = "VOLT Engine v3.0"`), biểu tượng thương hiệu `assets/volt.ico`, và manifest Win32 **`level="requireAdministrator"`** + **`PerMonitorV2`** DPI-aware.
  - Danh sách nguồn trong `CMakeLists.txt` phải khai báo tường minh (cấm `file(GLOB)`); mục tiêu `VOLT_Setup` phụ thuộc trực tiếp vào `VOLT` và `OBJECT_DEPENDS "${CMAKE_SOURCE_DIR}/release/VOLT.exe"` để luôn đóng gói đúng nhị phân `VOLT.exe` mới nhất, đồng thời tự đồng bộ ra `release/VOLT_Setup.exe`.
- **QUY TRÌNH 3 GIAI ĐOẠN BẮT BUỘC CỦA `VOLT_Setup.exe`:**
  1. **Giai đoạn 1 — `PreCheckDeps` (Chạy đầu tiên ngay khi mở trình cài đặt):** Quét thư mục `setup_deps\` đi kèm, cài đặt ngầm 100% thành phần phụ trợ (`CREATE_NO_WINDOW` + `SW_HIDE`, không nháy cửa sổ CMD/PowerShell) và đồng bộ toàn bộ công cụ portable vào `%ProgramData%\VOLT_Engine\tools\` đạt **100%** TRƯỚC KHI mở màn hình cấu hình `Configure`.
  2. **Giai đoạn 2 — `Configure` (`VOLT Aero-Tech` UI):** Giao diện cài đặt Win32 Direct2D/DirectWrite + WIC chuẩn sáng (`640×500` PerMonitorV2, ZERO `PushLayer`, ZERO icon tia sét, `0.0%` CPU Idle), cho phép chọn thư mục đích bằng hộp thoại COM hiện đại **`IFileOpenDialog`** (`FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM`) cùng 3 tùy chọn rõ ràng (Desktop `.lnk`, Start Menu + Windows Apps, Mở VOLT Engine ngay sau khi cài).
  3. **Giai đoạn 3 — `Installing` -> `Completed`:** Đóng êm `VOLT.exe` đang chạy, trích xuất nguyên tử payload `RCDATA` (`VOLT.exe` và `default_auth_config.json` — bảo toàn cấu hình cũ khi nâng cấp), tạo lối tắt `.lnk` thật qua COM `IShellLinkW` + `IPersistFile`, sao chép `Uninstall.exe` và đăng ký `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VOLTEngine_v3` (chế độ `--uninstall` bảo toàn kho khôi phục `%ProgramData%\VOLT_Engine\vss_vault\`), sau đó gọi `BundledSilentInstallerEngine::CleanupBundleDirSync` tự xóa sạch an toàn `setup_deps\` trên máy khách hàng (vẫn giữ nguyên `setup_deps\` trong cây mã nguồn dev).
- **QUY TẮC ĐÓNG GÓI PHÁT HÀNH SẠCH (`dist\VOLT_Engine_v3.0\`):**
  - Thư mục phân phối cuối cùng `dist\VOLT_Engine_v3.0\` chỉ chứa các tệp phát hành hợp lệ dành cho người dùng cuối (`VOLT_Setup.exe` và thư mục `setup_deps\` sạch nếu đi kèm gói offline).
  - **TUYỆT ĐỐI CẤM** đóng gói hoặc để sót bất kỳ dữ liệu cá nhân hay tệp phát triển nào trong `dist\`: cấm `auth_session.json`, `local_accounts.json`, tệp gỡ lỗi `.pdb`, nhật ký `*.log` (`errors.log`, `wave*_audit.log`, `*_selftest.log`) hoặc bản sao lưu cá nhân từ máy phát triển.
