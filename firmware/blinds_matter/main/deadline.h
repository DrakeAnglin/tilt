// A timed window: "open until uptime T". Both firmwares use it for every window that runs out (the controller's
// stay-awake and firmware-update window, the Tilt Hub's setup code lock, home windows and push alert back-off).
// `now` is always 64-bit uptime in ms (uptimeMs()), which never wraps, so a window that ran out stays closed however
// long the chip has been up. A 32-bit end with a signed compare read it as open again from day 24.9 to day 49.7.
// Never opened is an end of 0, and no `now` is under 0: no sentinel, no nonzero guard. The end is atomic, so one task
// may open it while another reads it (a plain 64-bit value on a 32-bit chip can be read half-written). Pure: no clock.
#pragma once
#include <atomic>
#include <cstdint>

struct Deadline {
  Deadline() {}
  Deadline(const Deadline &o) : end(o.end.load()) {}
  Deadline &operator=(const Deadline &o) { end.store(o.end.load()); return *this; }
  void openFor(uint64_t now, uint64_t forMs) { end.store(now + forMs); }   // open until now + forMs
  bool open(uint64_t now) const { return now < end.load(); }
  uint64_t left(uint64_t now) const { uint64_t e = end.load(); return now < e ? e - now : 0; }   // ms left, 0 when closed
  void close() { end.store(0); }

 private:
  std::atomic<uint64_t> end{0};
};
