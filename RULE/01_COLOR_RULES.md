# 01_COLOR_RULES.md — HỆ MÀU TRẮNG – XANH NHẠT HÒA TRỘN (BLENDED ICE WHITE & SOFT SKY BLUE)

BẮT BUỘC dùng tập trung trong `src/ui/Theme.h`. Cấm hardcode mã màu rải rác trong các file View. Tuyệt đối KHÔNG quay lại bảng màu nền tối/thẻ đen cũ.

## 1. Bảng màu nền & Bề mặt (Bắt buộc dùng đúng mã Hex)
- **Nền cửa sổ chính (`WindowBg` — Gradient chéo dịu nhẹ):** `#FFFFFF` (`0%`) -> `#F1F8FF` (`50%`) -> `#DCEEFF` (`100%`) *(trắng pha xanh nhạt hòa trộn êm mắt, KHÔNG dùng `#FFFFFF` phẳng gắt toàn màn hình)*
- **Viền ngoài cửa sổ bo góc (`WindowOuterBorder`):** `1px` anti-aliased `#C9E0F7` *(khi cửa sổ không maximize)*
- **Bề mặt thẻ (`CardBg` — Gradient dọc siêu mịn):** `#FFFFFF` -> `#F5FAFF` *(bo góc `14px`, viền mảnh `1px` `#D4E6FA`)*
- **Ô icon trên thẻ (`CardIconBox`):** Nền `#EBF4FE`, viền `1px` `#D4E6FA`, icon nét mảnh `#2E7FD6`
- **Đường phân cách trong thẻ (`CardDivider`):** `1px` `#E3EFFB`
- **Nền thẻ ánh xanh nhạt (`CardTintBg`):** `#F0F6FE`
- **Nền khi di chuột (`SurfaceHover`):** `#EBF3FD`
- **Nền phụ / Ô nhập liệu / Thanh cuộn (`SurfaceSubtle`):** `#EEF3F9`
- **Viền mặc định (`BorderDefault`):** `#D4E6FA`
- **Viền khi hover / focus (`BorderActive`):** `#B8D4F4`

## 2. Thanh điều hướng nổi đáy màn hình (Crystal-White Floating Bottom Dock — TUYỆT ĐỐI KHÔNG dùng nền đen!)
- **Thân thanh Dock (`DockBg`):** Gradient dọc `#FFFFFF` -> `#EDF6FF`
- **Viền mảnh sắc nét (`DockBorder`):** `1.2px` `#C5DDF8` kèm hào quang mảnh bên ngoài `2px` `#CFE3FA` (alpha `0.45`, TUYỆT ĐỐI KHÔNG dùng `PushLayer`/blur)
- **Quả cầu Active (`ActiveOrb`, đường kính `46px`):** Gradient chéo `#5CB3FF` (góc trên-trái) -> `#2B84E6` (góc dưới-phải), viền trắng mảnh bên trong `1px` (alpha `0.35`), icon `#FFFFFF` cỡ `22px` (nét `2.0px`, round cap/join)
- **Icon tab chưa chọn (`DockIconInactive`, `20px`):** `#567496`; khi di chuột hiện vòng tròn nền nhạt `#E3F1FE` (bán kính `18px`) và icon chuyển sang `#2B84E6`

## 3. Màu nhấn Xanh nhạt (Accent), Nút bấm & Biểu đồ trực tiếp
- **Nút chính (`PrimaryButton`):** Gradient dọc `#56AAF7` -> `#368EE8` (bo góc `10px`, chữ `#FFFFFF`)
- **Nút phụ (`SecondaryButton`):** Nền `#EEF6FF`, viền `1px` `#C9E1FA`, chữ `#1E63B3` (hover `#E1F0FE`)
- **Xanh chủ đạo (`AccentPrimary`):** `#4FA4F6` (hover `#368EE8`, pressed `#257AD0`)
- **Nền Pill chọn / Nhấn nhạt (`AccentSoftBg`):** `#E3F0FE` · Chữ `#1E63B3`
- **Biểu đồ CPU (`ChartCpu`):** Đường `#4DA3F5` · Gradient tô dưới đường alpha `0.22 -> 0.00`
- **Biểu đồ RAM (`ChartRam`):** Đường `#38BDF8` · Gradient tô dưới đường alpha `0.20 -> 0.00`

## 4. Phân cấp màu chữ (Typography — Đảm bảo tương phản dễ đọc)
- **Chữ tiêu đề & nội dung chính (`TextPrimary`):** `#16263A` *(xanh than đậm, dịu hơn đen tuyền `#000000`)*
- **Chữ mô tả & phụ đề (`TextSecondary`):** `#5A728E`
- **Chữ mờ / ghi chú phụ (`TextMuted`):** `#8BA3BD`
- **Chữ trên nền xanh chủ đạo (`TextOnAccent`):** `#FFFFFF`

## 5. Màu trạng thái (Pastel dịu mắt — luôn đi cặp Nền + Chữ)
- **An toàn / Đang bật / Thành công (`Ok`):** Nền `#E8F8F0` · Chữ `#15803D`
- **Lưu ý / Cần khởi động lại / Tùy chọn (`Warn`):** Nền `#FEF6E7` · Chữ `#B45309`
- **Lỗi / Cảnh báo cao / Dừng khẩn cấp (`Error`):** Nền `#FDECEC` · Chữ `#B91C1C`

## 6. Quy tắc đổ bóng & hiệu ứng
- **Phẳng gọn, sắc nét:** Phân tách thẻ bằng gradient dịu `#FFFFFF -> #F5FAFF` trên nền chéo `#FFFFFF -> #F1F8FF -> #DCEEFF` + viền mảnh `1px` `#D4E6FA`.
- **CẤM TUYỆT ĐỐI:** `ID2D1RenderTarget::PushLayer`, đổ bóng đậm (heavy drop shadow), hiệu ứng phát sáng Neon (Glow), và gradient lòe loẹt.

## 7. Bộ Token HyperCore – Bản đồ máy (`HC52_*`, Wave 52)
Giữ tuyệt đối ngôn ngữ sáng Trắng – Xanh băng nhạt, 1 màu nhấn xanh điện `#2B84E6`, cam dịu cho cảnh báo trôi/tương thích, đỏ dịu cho rủi ro — KHÔNG neon, KHÔNG glassmorphism, KHÔNG đổ bóng nặng:
- **Khung Bản đồ & Ngăn chi tiết:**
  - `HC52_CANVAS_BG` `#F8FBFF` · `HC52_CANVAS_BORDER` `#D4E6FA` · `HC52_CANVAS_GRID_DOT` `#D7E6F7`
  - `HC52_DRAWER_BG` `#FFFFFF` · `HC52_DRAWER_BORDER` `#C9E0F7` · `HC52_DRAWER_ROW_HOVER` `#F1F7FE` · `HC52_DRAWER_ROW_DRAFT` `#E8F3FE` · `HC52_DRAWER_ROW_LOCKED` `#F5F8FC`
- **9 Điểm, Vòng & Đường dẫn nguồn (Biểu đạt bằng nét vẽ):**
  - `HC52_NODE_BG` `#FFFFFF` · `HC52_NODE_BG_HOVER` `#F2F8FF` · `HC52_NODE_BG_SELECTED` `#E6F2FE`
  - `HC52_STROKE_IDLE` `#9BB7D6` · `HC52_STROKE_APPLIED` `#2B84E6` *(vòng liền = đã áp)* · `HC52_STROKE_DRAFT` `#3B96F0` *(nét đứt = kế hoạch)* · `HC52_STROKE_INAPPLICABLE` `#CBD9E8` *(nét mảnh mờ = không áp dụng)*
  - `HC52_RING_CORE_BG` `#EBF4FE` (alpha `0.55`) · `HC52_RING_SEC_STROKE` `#B8CBE0` · `HC52_BUS_TRACE` `#C7DCF4` · `HC52_BUS_TRACE_ACTIVE` `#4FA4F6`
  - `HC52_GLYPH_ACTIVE` `#1D6FD1` · `HC52_GLYPH_IDLE` `#4F6B8A` · `HC52_GLYPH_MUTED` `#A3B7CC` · `HC52_FOCUS_RING` `#2563EB`
- **Cần gạt cường độ & Chip Preset:**
  - `HC52_SLIDER_TRACK` `#DCEAF9` · `HC52_SLIDER_FILL` `#3B96F0` · `HC52_SLIDER_THUMB` `#257AD0` · `HC52_SLIDER_GHOST` `#94AECB`
  - `HC52_CHIP_BG` `#F2F7FD` · `HC52_CHIP_ACTIVE_BG` `#E3F0FE` · `HC52_CHIP_ACTIVE_BORDER` `#4FA4F6` · `HC52_CHIP_ACTIVE_TEXT` `#1E63B3`
- **Cảnh báo trôi/tương thích, Giữ để xác nhận & Cánh đồng tiến trình:**
  - `HC52_WARN_DOT` `#D97706` · `HC52_WARN_BG` `#FEF6E7` · `HC52_WARN_BORDER` `#FCD99B`
  - `HC52_RISK_ACCENT` `#DC2626` · `HC52_RISK_BG` `#FEF2F2` · `HC52_RISK_BORDER` `#FECACA` · `HC52_HOLD_TRACK` `#E2ECF7`
  - `HC52_DOT_CORE` `#1E4E8C` · `HC52_DOT_SERVICE` `#5288C4` · `HC52_DOT_REMOVED` `#94B8DE` · `HC52_WIPE_DIVIDER` `#2B84E6`
- **Máy thời gian (Ngăn xếp lớp `Gốc → HyperCore → Overdrive`):**
  - `HC52_LAYER_BASE_BG` `#EEF4FB` · `HC52_LAYER_BASE_BORDER` `#C5D8ED`
  - `HC52_LAYER_HC_BG` `#E3F0FE` · `HC52_LAYER_HC_BORDER` `#69B2FA`
  - `HC52_LAYER_OD_BG` `#DCEBFE` · `HC52_LAYER_OD_BORDER` `#2B84E6`

## 8. Bộ Token v3.1 — Bộ An Toàn, Nhãn "Mới" & Chẩn Đoán (`W53_*`, Wave 53)
Tiếp nối bảng màu sáng Trắng – Xanh băng nhạt, tương phản chữ `>= 4.5:1`, KHÔNG phụ thuộc duy nhất vào màu (luôn kèm nhãn chữ rõ ràng), KHÔNG neon / glassmorphism / `PushLayer`:
- **Nhãn "Mới" (`W53_NEW_*`) & Thanh giới thiệu không chặn (`W53_BANNER_*`):**
  - `W53_NEW_BG` `#E0F0FF` · `W53_NEW_BORDER` `#93C5FD` · `W53_NEW_TEXT` `#1D4ED8` *(tương phản `~6.0:1`, luôn đi kèm chữ `"Mới"`)* · `W53_NEW_DOT` `#2563EB`
  - `W53_BANNER_BG` `#F0F7FF` · `W53_BANNER_BORDER` `#B8D8FA` · `W53_BANNER_ACCENT` `#1E63B3`
- **Nhãn phạm vi ảnh hưởng (`Affects`) & Cảnh báo máy công ty (`W53_CORP_*`):**
  - Hiển thị (`Display`): `W53_AFFECT_DISPLAY_BG` `#EEF4FF` · `W53_AFFECT_DISPLAY_BORDER` `#BFD7FE` · `W53_AFFECT_DISPLAY_TEXT` `#1D4ED8`
  - Mạng (`Network`): `W53_AFFECT_NET_BG` `#ECFEFF` · `W53_AFFECT_NET_BORDER` `#A5F3FC` · `W53_AFFECT_NET_TEXT` `#0E7490`
  - Chuyên gia (`Expert`): `W53_AFFECT_EXPERT_BG` `#FEF2F2` · `W53_AFFECT_EXPERT_BORDER` `#FECACA` · `W53_AFFECT_EXPERT_TEXT` `#B91C1C`
  - Máy công ty (`Corporate`): `W53_CORP_BG` `#FEF6E7` · `W53_CORP_BORDER` `#FCD99B` · `W53_CORP_TEXT` `#92400E`
- **Hộp xác nhận hoàn tác (`ConfirmRevert`) & Màn hình Cứu hộ Safe Mode (`W53_RESCUE_*`):**
  - `W53_CONFIRM_SCRIM` `#16263A` (alpha `0.34`) · `W53_CONFIRM_RING_TRACK` `#DCEAF9` · `W53_CONFIRM_RING_FILL` `#2B84E6`
  - `W53_RESCUE_BG` `#F7FAFE` · `W53_RESCUE_BORDER` `#B8D4F4` · `W53_RESCUE_ACCENT` `#B45309`
- **Chẩn đoán & Thông số Phần cứng 4 trạng thái (Phần C):**
  - `W53_HEALTH_OK` `#15803D` · `W53_HEALTH_WARN` `#B45309` · `W53_HEALTH_CRIT` `#B91C1C` · `W53_HEALTH_UNKNOWN` `#64748B`
  - `W53_SPEC_KEY_TEXT` `#5A728E` · `W53_SPEC_DIVIDER` `#E3EFFB` · `W53_SPEC_GROUP_BG` `#F3F8FE`

## 9. Bộ Token v3.2 — Overdrive 20 Mô-đun & HyperCore 3 Tầng (`W54_*`, Wave 54)
Giữ vững hệ màu sáng Trắng Băng – Xanh Da Trời Nhạt (`Ice White – Soft Sky Blue`), tương phản chữ `>= 4.5:1`, KHÔNG neon / glassmorphism / `PushLayer`, công tắc giữ đồng nhất xanh thương hiệu (chỉ tô màu rủi ro lên nhãn badge):
- **Nhãn "Mới" màu xanh ngọc (`W54_NEW_*`):**
  - `W54_NEW_BG` `#E6FAF5` · `W54_NEW_BORDER` `#6EE7B7` · `W54_NEW_TEXT` `#047857` *(tương phản `~5.2:1`, luôn đi kèm chữ `"Mới"`)* · `W54_NEW_DOT` `#10B981`
- **Mũi tên biến thiên Overdrive (`W54_DELTA_*`) & Dải bảo vệ nhiệt (`W54_THERMAL_*`):**
  - `W54_DELTA_GOOD` `#15803D` · `W54_DELTA_NEUTRAL` `#64748B` · `W54_DELTA_WARN` `#D97706`
  - Bình thường: `W54_THERMAL_OK_BG` `#E8F8F0` · `W54_THERMAL_OK_BORDER` `#A7F3D0` · `W54_THERMAL_OK_TEXT` `#15803D`
  - Cảnh báo nhiệt: `W54_THERMAL_WARN_BG` `#FEF6E7` · `W54_THERMAL_WARN_BORDER` `#FCD99B` · `W54_THERMAL_WARN_TEXT` `#B45309`
- **Thanh chọn phân đoạn, Cường độ 3 mức, Thanh phiên chạy, Thẻ báo cáo & Mờ đáy (`NO PushLayer`):**
  - `W54_SEG_TRACK_BG` `#EEF4FB` · `W54_SEG_TRACK_BORDER` `#D4E6FA` · `W54_SEG_ACTIVE_BG` `#FFFFFF` · `W54_SEG_ACTIVE_BORDER` `#8EC3FA` · `W54_SEG_ACTIVE_TEXT` `#1D64D8`
  - `W54_SESSION_BAR_BG` `#F0F7FF` · `W54_SESSION_BAR_BORDER` `#93C5FD` · `W54_SESSION_BAR_TEXT` `#13263E`
  - `W54_REPORT_CARD_BG` `#F6FBFF` · `W54_REPORT_CARD_BORDER` `#B8D8FA`
  - `W54_GROUP_DIVIDER` `#DCEAF9` · `W54_GROUP_LABEL` `#526B87`
  - `W54_FADE_TOP` `#E8F3FF` (alpha `0.00`) · `W54_FADE_BOT` `#E4F1FF` (alpha `0.96`)
- **Nhãn mức độ rủi ro (`W54_RISK_*`):**
  - An toàn: `W54_RISK_SAFE_BG` `#E8F8F0` · `W54_RISK_SAFE_BORDER` `#A7F3D0` · `W54_RISK_SAFE_TEXT` `#15803D`
  - Cảnh báo: `W54_RISK_WARN_BG` `#FEF6E7` · `W54_RISK_WARN_BORDER` `#FCD99B` · `W54_RISK_WARN_TEXT` `#B45309`
  - Cao / Rủi ro: `W54_RISK_HIGH_BG` `#FEF2F2` · `W54_RISK_HIGH_BORDER` `#FECACA` · `W54_RISK_HIGH_TEXT` `#B91C1C`
- **Trình đơn phụ `⋯`, Lý do khóa & Dải cảnh báo trôi cấu hình (`W54_MENU_*`, `W54_DRIFT_*`):**
  - `W54_MENU_BG` `#FFFFFF` · `W54_MENU_BORDER` `#C5DDF8` · `W54_MENU_HOVER` `#EBF4FE` · `W54_DISABLED_REASON` `#64748B`
  - `W54_DRIFT_BG` `#FFFBEB` · `W54_DRIFT_BORDER` `#FCD34D` · `W54_DRIFT_TEXT` `#92400E` · `W54_DRIFT_BTN_BG` `#FEF3C7` · `W54_DRIFT_BTN_HOVER` `#FDE68A`
