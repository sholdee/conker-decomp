// A small Zstandard decoder for the pictures of a texture pack that is one file (.rtz). It is written from RFC 8878.
// It has no large constant tables: the tables of zstd's own library equal bytes of the game, so this one
// computes them from the short rules of the RFC when a picture is unpacked. A texture pack is untrusted data: each read
// and each write is checked, and any mistake gives false. It leaves out dictionaries (a .rtz file has none) and the
// optional checksum of a frame, because the ZIP file has a CRC-32 for each picture.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <vector>

namespace RT64::Conker::Zstd {
    struct Bad {}; // Thrown inside this file only.
    inline void need(bool ok) { if (!ok) throw Bad{}; }
    inline int highBit(uint32_t value) { return 31 - __builtin_clz(value); }

    // The bytes of the file, read forward.
    struct Bytes {
        const uint8_t *at, *end;
        size_t left() const { return size_t(end - at); }
        Bytes take(size_t count) {
            need(count <= left());
            const Bytes part{at, at + count};
            at += count;
            return part;
        }
        uint64_t number(unsigned count) { // little endian
            const Bytes part = take(count);
            uint64_t value = 0;
            for (unsigned i = 0; i < count; ++i) value |= uint64_t(part.at[i]) << (8 * i);
            return value;
        }
    };

    // Bits read forward, from the lowest bit of each byte (the description of an FSE table).
    struct ForwardBits {
        const Bytes &bytes;
        size_t position = 0;
        uint32_t peek(unsigned count) const {
            uint32_t value = 0;
            for (unsigned i = 0; i < count; ++i) {
                const size_t bit = position + i;
                if (bit / 8 < bytes.left()) value |= uint32_t(bytes.at[bit / 8] >> (bit % 8) & 1) << i;
            }
            return value;
        }
        uint32_t read(unsigned count) {
            const uint32_t value = peek(count);
            position += count;
            need(position <= bytes.left() * 8);
            return value;
        }
    };

    // Bits read backward from the end. The highest set bit of the last byte marks the end.
    struct BackwardBits {
        const uint8_t *data;
        size_t size;
        int64_t left; // Below zero after a read past the start: those bits are zero.
        explicit BackwardBits(Bytes bytes) : data(bytes.at), size(bytes.left()) {
            need(size > 0 && data[size - 1]);
            left = int64_t(size - 1) * 8 + highBit(data[size - 1]);
        }
        uint32_t peek(unsigned count) const { // at most 31 bits
            if (!count) return 0;
            int64_t start = left - int64_t(count);
            unsigned missing = 0;
            if (start < 0) {
                missing = unsigned(std::min<int64_t>(-start, count));
                start = 0;
            }
            if (missing == count) return 0;
            uint64_t word = 0;
            const size_t byte = size_t(start) / 8;
            memcpy(&word, data + byte, std::min<size_t>(8, size - byte));
            const uint64_t value = word >> (start % 8) & ((uint64_t(1) << (count - missing)) - 1);
            return uint32_t(value << missing);
        }
        uint32_t read(unsigned count) {
            const uint32_t value = peek(count);
            left -= count;
            return value;
        }
    };

    struct FseTable {
        struct Entry { uint8_t symbol, bits; uint16_t base; };
        std::vector<Entry> entries;
        int accuracy = -1; // -1: none yet
    };

    // RFC 8878, 4.1.1: the states of a distribution. -1 is a probability "less than 1".
    inline void buildFse(FseTable &table, const std::vector<int> &chances, int accuracy) {
        const uint32_t size = 1u << accuracy;
        std::vector<uint32_t> next(chances.size());
        table.entries.assign(size, {});
        table.accuracy = accuracy;
        uint32_t high = size;
        for (size_t s = 0; s < chances.size(); ++s) {
            if (chances[s] >= 0) continue;
            table.entries[--high].symbol = uint8_t(s);
            next[s] = 1;
        }
        const uint32_t step = (size >> 1) + (size >> 3) + 3;
        uint32_t position = 0;
        for (size_t s = 0; s < chances.size(); ++s) {
            if (chances[s] <= 0) continue;
            next[s] = uint32_t(chances[s]);
            for (int i = 0; i < chances[s]; ++i) {
                table.entries[position].symbol = uint8_t(s);
                do position = (position + step) & (size - 1);
                while (position >= high);
            }
        }
        need(position == 0);
        for (auto &entry : table.entries) {
            const uint32_t state = next[entry.symbol]++;
            entry.bits = uint8_t(accuracy - highBit(state));
            entry.base = uint16_t((state << entry.bits) - size);
        }
    }

    // RFC 8878, 4.1.1: the description of a table in the file.
    inline void readFse(FseTable &table, Bytes &bytes, int maxAccuracy, size_t maxSymbols) {
        ForwardBits bits{bytes};
        const int accuracy = int(bits.read(4)) + 5;
        need(accuracy <= maxAccuracy);
        std::vector<int> chances;
        int remaining = 1 << accuracy;
        while (remaining > 0) {
            need(chances.size() < maxSymbols);
            const int width = highBit(uint32_t(remaining) + 1) + 1;
            const uint32_t low = (1u << (width - 1)) - 1;
            const uint32_t threshold = (1u << width) - 1 - uint32_t(remaining + 1);
            uint32_t value = bits.peek(unsigned(width));
            if ((value & low) < threshold) {
                value &= low;
                bits.read(unsigned(width - 1));
            } else {
                if (value > low) value -= threshold;
                bits.read(unsigned(width));
            }
            const int chance = int(value) - 1;
            remaining -= chance < 0 ? 1 : chance;
            chances.push_back(chance);
            if (chance == 0) {
                uint32_t repeat;
                do {
                    repeat = bits.read(2);
                    need(chances.size() + repeat <= maxSymbols);
                    chances.insert(chances.end(), repeat, 0);
                } while (repeat == 3);
            }
        }
        need(remaining == 0);
        bytes.take((bits.position + 7) / 8);
        buildFse(table, chances, accuracy);
    }

    struct FseState {
        const FseTable *table;
        uint32_t state;
        FseState(const FseTable &from, BackwardBits &bits) : table(&from), state(bits.read(unsigned(from.accuracy))) {}
        uint8_t symbol() const { return table->entries[state].symbol; }
        void next(BackwardBits &bits) {
            const auto &entry = table->entries[state];
            state = entry.base + bits.read(entry.bits);
        }
    };

    struct Huffman {
        struct Entry { uint8_t symbol, bits; };
        std::vector<Entry> entries;
        int width = 0; // 0: none yet
    };

    // RFC 8878, 4.2.1.
    inline void readHuffman(Huffman &table, Bytes &bytes) {
        std::vector<uint8_t> weights;
        const unsigned head = unsigned(bytes.number(1));
        if (head >= 128) {
            const unsigned count = head - 127;
            const Bytes part = bytes.take((count + 1) / 2);
            for (unsigned i = 0; i < count; ++i) weights.push_back(i % 2 ? part.at[i / 2] & 15 : part.at[i / 2] >> 4);
        } else {
            Bytes part = bytes.take(head);
            FseTable fse;
            readFse(fse, part, 6, 256);
            BackwardBits bits(part);
            FseState one(fse, bits), two(fse, bits);
            need(bits.left >= 0);
            for (FseState *now = &one, *other = &two;; std::swap(now, other)) {
                need(weights.size() < 254);
                weights.push_back(now->symbol());
                now->next(bits);
                if (bits.left < 0) {
                    weights.push_back(other->symbol());
                    break;
                }
            }
        }
        uint32_t total = 0;
        for (const uint8_t weight : weights) {
            need(weight <= 11);
            if (weight) total += 1u << (weight - 1);
        }
        need(total > 0);
        const int width = highBit(total) + 1;
        const uint32_t rest = (1u << width) - total;
        need(width <= 11 && (rest & (rest - 1)) == 0 && weights.size() < 256);
        weights.push_back(uint8_t(highBit(rest) + 1));
        table.width = width;
        table.entries.assign(size_t(1) << width, {});
        size_t position = 0;
        for (int weight = 1; weight <= width; ++weight) {
            for (size_t s = 0; s < weights.size(); ++s) {
                if (weights[s] != weight) continue;
                const size_t count = size_t(1) << (weight - 1);
                need(position + count <= table.entries.size());
                std::fill_n(table.entries.begin() + ptrdiff_t(position), count,
                            Huffman::Entry{uint8_t(s), uint8_t(width + 1 - weight)});
                position += count;
            }
        }
        need(position == table.entries.size());
    }

    inline void huffmanStream(const Huffman &table, Bytes bytes, uint8_t *out, size_t count) {
        BackwardBits bits(bytes);
        for (size_t i = 0; i < count; ++i) {
            const auto &entry = table.entries[bits.peek(unsigned(table.width))];
            out[i] = entry.symbol;
            bits.left -= entry.bits;
            need(bits.left >= 0);
        }
        need(bits.left == 0);
    }

    // The lengths of literals and matches: a code gives a first value and a number of more bits. The first value of a
    // code follows from the code before it (RFC 8878, tables 14 and 15).
    struct Code { uint32_t first; uint8_t bits; };
    struct Codes {
        std::vector<Code> literals, matches;
        FseTable literal, match, offset; // The predefined tables (RFC 8878, 3.1.1.3.2.2).
        static std::vector<Code> codes(uint32_t first, int plain, std::initializer_list<int> bits) {
            std::vector<Code> list;
            for (int i = 0; i < plain; ++i) list.push_back({first++, 0});
            for (const int count : bits) {
                list.push_back({first, uint8_t(count)});
                first += 1u << count;
            }
            return list;
        }
        // Pairs: how many symbols have which chance.
        static std::vector<int> chances(std::initializer_list<std::pair<int, int>> runs) {
            std::vector<int> list;
            for (const auto &[count, chance] : runs) list.insert(list.end(), size_t(count), chance);
            return list;
        }
        Codes() {
            literals = codes(0, 16, {1, 1, 1, 1, 2, 2, 3, 3, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16});
            matches = codes(3, 32, {1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16});
            buildFse(literal, chances({{1, 4}, {1, 3}, {11, 2}, {3, 1}, {9, 2}, {1, 3}, {1, 2}, {5, 1}, {4, -1}}), 6);
            buildFse(match, chances({{1, 1}, {1, 4}, {1, 3}, {6, 2}, {37, 1}, {7, -1}}), 6);
            buildFse(offset, chances({{6, 1}, {3, 2}, {15, 1}, {5, -1}}), 5);
        }
    };

    class Decoder {
        static constexpr size_t BlockMax = 128 * 1024;
        const Codes &codes;
        uint8_t *const out;
        const size_t size;
        size_t written = 0;
        // Of the frame.
        size_t start = 0;
        size_t offsets[3] = {};
        Huffman huffman;
        FseTable literal, match, offset;
        std::vector<uint8_t> literals;

        void readLiterals(Bytes &bytes) {
            need(bytes.left() > 0);
            const unsigned type = bytes.at[0] & 3, form = bytes.at[0] >> 2 & 3;
            if (type < 2) { // stored, or one byte repeated
                const unsigned head = form == 1 ? 2 : form == 3 ? 3 : 1;
                const size_t count = size_t(bytes.number(head) >> (head == 1 ? 3 : 4));
                need(count <= BlockMax);
                const Bytes part = bytes.take(type == 0 ? count : 1);
                if (type == 0) literals.assign(part.at, part.end);
                else literals.assign(count, part.at[0]);
                return;
            }
            const unsigned head = form < 2 ? 3 : form == 2 ? 4 : 5, width = form < 2 ? 10 : form == 2 ? 14 : 18;
            const uint64_t numbers = bytes.number(head) >> 4;
            const size_t count = size_t(numbers & ((1u << width) - 1));
            const size_t packed = size_t(numbers >> width & ((1u << width) - 1));
            need(count > 0 && count <= BlockMax);
            Bytes part = bytes.take(packed);
            if (type == 2) readHuffman(huffman, part);
            need(huffman.width > 0);
            literals.resize(count);
            if (form == 0) return huffmanStream(huffman, part, literals.data(), count);
            const size_t each = (count + 3) / 4;
            need(count >= 6 && each * 3 <= count);
            size_t sizes[3];
            for (size_t &bytesOf : sizes) bytesOf = size_t(part.number(2));
            for (int i = 0; i < 4; ++i)
                huffmanStream(huffman, i < 3 ? part.take(sizes[i]) : part, literals.data() + each * size_t(i),
                              i < 3 ? each : count - each * 3);
        }

        void readTable(FseTable &table, const FseTable &given, unsigned mode, Bytes &bytes, int maxAccuracy,
                       size_t maxSymbols) {
            if (mode == 0) table = given;
            else if (mode == 1) {
                const uint8_t symbol = uint8_t(bytes.number(1));
                need(symbol < maxSymbols);
                table.entries.assign(1, {symbol, 0, 0});
                table.accuracy = 0;
            }
            else if (mode == 2) readFse(table, bytes, maxAccuracy, maxSymbols);
            need(table.accuracy >= 0); // mode 3 repeats the last table
        }

        void copyLiterals(size_t &from, size_t count) {
            need(count <= literals.size() - from && count <= size - written);
            if (count) memcpy(out + written, literals.data() + from, count);
            from += count;
            written += count;
        }

        void copyMatch(size_t distance, size_t count) {
            need(distance > 0 && distance <= written - start && count <= size - written);
            uint8_t *to = out + written;
            const uint8_t *from = to - distance;
            if (distance >= count) memcpy(to, from, count);
            else for (size_t i = 0; i < count; ++i) to[i] = from[i];
            written += count;
        }

        size_t distance(size_t value, bool noLiterals) {
            if (value > 3) {
                offsets[2] = offsets[1];
                offsets[1] = offsets[0];
                return offsets[0] = value - 3;
            }
            const size_t index = value - 1 + (noLiterals ? 1 : 0);
            if (index == 0) return offsets[0];
            const size_t found = index < 3 ? offsets[index] : offsets[0] - 1;
            if (index > 1) offsets[2] = offsets[1];
            offsets[1] = offsets[0];
            return offsets[0] = found;
        }

        void block(Bytes bytes) {
            const size_t before = written;
            readLiterals(bytes);
            size_t count = size_t(bytes.number(1)), used = 0;
            if (count == 255) count = size_t(bytes.number(2)) + 0x7F00;
            else if (count >= 128) count = ((count - 128) << 8) + size_t(bytes.number(1));
            if (count) {
                const unsigned modes = unsigned(bytes.number(1));
                need((modes & 3) == 0);
                readTable(literal, codes.literal, modes >> 6, bytes, 9, codes.literals.size());
                readTable(offset, codes.offset, modes >> 4 & 3, bytes, 8, 32);
                readTable(match, codes.match, modes >> 2 & 3, bytes, 9, codes.matches.size());
                BackwardBits bits(bytes);
                FseState literalState(literal, bits), offsetState(offset, bits), matchState(match, bits);
                for (size_t i = 0; i < count; ++i) {
                    const Code &literalCode = codes.literals[literalState.symbol()];
                    const Code &matchCode = codes.matches[matchState.symbol()];
                    const unsigned offsetCode = offsetState.symbol();
                    const size_t value = (size_t(1) << offsetCode) + bits.read(offsetCode);
                    const size_t matched = matchCode.first + bits.read(matchCode.bits);
                    const size_t plain = literalCode.first + bits.read(literalCode.bits);
                    need(bits.left >= 0);
                    copyLiterals(used, plain);
                    copyMatch(distance(value, plain == 0), matched);
                    need(written - before <= BlockMax);
                    if (i + 1 == count) break;
                    literalState.next(bits);
                    matchState.next(bits);
                    offsetState.next(bits);
                }
                need(bits.left == 0);
            }
            else need(bytes.left() == 0);
            copyLiterals(used, literals.size() - used);
            need(written - before <= BlockMax);
        }

        void frame(Bytes &bytes) {
            const unsigned head = unsigned(bytes.number(1));
            const bool single = head >> 5 & 1;
            need(!(head >> 3 & 1));
            if (!single) bytes.number(1); // The window: the whole output is there, so it sets no limit.
            const unsigned dictionary = head & 3;
            if (dictionary) need(bytes.number(dictionary == 3 ? 4 : dictionary) == 0);
            const unsigned sizeForm = head >> 6;
            if (sizeForm || single) bytes.number(1u << sizeForm); // The ZIP file gives the size.
            start = written;
            offsets[0] = 1, offsets[1] = 4, offsets[2] = 8;
            huffman = {};
            literal = match = offset = {};
            for (bool last = false; !last;) {
                const uint32_t block3 = uint32_t(bytes.number(3));
                last = block3 & 1;
                const unsigned type = block3 >> 1 & 3;
                const size_t count = block3 >> 3;
                need(type < 3 && count <= BlockMax);
                const Bytes part = bytes.take(type == 1 ? 1 : count);
                if (type == 2) block(part);
                else {
                    need(count <= size - written);
                    if (type == 0 && count) memcpy(out + written, part.at, count);
                    if (type == 1 && count) memset(out + written, part.at[0], count);
                    written += count;
                }
            }
            if (head >> 2 & 1) bytes.number(4); // The checksum of the frame.
        }

    public:
        Decoder(const Codes &codes, uint8_t *out, size_t size) : codes(codes), out(out), size(size) {}
        void run(Bytes bytes) {
            while (bytes.left()) {
                const uint32_t magic = uint32_t(bytes.number(4));
                if (magic == 0xFD2FB528u) frame(bytes);
                else {
                    need((magic & 0xFFFFFFF0u) == 0x184D2A50u); // a frame to skip
                    bytes.take(size_t(bytes.number(4)));
                }
            }
            need(written == size);
        }
    };

    // Unpack data into exactly size bytes of out. False if the data is not whole.
    inline bool unpack(const uint8_t *data, size_t dataSize, uint8_t *out, size_t size) {
        try {
            static const Codes codes;
            Decoder(codes, out, size).run({data, data + dataSize});
            return true;
        } catch (const Bad &) {
            return false;
        }
    }
}
