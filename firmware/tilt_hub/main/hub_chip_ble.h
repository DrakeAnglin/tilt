// The chip's side of the Bluetooth scan for new controllers (hub_care.h BleChip): NimBLE's calls only. An `if` here
// looks at NimBLE's own state and answers, never at what a device said. What a scan hears goes to hub_care.h
// bleHeard, which decides; the tests run it on the Mac with a fake of this. Part of hub.cpp.
#pragma once
#include <host/ble_hs.h>
#include <host/ble_gap.h>
#include "hub_care.h"

struct EspBleChip : BleChip {
  static int seen(ble_gap_event *ev, void *) {
    if (ev->type != BLE_GAP_EVENT_DISC) return 0;
    ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, ev->disc.data, ev->disc.length_data)) return 0;
    bleHeard(ev->disc.addr.val, ev->disc.rssi, f.name, f.name_len);
    return 0;
  }
  int scan(uint32_t durMs) override {            // listening 10 % of the time: Wi-Fi and Thread keep the radio
    if (!ble_hs_synced() || ble_gap_disc_active()) return 0;
    uint8_t own;
    if (ble_hs_id_infer_auto(0, &own)) return 0;
    ble_gap_disc_params dp = {};
    dp.itvl = 160;                               // 100 ms
    dp.window = 16;                              // 10 ms
    dp.passive = 0;                              // ask for the scan response (the name is there)
    return ble_gap_disc(own, durMs, &dp, seen, nullptr);
  }
};
static BleChip &bleChip() { static EspBleChip c; return c; }
