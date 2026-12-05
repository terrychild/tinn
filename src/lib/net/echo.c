#include "lib/net/echo.h"
#include "lib/mem/memory.h"
#include "lib/bytes.h"

typedef struct {
    IOOutbound server;
} Connection;

static void echo(void* context, Slice data) {
    Connection* connection = context;
    hexDump(data);
    ioSend(connection->server, data);
    ioRead(connection->server, data.length);
}

static IOInbound onConnect(__attribute__((unused)) void* context, IOOutbound server) {
    Connection* connection = allocate(server.mem, sizeof(Connection));
    connection->server = server;

    return (IOInbound) {
        .onReceived = echo,
        .context = connection
    };
}

bool echoServer(ServerInterface server) {
    return serverSetListener(server, onConnect, NULL);
}