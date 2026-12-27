// Deflate data (RFC 1951), unpacked from start to end with a window of 32 KiB. Own code, written from RFC 1951 and
// RFC 1952 (the CRC). It has no library and no table of numbers. The input is not trusted: bad data throws PackError.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "launcher/packs.h"

namespace launcher {
namespace packs {

// The CRC-32 of RFC 1952 (also the one of a zip file). Start with crc = 0.
uint32_t crc32Of(uint32_t crc, const void *data, size_t size);

class InflateStream {
public:
    // Gives up to size bytes of the packed data. 0 is the end.
    using Source = std::function<size_t(uint8_t *to, size_t size)>;
    // limit: more unpacked bytes than this throw. chunk: the bytes that one step reads and unpacks.
    InflateStream(Source source, uint64_t limit, size_t chunk = 1 << 20);

    size_t read(void *to, size_t size); // Up to size bytes. Fewer only at the end of the data.
    bool ended() const { return state == Done && outAt == outEnd; }
    uint64_t packedBytes() const { return taken - (inEnd - inAt) - held / 8; } // Packed bytes used so far.
    uint64_t unpackedBytes() const { return total - begin; } // Since the start or the last next().

    // After the end: false if the input has no more bytes. Else other deflate data starts with the next read, and it
    // cannot copy from the data before it. rawByte can take bytes first.
    bool next();

    // Bytes of a file format around the deflate data, before it or after its end. They start at a whole byte.
    uint8_t rawByte();

private:
    static constexpr size_t Window = 32768, LongestCopy = 258, Slack = 8;
    struct Table { std::vector<uint16_t> fast, symbols; uint16_t count[16], first[16], index[16]; };
    void fill();
    unsigned byte();
    void need(unsigned n) { if (held < n) refill(n); }
    void refill(unsigned n);
    uint32_t bits(unsigned n) {
        need(n);
        const uint32_t v = uint32_t(hold & ((uint64_t(1) << n) - 1));
        hold >>= n, held -= n;
        return v;
    }
    void notCut() const;
    static void build(Table &table, const uint8_t *lengths, unsigned n);
    unsigned symbol(const Table &table);
    void dynamicTables();
    void blockHeader();
    void step();

    Source source;
    std::vector<uint8_t> in, out;
    size_t inAt = 0, inEnd = 0, outAt = 0, outEnd = 0;
    uint64_t taken = 0, hold = 0, total = 0, begin = 0, limit;
    unsigned held = 0, over = 0; // over: zero bytes given after the end of the input
    enum { Block, Stored, Codes, Done } state = Block;
    bool last = false, eof = false;
    uint32_t stored = 0;
    Table ownLiterals, ownDistances, fixedLiterals, fixedDistances;
    const Table *literals = nullptr, *distances = nullptr;
    uint16_t lengthBase[29], distBase[30];
    uint8_t lengthExtra[29], distExtra[30];
};

}  // namespace packs
}  // namespace launcher
