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

---

## 7. Chẩn đoán — Sức khỏe máy & Linh kiện (Wave 53 v3.1)

### 7.1 Vị trí điều hướng (Giữ nguyên 8 tab Bottom Dock)
- **KHÔNG thêm tab mới trên Floating Bottom Dock** (giữ nguyên đúng **8 tab** hiện có).
- Thêm nhóm sidebar **`Chẩn đoán`** ở cuối thanh bên của `TweaksView` với **2 mục sub-view**:
  1. **`Sức khỏe máy`** (`HealthCheckSubView` — ID `page_health_check`, gắn chip **`Mới`** theo `AppStateManager` trên bản nâng cấp v3.0 -> v3.1).
  2. **`Linh kiện`** (`InventorySubView` — ID `page_hardware_inventory`, gắn chip **`Mới`**).
- Toàn bộ thao tác quét WMI / SMART / NVMe / Event Log / ICMP / I/O đều chạy trên Worker Thread có hủy (`std::atomic<bool> cancelFlag`) và **100% chỉ đọc** ở chế độ kiểm tra mặc định.

### 7.2 Bố cục `HealthCheckSubView` — Kiểm tra Sức khỏe máy (Blueprint 2 cột)
- **TUYỆT ĐỐI KHÔNG chấm điểm số ảo** (cấm vòng tròn `92/100`, cấm xếp hạng sao/A+, cấm số liệu bịa đặt; cảm biến không đọc được phải ghi rõ lý do bằng tiếng Việt tự nhiên).
- **Hàng trên (Top Summary Strip):**
  - Câu tóm tắt đời thường theo dữ liệu thật (ví dụ: `"Máy ổn định, có 1 mục cần chú ý về dung lượng ổ đĩa"`), kèm dòng xu hướng so với các lần quét trước (`config/health_history.json`, tối đa 10 bản ghi, so sánh mốc thời gian — không dùng timer nền).
  - Nút hành động: **`Kiểm tra lại`** (hỗ trợ **`Hủy`** khi đang chạy) và **`Xuất báo cáo chẩn đoán`** (`.html` nền sáng + `.txt` đã lọc sạch PII).
- **Cột trái (~36% rộng): Danh sách 9 thành phần hệ thống** (`Ổ đĩa`, `Pin`, `Bộ nhớ RAM`, `Nhiệt độ`, `Độ ổn định`, `Trình điều khiển`, `Khởi động`, `Mạng`, `Bảo mật`).
  - Mỗi hàng dùng **glyph vector Direct2D cache sẵn** (0 biểu tượng tia sét) và **mã hóa 4 trạng thái bằng NÉT VẼ + NHÃN CHỮ** (không phụ thuộc màu đơn thuần):
    | Trạng thái (`HealthState`) | Biểu đạt nét vẽ | Token màu (`W53_HEALTH_*`) | Nhãn chữ bắt buộc |
    |---|---|---|---|
    | `Good` | Vòng liền `2.0px` + dấu kiểm | `W53_HEALTH_OK` | `Ổn định` |
    | `Attention` | Cung liền bán phần `2.0px` | `W53_HEALTH_WARN` | `Cần chú ý` |
    | `ActionNeeded` | Vòng nét đứt `2.0px` + chấm cảnh báo | `W53_HEALTH_CRIT` | `Nên xử lý` |
    | `Unreadable` | Nét mảnh `1.0px` mờ | `W53_HEALTH_UNKNOWN` | `Không đọc được` |
- **Cột phải (~64% rộng): Ngăn chi tiết thành phần đang chọn** (trượt ngang mượt `<= 300ms` theo `EaseOutCubic`, dùng `PushAxisAlignedClip` + `D2D1_DRAW_TEXT_OPTIONS_NO_SNAP`):
  - **Giải thích đời thường** (tiếng Việt dễ hiểu, không lộ mã lỗi thô hoặc khóa Registry) hoặc lý do trung thực nếu `Unreadable`.
  - **Bảng bằng chứng đo thật (`HealthEvidenceRow`):** 3 cột (`Thông số` | `Đo được` | `Ngưỡng tham chiếu`) với kẻ ngang mảnh `W53_SPEC_DIVIDER`.
  - **Cụm chip gợi ý hành động (C3):** chỉ mở đúng công cụ liên quan (`Mở Dọn rác`, `Mở Khởi động`, `Mở Sửa lỗi`) hoặc nhãn `Lời khuyên` — **không tự ý sửa máy khi người dùng chưa yêu cầu**.

### 7.3 Bố cục `InventorySubView` — Chi tiết Linh kiện & Bài kiểm tra nhanh (Typography Spec-Sheet)
- **Phong cách Spec-Sheet kỹ thuật nền sáng** (dùng token `W53_SPEC_KEY_TEXT`, `W53_SPEC_DIVIDER`, `W53_SPEC_GROUP_BG`, nền trắng–xanh băng, **KHÔNG lưới thẻ iOS**, **KHÔNG `PushLayer`**):
  - **Hàng trên:** Tiêu đề, nút **`Quét lại`** (có `Hủy`), **`Sao chép thông số`** (đã lọc sạch PII qua `SafetyNetEngine::ScrubPiiText`: ẩn Serial, MAC, tên máy, tên người dùng, đường dẫn người dùng) và **`Xuất báo cáo`**.
  - **Thân Spec-Sheet cuộn mượt (`SmoothScrollController::OnWheelNotches`):** hiển thị tối đa **11 nhóm thông số thật** (`CPU`, `RAM` — giải mã JEDEC & cảnh báo XMP, `GPU` — tất cả GPU thật gồm dual-GPU, `Ổ cứng & Phân vùng`, `Pin` — **chỉ hiện khi máy có pin**, `Màn hình`, `Bo mạch & BIOS`, `Mạng` — không lộ MAC, `Âm thanh & Thiết bị ngoại vi`, `Windows`, `Trình điều khiển lõi`).
  - **Dải Bài kiểm tra nhanh (C4 — gọn ở cuối hoặc thanh thao tác chuyên biệt, chỉ chạy khi bấm):**
    1. **Loa Trái / Phải:** phát âm thanh nhẹ kênh đơn (`waveOutOpen`, dừng tức thì khi bấm hủy).
    2. **Điểm chết màn hình:** mở modal toàn màn hình chu kỳ màu cơ bản (`Đen / Trắng / Đỏ / Xanh lá / Xanh dương`), bấm chuột hoặc `Space`/`→` đổi màu, **`Esc`** thoát ngay.
    3. **Tốc độ ổ đĩa (256 MB):** từ chối nếu ổ trống `< 2 GB`, xóa tệp tạm bằng RAII ở mọi nhánh kể cả khi bấm Hủy.
    4. **Tải nhiệt ngắn (`<= 60s`):** chỉ bật khi cắm sạc AC và đọc được cảm biến nhiệt thật; tự dừng ngay nếu `>= 92°C`, tụt xung `> 25%`, hoặc bấm Hủy.

### 7.4 Điều hướng bàn phím, Hoạt ảnh & Quy tắc hiệu năng (`0.0% CPU Idle`)
- **Bàn phím:** `↑`/`↓` duyệt danh sách 9 mục Sức khỏe hoặc cuộn Spec-Sheet; `Tab` chuyển focus vùng; `Enter` kích hoạt nút đang chọn; `Esc` đóng modal điểm chết / hủy bài kiểm tra đang chạy. Viền focus `2.0px` `HC52_FOCUS_RING`.
- **Hoạt ảnh:** mọi chuyển cảnh ngăn chi tiết `<= 300ms` theo `EaseOutCubic`, kết thúc dứt khoát -> `NeedsAnimation() = false` -> **`0.0% CPU Idle`**.
- **Ràng buộc kỹ thuật bắt buộc:** chữ vùng cuộn dùng `D2D1_DRAW_TEXT_OPTIONS_NO_SNAP`, cuộn dùng `SmoothScrollController::OnWheelNotches`, cache toàn bộ `ID2D1PathGeometry` / `IDWriteTextFormat` / brush và giải phóng trong `OnDiscardDeviceResources()`, **0 `PushLayer(`**, **0 hardcoded hex ngoài `Theme.h`**, **0 `SetTimer` poll nền**, **0 biểu tượng tia sét**, chừa khoảng đệm đáy `>= 96px` trên Floating Bottom Dock.
