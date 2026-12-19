# 02_UI_UX_RULES.md — BỐ CỤC UX HỢP LÝ, CỬA SỔ BO GÓC & FLOATING BOTTOM DOCK

## 1. Khung cửa sổ cố định bo góc & Thanh tiêu đề tối giản
- **Cửa sổ không viền kích thước cố định `1140×720` (DPI-aware, không cho kéo giãn / không Maximize), bo 4 góc `18px` (Win10 + Win11):**
  - Windows 10: Áp dụng `SetWindowRgn` với `CreateRoundRectRgn` bo `18px` theo tỷ lệ DPI chuẩn.
  - Windows 11: Kết hợp `DwmSetWindowAttribute(..., DWMWA_WINDOW_CORNER_PREFERENCE, DWMWCP_ROUND)` và vẽ viền bo góc ngoài `1.2px` anti-aliased (`#C4DDF7`).
- **Thanh tiêu đề tối giản (`TopBar`, cao `48px`):**
  - Chỉ đặt logo `VOLT` + badge phiên bản ở góc trái, **2 nút cửa sổ tùy biến VOLT** (`Thu nhỏ` & `Đóng` — KHÔNG có nút Maximize) ở góc phải, phần giữa là vùng kéo cửa sổ (`HTCAPTION`).
  - **KHÔNG đặt tab điều hướng trên thanh tiêu đề** để giữ giao diện thoáng sạch.

## 2. Thanh điều hướng nổi đáy màn hình (5-Tab Crystal-White Floating Curved-Notch Bottom Dock & 60 FPS VSync)
- Giữ đúng **5 tab chính** với icon vector Direct2D sắc nét (KHÔNG tự ý thêm tab mới):
  1. `Trang chủ` / `Tổng quan` (Home)
  2. `Turbo` (Rocket)
  3. `Tinh chỉnh` (Wrench)
  4. `Trò chơi` (Gamepad)
  5. `Hệ thống` (Gear)
- **Kích thước & Hình học Dock (Precision U-Notch):**
  - Căn giữa nổi ở đáy cửa sổ: rộng `460px`, cao `58px`, bo góc `22px`, cách đáy cửa sổ `14px`.
  - Lề hai bên `sidePadding >= 56px` (chính xác `68px` để vai lõm `44px` không bao giờ chạm vào góc bo `22px` hai đầu).
  - Quả cầu Active đường kính `46px` đặt tại tâm `dockTop + 4px`, nằm gọn trong lõm cong chữ U đối xứng Cubic Bezier (`R_notch = 29px`, khe hở đều `6px`, vai lõm `44px`, tiếp tuyến ngang hoàn hảo ở cả miệng trên lẫn đáy lõm).
  - Phối màu Crystal-White (`#FFFFFF -> #EDF6FF`, viền `1.2px` `#C5DDF8`, hào quang `2px` `#CFE3FA` alpha `0.45`, Orb `#5CB3FF -> #2B84E6` + viền trong trắng `1px` alpha `0.35`, icon chờ `#567496`, hover vòng `#E3F1FE` bán kính `18px` + icon `#2B84E6`) — **TUYỆT ĐỐI KHÔNG dùng nền đen**.
- **Hoạt ảnh mượt 60 FPS VSync & 0.0% CPU Idle:**
  - Bộ điều nhịp VSync riêng (`QueryPerformanceCounter` + `DwmFlush()`) trên Pacer Thread ngủ hoàn toàn bằng `WaitForSingleObject(INFINITE)` khi rảnh (**`0.0% CPU Idle`**).
  - Chuyển tab trên Dock: trượt mượt theo thời gian `500ms` (`500–580ms` khi nhảy cách 3–4 tab) theo đường cong `EaseInOutCubic` kèm nâng nhẹ `2.5px` cho quả cầu Orb (`sin(t * pi) * 2.5px`), hỗ trợ đổi đích mượt ngay giữa chừng từ `activeX` hiện tại.
  - Chuyển trang nội dung: dùng Cached Offscreen Bitmap (`ID2D1BitmapRenderTarget`) trượt ngang `10px` + chuyển độ mờ (`0.0 -> 1.0`) trong `380ms` theo `EaseOutCubic`; luồng VSync ngủ ngay bằng `ResetEvent` khi `t >= 1.0f` (`0.0% CPU Idle`, **KHÔNG `PushLayer`**, **KHÔNG cấp phát mới D2D brush/geometry trong vòng lặp khung hình**).
  - Di chuột qua icon trên Dock hiện tooltip gọn phía trên icon hiển thị tên tab tương ứng.

## 3. Tỷ lệ không gian & Khoảng thở (Không nhồi nhét)
- **Lề ngoài khung nội dung:** `20px` đều các cạnh.
- **Khoảng đệm đáy bắt buộc (`>= 96px`):** Mọi View có cuộn bắt buộc chừa padding đáy tối thiểu `96px` để thanh Floating Bottom Dock không bao giờ che khuất thẻ hoặc nút ở cuối trang.
- **Khoảng cách giữa các thẻ (Gap):** `14px`.
- **Padding bên trong mỗi thẻ:** `16px`.
- **Bo góc đồng nhất:** Cửa sổ `18px`, Dock `22px`, Thẻ lớn `14px`, Nút chính `10px`, Nút phụ & ô nhập `8px`, Badge/Pill `6px`.
- **Lưới thẻ tinh chỉnh:** Tối đa **2 cột** đều nhau (TUYỆT ĐỐI KHÔNG nén 3–4 cột gây cắt cụt tiêu đề bằng dấu `...`).

## 4. Chữ viết & Khả năng đọc (Typography)
- Font hệ thống sắc nét: `Segoe UI Variable` (fallback `Segoe UI`), hỗ trợ DPI scaling chuẩn Windows (`PerMonitorV2`).
- Cấp bậc cỡ chữ cố định:
  - Tiêu đề trang: `20px SemiBold`
  - Tiêu đề thẻ / nhóm: `14px SemiBold`
  - Nội dung chính / tên nút: `13px Medium`
  - Mô tả tinh chỉnh: `12px Regular`, tối đa 2 dòng, viết bằng tiếng Việt tự nhiên, dễ hiểu (giải thích rõ tác dụng thật, không dùng thuật ngữ mơ hồ).

## 5. Quy tắc trải nghiệm người dùng (UX)
- **Không bao giờ treo cửa sổ:** Mọi thao tác hệ thống (Registry, Service, PowerCfg, ADB, Dọn rác, Khởi động lại giả lập) đều phải chạy trên **Worker Thread**.
- **Phản hồi trạng thái tức thì:** Nút đang chạy phải đổi sang trạng thái xử lý (`Đang áp dụng...`, `1/4 Đang tối ưu...`), vô hiệu hóa bấm đúp trong lúc chạy và kết thúc bằng **Toast thông báo gọn** (đặt đủ cao phía trên Dock để không đè lên thanh điều hướng).
- **Minh bạch rủi ro:** Các mục có ảnh hưởng phần cứng/thiết bị (`Hyper-V`, `Bluetooth`, `Máy in`, `Chế độ Siêu nhẹ`, `Ép xung Hz`) bắt buộc gắn nhãn cảnh báo rõ ràng và **mặc định TẮT** — chỉ chạy khi người dùng chủ động bật và xác nhận.
- **Không phô trương thông số ảo:** Chỉ hiển thị chỉ số đọc thật từ máy (số tiến trình thật, RAM 1/2 kênh thật, trạng thái tinh chỉnh đọc trực tiếp từ Windows).

---

## 6. HyperCore – Bản đồ máy (Wave 52)

### 6.1 Nguyên tắc & Cấm kỵ (Chống mẫu giao diện đại trà)
- **MỘT tiêu điểm thị giác duy nhất:** Sơ đồ kỹ thuật vector **Bản đồ máy** phản ánh phần cứng thật của chiếc máy đang chạy (Laptop có điểm Pin + khóa Wi-Fi; PC có cổng LAN; tên CPU/GPU/RAM/Ổ cứng đọc thật từ `HardwareProbe`).
- **CẤM TUYỆT ĐỐI:** lưới thẻ giống nhau lặp 9–12 lần với công tắc kiểu iOS; thanh tab dạng pill nhỏ; popup hộp thoại xác nhận cho mọi thao tác; vòng donut "điểm số" bịa đặt; thanh tiến độ giả; biểu tượng tia sét; icon sẵn có không đồng bộ; banner nền tối có nút "Bật" to; chữ kỹ thuật lộ khóa Registry / GUID / lệnh thô.
- **Ngôn ngữ hướng KẾT QUẢ:** Tiếng Việt ngắn gọn dễ hiểu ("Bớt giật khi load map", "Máy mở game nhanh hơn", "Giữ nguyên quạt và pin"). Mọi con số đều đo thật từ Windows; chưa có dữ liệu thì để trống, không bịa.

### 6.2 Sơ đồ bố cục bất đối xứng 4 vùng (ASCII — bên phải sidebar `TweaksView`, trên Bottom Dock, DPI-aware theo tỷ lệ)
```text
+-------------------------------------------------------------------------------------------+
| HÀNG TRÊN (~88px): CẦN GẠT CƯỜNG ĐỘ + 4 CHIP PRESET + DÒNG DỰ BÁO THẬT                    |
|  [●=========●─────────○─────────○] (Tùy chỉnh)   [Game] [Giả lập] [Cân bằng pin] [Làm việc]|
|  Gốc      Cơ bản    Trung bình  Cao                                               [Khám lại]|
|  Sẽ đổi N mục • Giảm khoảng X tiến trình • Cần khởi động lại: Có/Không • Rủi ro cao nhất: …|
+------------------------------------------------------+------------------------------------+
| TRÁI (~62% rộng): BẢN ĐỒ MÁY (Direct2D Vector Cache) | PHẢI (~38% rộng): NGĂN CHI TIẾT    |
|                                                      | (trượt vào 260ms EaseOutCubic)     |
|        . . . . . (Lớp bảo vệ - vòng ngoài) . . . .   |  Tiêu đề theo máy thật:            |
|      .    [ Game & Ứng dụng (lớp phủ trên) ]      .  |  "CPU Intel i3-1115G4 • 3/7 tối ưu"|
|     .         /                      \             . |  --------------------------------- |
|    .   [Đồ họa]  ---  (BỘ XỬ LÝ)  ---  [Bộ nhớ]    . |  [●] Giảm khựng khung hình  [An toàn]|
|   .       |         /   [TÂM]   \          |        .|      Ưu tiên nhân xử lý khi chơi    |
|   .    [Lưu trữ] --( Windows lõi )-- [Mạng/Wi-Fi]  . |  [◐] Tối ưu độ trễ ẩn  [Cảnh báo]  |
|    .        \      (vòng nền sau)      /          .  |  [○] Tắt lớp bảo vệ    [Rủi ro]    |
|     .        === [Nhiệt & Nguồn / Pin] ===       .   |      (Giữ 0.9s: vòng tròn đầy -> bật)|
|      . . . . . . . . . . . . . . . . . . . . . .     |  --------------------------------- |
|  (Hover: hiện 1 dòng mô tả • Tab/Enter/Esc focus)    |  [Cánh đồng tiến trình <=200 chấm] |
|  (Gợi ý máy: "Laptop Dell Intel UHD -> Cân bằng pin")|  [Thanh kéo Trước | Sau (Clip)]    |
|                                                      |  [Thẻ kết quả / Đo & Xuất báo cáo] |
+------------------------------------------------------+------------------------------------+
| HÀNG DƯỚI (~64px): MÁY THỜI GIAN (Ngăn xếp lớp) + HÀNH ĐỘNG                               |
|  [ Gốc ] → [ HyperCore (Giữ để bóc) ] → [ Overdrive ]   [✓] Tự tạo VSS   [Về gốc 100%]    |
|                                                           [ Áp dụng kế hoạch (N mục) / Hủy]|
+-------------------------------------------------------------------------------------------+
                                (Chừa >= 108px trên Floating Bottom Dock)
```

### 6.3 Quy tắc biểu đạt trạng thái bằng NÉT VẼ & Hành vi tương tác
| Thành phần | Trạng thái | Biểu đạt thị giác (Token `HC52_*`) | Tương tác |
|---|---|---|---|
| **9 Điểm trên Bản đồ** | Đã áp 100% | Vòng liền `2.2px` `HC52_STROKE_APPLIED` (`#2B84E6`) + glyph `HC52_GLYPH_ACTIVE` | Hover nổi nhẹ `HC52_NODE_BG_HOVER`, hiện 1 dòng mô tả |
| | Áp một phần | Cung liền tỷ lệ thật `HC52_STROKE_APPLIED` trên nền vòng `HC52_STROKE_IDLE` | Click chọn điểm -> mở Ngăn chi tiết |
| | Sẽ đổi (Kế hoạch) | Vòng nét đứt `2.0px` `HC52_STROKE_DRAFT` (`#3B96F0`) | Cập nhật tức thì khi kéo Cần gạt / đổi hàng (chưa ghi máy) |
| | Không áp dụng | Nét mảnh mờ `1.0px` `HC52_STROKE_INAPPLICABLE` + glyph `HC52_GLYPH_MUTED` | Hiện lý do ngắn ("Không có card NVIDIA"…) |
| | Bị trôi / Cảnh báo | Chấm tròn cam `6px` `HC52_WARN_DOT` (`#D97706`) ở góc trên-phải điểm | Mở ngăn để xem DriftGuard / CompatScanner & hỏi "Áp dụng lại" |
| **Cần gạt cường độ** | 4 nấc + Tùy chỉnh | Thanh ngang `HC52_SLIDER_TRACK` / `HC52_SLIDER_FILL`, chấm `HC52_SLIDER_THUMB`, dấu mờ `HC52_SLIDER_GHOST` | Kéo, bấm nấc, hoặc phím `←`/`→`; thả hít nấc gần nhất |
| **Hàng trong Ngăn chi tiết** | 4 trạng thái glyph | Glyph tự vẽ (không dùng công tắc iOS): Đã áp (tròn đặc), Chưa áp (tròn rỗng), Một phần (bán nguyệt), Bị trôi (vòng cam) | Bấm hàng đưa vào/bỏ khỏi bản nháp; đọc trạng thái trực tiếp từ Windows |
| **Mục RỦI RO & Bóc lớp** | Hold-to-Confirm | Vòng tròn tiến độ `HC52_RISK_ACCENT` trên nền `HC52_HOLD_TRACK` ngay tại hàng/nút (KHÔNG popup!) | Giữ chuột trái hoặc giữ phím `Enter` đủ `900ms`; nhả sớm -> hủy mượt |
| **Cánh đồng tiến trình** | Trước / Sau | Tối đa `200` chấm (`HC52_DOT_CORE`, `HC52_DOT_SERVICE`, `HC52_DOT_REMOVED`), vạch kéo `HC52_WIPE_DIVIDER` | Cắt vùng bằng `PushAxisAlignedClip` (TUYỆT ĐỐI KHÔNG `PushLayer`) |
| **Bàn phím & Focus** | Accessibility | Viền focus `2.0px` `HC52_FOCUS_RING` (`#2563EB`) | `Tab` đi qua 9 điểm, `Enter` chọn / giữ xác nhận, `Esc` bỏ chọn, `←`/`→` đổi nấc |

### 6.4 Bảng Animation, Easing & Quy tắc hiệu năng (`0.0% CPU Idle`)
| Animation | Thời lượng | Đường cong (Easing) | Quy tắc kết thúc & Idle |
|---|---|---|---|
| **Khám máy lần đầu (Draw-in)** | `<= 700ms` (1 lần duy nhất) | `EaseOutCubic` | Vẽ tuần tự 9 điểm trong lúc Worker quét chỉ-đọc; xong dừng hẳn |
| **Hít nấc Cần gạt cường độ** | `180ms` | `EaseOutCubic` (KHÔNG bounce) | Dừng đúng tọa độ nấc -> `NeedsAnimation() = false` |
| **Trượt Ngăn chi tiết** | `260ms` | `EaseOutCubic` | Trượt ngang từ cạnh phải; khóa vị trí cuối và ngủ |
| **Giữ để xác nhận (Hold-to-Confirm)** | `900ms` giữ liên tục (`160ms` xả nếu nhả sớm) | Tuyến tính khi giữ / `EaseOutCubic` khi hủy | Đủ `900ms` kích hoạt 1 lần; không giữ -> ngủ |
| **Tiến độ áp dụng (Nét đứt -> Nét liền)** | Theo từng bước thực thi thật từ Worker | `EaseInOutCubic` (`220ms`/bước) | Phản ánh đúng bước hoàn tất thực tế, không chạy giả |
| **Chấm tiến trình tan dần** | `700ms` (so le `stagger` theo chỉ số) | `EaseOutCubic` | Hết `700ms` toàn bộ vùng ngủ hẳn, `0.0% CPU Idle` |
- **Bắt buộc kỹ thuật:** Cache 1 lần toàn bộ `ID2D1PathGeometry` (đường sơ đồ, 9 glyph, vòng cung) và tạo lại khi `OnDiscardDeviceResources()`; chỉ vẽ lại khi có sự kiện hover / chọn / animation; chữ trong vùng cuộn dùng `D2D1_DRAW_TEXT_OPTIONS_NO_SNAP` (`>= 12px`); cuộn dùng `SmoothScrollController::OnWheelNotches`; mọi đo đạc Win32 / I/O chạy trên Worker Thread; **0 timer poll nền, 0 animation lặp vô hạn, 0 `PushLayer(`**.
