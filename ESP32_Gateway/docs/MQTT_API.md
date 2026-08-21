# Tài liệu Giao thức MQTT (BMS Gateway)

Tài liệu này mô tả chi tiết các Topic và Payload (dữ liệu) để Server / Cloud giao tiếp với hệ thống BMS (ESP32 Gateway + STM32) thông qua MQTT.

**Base Topic:** `bambo_bms/gateway/`

---

## 1. Yêu cầu Dữ liệu (Telemetry)

Sử dụng cơ chế Request-Response để tối ưu băng thông. Cloud gửi yêu cầu text, Gateway sẽ trả về JSON tương ứng.

### 1.1 Topic Giao tiếp
- **Topic Gửi Lệnh (Cloud ➔ Gateway):** `bambo_bms/gateway/telemetry/req`
- **Topic Trả Về (Gateway ➔ Cloud):** `bambo_bms/gateway/telemetry/res`

### 1.2 Chi tiết các Lệnh

| Lệnh gửi xuống | Mô tả | Payload JSON trả về |
| :--- | :--- | :--- |
| `"VOL"` | Đọc điện áp các cell và Pack | `{"type": "VOL", "pack_mv": 15000, "cells_mv": [3200, 3210, 3190, 0, 0, 0, 0, 0]}` |
| `"TEMP"` | Đọc nhiệt độ board và NTC cells | `{"type": "TEMP", "board_c": 35.2, "cells_c": [29, -7, -7, -7, -7, -7, -7, -7]}` |
| `"IR"` | Đọc nội trở các cell | `{"type": "IR", "cells_mohm": [10, 11, 10, 0, 0, 0, 0, 0]}` |
| `"STATUS"`| Đọc trạng thái tổng quát | `{"type": "STATUS", "state": 21, "cell_id": 0, "dcdc_i_ma": 0, "dcdc_v_mv": 0}` |

*(Lưu ý: Mảng `cells_mv`, `cells_c`, `cells_mohm` luôn có độ dài cố định là 8).*

---

## 2. Quản lý Cấu Hình (Configuration)

### 2.1 Đọc Cấu Hình (GET)
Lấy cấu hình hệ thống đang được lưu trữ dưới mạch STM32.

- **Topic Gửi (Cloud ➔ Gateway):** `bambo_bms/gateway/config/req`
- **Payload:** `"GET"`
- **Topic Phản Hồi:** `bambo_bms/gateway/config/res`
- **JSON Phản Hồi:**
  ```json
  {
    "type": "CONFIG",
    "delta_cv": 62,
    "current_ca": 200,
    "overtemp_c": 99,
    "balance_ms": 30000,
    "relax_ms": 3000,
    "vset_mv": 15000,
    "ovp_mv": 18030,
    "ocp_ma": 3000
  }
  ```

### 2.2 Ghi Cấu Hình (SET)
Cập nhật một hoặc nhiều thông số cấu hình. Gateway sẽ tự động lấy các thông số còn lại đắp vào để đảm bảo tính toàn vẹn trước khi nạp xuống STM32.

- **Topic Gửi (Cloud ➔ Gateway):** `bambo_bms/gateway/config/set`
- **Payload JSON (Gửi 1 hoặc nhiều thông số):**
  ```json
  {
    "ovp_mv": 18050,
    "vset_mv": 14900
  }
  ```
- **Topic Phản Hồi:** `bambo_bms/gateway/config/res`
- **JSON Phản Hồi (Xác nhận thành công/thất bại):**
  ```json
  {
    "type": "SET_ACK",
    "status": "SUCCESS",
    "delta_cv": 62,
    "current_ca": 200,
    "overtemp_c": 99,
    "balance_ms": 30000,
    "relax_ms": 3000,
    "vset_mv": 15000,
    "ovp_mv": 18050,
    "ocp_ma": 3000
  }
  ```

---

## 3. Cập nhật Firmware (OTA)

Kích hoạt tiến trình nạp Firmware (YMODEM) từ ESP32 xuống STM32. Khi đang OTA, toàn bộ logic đọc/ghi Serial sẽ bị tạm dừng.

- **Topic Gửi (Cloud ➔ Gateway):** `bambo_bms/gateway/ota/cmd`
- **Payload:** `"1"`
- **Topic Trạng Thái OTA (Gateway ➔ Cloud):** `bambo_bms/gateway/ota/status`
- **Log Phản Hồi:** (Plain Text)
  - `"Triggering OTA Check..."`
  - `"OTA Downloading firmware from Github..."`
  - `"OTA Flashing STM32 via YMODEM..."`
  - `"OTA Update SUCCESS! STM32 is running new firmware."`
  - Hoặc báo lỗi: `"OTA Update FAILED! Error: ..."`

---

## 4. Trạng thái Kết Nối (LWT / Online Status)

Mỗi khi ESP32 Gateway khởi động xong và kết nối MQTT thành công, nó sẽ gửi bản tin thông báo Online.

- **Topic:** `bambo_bms/gateway/ota/status`
- **Payload:** `"Gateway MQTT Online"`

*(Tương lai có thể cấu hình LWT - Last Will and Testament để báo Offline khi mất kết nối).*
