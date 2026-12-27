#include "inflate_stream.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace launcher {
namespace packs {

// The tables of RFC 1951 and the CRC table are computed: written out, they would equal bytes of the game's ROM.
//
uint32_t crc32Of(uint32_t crc, const void *data, size_t size) {
    static const auto table = [] {
        std::array<std::array<uint32_t, 256>, 8> t;
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            t[0][i] = c;
        }
        for (int n = 1; n < 8; n++)
            for (int i = 0; i < 256; i++) t[n][i] = (t[n - 1][i] >> 8) ^ t[0][t[n - 1][i] & 255];
        return t;
    }();
    uint32_t c = ~crc;
    const auto *p = static_cast<const uint8_t *>(data);
    for (; size >= 8; p += 8, size -= 8) {
        uint32_t a, b;
        std::memcpy(&a, p, 4), std::memcpy(&b, p + 4, 4); // Little endian, as every machine of the port.
        a ^= c;
        c = table[7][a & 255] ^ table[6][a >> 8 & 255] ^ table[5][a >> 16 & 255] ^ table[4][a >> 24] ^
            table[3][b & 255] ^ table[2][b >> 8 & 255] ^ table[1][b >> 16 & 255] ^ table[0][b >> 24];
    }
    for (; size; p++, size--) c = table[0][(c ^ *p) & 255] ^ (c >> 8);
    return ~c;
}

InflateStream::InflateStream(Source source, uint64_t limit, size_t chunk)
    : source(std::move(source)), in(std::max<size_t>(chunk / 4, 16)), out(Window + chunk + LongestCopy + Slack), limit(limit) {
    unsigned base = 3;
    for (unsigned i = 0; i < 28; i++) {
        lengthExtra[i] = uint8_t(i < 8 ? 0 : i / 4 - 1);
        lengthBase[i] = uint16_t(base);
        base += 1u << lengthExtra[i];
    }
    lengthBase[28] = 258, lengthExtra[28] = 0;
    base = 1;
    for (unsigned i = 0; i < 30; i++) {
        distExtra[i] = uint8_t(i < 4 ? 0 : i / 2 - 1);
        distBase[i] = uint16_t(base);
        base += 1u << distExtra[i];
    }
    // The fixed codes of block type 1. Built once: a small file can hold millions of such blocks.
    uint8_t lengths[288];
    for (unsigned i = 0; i < 288; i++) lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    build(fixedLiterals, lengths, 288);
    std::memset(lengths, 5, 32);
    build(fixedDistances, lengths, 32);
}

void InflateStream::fill() {
    inAt = 0, inEnd = source(in.data(), in.size());
    if (inEnd > in.size()) throw PackError("The pack cannot be read.");
    taken += inEnd, eof = !inEnd;
}

unsigned InflateStream::byte() {
    if (inAt == inEnd && !eof) fill();
    if (inAt < inEnd) return in[inAt++];
    // The code reader looks ahead by a few bytes, so zeros follow the end. More than that means a cut file.
    if (++over > 8) throw BadPack("The pack ends too early. The download is not complete.");
    return 0;
}

void InflateStream::refill(unsigned n) {
    if (inEnd - inAt >= 8 && held < 56) {
        uint64_t v;
        std::memcpy(&v, in.data() + inAt, 8);
        hold |= v << held;
        inAt += (63 - held) >> 3;
        held |= 56;
        hold &= (uint64_t(1) << held) - 1;
        return;
    }
    while (held < n) hold |= uint64_t(byte()) << held, held += 8;
}

void InflateStream::notCut() const {
    if (over > held / 8) throw BadPack("The pack ends too early. The download is not complete.");
}

uint8_t InflateStream::rawByte() {
    bits(held & 7);
    const auto v = uint8_t(bits(8));
    notCut();
    return v;
}

bool InflateStream::next() {
    bits(held & 7);
    if (held / 8 <= over && inAt == inEnd && !eof) fill();
    if (held / 8 <= over && inAt == inEnd) return false;
    state = Block, last = false, begin = total;
    return true;
}

void InflateStream::build(Table &t, const uint8_t *lengths, unsigned n) {
    std::fill(t.count, t.count + 16, 0);
    for (unsigned i = 0; i < n; i++) t.count[lengths[i]]++;
    const unsigned used = n - t.count[0];
    t.count[0] = 0;
    int left = 1;
    unsigned code = 0, at = 0;
    uint16_t next[16] = {};
    for (unsigned l = 1; l < 16; l++) {
        left = left * 2 - t.count[l];
        if (left < 0) throw BadPack("The pack is damaged (codes).");
        code = (code + t.count[l - 1]) << 1;
        t.first[l] = uint16_t(code), t.index[l] = uint16_t(at), next[l] = uint16_t(at);
        at += t.count[l];
    }
    // RFC 1951 allows only one incomplete code: one symbol of one bit. A block without copies has no distance at all.
    if (left > 0 && used && !(used == 1 && t.count[1])) throw BadPack("The pack is damaged (incomplete codes).");
    t.symbols.assign(used, 0);
    for (unsigned i = 0; i < n; i++)
        if (lengths[i]) t.symbols[next[lengths[i]]++] = uint16_t(i);
    t.fast.assign(1 << 11, 0); // symbol << 4 | length. 0: a longer code, or none.
    for (unsigned l = 1; l <= 11; l++)
        for (unsigned i = 0; i < t.count[l]; i++) {
            unsigned c = t.first[l] + i, r = 0;
            for (unsigned b = 0; b < l; b++) r |= ((c >> b) & 1) << (l - 1 - b);
            for (; r < 1u << 11; r += 1u << l) t.fast[r] = uint16_t(t.symbols[t.index[l] + i] << 4 | l);
        }
}

inline unsigned InflateStream::symbol(const Table &t) {
    need(15);
    const unsigned e = t.fast[hold & 2047];
    if (e) { hold >>= e & 15; held -= e & 15; return e >> 4; }
    unsigned code = 0;
    for (unsigned l = 1; l < 16; l++) {
        code = code << 1 | unsigned(hold >> (l - 1) & 1);
        if (code - t.first[l] < t.count[l] && code >= t.first[l]) {
            hold >>= l, held -= l;
            return t.symbols[t.index[l] + code - t.first[l]];
        }
    }
    throw BadPack("The pack is damaged (code).");
}

void InflateStream::dynamicTables() {
    const unsigned nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4;
    if (nl > 286 || nd > 30) throw BadPack("The pack is damaged (counts).");
    uint8_t lengths[320] = {};
    for (unsigned i = 0; i < nc; i++) {
        // 16, 17, 18, 0, then 8, 7, 9, 6, 10, 5, ... 1, 15
        const unsigned at = i < 3 ? 16 + i : i == 3 ? 0 : i & 1 ? 8 - (i - 3) / 2 : 8 + (i - 4) / 2;
        lengths[at] = uint8_t(bits(3));
    }
    Table codes;
    build(codes, lengths, 19);
    if (codes.symbols.size() < 2) throw BadPack("The pack is damaged (incomplete codes).");
    std::memset(lengths, 0, sizeof(lengths));
    for (unsigned i = 0; i < nl + nd;) {
        const unsigned s = symbol(codes);
        if (s < 16) { lengths[i++] = uint8_t(s); continue; }
        const uint8_t value = s == 16 && i ? lengths[i - 1] : 0;
        if (s == 16 && !i) throw BadPack("The pack is damaged (lengths).");
        const unsigned n = s == 16 ? 3 + bits(2) : s == 17 ? 3 + bits(3) : 11 + bits(7);
        if (i + n > nl + nd) throw BadPack("The pack is damaged (lengths).");
        std::memset(lengths + i, value, n);
        i += n;
    }
    if (!lengths[256]) throw BadPack("The pack is damaged (no end code).");
    build(ownLiterals, lengths, nl);
    build(ownDistances, lengths + nl, nd);
    literals = &ownLiterals, distances = &ownDistances;
}

void InflateStream::blockHeader() {
    last = bits(1);
    const unsigned type = bits(2);
    if (type == 0) {
        bits(held & 7);
        const unsigned n = bits(16), inverse = bits(16);
        if ((n ^ inverse) != 0xffff) throw BadPack("The pack is damaged (stored block).");
        stored = n, state = Stored;
    } else if (type == 1) {
        literals = &fixedLiterals, distances = &fixedDistances, state = Codes;
    } else if (type == 2) {
        dynamicTables(), state = Codes;
    } else {
        throw BadPack("The pack is damaged (block type).");
    }
}

void InflateStream::step() {
    if (outEnd > Window) { // Keep the window.
        std::memmove(out.data(), out.data() + outEnd - Window, Window);
        outEnd = outAt = Window;
    }
    const size_t stop = out.size() - LongestCopy - Slack;
    uint8_t *const o = out.data();
    while (state != Done && outEnd < stop) {
        const size_t before = outEnd;
        size_t at = outEnd;
        if (state == Block) {
            blockHeader();
        } else if (state == Stored) {
            for (; stored && at < stop; stored--) o[at++] = uint8_t(bits(8));
            if (!stored) state = last ? Done : Block;
        } else {
            while (at < stop) {
                const unsigned s = symbol(*literals);
                if (s < 256) { o[at++] = uint8_t(s); continue; }
                if (s == 256) { state = last ? Done : Block; break; }
                if (s > 285) throw BadPack("The pack is damaged (length).");
                const unsigned length = lengthBase[s - 257] + bits(lengthExtra[s - 257]), d = symbol(*distances);
                if (d > 29) throw BadPack("The pack is damaged (distance).");
                const size_t distance = distBase[d] + bits(distExtra[d]);
                if (distance > total - begin + (at - before)) throw BadPack("The pack is damaged (distance).");
                const uint8_t *from = o + at - distance;
                uint8_t *to = o + at;
                at += length;
                if (distance >= 8) for (unsigned i = 0; i < length; i += 8) std::memcpy(to + i, from + i, 8);
                else for (unsigned i = 0; i < length; i++) to[i] = from[i];
            }
        }
        total += at - before, outEnd = at;
        if (total > limit) throw BadPack("The pack is larger than allowed.");
    }
    if (state == Done) notCut();
}

size_t InflateStream::read(void *to, size_t size) {
    auto *p = static_cast<uint8_t *>(to);
    size_t done = 0;
    while (done < size) {
        if (outAt == outEnd) {
            if (state == Done) break;
            step();
            continue;
        }
        const size_t n = std::min(size - done, outEnd - outAt);
        std::memcpy(p + done, out.data() + outAt, n);
        done += n, outAt += n;
    }
    return done;
}

}  // namespace packs
}  // namespace launcher
