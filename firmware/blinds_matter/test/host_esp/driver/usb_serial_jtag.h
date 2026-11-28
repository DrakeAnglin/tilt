// Stand-in for ESP-IDF's driver/usb_serial_jtag.h on the host board (host_board.h): whether a computer is on the USB
// port is what a test set (host::setUsb). Tests only.
#pragma once
#include "../host_board.h"
inline bool usb_serial_jtag_is_connected() { return host::board().usb; }
