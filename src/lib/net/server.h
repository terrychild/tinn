#ifndef LIB_NET_SERVER_H
#define LIB_NET_SERVER_H

#include "lib/types.h"
#include "lib/net/ioi.h"
#include "lib/sys/polling.h"

// Server interface
typedef IOInbound (*ServerConnectedFunc)(void* context, IOOutbound server);
typedef void (*ServerListenFunc)(void* server_context, ServerConnectedFunc onConnect, void* context);

typedef struct {
    ServerListenFunc setListener;
    void* context;
} ServerInterface;

bool serverSetListener(ServerInterface interface, ServerConnectedFunc onConnect, void* context);
void serverClose(ServerInterface interface);

// New server
ServerInterface serverNew(Memory* mem, Polling* polling, const char* port);

#endif