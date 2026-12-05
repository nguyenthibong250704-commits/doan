# Điểm danh khuôn mặt + RFID chạy trên ESP32-S3 (Cách A: embedding)

```
Camera (quay liên tục) ─► ESP32-S3 ─► phát hiện mặt + 5 landmark ─► căn chỉnh ─► MobileFaceNet (INT8) ─► vector 512 chiều (L2)
                                                                                                          │
                                       so khớp cosine với dataset trong flash ◄───────────────────────────┘
                                                   │ (3 khung liên tiếp cùng người)
                                                   ▼  UART  "F,<tên>,<độ giống>"
Module RFID ─► Arduino ─► so UID với danh sách ─► (mặt + thẻ cùng một người) ─► Điểm danh OK / từ chối

Trình duyệt ◄─ WiFi ─► ESP32-S3: xem camera trực tiếp + khung mặt, upload dataset, chỉnh ngưỡng
```

Không có phần nào chạy trên PC. Việc huấn luyện đã được Espressif làm sẵn cho hai mô hình dùng ở đây.

## Cấu trúc

| Đường dẫn | Chức năng |
|---|---|
| `firmware/main/camera.*` | Khởi tạo camera (esp32-camera), RGB565 320×240 |
| `firmware/main/frame_hub.*` | Một task giữ camera chạy liên tục; chia khung hình cho nhận diện và cho luồng xem |
| `firmware/main/face_engine.*` | Phát hiện mặt và trích embedding (MobileFaceNet). Chỉ file này cần sửa nếu đổi bộ phát hiện |
| `firmware/main/face_store.*` | Dataset embedding trong PSRAM, lưu vào flash (`/storage/faces.bin`), so khớp cosine |
| `firmware/main/wifi.*`, `web_view.*`, `web/index.html` | WiFi, web server, trang giao diện (HTML nằm trong firmware, sửa được) |
| `firmware/main/status.*` | Trạng thái thời gian thực cho trang web |
| `firmware/main/link.*` | UART tới Arduino |
| `firmware/main/app_config.hpp` | **Ngưỡng nhận diện và mọi tham số chính nằm trong code** (ngưỡng, số khung xác nhận, WiFi, Google Sheets) |
| `firmware/main/tft.*`, `gfx.*`, `font8x16.inc` | Màn hình TFT: hình camera, khung mặt, tên, độ giống, kết quả điểm danh |
| `firmware/main/sdcard.*` | Ghi attendance.csv và ảnh điểm danh lên thẻ nhớ |
| `firmware/main/sheets.*` | Gửi bản ghi điểm danh lên Google Sheets qua HTTPS, có hàng đợi và gửi lại |
| `google_sheets/Code.gs` | Script dán vào Google Apps Script (xem `google_sheets/README.md`) |
| `firmware/main/app_main.cpp` | Vòng nhận diện, bỏ phiếu nhiều khung, lệnh console |
| `arduino_rfid/arduino_rfid.ino` | Đọc RC522, so UID, xác thực kép mặt + thẻ, LED/còi |

## Build và nạp

Cần ESP-IDF từ 5.4 trở lên. Dùng đường dẫn project không dấu, không dấu cách.

```
cd firmware
idf.py set-target esp32s3
idf.py menuconfig        # menu "Attendance (face + RFID)": chân camera, chân UART, màn hình TFT
idf.py build
idf.py -p COM5 flash monitor
```

Ngưỡng, WiFi, Google Sheets: sửa trực tiếp trong `firmware/main/app_config.hpp`, không qua menuconfig.

Nếu bạn từng build bản cũ: xoá file `firmware/sdkconfig` rồi `idf.py fullclean` để nhận cấu hình mới (`sdkconfig.defaults` đã đổi, flash 16 MB).

Lần build đầu, trình quản lý component sẽ tải `esp-dl`, `human_face_detect`, `human_face_recognition`, `esp32-camera` (cần internet).

## Giao diện web: xem trực tiếp và upload dataset

**Kết nối WiFi** (sửa `WIFI_SSID`, `WIFI_PASSWORD` trong `app_config.hpp`):
- Điền `WiFi network to join` và mật khẩu để bo vào WiFi nhà/lớp. Địa chỉ IP in ra trong log: `Open in your browser: http://192.168.x.x/`.
- Để trống tên WiFi thì bo tự phát WiFi `FaceCam` (mật khẩu `12345678`). Nối điện thoại hoặc laptop vào đó rồi mở `http://192.168.4.1/`.
- Chỉ dùng WiFi 2.4 GHz.

**Trên trang web** (chỉ dùng để đăng ký dữ liệu, không có camera trực tiếp):
- **Dữ liệu đã đăng ký:** danh sách người và số mẫu, nút xoá từng người hoặc xoá hết.
- **Thêm người mới:** nhập họ tên (có dấu, có dấu cách đều được; dấu cách được đổi thành `_`), chọn 3 đến 10 ảnh rõ mặt rồi bấm Tải lên. Hoặc chọn cả thư mục dataset, mỗi người một thư mục con.
- Ảnh được thu nhỏ trên trình duyệt, thiết bị chỉ lưu đặc trưng khuôn mặt (embedding), không lưu ảnh.
- Tên trong bảng `CARDS` của sketch Arduino phải trùng đúng tên đã đăng ký (kể cả dấu `_`).
- Ngoài ra còn `/photos` và `/log.csv` để xem ảnh điểm danh và tải CSV từ thẻ nhớ (gõ trực tiếp vào địa chỉ).

**Trên màn hình TFT:** khi nhận ra khuôn mặt, ô HO TEN hiện tên, ô ảnh hiện ảnh chụp người đó và ô THOI GIAN hiện giờ. Khi Arduino xác nhận thẻ RFID thì ô THE RFID hiện mã thẻ và có khung xanh DIEM DANH.

## Lệnh console (tuỳ chọn, trong `idf.py monitor`)

```
face> enroll Nguyen_Van_A        # chụp 5 mẫu từ camera
face> list
face> delete Nguyen_Van_A
face> clear
face> thr 55
```

## Ngưỡng nhận diện (trong code)

Mở `firmware/main/app_config.hpp`:

| Tham số | Mặc định | Ý nghĩa |
|---|---|---|
| `SIM_THRESHOLD` | 0.50 | Độ giống cosine tối thiểu để coi là đúng người. Tăng (0.55 đến 0.65) thì ít nhận nhầm nhưng dễ bỏ sót; giảm thì ngược lại |
| `CONFIRM_FRAMES` | 3 | Số khung liên tiếp cùng một người mới gửi sang Arduino |
| `COOLDOWN_MS` | 10000 | Thời gian chờ giữa hai lần gửi cho cùng một người |
| `ENROLL_SAMPLES` | 5 | Số mẫu khi đăng ký bằng lệnh console |

Sửa xong build và nạp lại. Lệnh `thr` trong monitor chỉ đổi tạm thời.

## Màn hình TFT (2.8" ILI9341 240×320, mặc định)

Sơ đồ nối đầy đủ nằm ở đầu file `firmware/main/pins.hpp`. Bo: ESP32-S3 N16R8 (16 MB flash, PSRAM octal 8 MB).

| Chân trên module TFT | Nối vào ESP32-S3 |
|---|---|
| VCC | **5V** (module có IC ổn áp 3.3V; để nguyên mối hàn J1 hở. Nếu cấp 3V3 thì phải hàn nối J1) |
| GND | GND |
| CS | GPIO 14 |
| RESET | GPIO 42 |
| DC | GPIO 48 |
| SDI (MOSI) | GPIO 47 |
| SCK | GPIO 21 |
| LED (đèn nền) | GPIO 41 (hoặc nối thẳng 3V3) |
| SDO (MISO) | không nối |
| T_CLK, T_CS, T_DIN, T_DO, T_IRQ | không nối (cảm ứng không dùng) |
| SD_SCK, SD_MISO, SD_MOSI, SD_CS | không nối (thẻ nhớ không dùng) |

Chân GPIO 26 đến 37 bị flash và PSRAM chiếm trên N16R8, không dùng được. Tránh thêm GPIO 0, 3, 45, 46 (chân khởi động) và 19, 20 (USB). Camera OV3660 dùng các chân 4 đến 18 theo bố cục bo Freenove ESP32-S3 WROOM CAM; nếu bo camera của bạn khác thì sửa trong menuconfig, mục Camera pins, và báo tôi chân thật để tránh trùng với TFT.

Màn hình hiện hình camera, khung mặt, tên, độ giống và thông báo **DIEM DANH** (xanh) hoặc **TU CHOI** (đỏ). Tên tiếng Việt bị bỏ dấu vì font chỉ có ASCII. Driver ILI9341 cần component `espressif/esp_lcd_ili9341`, đã khai báo sẵn trong `idf_component.yml` và tự tải khi build.

Nếu hình ngược, lật hoặc sai màu: `idf.py menuconfig` > Attendance > TFT, đổi Mirror X, Mirror Y, Swap XY, Invert, BGR. Thường chỉ cần đổi 1 đến 2 tuỳ chọn.

## Lấy địa chỉ trang web và xem dữ liệu trên Google Sheets

1. Điền `WIFI_SSID`, `WIFI_PASSWORD` (WiFi 2.4 GHz có Internet) trong `firmware/main/app_config.hpp`, build và nạp.
2. Mở theo dõi: `idf.py -p COM5 monitor` (đổi COM5 theo máy). Sau khi nối WiFi, log in dòng `Open in your browser:  http://192.168.x.x/`. Địa chỉ này cũng hiện ở góc dưới bên phải màn hình TFT.
3. Quên địa chỉ: trong `monitor` gõ lệnh `ip`. Mở địa chỉ đó trên điện thoại hoặc máy tính **cùng WiFi**.
4. Để trống `WIFI_SSID` thì bo tự phát WiFi `FaceCam` (mật khẩu `12345678`); nối vào rồi mở `http://192.168.4.1/`. Chế độ này không có Internet nên không gửi được lên Google Sheets và TFT không có giờ.
5. Thử Google Sheets: đặt `SHEETS_ENABLE = true`, điền `SHEETS_URL`, `SHEETS_TOKEN`, nạp lại, trong `monitor` gõ `sheet`. Log hiện `sent: ... (HTTP 200/302)` và sheet có thêm dòng `Test_ESP32` ở tab **ChamCong**. Nếu không thấy, vào Apps Script > Executions (Lượt thực thi) để xem lỗi.

## Thẻ nhớ microSD (khe SD_MMC trên bo)

Cắm thẻ vào khe trên bo (định dạng **FAT32**; thẻ 32 GB thường đã là FAT32; thẻ exFAT sẽ không đọc được). Chân SD: CLK 39, CMD 38, D0 40 (chế độ 1 dây), đổi trong `firmware/main/pins.hpp` nếu bo khác.

Mỗi lần Arduino xác nhận điểm danh, hoặc từ chối:
- `/sdcard/attendance.csv`: thêm một dòng (giờ, tên, kết quả, độ giống, cách xác thực, UID thẻ, tên file ảnh, thiết bị). Mở bằng Excel, tiếng Việt hiển thị đúng.
- `/sdcard/photos/<ngày_giờ>_<tên>.jpg`: ảnh camera lúc điểm danh (chỉ khi được chấp nhận).

Xem trên web: `http://<IP>/photos` (ảnh mới nhất) và `http://<IP>/log.csv` (tải file CSV). Có link ngay trên trang chính. Không có thẻ thì mọi thứ khác vẫn chạy bình thường; log ghi `no usable SD card`. Chưa có WiFi/Internet thì cột giờ ghi dạng `uptime 123s`.

Ghi dữ liệu xong mỗi dòng đều đóng file, nên cúp điện giữa chừng không hỏng file. Muốn rút thẻ để đọc trên máy tính thì tắt nguồn bo trước.

## Google Sheets

Xem `google_sheets/README.md`. Tóm tắt: dán `Code.gs` vào Apps Script, deploy dạng Web app, điền `SHEETS_ENABLE`, `SHEETS_URL`, `SHEETS_TOKEN` trong `app_config.hpp`. Cần WiFi có Internet.

## Đấu nối

- **Camera:** mặc định theo bố cục chân của bo Freenove ESP32-S3 WROOM CAM (cũng dùng được cho camera OV3660). Bo khác thì sửa trong menuconfig.
- **ESP32-S3 ↔ Arduino:** TX (GPIO1) → D2, RX (GPIO2) ← D3, chung GND. Chân D3 của Arduino là 5V nên phải qua cầu chia áp (ví dụ 1k/2k) trước khi vào RX của ESP32-S3.
- **RC522:** SDA→D10, SCK→D13, MOSI→D11, MISO→D12, RST→D9, **3.3V** (không cấp 5V).
- LED xanh D6, LED đỏ D7, còi D8.

## Giao thức UART (9600 baud, mỗi dòng kết thúc bằng `\n`)

- ESP32-S3 → Arduino: `F,<tên>,<độ giống 0-100>`
- Arduino → ESP32-S3: `R,OK,<tên>,<FACE|RFID|FACE+RFID>` hoặc `R,DENY,<lý do>`

Trong sketch Arduino, `DUAL_AUTH = true` yêu cầu mặt và thẻ cùng một người trong vòng 10 giây. Đặt `false` để chỉ cần một trong hai. Tên trong bảng `CARDS` phải trùng tên trong dataset.

## Về YOLO: điều đã kiểm tra trong mã nguồn ESP-DL

Mặc định firmware dùng bộ phát hiện **MSR+MNP** của Espressif, không phải YOLO. Lý do:

1. Mạng trích đặc trưng MobileFaceNet của ESP-DL **căn chỉnh mặt bằng 5 điểm landmark** và dừng chương trình (`assert(landmarks.size() == 10)`) nếu không có.
2. Mô hình YOLO phát hiện mặt có sẵn (`ESPDET_PICO_224_224_FACE`, dựa trên YOLO11) **chỉ trả hộp bao, không có landmark**, nên chưa nối thẳng vào bước trích đặc trưng được.
3. Bộ hậu xử lý YOLO11-pose của ESP-DL **cố định 17 keypoint (COCO)**. Mô hình YOLO tự huấn luyện với 5 landmark cần sửa số keypoint từ 17 thành 5 trong `dl_pose_yolo11_postprocessor.cpp`.

Muốn YOLO thật sự: huấn luyện `yolo11n-pose` với 5 keypoint trên PC, lượng tử hoá bằng ESP-PPQ ra file `.espdl`, sửa hậu xử lý, rồi thay phần phát hiện trong `face_engine.cpp`. Phần còn lại giữ nguyên.

## Đã kiểm tra và chưa kiểm tra

**Đã kiểm tra:**
- Tên hàm, kiểu dữ liệu so với mã nguồn ESP-DL, `esp32-camera`, `esp_console`, `esp_http_server` của ESP-IDF.
- Logic cơ sở dữ liệu khuôn mặt, chuẩn hoá tên và JSON trạng thái: biên dịch và chạy trên máy tính với các lệnh giả lập.
- Trang web đăng ký (bản trước khi rút gọn) đã chạy thử trong Chromium với máy chủ giả lập; **bản rút gọn hiện tại chưa chạy thử**.

**Chưa kiểm tra, cần thử trên bo thật:**
- **Chưa biên dịch bằng ESP-IDF** và chưa chạy trên phần cứng, nên có thể còn lỗi biên dịch nhỏ.
- Chân camera và chế độ PSRAM (`OCT` hoặc `QUAD`) tuỳ bo của bạn.
- Thứ tự byte RGB565: nếu hình stream bị lệch màu hoặc nhận diện kém, tắt `ATT_CAM_RGB565_BIG_ENDIAN`.
- Tốc độ: README của Espressif ghi MSR khoảng 31 ms, MNP khoảng 5 ms, MobileFaceNet khoảng 247 ms trên ESP32-S3 (khoảng 3 khung hình/giây). Nén JPEG và WiFi sẽ tốn thêm CPU; giảm `ATT_STREAM_FPS` nếu nhận diện chậm khi đang mở trang. Chưa đo trên hệ thống này.
- **TFT và Google Sheets chưa chạy thử trên phần cứng**: phần vẽ chữ/hình đã kiểm tra trên máy tính, phần SPI/HTTPS chưa. TLS dùng nhiều RAM, nếu log báo thiếu bộ nhớ khi gửi thì giảm `SHEETS_LOG_FACE_ONLY` hoặc tắt luồng xem web khi gửi.
- Ngưỡng 0.50 là mặc định của Espressif, cần chỉnh theo dữ liệu thật.
- Chưa có đồng hồ thời gian thực nên log và danh sách điểm danh chỉ có "x giây trước".
- Chưa chống giả mạo bằng ảnh in hoặc ảnh trên điện thoại. Chế độ mặt + thẻ giảm rủi ro này.
