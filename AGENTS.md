---
description: Quy tắc cố định bắt buộc cho dự án C++ Sora Utility tại d:\file\toiuu
---

# Sora Utility — Quy tắc cố định dự án (`d:\file\toiuu`)

1. **Thương hiệu & tệp đầu ra:**
   - App đã chính thức đổi tên sang **Sora Utility** (logo rồng trời tại `assets/volt.ico`).
   - Đầu ra bắt buộc là `release\SoraUtility.exe` và `release\SoraUtility_Setup.exe`.
   - Tuyệt đối không sửa ngược tên giao diện hay tên tệp `.exe` về `VOLT Engine`, `VOLT.exe` hoặc `VOLT_Setup.exe`.
   - Luôn đọc file thực tế trên đĩa trước khi sửa.

2. **Tương thích ngược bắt buộc giữ nguyên:**
   - Tên target CMake: `VOLT` và `VOLT_Setup`.
   - Mutex và window class trong `src/core/AppBrand.h`.
   - Khóa Registry Uninstall: `VOLTEngine_v3`.
   - Thư mục cấu hình: `config\`.
   - Kho sao lưu VSS: `%ProgramData%\VOLT_Engine\vss_vault`.
   - Kho GitHub phát hành & cập nhật: `baodeptrai8102/voltultility`.

3. **Lệnh build chuẩn:**
   - Luôn chạy lệnh với `CWD = d:\file\toiuu` (không dùng `d:\toiuu` vì thư mục này không tồn tại).
   - Nạp môi trường bằng `"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"`.
   - Build bằng Ninja cấu hình Release x64 với cờ `/MT /W4` (bắt buộc **0 lỗi, 0 cảnh báo**).
   - Xóa `build\CMakeFiles\*\*.res` mỗi khi thay đổi tệp `.rc` hoặc `.ico` trước khi build lại.

4. **Luật kỹ thuật cứng & bảo mật:**
   - `0` lời gọi `ID2D1RenderTarget::PushLayer` (dùng `PushAxisAlignedClip`, gradient, alpha).
   - `0` icon sấm sét trên toàn ứng dụng.
   - `0` ghi `IDLEDISABLE=1`.
   - `0` xóa file `.sys`.
   - Giữ `CPU Idle = 0.0%` khi nghỉ, thu nhỏ xuống khay hoặc chuyển tab.
   - Mọi tiến trình con chạy ẩn bằng `CREATE_NO_WINDOW` (cấm dùng `tasklist | find`).
   - Luôn bảo vệ `SoraUtility.exe` trong các danh sách whitelist an toàn.
   - Không tự ý push GitHub hay tạo Release khi chưa có lệnh rõ ràng của người dùng.
   - Tuyệt đối không lộ hoặc commit `src/engine/AuthDefaults.local.h`.
