// The one hex writer and the one hex reader, for every id and every other hex value in both firmwares (the controller
// and the Tilt Hub). No mbedtls and no ESP-IDF here, so logic.h and the hub's hub_people.h can use it on the Mac too.
// The writer writes lower case; the reader takes only that, so an id has one spelling and comparing ids as text
// means the same as comparing them as bytes.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

inline std::string hexOf(const uint8_t *b, int n) {
  static const char *H = "0123456789abcdef";
  std::string s;
  for (int i = 0; i < n; i++) { s += H[b[i] >> 4]; s += H[b[i] & 15]; }
  return s;
}
// Exactly n bytes from 2n hex digits; false on anything else. Digits are 0-9 and a-f only (as hexOf writes them): upper
// case, a sign, a space or any other character is refused. On false, out may be partly written.
inline bool unhex(const std::string &s, uint8_t *out, size_t n) {
  if (s.length() != n * 2) return false;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    if (v < 0) return false;
    if (i % 2) out[i / 2] |= (uint8_t)v; else out[i / 2] = (uint8_t)(v << 4);
  }
  return true;
}
