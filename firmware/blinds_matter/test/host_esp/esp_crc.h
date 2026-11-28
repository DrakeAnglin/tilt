// Stand-in for ESP-IDF's esp_crc.h on the host board: a real CRC-32 (the reflected 0xEDB88320 one, as the chip's ROM
// and zlib compute it), so a checksum the test reads is what the chip sends. Tests only.
#pragma once
#include <cstddef>
#include <cstdint>
inline uint32_t esp_crc32_le(uint32_t crc, const uint8_t *buf, uint32_t len) {
  crc = ~crc;
  for (uint32_t i = 0; i < len; i++) {
    crc ^= buf[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}
