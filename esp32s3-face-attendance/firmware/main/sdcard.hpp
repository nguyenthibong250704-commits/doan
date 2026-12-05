#pragma once
#include <string>

// microSD card on the board's SD_MMC slot (1-bit mode, pins in pins.hpp).
//   /sdcard/attendance.csv        one row per attendance / refusal
//   /sdcard/photos/<time>_<name>.jpg   camera picture taken at the moment of attendance
// Works without a card too: everything is simply skipped.
void sd_start();
bool sd_ok();

// Queue one record (written by a background task, never blocks recognition).
// result: "DIEM_DANH" / "TU_CHOI". photo=true also saves a JPEG of the current camera frame.
void sd_log(const std::string &name, const std::string &result, int sim, const std::string &detail,
            const std::string &uid, bool photo);
