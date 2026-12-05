#pragma once
// ============================================================================
//  SO DO CHAN (PIN MAP) - ESP32-S3 N16R8 + camera OV3660 + TFT 2.8" ILI9341
//  Sua o day neu day noi khac. Moi so la so GPIO in tren bo ESP32-S3.
//
//  GPIO KHONG DUOC DUNG tren N16R8 (flash + PSRAM octal chiem san):
//     26..32 (flash), 33..37 (PSRAM octal). Tranh them: 0, 3, 45, 46 (strapping),
//     19, 20 (USB).
//
//  ---------------------------------------------------------------------------
//  TFT 2.8" ILI9341 (dung 8 day)          ESP32-S3
//  ---------------------------------------------------------------------------
//     VCC  ------------------------------  5V   (module co IC on ap 3.3V; de J1 ho)
//     GND  ------------------------------  GND
//     CS   ------------------------------  GPIO 14
//     RESET ----------------------------   GPIO 42
//     DC   ------------------------------  GPIO 48
//     SDI(MOSI) -------------------------  GPIO 47
//     SCK  ------------------------------  GPIO 21
//     LED  ------------------------------  GPIO 41   (den nen; hoac noi thang 3V3)
//     SDO(MISO) -------------------------  KHONG NOI (chi ve hinh, khong doc ve)
//     T_CLK T_CS T_DIN T_DO T_IRQ --------  KHONG NOI (cam ung khong dung)
//     SD_SCK SD_MISO SD_MOSI SD_CS -------  KHONG NOI (the nho khong dung)
//
//  ---------------------------------------------------------------------------
//  The SD card slot ON THE BOARD (SD_MMC, 1-bit mode) - nothing to wire:
//     CLK GPIO 39, CMD GPIO 38, D0 GPIO 40      (Freenove-style layout)
//     Card must be FAT32 (a 32 GB card is usually formatted FAT32 already).
//     If your board uses other pins, change the three SD_* numbers below.
//
//  ---------------------------------------------------------------------------
//  Camera OV3660 (cac chan nay co san tren bo, KHONG noi them day)
//  Mac dinh theo bo Freenove ESP32-S3 WROOM CAM / ESP32-S3-EYE-style.
//  Bo khac: doi trong  idf.py menuconfig > Camera pins.
//     XCLK 15, SIOD 4, SIOC 5, VSYNC 6, HREF 7, PCLK 13
//     D0 11, D1 9, D2 8, D3 10, D4 12, D5 18, D6 17, D7 16
//
//  ---------------------------------------------------------------------------
//  Arduino Nano da duoc loai bo. GPIO1/2 duoc tai su dung cho MFRC522.
//  MFRC522 dung chung SPI2_HOST voi TFT; CS rieng GPIO1, MISO GPIO2.
//  RST cua MFRC522 noi 3V3; khong dung GPIO reset.
// ============================================================================
namespace pins {
inline constexpr int TFT_SCLK = 21;
inline constexpr int TFT_MOSI = 47;
inline constexpr int TFT_CS = 14;
inline constexpr int TFT_DC = 48;
inline constexpr int TFT_RST = 42;   // -1 neu RESET noi thang 3V3
inline constexpr int TFT_BL = 41;    // -1 neu LED noi thang 3V3
inline constexpr int SD_CLK = 39;
inline constexpr int SD_CMD = 38;
inline constexpr int SD_D0 = 40;

// MFRC522 shares SPI2_HOST with ILI9341. TFT has its own CS (GPIO14).
// GPIO1/2 are released after removing the old UART-to-Arduino connection.
inline constexpr int RFID_CS = 1;
inline constexpr int RFID_MISO = 2;
// MFRC522 RST is tied to 3V3 to avoid consuming another GPIO.
}  // namespace pins
