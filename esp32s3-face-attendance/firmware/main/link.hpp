#pragma once
#include <string>

// Text protocol to the Arduino (one line per message, '\n' terminated):
//   ESP32-S3 -> Arduino : F,<name>,<similarity 0-100>
//   Arduino  -> ESP32-S3: R,OK,<name>,<FACE|RFID|FACE+RFID>[,<card uid>]   attendance granted
//                         R,DENY,<reason>                      attendance refused
void link_init();
void link_send_face(const std::string &name, int similarity_pct);

// Called from the link task for every R,... line from the Arduino.
// OK  : a = name,   b = how it was granted, c = RFID card UID ("" if none)
// DENY: a = reason, b = "", c = ""
typedef void (*link_result_cb_t)(bool ok, const std::string &a, const std::string &b, const std::string &c);
void link_set_result_cb(link_result_cb_t cb);
