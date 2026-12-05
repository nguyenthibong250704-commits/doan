#pragma once
#include <string>

// Sends attendance records to a Google Sheet through a Google Apps Script web app
// (see google_sheets/). Records are queued, so a short Internet outage does not lose them.
void sheets_start();

// result: "DIEM_DANH", "TU_CHOI" or "NHAN_DIEN_MAT". sim = face similarity in percent (-1 if unknown).
// The time is stamped by Google when the record arrives, corrected by how long the record waited in the queue.
void sheets_log(const std::string &name, const std::string &result, int sim, const std::string &detail);
