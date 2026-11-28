// Stand-in for lwIP's sockets.h on the host board: the address types, from the Mac's (or Linux's) own headers, as the
// Tilt Hub's stand-in has. The socket itself is the chip's (hub_chip.h); the test gives its own (hub_link.h HubChip).
// Tests only.
#pragma once
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
