#ifndef LIB_NET_IOI_H
#define LIB_NET_IOI_H

#include "lib/types.h"

// Inbound interface
typedef void (*IOReceivedFunc)(void* context, Slice data);
typedef void (*IOSentFunc)(void* context);
typedef void (*IODisconnectedFunc)(void* context);

typedef struct {
    IOReceivedFunc onReceived;
    IOSentFunc onSent;
    IODisconnectedFunc onDisconnected;
    void* context;
} IOInbound;

void ioRecived(IOInbound interface, Slice data);
void ioSent(IOInbound interface);
void ioDisconnected(IOInbound interface);

// Outbound interface
typedef void (*IOReadFunc)(void* context, Size length);
typedef void (*IOSendFunc)(void* context, Slice message);
typedef void (*IODisconnectFunc)(void* context);

typedef struct {
    Memory* mem;
    IOReadFunc read;
    IOSendFunc send;
    IODisconnectFunc disconnect;
    void* context;
} IOOutbound;

void ioRead(IOOutbound interface, Size length);
void ioSend(IOOutbound interface, Slice data);
void ioDisconnect(IOOutbound interface);

#endif