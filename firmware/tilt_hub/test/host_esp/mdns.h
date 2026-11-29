// Stand-in for ESP-IDF's mdns.h on the host board: the services the hub announces on Bonjour, kept by name with their
// port and text record (hub_board.h: services). A text set for a service not added yet fails, as mDNS's does; a
// removal is kept by name (removed) and fails for one not added.
// Tests only.
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include "esp_err.h"
#include "hub_board.h"
struct mdns_txt_item_t { const char *key, *value; };
inline std::map<std::string, std::string> hostMdnsTxt(mdns_txt_item_t txt[], size_t n) {
  std::map<std::string, std::string> m;
  for (size_t i = 0; i < n; i++) m[txt[i].key] = txt[i].value;
  return m;
}
inline std::string hostMdnsName(const char *instance, const char *type, const char *proto) {
  return std::string(instance) + "." + type + "." + proto;
}
inline esp_err_t mdns_service_add_for_host(const char *instance, const char *type, const char *proto, const char *,
                                           uint16_t port, mdns_txt_item_t txt[], size_t n) {
  hubhost::Service &s = hubhost::hubBoard().services[hostMdnsName(instance, type, proto)];
  s.port = port;
  s.txt = hostMdnsTxt(txt, n);
  s.adds++;
  return ESP_OK;
}
inline esp_err_t mdns_service_txt_set_for_host(const char *instance, const char *type, const char *proto, const char *,
                                               mdns_txt_item_t txt[], uint8_t n) {
  auto it = hubhost::hubBoard().services.find(hostMdnsName(instance, type, proto));
  if (it == hubhost::hubBoard().services.end()) return ESP_ERR_NOT_FOUND;
  it->second.txt = hostMdnsTxt(txt, n);
  it->second.sets++;
  return ESP_OK;
}
inline esp_err_t mdns_service_remove_for_host(const char *instance, const char *type, const char *proto, const char *) {
  std::string name = hostMdnsName(instance, type, proto);
  hubhost::hubBoard().removed.push_back(name);
  return hubhost::hubBoard().services.erase(name) ? ESP_OK : ESP_ERR_NOT_FOUND;
}
