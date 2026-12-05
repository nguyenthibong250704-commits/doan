#pragma once
#include <string>
#include <functional>

using rfid_result_cb_t = std::function<void(bool ok, const std::string &name,
                                             const std::string &uid, const std::string &reason)>;

// Must be called after sd_start() and tft_start(); uses the TFT's initialized SPI2 bus.
bool rfid_init();
void rfid_set_result_cb(rfid_result_cb_t cb);

// Face and card must belong to the same registered person and arrive within 10 seconds.
void rfid_face_seen(const std::string &name, int similarity_pct);

// Web enrollment: arm reader for a person, then present one card.
bool rfid_arm(const std::string &name);
void rfid_cancel_arm();
bool rfid_arm_status(bool &done, std::string &name, std::string &uid, std::string &error);
std::string rfid_uid_for(const std::string &name);
void rfid_unbind_person(const std::string &name);
void rfid_clear_all();
