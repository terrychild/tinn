#ifndef LIB_NET_CLIENT_H
#define LIB_NET_CLIENT_H

#include "lib/types.h"
#include "lib/net/ioi.h"
#include "lib/sys/polling.h"

// New client
IOOutbound clientNew(Memory* mem, Polling* polling, const char* address, const char* port, IOInbound server);

#endif