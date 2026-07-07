#ifndef CHUNK_H
#define CHUNK_H

// ─────────────────────────────────────────────────────────────────────────────
// chunk.h  –  ShareNet Phase 2
// Fixed-size binary header that precedes every data chunk on the wire.
// ─────────────────────────────────────────────────────────────────────────────

#include <cstdint>

struct ChunkHeader
{
    uint32_t chunkIndex;   // 0-based index of this chunk
    uint32_t totalChunks;  // total number of chunks in the transfer
    uint32_t chunkSize;    // payload bytes that follow this header
};

#endif // CHUNK_H