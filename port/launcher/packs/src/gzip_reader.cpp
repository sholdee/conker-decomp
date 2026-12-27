#include "gzip_reader.h"

namespace launcher {
namespace packs {

GzipReader::GzipReader(InflateStream::Source source, uint64_t limit, size_t chunk) : stream(std::move(source), limit, chunk) {
    header("This is not a texture pack of the .htc kind.");
}

void GzipReader::header(const char *message) {
    uint8_t h[10] = {};
    try {
        for (auto &b : h) b = stream.rawByte();
    } catch (const BadPack &) {
        throw BadPack(message);
    }
    if (h[0] != 0x1f || h[1] != 0x8b || h[2] != 8 || h[3] & 0xe0) throw BadPack(message);
    if (h[3] & 4) {
        unsigned n = stream.rawByte();
        for (n |= unsigned(stream.rawByte()) << 8; n; n--) stream.rawByte();
    }
    for (int flag : {8, 16}) { // The name and the comment.
        if (!(h[3] & flag)) continue;
        for (unsigned n = 0; stream.rawByte(); n++)
            if (n >= 65536) throw BadPack("The pack is damaged (head).");
    }
    if (h[3] & 2) stream.rawByte(), stream.rawByte();
}

void GzipReader::trailer() {
    uint32_t want[2] = {};
    for (auto &w : want) for (int i = 0; i < 32; i += 8) w |= uint32_t(stream.rawByte()) << i;
    if (want[0] != crc || want[1] != uint32_t(stream.unpackedBytes())) throw BadPack("The pack is damaged (checksum).");
    // gzip allows several members, one after the other: the data goes on.
    crc = 0, over = !stream.next();
    if (!over) header("The pack is damaged (bytes after its end).");
}

bool GzipReader::read(void *to, size_t size) {
    auto *p = static_cast<uint8_t *>(to);
    size_t done = 0;
    while (!over && done < size) {
        const size_t n = stream.read(p + done, size - done);
        crc = crc32Of(crc, p + done, n);
        done += n;
        if (stream.ended()) trailer();
    }
    if (done == size) return true;
    if (done) throw BadPack("The pack ends too early. The download is not complete.");
    return false;
}

}  // namespace packs
}  // namespace launcher
