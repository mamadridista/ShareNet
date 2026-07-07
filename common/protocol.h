#ifndef PROTOCOL_H
#define PROTOCOL_H

// ─────────────────────────────────────────────────────────────────────────────
// protocol.h  –  ShareNet Phase 2
// Message type identifiers shared by client and server.
// Values are kept identical to Phase 1 for full wire-compatibility.
// ─────────────────────────────────────────────────────────────────────────────

enum MessageType : uint32_t
{
    REQUEST_LIST     = 1,
    LIST_RESPONSE    = 2,
    REQUEST_UPLOAD   = 3,
    DOWNLOAD_REQUEST = 4,
    CHUNK_DATA       = 5,
    DONE_TRANSFER    = 6,
    ERROR_MSG        = 7,
    TRANSFER_SUCCESS = 8
};

#endif // PROTOCOL_H