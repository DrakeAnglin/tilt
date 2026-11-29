// Stand-in for lwIP's sockets.h on the host board: the address types, from the Mac's (or Linux's) own headers. The
// socket itself is the chip's (hub_chip.h); the test gives its own (hub_link.h HubChip). The Tilt Hub's stand-in has
// its own copy, with a stand-in socket (firmware/tilt_hub/test/host_esp/lwip/sockets.h).
// Tests only.
#pragma once
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
