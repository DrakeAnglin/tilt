// Bluetooth setup. A controller that has not been added to a home advertises over Bluetooth for 15 minutes after it
// starts (Matter does that). This adds one more service next to Matter's, for the blinds app:
//
//   service  B11D0001-7A3C-4F52-9E0D-6C2A91D4E5F0
//   RX       B11D0002-...   the app writes a request:  'H' hello | 'P' + pairing JSON |
//                           'R' + the same JSON, recovering (people.h) | 'Q' recovery progress | 'X' + sealed command (sec.h)
//   TX       B11D0003-...   the app then reads the answer:  status digit ('2' good, '4' refused) + answer
//
// Which letter gets which answer, whose answer a read gets and the scan response are in letters.h; this file is the
// NimBLE service around them. Pairing and commands are exactly the ones in sec.h, so the hub's network travels sealed
// with the phone's key (/api/hubjoin), never in the clear. A Bluetooth link by itself gives a stranger nothing once an
// owner exists.
#pragma once
#include <vector>
#include <host/ble_hs.h>
#include <host/ble_uuid.h>
#include <platform/internal/BLEManager.h>
#include "letters.h"

static const ble_uuid128_t BLINDS_SVC = BLE_UUID128_INIT(BLINDS_SVC_BYTES);
static const ble_uuid128_t BLINDS_RX = BLE_UUID128_INIT(0xF0, 0xE5, 0xD4, 0x91, 0x2A, 0x6C, 0x0D, 0x9E, 0x52, 0x4F, 0x3C, 0x7A, 0x02, 0x00, 0x1D, 0xB1);
static const ble_uuid128_t BLINDS_TX = BLE_UUID128_INIT(0xF0, 0xE5, 0xD4, 0x91, 0x2A, 0x6C, 0x0D, 0x9E, 0x52, 0x4F, 0x3C, 0x7A, 0x03, 0x00, 0x1D, 0xB1);
static BleAnswers bleAnswers;
static uint16_t bleTxHandle = 0;

static int bleAccess(uint16_t conn, uint16_t, struct ble_gatt_access_ctxt *c, void *arg)
{
    if (c->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        std::string a = bleAnswers.read(conn);
        return os_mbuf_append(c->om, a.data(), a.size()) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (c->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    uint16_t n = OS_MBUF_PKTLEN(c->om), got = 0;
    if (!bleRequestSizeOk(n)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    std::string in(n, 0);
    if (ble_hs_mbuf_to_flat(c->om, &in[0], n, &got) != 0) return BLE_ATT_ERR_UNLIKELY;
    bleAnswers.write(conn, in);
    return 0;
}
static const struct ble_gatt_chr_def bleChrs[] = {
    {.uuid = &BLINDS_RX.u, .access_cb = bleAccess, .arg = nullptr, .descriptors = nullptr, .flags = BLE_GATT_CHR_F_WRITE, .min_key_size = 0, .val_handle = nullptr, .cpfd = nullptr},
    {.uuid = &BLINDS_TX.u, .access_cb = bleAccess, .arg = nullptr, .descriptors = nullptr, .flags = BLE_GATT_CHR_F_READ, .min_key_size = 0, .val_handle = &bleTxHandle, .cpfd = nullptr},
    {}};
static std::vector<uint8_t> bleScanRsp;          // kept for as long as Matter advertises with it

void bleSetupBegin()                             // before Matter starts
{
    std::vector<struct ble_gatt_svc_def> svcs;
    struct ble_gatt_svc_def s = {};
    s.type = BLE_GATT_SVC_TYPE_PRIMARY;
    s.uuid = &BLINDS_SVC.u;
    s.characteristics = bleChrs;
    svcs.push_back(s);
    auto &mgr = chip::DeviceLayer::Internal::BLEMgrImpl();
    mgr.ConfigureExtraServices(svcs, true);
    bleScanRsp = bleScanResponse(owned());
    mgr.ConfigureScanResponseData(chip::ByteSpan(bleScanRsp.data(), bleScanRsp.size()));
}
