#pragma once
// ============================================================================
//  CẤU HÌNH CHÍNH CỦA ĐỒ ÁN: sửa các giá trị ở đây rồi build và nạp lại.
//  (Chân camera, chân màn hình TFT, chân UART vẫn chỉnh trong `idf.py menuconfig`.)
// ============================================================================
namespace app_cfg {

// ---------------------------------------------------------------- Nhận diện
// Ngưỡng độ giống (cosine, 0.0 - 1.0). Từ ngưỡng này trở lên mới coi là "đúng người".
//   - Người lạ bị nhận nhầm  -> TĂNG (ví dụ 0.55, 0.60)
//   - Người quen bị báo "Người lạ" -> GIẢM (ví dụ 0.45, 0.40) hoặc thêm ảnh cho người đó
// 0.50 là giá trị mặc định của Espressif cho mô hình này; cần chỉnh theo dữ liệu thật.
// Thanh trượt trên trang web và lệnh `thr` chỉ đổi tạm thời; khởi động lại sẽ về giá trị này.
constexpr float SIM_THRESHOLD = 0.50f;

// Số khung hình liên tiếp phải cùng một người thì mới chấp nhận (chống nhầm).
constexpr int CONFIRM_FRAMES = 3;

// Không báo lại cùng một người trong khoảng thời gian này (mili-giây).
constexpr int COOLDOWN_MS = 10000;

// Số mẫu mặc định khi đăng ký bằng camera.
constexpr int ENROLL_SAMPLES = 5;

// ----------------------------------------------------------------- Giao diện web
constexpr bool WEB_ENABLE = true; // bật WiFi + trang web xem camera / upload dataset

// --------------------------------------------------------------------- WiFi
// Điền WIFI_SSID để bo vào WiFi có Internet (BẮT BUỘC nếu dùng Google Sheets).
// Để trống "" thì bo tự phát WiFi riêng (AP_SSID) và KHÔNG có Internet.
// Chỉ dùng WiFi 2.4 GHz.
inline constexpr const char *WIFI_SSID = "Bống";
inline constexpr const char *WIFI_PASSWORD = "57575757";
inline constexpr const char *AP_SSID = "FaceCam";
inline constexpr const char *AP_PASSWORD = "12345678"; // từ 8 ký tự, rỗng = WiFi mở

// Đồng hồ thật lấy từ Internet (cần WIFI_SSID có mạng). Hiện ngày giờ trên màn hình TFT.
inline constexpr const char *NTP_SERVER = "pool.ntp.org";
inline constexpr const char *TIMEZONE = "ICT-7"; // Việt Nam, UTC+7

// ------------------------------------------------------------ Google Sheets
// Xem hướng dẫn tạo SHEETS_URL trong thư mục google_sheets/ (file Code.gs và README).
constexpr bool SHEETS_ENABLE = false;
inline constexpr const char *SHEETS_URL = "https://script.google.com/macros/s/DAN_ID_CUA_BAN_VAO_DAY/exec";
inline constexpr const char *SHEETS_TOKEN = "doi-chuoi-bi-mat-nay"; // phải TRÙNG với TOKEN trong Code.gs
inline constexpr const char *DEVICE_NAME = "cong-chinh";           // tên thiết bị, ghi vào bảng tính

// true : ghi cả lần nhận diện mặt (dù chưa quẹt thẻ) với trạng thái NHAN_DIEN_MAT
// false: chỉ ghi kết quả cuối do Arduino xác nhận (DIEM_DANH / TU_CHOI)
constexpr bool SHEETS_LOG_FACE_ONLY = false;

// ---------------------------------------------------------------- Màn hình TFT
constexpr bool TFT_SHOW_IP = true;       // hiện địa chỉ trang web ở góc trên màn hình
constexpr int TFT_RESULT_SHOW_MS = 3000; // thời gian hiện thông báo ĐIỂM DANH / TỪ CHỐI

} // namespace app_cfg
