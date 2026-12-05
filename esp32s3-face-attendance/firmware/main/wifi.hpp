#pragma once
// Joins the configured WiFi network (station mode). If no SSID is configured,
// the board creates its own access point instead. Logs the page address.
void wifi_start();
// Address of the web page ("" until the board has an IP).
const char *wifi_ip_str();
// true when joined to a WiFi network with an IP (station mode only).
bool wifi_is_online();
