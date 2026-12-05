#include "lib/net/ioi.h"

// Inbound interface
void ioRecived(IOInbound interface, Slice data) {
    if (interface.onReceived) {
        interface.onReceived(interface.context, data);
    }
}
void ioSent(IOInbound interface) {
    if (interface.onSent) {
        interface.onSent(interface.context);
    }
}
void ioDisconnected(IOInbound interface) {
    if (interface.onDisconnected) {
        interface.onDisconnected(interface.context);
    }
}

// Outbound interface
void ioRead(IOOutbound interface, Size length) {
    if (interface.read) {
        interface.read(interface.context, length);
    }
}
void ioSend(IOOutbound interface, Slice data) {
    if (interface.send) {
        interface.send(interface.context, data);
    }
}
void ioDisconnect(IOOutbound interface) {
    if (interface.disconnect) {
        interface.disconnect(interface.context);
    }
}