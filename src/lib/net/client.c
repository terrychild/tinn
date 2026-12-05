#include <unistd.h>
#include <netinet/in.h>

#include "lib/net/client.h"
#include "lib/macros.h"
#include "lib/sys/sockets.h"
#include "lib/mem/memory.h"
#include "lib/mem/buffer.h"
#include "lib/log.h"

// Client state
typedef struct {
    Polling* polling;
    int socket;
    char address[INET6_ADDRSTRLEN];
    Memory* mem;
    Buffer* request;
    Slice response; //TODO: should be an array of slices to support multiple sends
    IOInbound interface;
    void* context;
} Client;

// Client events
static void clientClose(Client* client) {
    ioDisconnected(client->interface);
    pollingRemove(client->polling, client->socket);
    memoryRelease(client->mem);
    close(client->socket);
    LOG("Connection to %s (%d) closed", client->address, client->socket);
}

static void onClientDisconnect(void* context) {
    Client* client = context;
    clientClose(client);
}

static ssize_t clientSend(Client* client) {
    ssize_t sent = send(client->socket, client->response.start, client->response.length, MSG_DONTWAIT);
    if (sent >= 0) {
        DEBUG("Sent: %ld/%ld bytes", sent, client->response.length);
        if ((size_t)sent < client->response.length) {
            client->response.start += sent;
            client->response.length -= sent;
            pollingEvents(client->polling, client->socket, POLLOUT);//TODO: make this an add and not a set?
        } else {
            pollingEvents(client->polling, client->socket, POLLIN);
            ioSent(client->interface);
        }
    } else {
        ERROR("send error on connection to %s (%d)", client->address, client->socket);
    }
    return sent;
}

static void onClientSend(void* context, Slice response) {
    Client* client = context;
    client->response = response;
    if (clientSend(client) < 0) {
        clientClose(client);
    }
}

static void onClientRead(void* context, Size length) {
    Client* client = context;
    bufConsume(client->request, length);
}

static void onClientEvent(struct pollfd* pfd, void* context) {
    Client* client = context;

    if (pfd->revents & POLLHUP) {
        LOG("Connection to %s (%d) hung up", client->address, pfd->fd);
        clientClose(client);
    } else if (pfd->revents & (POLLERR | POLLNVAL)) {
        ERROR("Socket error on connection to %s (%d): %d", client->address, pfd->fd, pfd->revents);
        clientClose(client);
    } else {
        if (pfd->revents & POLLIN) {
            BufferSpace wrtie_buf = bufReadyWrite(client->request, KiB(1));
            ssize_t recvied = recv(pfd->fd, wrtie_buf.start, wrtie_buf.length, 0);
            if (recvied > 0) {
                DEBUG("Recived: %ld bytes", recvied);
                bufConfirmWrite(client->request, recvied);
                ioRecived(client->interface, bufAsSlice(client->request));
            } else {
                if (recvied < 0) {
                    ERROR("recv error on connection to %s (%d)", client->address, pfd->fd);
                }
                clientClose(client);
            }

        } else if (pfd->revents & POLLOUT) {
            if (clientSend(client) < 0) {
                clientClose(client);
            }
        }
    }
}

// Client setup
IOOutbound clientNew(Memory* mem, Polling* polling, const char* address, const char* port, IOInbound interface) {
    Client* client = allocate(mem, sizeof(Client));
    client->polling = polling;

    DEBUG("Opening client socket for %s on port %s", address, port);
    client->socket = connectSocket(address, port);
    if (client->socket < 0) {
        return (IOOutbound) {0};
    }

    client->mem = memoryNew(MiB(100));
    client->request = bufNew(client->mem, KiB(4));
    client->interface = interface;

    pollingAdd(client->polling, client->socket, (PollingCallback) {
        .func = onClientEvent,
        .context = client
    });

    return (IOOutbound) {
        .mem = mem,
        .read = onClientRead,
        .send = onClientSend,
        .disconnect = onClientDisconnect,
        .context = client
    };
}