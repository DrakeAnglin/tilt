// Stand-in for ESP-IDF's bootloader_random.h on the host board: whether the random source for the radio-off draw is
// on (hub_board.h: randomSourceOn). Tests only.
#pragma once
#include "hub_board.h"
inline void bootloader_random_enable() { hubhost::hubBoard().randomSourceOn = true; }
inline void bootloader_random_disable() { hubhost::hubBoard().randomSourceOn = false; }
