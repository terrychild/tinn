#include <unistd.h>
#include <netinet/in.h>

#include "lib/net/server.h"
#include "lib/macros.h"
#include "lib/sys/sockets.h"
#include "lib/mem/memory.h"
#include "lib/mem/pool.h"
#include "lib/mem/buffer.h"
#include "lib/log.h"

// Server state
typedef struct {
    Polling* polling;
    int socket;
    Pool* connections;
    Size connection_size;
    ServerConnectedFunc onConnect;
    void* context;
} Server;

typedef struct {
    int socket;
    char address[INET6_ADDRSTRLEN];
    Server* server;
    Memory* mem;
    Buffer* request;
    Slice response; //TODO: should be an array of slices to support multiple sends
    IOInbound interface;
} Connection;

// Connection events
static void connectionClose(Connection* connection, bool remove_from_pool) {
    ioDisconnected(connection->interface);
    pollingRemove(connection->server->polling, connection->socket);
    memoryRelease(connection->mem);
    close(connection->socket);
    LOG("Connection from %s (%d) closed", connection->address, connection->socket);
    if (remove_from_pool) {
        poolRemove(connection->server->connections, connection);
    }
}

static void onConnectionDisconnect(void* context) {
    Connection* connection = context;
    connectionClose(connection, true);
}

static ssize_t connectionSend(Connection* connection) {
    ssize_t sent = send(connection->socket, connection->response.start, connection->response.length, MSG_DONTWAIT);
    if (sent >= 0) {
        DEBUG("Sent: %ld/%ld bytes", sent, connection->response.length);
        if ((size_t)sent < connection->response.length) {
            connection->response.start += sent;
            connection->response.length -= sent;
            pollingEvents(connection->server->polling, connection->socket, POLLOUT);//TODO: make this an add and not a set?
        } else {
            pollingEvents(connection->server->polling, connection->socket, POLLIN);
            ioSent(connection->interface);
        }
    } else {
        ERROR("send error for %s (%d)", connection->address, connection->socket);
    }
    return sent;
}

static void onConnectionSend(void* context, Slice response) {
    Connection* connection = context;
    connection->response = response;
    if (connectionSend(connection) < 0) {
        connectionClose(connection, true);
    }
}

static void onConnectionRead(void* context, Size length) {
    Connection* connection = context;
    bufConsume(connection->request, length);
}

static void onConnectionEvent(struct pollfd* pfd, void* context) {
    Connection* connection = context;

    if (pfd->revents & POLLHUP) {
        LOG("Connection from %s (%d) hung up", connection->address, pfd->fd);
        connectionClose(connection, true);
    } else if (pfd->revents & (POLLERR | POLLNVAL)) {
        ERROR("Socket error from %s (%d): %d", connection->address, pfd->fd, pfd->revents);
        connectionClose(connection, true);
    } else {
        if (pfd->revents & POLLIN) {
            BufferSpace wrtie_buf = bufReadyWrite(connection->request, KiB(1));
            ssize_t recvied = recv(pfd->fd, wrtie_buf.start, wrtie_buf.length, 0);
            if (recvied > 0) {
                DEBUG("Recived: %ld bytes", recvied);
                bufConfirmWrite(connection->request, recvied);
                ioRecived(connection->interface, bufAsSlice(connection->request));
            } else {
                if (recvied < 0) {
                    ERROR("recv error from %s (%d)", connection->address, pfd->fd);
                }
                connectionClose(connection, true);
            }

        } else if (pfd->revents & POLLOUT) {
            if (connectionSend(connection) < 0) {
                connectionClose(connection, true);
            }
        }
    }
}

// Server interface
bool serverSetListener(ServerInterface interface, ServerConnectedFunc onConnect, void* context) {
    if (!interface.setListener) {
        return false;
    }
    interface.setListener(interface.context, onConnect, context);
    return true;
}

void serverClose(ServerInterface interface) {
    DEBUG("Close server");
    Server* server = interface.context;
    PoolNode* node = server->connections->first;
    while (node != NULL) {
        Connection* connection = (Connection*)node->data;
        connectionClose(connection, false);
        node = node->next;
    }
    pollingRemove(server->polling, server->socket);
}

// Server events
static void onServerEvent(struct pollfd* pfd, void* context) {
    Server* server = context;

    if (pfd->revents & (POLLERR | POLLHUP | POLLNVAL)) {
        PANIC("Error on server socket: %d", pfd->revents);
    }

    Connection* connection = poolAdd(server->connections);

    connection->socket = acceptSocket(pfd->fd, connection->address);
    if (connection->socket < 0) {
        poolRemove(server->connections, connection);
    } else {
        connection->server = server;
        connection->mem = memoryNew(server->connection_size);
        connection->request = bufNew(connection->mem, KiB(4));

        connection->interface = server->onConnect(server->context, (IOOutbound) {
            .mem = connection->mem,
            .read = onConnectionRead,
            .send = onConnectionSend,
            .disconnect = onConnectionDisconnect,
            .context = connection
        });

        pollingAdd(server->polling, connection->socket, (PollingCallback) {
            .func = onConnectionEvent,
            .context = connection
        });

        LOG("Connection from %s (%d) opened", connection->address, connection->socket);
    }
}

// Server setup
static void setListener(void* server_context, ServerConnectedFunc onConnect, void* context) {
    Server* server = server_context;
    server->onConnect = onConnect;
    server->context = context;
}

ServerInterface serverNew(Memory* mem, Polling* polling, const char* port) {
    Server* server = allocate(mem, sizeof(Server));
    server->polling = polling;

    DEBUG("Opening server socket on port %s", port);
    server->socket = listenToSocket(port);
    if (server->socket < 0) {
        return (ServerInterface) {0};
    }

    pollingAdd(server->polling, server->socket, (PollingCallback) {
        .func = onServerEvent,
        .context = server
    });

    server->connections = poolNew(mem, sizeof(Connection), 256);
    server->connection_size = MiB(100);

    server->onConnect = NULL;
    server->context = NULL;

    return (ServerInterface) {
        .setListener = setListener,
        .context = server,
    };
}