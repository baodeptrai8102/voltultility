# VOLT Engine

Công cụ tối ưu Windows viết bằng C++20 thuần Win32 + Direct2D / DirectWrite (liên kết tĩnh `/MT`, yêu cầu quyền Administrator).

## Tải xuống (GitHub Releases)

- **Bản phát hành mới nhất (khuyên dùng):** [Tải VOLT Engine từ GitHub Releases](https://github.com/baodeptrai8102/voltultility/releases/latest)
- **Tải trực tiếp bộ cài `VOLT_Setup.exe` (v3.2.0):** [VOLT_Setup.exe (7.81 MB)](https://github.com/baodeptrai8102/voltultility/releases/download/v3.2.0/VOLT_Setup.exe)
- **Tự động cập nhật:** Khi mở `VOLT.exe`, ứng dụng tự kiểm tra bản mới nhất từ GitHub Releases (kèm xác minh `SHA-256`) và nâng cấp ngầm 1-click không hiện cửa sổ đen.

## Build

Yêu cầu: Visual Studio 2022 (Desktop development with C++), CMake và Ninja đi kèm VS.

```bat
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Kết quả: `build\VOLT.exe`, `release\VOLT.exe` và `release\VOLT_Setup.exe`.

## Đăng nhập Google (tùy chọn)

Khóa Google OAuth KHÔNG nằm trong repo. Để bật đăng nhập Google trong bản build của bạn:

1. Sao chép `src/engine/AuthDefaults.example.h` thành `src/engine/AuthDefaults.local.h` (tệp này đã nằm trong `.gitignore`).
2. Điền Client ID / Client Secret của ứng dụng Google OAuth (loại Desktop app) của chính bạn. Redirect URI: `http://127.0.0.1:48912/callback`.

Không có tệp này, đăng nhập Google hiển thị "chưa cấu hình" (Discord và tài khoản cục bộ vẫn hoạt động). Có thể đặt thêm `googleClientId` / `googleClientSecret` trong `config/auth_config.json` lúc chạy.

## Lưu ý

- Thư mục `build/`, `release/`, `dist/` và mọi tệp `config/` (dữ liệu người dùng, phiên đăng nhập) không được đưa lên git. Bản chạy được phát hành qua GitHub Releases.
- Luật thiết kế và tối ưu của dự án nằm trong thư mục `RULE/`.
