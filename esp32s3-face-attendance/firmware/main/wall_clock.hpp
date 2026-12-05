#pragma once
#include <string>

// Real date/time from the Internet (SNTP). Needs WiFi in station mode with Internet
// (WIFI_SSID set in app_config.hpp). Without it clock_valid() stays false.
void clock_start();
bool clock_valid();
std::string clock_fmt(const char *strftime_fmt); // e.g. "%H:%M:%S"; "" when not valid
