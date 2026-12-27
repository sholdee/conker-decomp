// A gzip file (RFC 1952) with one or more members, read from start to end.
#pragma once
#include "inflate_stream.h"

namespace launcher {
namespace packs {

class GzipReader {
public:
    GzipReader(InflateStream::Source source, uint64_t limit, size_t chunk = 1 << 20);
    // Reads exactly size bytes. False only if the data ends before the first byte. A cut or damaged file throws.
    bool read(void *to, size_t size);
    uint64_t fileBytes() const { return stream.packedBytes(); } // Bytes of the file used, for the progress.

private:
    void header(const char *message);
    void trailer();
    InflateStream stream;
    uint32_t crc = 0;
    bool over = false;
};

}  // namespace packs
}  // namespace launcher
