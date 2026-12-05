/**
 * Nhận bản ghi điểm danh từ ESP32-S3 và thêm vào Google Sheet.
 * Dán toàn bộ file này vào Extensions > Apps Script của bảng tính, sửa TOKEN,
 * rồi Deploy > New deployment > Web app (xem README.md cùng thư mục).
 */

// Chuỗi bí mật. PHẢI TRÙNG với SHEETS_TOKEN trong firmware/main/app_config.hpp.
const TOKEN = "doi-chuoi-bi-mat-nay";

// Tên sheet (tab) chứa dữ liệu. Tự tạo nếu chưa có.
const SHEET_NAME = "ChamCong";

function doPost(e) {
  const lock = LockService.getScriptLock();
  try {
    const d = JSON.parse(e.postData.contents);
    if (d.token !== TOKEN) {
      return reply_({ ok: false, error: "sai token" });
    }

    lock.waitLock(10000); // nhiều bản ghi đến cùng lúc thì xếp hàng, không ghi đè nhau

    const ss = SpreadsheetApp.getActiveSpreadsheet();
    let sh = ss.getSheetByName(SHEET_NAME);
    if (!sh) sh = ss.insertSheet(SHEET_NAME);
    if (sh.getLastRow() === 0) {
      sh.appendRow(["Thời gian", "Ngày", "Giờ", "Họ tên", "Kết quả", "Độ giống (%)", "Cách xác thực / ghi chú", "Thiết bị"]);
      sh.setFrozenRows(1);
    }

    // Giờ do Google đóng dấu, trừ đi thời gian bản ghi nằm chờ trong ESP32 (age_s) nếu bị mất mạng.
    const when = new Date(Date.now() - (Number(d.age_s) || 0) * 1000);
    const tz = ss.getSpreadsheetTimeZone();
    sh.appendRow([
      when,
      Utilities.formatDate(when, tz, "yyyy-MM-dd"),
      Utilities.formatDate(when, tz, "HH:mm:ss"),
      String(d.name || ""),
      String(d.result || ""),
      d.sim >= 0 ? Number(d.sim) : "",
      String(d.detail || ""),
      String(d.device || ""),
    ]);
    return reply_({ ok: true });
  } catch (err) {
    return reply_({ ok: false, error: String(err) });
  } finally {
    try { lock.releaseLock(); } catch (e2) {}
  }
}

// Mở địa chỉ Web app trên trình duyệt sẽ thấy dòng này: dùng để kiểm tra đã deploy đúng chưa.
function doGet() {
  return ContentService.createTextOutput("Máy chủ điểm danh đang chạy.");
}

function reply_(obj) {
  return ContentService.createTextOutput(JSON.stringify(obj)).setMimeType(ContentService.MimeType.JSON);
}
