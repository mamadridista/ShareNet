#ifndef SOCKET_UTILS_H
#define SOCKET_UTILS_H

// ─────────────────────────────────────────────────────────────────────────────
// socket_utils.h  –  ShareNet Phase 2
// Reliable send/recv wrappers that loop until all bytes are transferred or
// an error occurs.  Defined inline so the header can be included by both
// translation units without violating the ODR.
// ─────────────────────────────────────────────────────────────────────────────

#include <sys/socket.h>
#include <cstddef>

inline bool sendAll(int socket, const void* data, size_t length)
{
    const char* buf = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < length)
    {
        ssize_t n = send(socket, buf + sent, length - sent, 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

inline bool recvAll(int socket, void* data, size_t length)
{
    char* buf = static_cast<char*>(data);
    size_t received = 0;
    while (received < length)
    {
        ssize_t n = recv(socket, buf + received, length - received, 0);
        if (n <= 0) return false;
        received += static_cast<size_t>(n);
    }
    return true;
}

#endif // SOCKET_UTILS_H