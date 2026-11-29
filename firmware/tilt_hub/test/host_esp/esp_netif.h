// Stand-in for ESP-IDF's esp_netif.h on the host board, for the hub (it comes before the controller's in
// firmware/blinds_matter/test/host_esp): the Wi-Fi station interface and its address, as a test sets them
// (hub_board.h: setIp, noStation). Tests only.
#pragma once
#include <cstdint>
#include <cstring>
#include "esp_err.h"
#include "hub_board.h"
struct esp_netif_obj {};
typedef struct esp_netif_obj esp_netif_t;
typedef struct { uint32_t addr; } esp_ip4_addr_t;
typedef struct { esp_ip4_addr_t ip, netmask, gw; } esp_netif_ip_info_t;
#define IPSTR "%d.%d.%d.%d"
#define IP2STR(a) (int)((a)->addr & 0xff), (int)(((a)->addr >> 8) & 0xff), (int)(((a)->addr >> 16) & 0xff), (int)(((a)->addr >> 24) & 0xff)
inline esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key) {
  static esp_netif_t sta;
  return !hubhost::hubBoard().noStation && !strcmp(key, "WIFI_STA_DEF") ? &sta : nullptr;
}
inline esp_err_t esp_netif_get_ip_info(esp_netif_t *, esp_netif_ip_info_t *info) {
  memset(info, 0, sizeof *info);
  info->ip.addr = hubhost::hubBoard().ip;
  return ESP_OK;
}
