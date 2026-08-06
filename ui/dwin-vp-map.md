# DWIN VP Map - DMG48270C043_15WTR

Nguồn kiểm tra: `C:\Users\bongd\Downloads\DMG48270C043_15WTR_Datasheet.pdf`

## Ghi chú từ datasheet

- Model: `DMG48270C043_15WTR`.
- Datasheet ghi màn `4.3 inch`, độ phân giải `480x272`. UI hiện tại đang đúng `480x272`.
- IC: `T5L0 ASIC`, chạy nền tảng `DGUS II HMI`.
- Flash UI: `8 MBytes NOR Flash`, đủ nhẹ cho 5 ảnh nền hiện tại.
- Vùng biến trao đổi của T5L: `128 KBytes`. Map dưới đây dùng VP dưới `0x3000` và tránh `SPADDRESS=0x5000` trong `DWprj.hmi`.
- Giao tiếp mặc định theo datasheet: `UART2: RS232`, `115200 bps` điển hình, `N81`. Có thể dùng `UART4: RS485`, nhưng cần cấu hình OS/DGUS cho UART4 RS485 trước khi dùng.
- Với dữ liệu UI thông thường, firmware chỉ cần đọc/ghi VP theo map này bằng frame DGUS `5A A5 ... 82/83 ...`; không cần thao tác register phần cứng nội bộ của màn. Chỉ cần quan tâm system register/SP khi muốn đổi các chức năng hệ thống như brightness, RTC, page control bằng lệnh hệ thống, buzzer, cấu hình UART, v.v.
- Nếu MCU là TTL UART thì không đấu trực tiếp vào UART2 RS232; cần transceiver RS232 hoặc chuyển sang cấu hình RS485 phù hợp.

## Quy ước chung

- Trong DGUS Tool, nhập VP theo HEX. Ví dụ nhập `2000` nghĩa là `0x2000`.
- Tất cả giá trị động dùng `1 word unsigned 16-bit` trước. Nếu sau này có giá trị âm hoặc lớn hơn `65535`, mới đổi kiểu.
- Đơn vị `V`, `A`, `°C`, `mΩ`, chữ `BÌNH`, chữ `PWM ACTIVE` là nền tĩnh, không tạo VP cho các phần này.
- MCU ghi dữ liệu bằng lệnh DWIN `0x82` vào các VP bên dưới.
- Với số thập phân, MCU gửi số đã nhân scale. Ví dụ `12.65V` gửi `1265` tại VP scale `x100`.

## Nhóm VP

| Nhóm | Vùng VP | Mục đích |
|---|---:|---|
| Overview | `0x1000-0x100F` | Giá trị tổng quan và số bình cực trị |
| Voltage | `0x1101-0x1108` | Điện áp 8 bình |
| Temperature | `0x1201-0x1208` | Nhiệt độ 8 bình |
| Resistance | `0x1301-0x1308` | Nội trở 8 bình |
| Settings | `0x2000-0x2020` | Tham số người dùng chỉnh trên DWIN |

## VP hiển thị động

| Screen | Label | VP | Scale | DGUS decimal | Ví dụ MCU gửi | Hiển thị | X | Y | W | H | Màu gợi ý |
|---|---|---:|---:|---:|---:|---|---:|---:|---:|---:|---|
| Overview | Chênh lệch điện áp | `0x1000` | x100 | 2 | `13` | `0.13` | 140 | 86 | 83 | 40 | amber `0xFDE4` |
| Overview | Dòng cân bằng | `0x1001` | x10 | 1 | `20` | `2.0` | 344 | 86 | 68 | 40 | emerald `0x3693` |
| Overview | Điện áp max | `0x1002` | x100 | 2 | `1268` | `12.68` | 126 | 195 | 112 | 40 | cyan `0x269D` |
| Overview | Nhiệt độ max | `0x1003` | x10 | 1 | `330` | `33.0` | 331 | 195 | 95 | 40 | rose `0xF1EB` |
| Overview | Số bình điện áp max | `0x1004` | x1 | 0 | `3` | `3` | 125 | 248 | 12 | 12 | slate `0x9517` |
| Overview | Số bình nhiệt độ max | `0x1005` | x1 | 0 | `4` | `4` | 321 | 248 | 12 | 12 | slate `0x9517` |
| Voltage | Bình B1 | `0x1101` | x100 | 2 | `1265` | `12.65` | 94 | 116 | 75 | 27 | cyan `0x269D` |
| Voltage | Bình B2 | `0x1102` | x100 | 2 | `1263` | `12.63` | 193 | 116 | 75 | 27 | cyan `0x269D` |
| Voltage | Bình B3 | `0x1103` | x100 | 2 | `1268` | `12.68` | 292 | 116 | 75 | 27 | cyan `0x269D` |
| Voltage | Bình B4 | `0x1104` | x100 | 2 | `1255` | `12.55` | 391 | 116 | 75 | 27 | cyan `0x269D` |
| Voltage | Bình B5 | `0x1105` | x100 | 2 | `1261` | `12.61` | 94 | 211 | 75 | 27 | cyan `0x269D` |
| Voltage | Bình B6 | `0x1106` | x100 | 2 | `1264` | `12.64` | 193 | 211 | 75 | 27 | cyan `0x269D` |
| Voltage | Bình B7 | `0x1107` | x100 | 2 | `1259` | `12.59` | 292 | 211 | 75 | 27 | cyan `0x269D` |
| Voltage | Bình B8 | `0x1108` | x100 | 2 | `1262` | `12.62` | 391 | 211 | 75 | 27 | cyan `0x269D` |
| Temperature | Bình B1 | `0x1201` | x10 | 1 | `315` | `31.5` | 103 | 116 | 58 | 27 | amber `0xF4E1` |
| Temperature | Bình B2 | `0x1202` | x10 | 1 | `322` | `32.2` | 199 | 116 | 63 | 27 | amber `0xF4E1` |
| Temperature | Bình B3 | `0x1203` | x10 | 1 | `311` | `31.1` | 304 | 116 | 50 | 27 | amber `0xF4E1` |
| Temperature | Bình B4 | `0x1204` | x10 | 1 | `330` | `33.0` | 397 | 116 | 64 | 27 | amber `0xF4E1` |
| Temperature | Bình B5 | `0x1205` | x10 | 1 | `320` | `32.0` | 100 | 211 | 64 | 27 | amber `0xF4E1` |
| Temperature | Bình B6 | `0x1206` | x10 | 1 | `318` | `31.8` | 202 | 211 | 58 | 27 | amber `0xF4E1` |
| Temperature | Bình B7 | `0x1207` | x10 | 1 | `324` | `32.4` | 297 | 211 | 65 | 27 | amber `0xF4E1` |
| Temperature | Bình B8 | `0x1208` | x10 | 1 | `329` | `32.9` | 397 | 211 | 63 | 27 | amber `0xF4E1` |
| Resistance | Bình B1 | `0x1301` | x10 | 1 | `114` | `11.4` | 105 | 116 | 53 | 27 | indigo `0x847F` |
| Resistance | Bình B2 | `0x1302` | x10 | 1 | `118` | `11.8` | 205 | 116 | 52 | 27 | indigo `0x847F` |
| Resistance | Bình B3 | `0x1303` | x10 | 1 | `109` | `10.9` | 300 | 116 | 58 | 27 | indigo `0x847F` |
| Resistance | Bình B4 | `0x1304` | x10 | 1 | `125` | `12.5` | 400 | 116 | 57 | 27 | indigo `0x847F` |
| Resistance | Bình B5 | `0x1305` | x10 | 1 | `112` | `11.2` | 106 | 211 | 52 | 27 | indigo `0x847F` |
| Resistance | Bình B6 | `0x1306` | x10 | 1 | `110` | `11.0` | 204 | 211 | 53 | 27 | indigo `0x847F` |
| Resistance | Bình B7 | `0x1307` | x10 | 1 | `121` | `12.1` | 305 | 211 | 49 | 27 | indigo `0x847F` |
| Resistance | Bình B8 | `0x1308` | x10 | 1 | `116` | `11.6` | 403 | 211 | 52 | 27 | indigo `0x847F` |
| Settings | Chênh lệch điện áp | `0x2010` | x100 | 2 | `5` | `0.05` | 345 | 93 | 57 | 36 | amber `0xFDE4` |
| Settings | Dòng cân bằng | `0x2000` | x10 | 1 | `20` | `2.0` | 354 | 156 | 41 | 36 | emerald `0x3693` |
| Settings | Bảo vệ quá nhiệt | `0x2020` | x1 | 0 | `55` | `55` | 358 | 220 | 32 | 36 | rose `0xF1EB` |

## Touch map

Các nút menu bên trái nên tạo giống nhau trên cả 5 page, kiểu `Page Switch`.

| Touch | Page đích | X | Y | W | H |
|---|---:|---:|---:|---:|---:|
| Tổng quan | 1 | 4 | 4 | 71 | 50 |
| Điện áp | 2 | 4 | 58 | 71 | 50 |
| Nhiệt độ | 3 | 4 | 111 | 71 | 50 |
| Nội trở | 4 | 4 | 165 | 71 | 50 |
| Cài đặt | 5 | 4 | 218 | 71 | 50 |

Các vùng nhập ở màn Cài đặt nên dùng touch input hoặc data input gắn cùng VP hiển thị.

| Setting | VP | Min | Max | X | Y | W | H |
|---|---:|---:|---:|---:|---:|---:|---:|
| Chênh lệch điện áp | `0x2010` | `0.01V` | `0.20V` | 318 | 91 | 112 | 42 |
| Dòng cân bằng | `0x2000` | `0.5A` | `2.0A` | 318 | 154 | 112 | 42 |
| Bảo vệ quá nhiệt | `0x2020` | `35°C` | `75°C` | 318 | 217 | 112 | 42 |

## Gợi ý cập nhật từ MCU

Khi refresh UI, MCU có thể ghi theo nhóm để giảm số frame:

- Overview: ghi `0x1000` với 6 word liên tiếp.
- Voltage: ghi `0x1101` với 8 word liên tiếp.
- Temperature: ghi `0x1201` với 8 word liên tiếp.
- Resistance: ghi `0x1301` với 8 word liên tiếp.
- Settings: MCU nên đọc/poll các VP `0x2000`, `0x2010`, `0x2020` sau khi người dùng chỉnh. Nếu muốn báo tức thời, cần cấu hình touch upload trong DGUS Tool.

Ví dụ frame ghi 2 word từ MCU vào VP `0x1000`:

```text
5A A5 07 82 10 00 00 0D 00 14
```

Nghĩa là:

- `0x1000 = 13` -> `0.13V`
- `0x1001 = 20` -> `2.0A`