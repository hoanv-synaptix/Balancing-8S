# DWIN export thử nghiệm

Thư mục này chứa ảnh nền tĩnh `480x272` xuất từ `UI/index.html` để thử đưa vào DWIN DGUS/T5L.

Các ảnh trong thư mục này chỉ chứa thành phần tĩnh: logo, menu, khung, nhãn và đơn vị. Các số đo, trạng thái động và giá trị cài đặt mẫu đã được ẩn khi export để sau này đặt VP control chồng lên trong DGUS.

## File ảnh

- `01-overview.png`: màn Tổng quan
- `02-voltage.png`: màn Điện áp
- `03-temperature.png`: màn Nhiệt độ
- `04-resistance.png`: màn Nội trở
- `05-settings.png`: màn Thiết lập tham số

Tất cả ảnh đã kiểm tra đúng kích thước `480x272`.

## Cách thử trên DWIN/DGUS

1. Tạo project DGUS mới với độ phân giải `480x272`.
2. Import các PNG này vào thư viện ảnh/background của DGUS.
3. Tạo 5 page tương ứng 5 ảnh nền.
4. Tạo touch area cho menu trái để nhảy page.
5. Đặt các control VP/Text/Numeric Display chồng lên vùng trống của từng ảnh.

## Nên để tĩnh trong ảnh nền

- Logo/header
- Menu trái
- Khung ô/card
- Nhãn: Chênh lệch ΔV, Dòng cân bằng, Điện áp Max, Nhiệt độ Max
- Đơn vị: V, A, °C, mΩ
- Tên tham số và dải cài đặt

## Nên dùng VP động

- Tổng quan: delta V, dòng cân bằng, trạng thái cân bằng, điện áp max, nhiệt độ max, bình max áp, bình max nhiệt
- Điện áp: 8 giá trị điện áp
- Nhiệt độ: 8 giá trị nhiệt độ
- Nội trở: 8 giá trị nội trở
- Cài đặt: 3 giá trị thiết lập

## Export lại sau khi sửa HTML

Chạy từ thư mục gốc project:

```powershell
powershell -ExecutionPolicy Bypass -File UI\export-dwin.ps1
```

Script sẽ xuất lại 5 ảnh nền tĩnh vào thư mục này.
