# Đẩy dữ liệu chấm công lên Google Sheets

ESP32-S3 gửi mỗi lần điểm danh tới một **Google Apps Script web app**. Script này ghi một dòng mới vào bảng tính của bạn. Bạn xem bảng tính từ bất kỳ đâu, không cần mở máy tính hay trang web của thiết bị.

Giờ ghi trong bảng do **Google đóng dấu**, nên thiết bị không cần đồng hồ thời gian thực. Nếu thiết bị mất mạng một lúc, bản ghi được xếp hàng và gửi lại khi có mạng, kèm thời gian đã chờ để giờ vẫn đúng.

## Tạo bảng tính và script (làm một lần, khoảng 5 phút)

1. Vào Google Drive, tạo **Google Sheets** mới, đặt tên ví dụ "Cham cong".
2. Vào **File > Settings (Cài đặt)** và đặt múi giờ (Time zone) là **(GMT+07:00) Ho Chi Minh** để cột Giờ đúng.
3. Vào **Extensions (Tiện ích) > Apps Script**. Xoá hết code mẫu, dán toàn bộ nội dung file `Code.gs` vào.
4. Sửa dòng `const TOKEN = "doi-chuoi-bi-mat-nay";` thành một chuỗi bí mật do bạn tự đặt (chữ và số, không dấu, không dấu ngoặc kép bên trong). Bấm biểu tượng lưu.
5. Bấm **Deploy (Triển khai) > New deployment (Tạo bản triển khai mới)**:
   - Bấm biểu tượng bánh răng, chọn loại **Web app**.
   - **Execute as (Thực thi với tư cách):** Me (Tôi).
   - **Who has access (Ai có quyền truy cập):** **Anyone (Bất kỳ ai)**.
   - Bấm Deploy, đồng ý các quyền Google yêu cầu (lần đầu sẽ có cảnh báo "chưa xác minh", chọn Advanced rồi Go to ... để tiếp tục, vì script này là của chính bạn).
6. Copy **Web app URL** (dạng `https://script.google.com/macros/s/.../exec`).
7. Kiểm tra: mở URL đó trên trình duyệt, thấy dòng "Máy chủ điểm danh đang chạy." là đúng.

## Cấu hình trong firmware

Mở `firmware/main/app_config.hpp` và sửa:

```cpp
inline constexpr const char *WIFI_SSID = "ten-wifi-cua-ban";      // bắt buộc có Internet
inline constexpr const char *WIFI_PASSWORD = "mat-khau-wifi";

constexpr bool SHEETS_ENABLE = true;
inline constexpr const char *SHEETS_URL = "https://script.google.com/macros/s/.../exec";
inline constexpr const char *SHEETS_TOKEN = "chuoi-bi-mat-ban-da-dat";   // trùng TOKEN trong Code.gs
inline constexpr const char *DEVICE_NAME = "cong-chinh";
```

Build và nạp lại. Khi có điểm danh, log của ESP32-S3 sẽ hiện `sent: DIEM_DANH Nguyen_Van_A (HTTP 302)` và bảng tính có thêm một dòng.

## Cột trong bảng tính

| Cột | Ý nghĩa |
|---|---|
| Thời gian, Ngày, Giờ | Thời điểm điểm danh (giờ Google, theo múi giờ của bảng tính) |
| Họ tên | Tên người, đúng như trong dataset |
| Kết quả | `DIEM_DANH` (Arduino xác nhận), `TU_CHOI` (từ chối), `NHAN_DIEN_MAT` (chỉ nhận ra mặt, nếu bật `SHEETS_LOG_FACE_ONLY`) |
| Độ giống (%) | Độ giống khuôn mặt lúc nhận diện |
| Cách xác thực / ghi chú | `FACE+RFID`, `FACE`, `RFID`, hoặc lý do từ chối |
| Thiết bị | Giá trị `DEVICE_NAME` |

## Lưu ý

- **Phải dùng WiFi có Internet.** Chế độ bo tự phát WiFi (`WIFI_SSID` để trống) không ra được Internet nên không gửi được.
- Bất kỳ ai biết **URL và TOKEN** đều ghi được dữ liệu vào bảng của bạn. Đừng chia sẻ hai thông tin này và đừng đưa lên GitHub công khai.
- Mỗi lần sửa `Code.gs`, phải **Deploy > Manage deployments > Edit > New version** thì thay đổi mới có hiệu lực.
- Dữ liệu chờ gửi nằm trong RAM của ESP32-S3 (tối đa 24 bản ghi). Mất điện hoặc mất mạng quá lâu thì các bản ghi đó mất.
- Cùng một người điểm danh nhiều lần trong ngày sẽ có nhiều dòng. Muốn lấy lần vào đầu tiên mỗi ngày, dùng bảng tổng hợp (Pivot table) hoặc hàm lọc trong Sheets trên cột Ngày và Họ tên.
