// Stand-in for ESP-IDF's esp_wifi.h on the host board, as far as the hub's care round and hub_api.h use it: a scan for
// the networks in range (hub_board.h: the networks a test sets, or a scan that does not start), how many times Wi-Fi
// was let go and joined again, and the network the hub is on (its signal). Tests only.
#pragma once
#include <cstdint>
#include <cstring>
#include "esp_err.h"
#include "hub_board.h"
typedef struct { uint8_t *ssid; uint8_t *bssid; uint8_t channel; bool show_hidden; } wifi_scan_config_t;
typedef struct { uint8_t bssid[6]; uint8_t ssid[33]; uint8_t primary; int8_t rssi; } wifi_ap_record_t;
inline esp_err_t esp_wifi_disconnect() { hubhost::hubBoard().wifiDisconnects++; return ESP_OK; }
inline esp_err_t esp_wifi_connect() { hubhost::hubBoard().wifiConnects++; return ESP_OK; }
inline esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *c, bool block) {
  if (!block) host::fault("a Wi-Fi scan that does not wait (the hub's scans wait)");
  hubhost::hubBoard().scanHidden = c && c->show_hidden;
  return hubhost::hubBoard().scanFails ? ESP_FAIL : ESP_OK;
}
// Up to *n of the networks found; *n becomes how many were given.
inline esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n, wifi_ap_record_t *out) {
  const std::vector<hubhost::WifiAp> &aps = hubhost::hubBoard().aps;
  uint16_t k = 0;
  for (; k < *n && k < aps.size(); k++) {
    memset(&out[k], 0, sizeof out[k]);
    strlcpy((char *)out[k].ssid, aps[k].ssid.c_str(), sizeof out[k].ssid);
    out[k].primary = (uint8_t)aps[k].channel;
    out[k].rssi = (int8_t)aps[k].rssi;
  }
  *n = k;
  return ESP_OK;
}
#define ESP_ERR_WIFI_NOT_CONNECT 0x300f
// The network the hub is on: its signal (hub_board.h joined, apRssi); every ask counted (apAsks).
inline esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap) {
  hubhost::hubBoard().apAsks++;
  if (!hubhost::hubBoard().joined) return ESP_ERR_WIFI_NOT_CONNECT;
  memset(ap, 0, sizeof *ap);
  ap->rssi = (int8_t)hubhost::hubBoard().apRssi;
  return ESP_OK;
}
