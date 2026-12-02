#include <ultra64.h>
#include "structs.h"
#include "conker/text.h"
#include "libc/string.h"

/*
 * Ring buffer of length-prefixed messages (MsgRing):
 *   unk0 = buffer, unk4 = capacity, unk8 = read offset, unkC = write offset.
 */

/** Initialise a ring buffer over `buffer` of `capacity` bytes. */
void text_ringInit(MsgRing *ring, u8 *buffer, s32 capacity) {
    if (ring != NULL) {
        ring->buffer = buffer;
        ring->capacity = capacity;
        ring->writeOffset = 0;
        ring->readOffset = 0;
    }
}

/** Copy `size` bytes from `src` into the ring at `offset`, wrapping; returns the new offset. */
s32 text_ringWrite(u8 *buffer, s32 capacity, s32 offset, u8 *src, s32 size) {
    s32 chunk;

    while (size != 0) {
        if (capacity < offset + size) {
            chunk = capacity - offset;
        } else {
            chunk = size;
        }
        memcpy(buffer + offset, src, chunk);
        offset += chunk;
        src += chunk;
        size -= chunk;
        if (offset >= capacity) {
            offset = 0;
        }
    }
    return offset;
}

/** Copy `size` bytes out of the ring at `offset` into `dst`, wrapping; returns the new offset. */
s32 text_ringRead(u8 *buffer, s32 capacity, s32 offset, u8 *dst, s32 size) {
    s32 chunk;

    while (size != 0) {
        if (capacity < offset + size) {
            chunk = capacity - offset;
        } else {
            chunk = size;
        }
        memcpy(dst, buffer + offset, chunk);
        offset += chunk;
        dst += chunk;
        size -= chunk;
        if (offset >= capacity) {
            offset = 0;
        }
    }
    return offset;
}

/** Advance `offset` past `size` bytes of the ring, wrapping; returns the new offset. */
s32 text_ringSkip(u8 *buffer, s32 capacity, s32 offset, s32 size) {
    s32 chunk;

    while (size != 0) {
        if (capacity < offset + size) {
            chunk = capacity - offset;
        } else {
            chunk = size;
        }
        offset += chunk;
        size -= chunk;
        if (offset >= capacity) {
            offset = 0;
        }
    }
    return offset;
}

/** Push a `size`-byte message; returns 1 if it does not fit, 0 otherwise. */
s32 text_ringPush(MsgRing *ring, u8 *message, s32 size) {
    s32 writeOffset;
    s32 readOffset;

    if (size != 0 && message != NULL) {
        size += 4;
        size = (size + 3) & ~3;
        writeOffset = ring->writeOffset;
        readOffset = ring->readOffset;
        if (writeOffset < readOffset) {
            if (writeOffset + size >= readOffset) {
                return 1;
            }
        } else if (writeOffset + size - ring->capacity >= readOffset) {
            return 1;
        }
        size -= 4;
        writeOffset = text_ringWrite(ring->buffer, ring->capacity, writeOffset, (u8 *)&size, 4);
        ring->writeOffset = text_ringWrite(ring->buffer, ring->capacity, writeOffset, message, size);
    }
    return 0;
}

/**
 * Pop the next message into `dst` (at most `dstSize` bytes; a longer message is truncated and
 * NUL-terminated). Returns the message's stored size, or 0 if the ring is empty.
 */
s32 text_ringPop(MsgRing *ring, u8 *dst, s32 dstSize) {
    s32 size; // matching: the length is compared from a register copy, not reloaded
    s32 messageSize;
    s32 readOffset;
    s32 offset;

    messageSize = 0;
    readOffset = ring->readOffset;
    if (readOffset == ring->writeOffset) {
        return 0;
    }
    offset = text_ringRead(ring->buffer, ring->capacity, readOffset, (u8 *)&messageSize, 4);
    size = messageSize;
    if (dstSize < size) {
        dstSize -= 1;
        offset = text_ringRead(ring->buffer, ring->capacity, offset, dst, dstSize);
        dst[dstSize] = 0;
        offset = text_ringSkip(ring->buffer, ring->capacity, offset, messageSize - dstSize);
    } else if (size != 0) {
        offset = text_ringRead(ring->buffer, ring->capacity, offset, dst, messageSize);
    }
    ring->readOffset = offset;
    return messageSize;
}
