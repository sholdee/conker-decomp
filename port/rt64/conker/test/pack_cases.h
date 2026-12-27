// CPU cases for texture packs: the checked reader (rt64_conker_pack.h), RT64's texture cache with a pack on
// the fake card of error_cases.h, and the zstd decoder. All pictures are plain colors that these cases make.
#pragma once
#include "../../../front/pack_name.h"
#include "../rt64_conker_pack.h"
#include "../rt64_conker_trim.h"
#include "../rt64_conker_zstd.h"
#include "error_cases.h"
#include "xxHash/xxh3.h"
#include "common/rt64_tmem_decoder.h"
#include "common/rt64_tmem_hasher.h"
#include "render/rt64_texture_cache.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <thread>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace RT64::Conker {
    using PackBytes = std::vector<uint8_t>;
    static_assert(PackHashVersion == TMEMHasher::CurrentHashVersion);

    inline void packCheck(bool ok, const std::string &what) { if (!ok) throw std::runtime_error("texture pack: " + what); }

    inline PackBytes packText(const std::string &text) { return {text.begin(), text.end()}; }

    // A DDS file of one plain color, 4 bytes for each pixel, with all its smaller sizes if mips is more than 1.
    inline PackBytes plainDds(uint32_t width, uint32_t height, uint32_t mips = 1) {
        PackBytes bytes(128);
        auto put = [&](size_t at, uint32_t value) { memcpy(&bytes[at], &value, 4); };
        memcpy(bytes.data(), "DDS ", 4);
        put(4, 124), put(8, 0x100F), put(12, height), put(16, width), put(20, width * 4), put(28, mips), put(76, 32), put(80, 0x41);
        put(88, 32), put(92, 0xFF), put(96, 0xFF00), put(100, 0xFF0000), put(104, 0xFF000000), put(108, 0x1000);
        for (uint32_t m = 0; m < mips; ++m)
            for (uint32_t i = std::max(width >> m, 1u) * std::max(height >> m, 1u); i; --i)
                for (const uint8_t part : {0, 255, 0, 255}) bytes.push_back(part);
        return bytes;
    }

    // A PNG file with these pixel bytes, stored and not packed. RT64 and stb_image do not compare the two checksums.
    inline PackBytes plainPng(uint32_t width, uint32_t height, const PackBytes &raw, uint8_t depth = 8, uint8_t type = 6, uint8_t lace = 0,
                              const PackBytes &first = {}) {
        PackBytes png = {0x89, 'P', 'N', 'G', 13, 10, 26, 10}, data = {0x78, 1};
        auto big = [](PackBytes &to, uint32_t value) { for (int i = 24; i >= 0; i -= 8) to.push_back(uint8_t(value >> i)); };
        auto chunk = [&](const char *name, const PackBytes &bytes) {
            big(png, uint32_t(bytes.size()));
            png.insert(png.end(), name, name + 4);
            png.insert(png.end(), bytes.begin(), bytes.end());
            big(png, 0);
        };
        for (size_t at = 0, size; at < raw.size(); at += size) {
            size = std::min<size_t>(raw.size() - at, 0xFFFF);
            for (const size_t value : {size_t(at + size == raw.size()), size & 255, size >> 8, ~size & 255, ~size >> 8 & 255}) data.push_back(uint8_t(value));
            data.insert(data.end(), raw.begin() + ptrdiff_t(at), raw.begin() + ptrdiff_t(at + size));
        }
        big(data, 0);
        PackBytes head;
        big(head, width), big(head, height);
        for (const uint8_t value : {depth, type, uint8_t(0), uint8_t(0), lace}) head.push_back(value);
        if (!first.empty()) chunk("CgBI", first);
        chunk("IHDR", head);
        const size_t half = data.size() / 2; // two parts, as a writer can make them
        chunk("IDAT", PackBytes(data.begin(), data.begin() + ptrdiff_t(half)));
        chunk("IDAT", PackBytes(data.begin() + ptrdiff_t(half), data.end()));
        chunk("IEND", {});
        return png;
    }

    // A ZIP file of stored files, or of one file with the given method and packed bytes.
    struct Zip {
        PackBytes bytes, list;
        unsigned count = 0;
        static void put(PackBytes &to, uint64_t value, unsigned size) {
            for (unsigned i = 0; i < size; ++i) to.push_back(uint8_t(value >> (8 * i)));
        }
        static uint32_t crc(const PackBytes &data) {
            uint32_t crc = ~0u;
            for (const uint8_t byte : data) {
                crc ^= byte;
                for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
            }
            return ~crc;
        }
        // size, if it is not 0, is the size that the directory names. wide puts the sizes and the place into a ZIP64 field.
        void add(const std::string &name, const PackBytes &data, unsigned method = 0, const PackBytes *packed = nullptr,
                 unsigned flags = 0, uint64_t size = 0, bool wide = false) {
            const PackBytes &stored = packed ? *packed : data;
            const uint32_t at = uint32_t(bytes.size());
            for (PackBytes *to : {&bytes, &list}) {
                put(*to, to == &bytes ? 0x04034B50 : 0x02014B50, 4);
                if (to == &list) put(*to, 20, 2);
                put(*to, 20, 2), put(*to, flags, 2), put(*to, method, 2), put(*to, 0, 4), put(*to, crc(data), 4);
                const bool zip64 = wide && to == &list;
                put(*to, zip64 ? ~0u : stored.size(), 4), put(*to, zip64 ? ~0u : size ? size : data.size(), 4);
                put(*to, name.size(), 2), put(*to, zip64 ? 28 : 0, 2);
                if (to == &list) put(*to, 0, 2), put(*to, 0, 2), put(*to, 0, 2), put(*to, 0, 4), put(*to, zip64 ? ~0u : at, 4);
                to->insert(to->end(), name.begin(), name.end());
                if (zip64) put(*to, 1, 2), put(*to, 24, 2), put(*to, size ? size : data.size(), 8), put(*to, stored.size(), 8), put(*to, at, 8);
            }
            bytes.insert(bytes.end(), stored.begin(), stored.end());
            count++;
        }
        // With the ZIP64 records at the end. The three numbers replace the right ones if they are not 0.
        PackBytes wideFile(uint64_t entries = 0, uint64_t size = 0, uint64_t start = 0, uint64_t record = 0) const {
            PackBytes out = bytes;
            out.insert(out.end(), list.begin(), list.end());
            const uint64_t at = out.size();
            put(out, 0x06064B50, 4), put(out, 44, 8), put(out, 45, 2), put(out, 45, 2), put(out, 0, 4), put(out, 0, 4);
            for (int i = 0; i < 2; ++i) put(out, entries ? entries : count, 8);
            put(out, size ? size : list.size(), 8), put(out, start ? start : bytes.size(), 8);
            put(out, 0x07064B50, 4), put(out, 0, 4), put(out, record ? record : at, 8), put(out, 1, 4);
            put(out, 0x06054B50, 4), put(out, 0, 4), put(out, 0xFFFF, 2), put(out, 0xFFFF, 2), put(out, ~0u, 4), put(out, ~0u, 4), put(out, 0, 2);
            return out;
        }
        PackBytes file(const std::string &comment = "") const {
            PackBytes out = bytes;
            out.insert(out.end(), list.begin(), list.end());
            put(out, 0x06054B50, 4), put(out, 0, 4), put(out, count, 2), put(out, count, 2);
            put(out, list.size(), 4), put(out, bytes.size(), 4), put(out, comment.size(), 2);
            out.insert(out.end(), comment.begin(), comment.end());
            return out;
        }
    };

    // A folder of its own for the files of the cases.
    struct PackFolder {
        std::filesystem::path root;
        PackFolder() {
            for (unsigned i = 0;; ++i) {
                root = std::filesystem::temp_directory_path() / ("conker-pack-cases-" + std::to_string(getpid()) + "-" + std::to_string(i));
                if (std::filesystem::create_directory(root)) return;
                if (i == 100) throw std::runtime_error("texture pack: no folder for the cases");
            }
        }
        ~PackFolder() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
        std::filesystem::path write(const std::string &name, const PackBytes &bytes) const {
            const auto path = root / std::filesystem::u8path(name);
            std::filesystem::create_directories(path.parent_path());
            std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
            return path;
        }
    };

    inline std::string packJson(const std::vector<std::string> &paths, const std::string &config = "") {
        std::string text = "{\"configuration\":{\"configurationVersion\":3,\"hashVersion\":5" + config + "},\"textures\":[";
        for (size_t i = 0; i < paths.size(); ++i)
            text += (i ? "," : "") + ("{\"path\":\"" + paths[i] + "\",\"hashes\":{\"rt64\":\"") + std::to_string(i + 1) + "\"}}";
        return text + "]}";
    }

    inline PackBytes hexBytes(const char *text) {
        PackBytes bytes;
        for (; text[0] && text[1]; text += 2) bytes.push_back(uint8_t(std::stoi(std::string(text, 2), nullptr, 16)));
        return bytes;
    }

    // plainDds(8, 8), packed by zlib and by zstd.
    constexpr const char *DdsDeflate = "73710956a8616060e0176060e06080600506086064200d80f43922b1ff33a011025834fd1fd91000";
    constexpr const char *DdsZstd = "28b52ffd6080008501003203080ee0e900002e28b13e8c9ed89c61a7b77c7ffffff93bfcfffdf9f3257e6b110504"
                                    "00fb1c255c0f43e9829b200f";
    // 60 lines "line N of the test, abcabc...", packed by zstd -19: Huffman literals, FSE tables and repeated offsets.
    constexpr const char *TextZstd =
        "28b52ffd642806ad050052871411a0ed06b56b7aaa026e2352ca70e9ef260cc714d2dddcdb6fedd1c714c2cdcccb67e5c1c714b2bdbcbb5fdd"
        "b1c714f23e7fffebc78f29449b75f5aa3af498429af72a2105414cb966586d0616c3080bba1742a06160bdfd3790e3161ea070d0f70732fedd"
        "be9ea66472f46eafa57d4882171982d23f91e26e6dea1f9649f177db1aed07e49114b90cddca3a6bbeb3fb8425e92a38eb8d2d6a55a157f9cc"
        "c4a3618b84662a060d53f41a9dd862962ca2f0abcc33a0fe";

    inline void probePackReader() {
        const Quiet quiet;
        unsigned cases = 0;
        // zstd
        std::string text;
        for (int i = 0; i < 60; ++i) {
            text += "line " + std::to_string(i) + " of the test, ";
            for (int k = 0; k < i % 7; ++k) text += "abc";
            text += "\n";
        }
        PackBytes packed = hexBytes(TextZstd), out(text.size());
        packCheck(Zstd::unpack(packed.data(), packed.size(), out.data(), out.size()) && out == packText(text), "zstd");
        packCheck(!Zstd::unpack(packed.data(), packed.size(), out.data(), out.size() - 1), "zstd with too little room");
        for (size_t cut = 0; cut < packed.size(); ++cut) {
            const PackBytes part(packed.begin(), packed.begin() + ptrdiff_t(cut));
            packCheck(!Zstd::unpack(part.data(), part.size(), out.data(), out.size()), "a cut zstd file");
        }
        for (size_t at = 0; at < packed.size() * 8; ++at) { // Any answer, but no crash (the test also runs with sanitizers).
            PackBytes changed = packed;
            changed[at / 8] ^= uint8_t(1 << at % 8);
            Zstd::unpack(changed.data(), changed.size(), out.data(), out.size());
        }
        cases++;

        // Pictures
        auto picture = [&](const std::string &name, PackBytes bytes, const std::string &reason, uint64_t size = 0) {
            size_t used = bytes.size();
            bytes.resize(used + 20);
            const std::string actual = checkPicture(bytes.data(), used, bytes.size());
            bytes.resize(used);
            packCheck(actual == reason, name + ": " + (actual.empty() ? "taken" : actual));
            if (reason.empty()) packCheck(pictureMemory(bytes) == size, name + ": another size");
            cases++;
        };
        auto with = [](PackBytes bytes, size_t at, uint32_t value) {
            memcpy(&bytes[at], &value, 4);
            return bytes;
        };
        auto cut = [](PackBytes bytes, size_t size) {
            bytes.resize(size);
            return bytes;
        };
        auto code = [&](const char *text, uint32_t side, size_t size) {
            PackBytes bytes = with(plainDds(side, side), 80, 4);
            memcpy(&bytes[84], text, 4);
            return cut(bytes, 128 + size);
        };
        const PackBytes good = plainDds(16, 8);
        const std::string isCut = "the file is cut", head = "its header is damaged", form = "its format is not supported",
                          side = "its size is not allowed", flat = "it is not one flat picture";
        picture("a plain DDS", good, "", 8 * 256);
        picture("smaller sizes", plainDds(8, 8, 4), "", 2048 + 1024 + 512 + 256);
        picture("DXT1", code("DXT1", 8, 32), "", 2 * 256);
        picture("DXT5 with sides that are no blocks", code("DXT5", 6, 64), "", 2 * 256);
        picture("one byte less", cut(good, good.size() - 1), isCut);
        picture("a cut header", cut(good, 100), "it is no DDS or PNG picture");
        picture("an empty file", {}, "it is no DDS or PNG picture");
        picture("a side of 0", with(good, 16, 0), side);
        picture("a side of 8193", with(good, 12, 8193), side);
        picture("sides of 4 G", with(with(good, 12, ~0u), 16, ~0u), side);
        picture("too many sizes", with(good, 28, 40), head);
        picture("more sizes than bytes", with(good, 28, 4), isCut);
        picture("a cube", with(good, 112, 0xFE00), flat);
        picture("an unknown code", code("ABCD", 8, 64), form);
        picture("16 bits for a pixel", with(good, 88, 16), form);
        const std::string data = "its pixel data is damaged";
        const PackBytes png = plainPng(4, 2, PackBytes(2 * 17));
        picture("PNG", png, "", 2 * 256);
        picture("PNG with 16 bits", plainPng(3, 2, PackBytes(2 * 25), 16), "", 2 * 256);
        picture("PNG with 1 bit", plainPng(9, 2, PackBytes(2 * 3), 1, 0), "", 2 * 256);
        picture("an interlaced PNG", plainPng(8, 8, PackBytes(15 + 64 * 4), 8, 6, 1), "", 8 * 256);
        picture("an interlaced PNG of one pixel", plainPng(1, 1, PackBytes(5), 8, 6, 1), "", 256);
        picture("a PNG of 65,540 pixels", with(png, 16, 0x04000100), side);
        picture("a PNG with one byte more", plainPng(4, 2, PackBytes(2 * 17 + 1)), data);
        picture("a PNG with much more data", plainPng(4, 2, PackBytes(1 << 19)), data);
        picture("a PNG with 2 MiB more", plainPng(4, 2, PackBytes(2 << 20)), "its file is too large for its pixels");
        picture("a PNG with one byte less", plainPng(4, 2, PackBytes(2 * 17 - 1)), data);
        picture("a PNG of Apple's form", plainPng(4096, 4096, PackBytes(64), 8, 6, 0, {0, 0, 0, 4, 0, 0, 0, 4}), head);
        picture("a PNG with a long header", with(png, 8, 0x0E000000), head);
        picture("a PNG with an unknown depth", plainPng(4, 2, PackBytes(2 * 17), 7), head);
        picture("a cut PNG", cut(png, png.size() - 13), isCut);
        picture("a PNG with a part that is too long", with(png, 33, 0xFFFFFF7F), isCut);

        // rt64.json
        auto database = [&](const std::string &name, const std::string &text, const std::string &reason, size_t entries,
                            size_t dropped) {
            std::string actual;
            size_t in = 0, bad = 0;
            const std::string clean = cleanDatabase(packText(text), actual, in, bad);
            packCheck(actual == reason && in == entries && bad == dropped, name + ": " + actual + ", " + std::to_string(in) +
                      " entries, " + std::to_string(bad) + " bad");
            packCheck(clean.empty() == !reason.empty(), name + ": the clean copy");
            if (!clean.empty()) {
                ReplacementDatabase read = json::parse(clean); // RT64's own reader
                packCheck(read.textures.size() == entries, name + ": RT64 reads another number");
                packCheck(read.config.defaultOperation == ReplacementOperation::Stream, name + ": a picture can stop the game");
                json whole = json::parse(text); // the file without cleaning; RT64 does not read a list with bad entries
                whole.erase("textures");
                const ReplacementConfiguration own = ReplacementDatabase(whole).config;
                packCheck(read.config.hashVersion == own.hashVersion && read.config.defaultShift == own.defaultShift &&
                          read.config.autoPath == own.autoPath, name + ": RT64 itself takes other defaults");
            }
            cases++;
        };
        const std::string damaged = "rt64.json is damaged";
        database("a good file", packJson({"a.dds", "b/c.png"}), "", 2, 0);
        const std::string one = "\"textures\":[{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"1\"}}]}";
        database("no configuration", "{" + one, "", 1, 0);
        database("an empty configuration", "{\"configuration\":{}," + one, "", 1, 0);
        database("an older configuration", "{\"configuration\":{\"configurationVersion\":2,\"hashVersion\":4}," + one, "", 1, 0);
        database("a configuration without a hash version", "{\"configuration\":{\"configurationVersion\":3}," + one, "", 1, 0);
        database("preload", packJson({"a.dds"}, ",\"defaultOperation\":\"preload\""), "", 1, 0);
        database("an empty file", "", damaged, 0, 0);
        database("a cut file", packJson({"a.dds"}).substr(0, 70), damaged, 0, 0);
        database("a list", "[]", damaged, 0, 0);
        database("depth", std::string(300000, '['), damaged, 0, 0);
        database("a newer hash", "{\"configuration\":{\"hashVersion\":6},\"textures\":[]}", "it is made for a newer version of RT64", 0, 0);
        database("a text as the version", "{\"configuration\":{\"hashVersion\":\"5\"}}", damaged, 0, 0);
        const auto deep = [](int levels) { return std::string(size_t(levels), '[') + std::string(size_t(levels), ']'); };
        database("closed brackets in the configuration", "{\"configuration\":{\"x\":" + deep(100000) + "}," + one, damaged, 0, 0);
        database("some brackets", "{\"configuration\":{\"x\":" + deep(30) + "}," + one, "", 1, 0);
        database("brackets in a text", "{\"x\":\"\\\"" + deep(100) + "\"," + one, "", 1, 0);
        const auto filters = [&](int count, size_t length) {
            std::string text = "{\"shiftFilters\":[";
            for (int i = 0; i < count; ++i)
                text += (i ? "," : "") + ("{\"wildcard\":\"*" + std::string(length, 'a')) + "\",\"shift\":\"none\"}";
            return text + "]," + one;
        };
        database("100 filters", filters(100, 20), "", 1, 0);
        database("101 filters", filters(101, 20), "it has too many filters", 0, 0);
        {
            std::vector<std::string> paths;
            for (int i = 0; i < 5000; ++i) paths.push_back(std::string(1000, 'a') + std::to_string(i) + ".dds");
            std::string much = packJson(paths);
            much.insert(1, filters(100, 1000).substr(1, filters(100, 1000).find("]") ) + ",");
            database("filters with too much work", much, "it has too many filters", 5000, 0);
        }
        database("marks that turn the text", "{\"textures\":[{\"path\":\"a\\u202egnp.dds\",\"hashes\":{\"rt64\":\"1\"}},"
                 "{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"2\"}}]}", "", 1, 1);
        database("no textures", "{}", "rt64.json names no texture", 0, 0);
        database("textures of another type", "{\"textures\":{}}", damaged, 0, 0);
        database("bad entries", "{\"textures\":[7,{},{\"path\":3},{\"path\":\"../x.dds\",\"hashes\":{\"rt64\":\"1\"}},"
                 "{\"path\":\"/x.dds\",\"hashes\":{\"rt64\":\"1\"}},{\"path\":\"C:/x.dds\",\"hashes\":{\"rt64\":\"1\"}},"
                 "{\"path\":\"a\\\\..\\\\b\",\"hashes\":{\"rt64\":\"1\"}},{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"0\"}},"
                 "{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"xyz\"}},{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"A1\"}}]}", "", 1, 9);

        // Whole packs: a folder, and one file with each packing.
        const PackFolder folder;
        const PackBytes dds = plainDds(8, 8), list = packText(packJson({"a.dds", "sub/b.dds"}));
        folder.write("folder/rt64.json", list);
        folder.write("folder/a.dds", dds);
        folder.write("folder/sub/b.dds", good);
        folder.write("folder/readme.txt", packText("text"));
        auto zip = [&](unsigned method, const PackBytes *packed) {
            Zip zip;
            zip.add("rt64.json", list);
            zip.add("a.dds", dds, method, packed);
            zip.add("sub/b.dds", good);
            zip.add("../out.dds", good);
            return zip;
        };
        const PackBytes deflated = hexBytes(DdsDeflate), zstd = hexBytes(DdsZstd);
        folder.write("stored.rtz", zip(0, nullptr).file("a comment"));
        folder.write("deflate.RTZ", zip(8, &deflated).file());
        folder.write("zstd.rtz", zip(93, &zstd).file());
        auto load = [](const Pack &pack, const std::string &path) {
            PackBytes bytes(pack.getSize(path));
            return !bytes.empty() && pack.load(path, bytes.data(), bytes.size()) ? bytes : PackBytes();
        };
        const auto wanted = load(*openPack(folder.root / "folder"), "a.dds");
        for (const char *name : {"folder", "stored.rtz", "deflate.RTZ", "zstd.rtz"}) {
            const auto pack = openPack(folder.root / name);
            packCheck(pack->failure.empty() && pack->entries == 2 && !pack->dropped, std::string(name) + ": " + pack->failure);
            size_t files = 0;
            for (auto it = pack->begin(); it != pack->end(); ++it) files++;
            packCheck(files == 3, std::string(name) + ": other files than the pack has");
            packCheck(!wanted.empty() && load(*pack, "a.dds") == wanted, std::string(name) + ": another picture");
            packCheck(!load(*pack, "sub/b.dds").empty() && pack->exists("SUB/B.dds") && !pack->exists("../out.dds") &&
                      load(*pack, "../folder/a.dds").empty(), std::string(name) + ": paths");
            cases++;
        }
        auto fails = [&](const std::string &name, const PackBytes *bytes, const std::string &reason) {
            if (bytes) folder.write(name, *bytes);
            const auto pack = openPack(folder.root / name);
            packCheck(pack->failure == reason, name + ": " + pack->failure);
            packCheck(!pack->exists("a.dds") || load(*pack, ReplacementDatabaseFilename).empty(), name + ": RT64 gets a list");
            cases++;
        };
        const std::string broken = "the file is damaged";
        PackBytes file = zip(0, nullptr).file();
        fails("missing", nullptr, "it is missing");
        for (size_t size : {size_t(0), size_t(10), size_t(500), file.size() - 1}) {
            const PackBytes part(file.begin(), file.begin() + ptrdiff_t(size));
            fails("cut" + std::to_string(size) + ".rtz", &part, broken);
        }
        Zip locked = zip(0, nullptr), odd = locked, none;
        locked.add("c.dds", dds, 0, nullptr, 1);
        odd.add("c.dds", dds, 12);
        none.add("a.dds", dds);
        const PackBytes lockedFile = locked.file(), oddFile = odd.file(), noneFile = none.file();
        fails("locked.rtz", &lockedFile, "it is encrypted");
        fails("odd.rtz", &oddFile, "its compression is unknown");
        fails("none.rtz", &noneFile, "rt64.json is missing");
        folder.write("empty/a.dds", dds);
        fails("empty", nullptr, "rt64.json is missing");
        // Each byte changed, with each packing: the picture is right or not there.
        for (const PackBytes &whole : {file, zip(8, &deflated).file(), zip(93, &zstd).file()}) {
            for (size_t at = 0; at < whole.size(); ++at) {
                PackBytes changed = whole;
                changed[at] ^= 0x55;
                const auto pack = openPack(folder.write("changed.rtz", changed));
                if (!pack->failure.empty()) continue;
                const PackBytes picture = load(*pack, "a.dds");
                packCheck(picture.empty() || picture == wanted, "a damaged file gives a wrong picture");
            }
            cases++;
        }
        // ZIP64, with right and with wrong numbers
        {
            Zip wide;
            wide.add("rt64.json", list, 0, nullptr, 0, 0, true);
            wide.add("a.dds", dds, 8, &deflated, 0, 0, true);
            const auto pack = openPack(folder.write("wide.rtz", wide.wideFile()));
            packCheck(pack->failure.empty() && load(*pack, "a.dds") == wanted, "a ZIP64 file: " + pack->failure);
            const uint64_t most = ~uint64_t(0), start = wide.bytes.size();
            for (const PackBytes &bytes : {wide.wideFile(most), wide.wideFile(0, most), wide.wideFile(0, 0, most), wide.wideFile(0, most - start + 6),
                                           wide.wideFile(0, 0, 0, most - 9), wide.wideFile(3)}) fails("wrong.rtz", &bytes, broken);
        }
        // Sizes that the packed bytes cannot give, a name with a zero byte, and two files with one name: the first one counts.
        {
            Zip odd;
            odd.add("rt64.json", list);
            odd.add("a.dds", dds, 8, &deflated);
            odd.add("a.dds", packText("another file"));
            odd.add("large.dds", dds, 0, nullptr, 0, 300 << 20);
            odd.add("large8.dds", dds, 8, &deflated, 0, 300 << 20);
            odd.add("large93.dds", dds, 93, &zstd, 0, 300 << 20);
            odd.add("wide.dds", dds, 8, &deflated, 0, uint64_t(1) << 63, true);
            odd.add(std::string("b\0.dds", 6), dds);
            const auto pack = openPack(folder.write("odd.rtz", odd.file()));
            packCheck(pack->failure.empty() && load(*pack, "a.dds") == wanted, "two files with one name");
            for (const std::string &name : {std::string("large.dds"), std::string("large8.dds"), std::string("large93.dds"), std::string("wide.dds"),
                                            std::string("b\0.dds", 6)}) packCheck(!pack->getSize(name), "a wrong entry: " + name);
            cases++;
        }
        // The end of an opening, by the time and by a stop, also while a large list is read
        {
            PackEnd over;
            over.last = {};
            packCheck(openPackFolder(folder.root / "folder", over)->failure == "it takes too long to read", "no end for a slow folder");
            const std::string stopped = "the opening was stopped";
            packCheck(openPack(folder.root / "folder", [] { return true; })->failure == stopped &&
                      openPack(folder.root / "stored.rtz", [] { return true; })->failure == stopped, "the stop of an opening");
            std::string text = "{\"textures\":[";
            while (text.size() < 12 << 20) text += "{},";
            const PackBytes large = packText(text + "{}]}");
            PackEnd end;
            int asked = 0;
            end.stop = [&] { return ++asked == 3; };
            std::string reason;
            size_t in, bad;
            cleanDatabase(large, reason, in, bad, 1024, end);
            packCheck(reason == stopped && asked == 3, "the stop while a list is read: " + reason);
            packCheck(openPack(folder.root / "folder", [] { return false; })->failure.empty(), "an opening without a stop");
            packCheck(openPack(folder.root / "folder", {}, 0)->failure == "it takes too long to read", "a shorter time for an opening");
            cases++;
        }
        // The directory names fewer bytes than the packed picture gives: it is not loaded.
        for (const unsigned method : {8u, 93u}) {
            Zip shorter;
            shorter.add("rt64.json", list);
            shorter.add("a.dds", PackBytes(dds.begin(), dds.end() - 1), method, method == 8 ? &deflated : &zstd);
            const auto pack = openPack(folder.write("small.rtz", shorter.file()));
            packCheck(pack->failure.empty() && load(*pack, "a.dds").empty(), "a picture with more bytes than its entry names");
            cases++;
        }

        // Entries without a path: the name of the file is the hash as the list writes it.
        folder.write("names/rt64.json", packText("{\"textures\":[{\"hashes\":{\"rt64\":\"a1\"}},{\"hashes\":{\"rt64\":\"00000000000000b2\"}},"
                                                 "{\"hashes\":{\"rt64\":\"c3\"}}]}"));
        for (const char *name : {"a1", "00000000000000b2", "00000000000000c3"}) folder.write(std::string("names/") + name + ".dds", dds);
        const auto byName = openPack(folder.root / "names");
        const PackBytes byNameList = load(*byName, ReplacementDatabaseFilename);
        ReplacementDatabase names64 = json::parse(byNameList.begin(), byNameList.end());
        std::unordered_map<uint64_t, ReplacementResolvedPath> found;
        names64.resolvePaths(byName.get(), 0, found, false);
        packCheck(found.size() == 2 && found[0xA1].relativePath == "a1.dds" && found[0xB2].relativePath == "00000000000000b2.dds",
                  "a picture that only its name connects to the hash");
        cases++;

#ifndef _WIN32
        // Links: inside the pack yes, out of it no.
        folder.write("secret.dds", dds);
        std::filesystem::create_symlink("../secret.dds", folder.root / "folder/out.dds");
        std::filesystem::create_symlink("a.dds", folder.root / "folder/in.dds");
        const auto linked = openPack(folder.root / "folder");
        packCheck(linked->exists("in.dds") && !linked->exists("out.dds") && !load(*linked, "in.dds").empty(), "links");
        cases++;
        // A file that changes after the pack was opened: a link out of the pack, a folder outside, and a pipe.
        for (int kind = 0; kind < 3; ++kind) {
            const std::filesystem::path root = folder.root / ("later" + std::to_string(kind));
            folder.write(root.filename().u8string() + "/rt64.json", list);
            folder.write(root.filename().u8string() + "/sub/a.dds", dds);
            folder.write("outside/a.dds", dds);
            const auto pack = openPack(root);
            packCheck(!load(*pack, "sub/a.dds").empty(), "the file before the change");
            if (kind == 1) {
                std::filesystem::rename(root / "sub", root / "old");
                std::filesystem::create_directory_symlink("../outside", root / "sub");
            }
            else {
                std::filesystem::remove(root / "sub/a.dds");
                if (!kind) std::filesystem::create_symlink("../../secret.dds", root / "sub/a.dds");
                else packCheck(!mkfifo((root / "sub/a.dds").c_str(), 0600), "no pipe");
            }
            packCheck(load(*pack, "sub/a.dds").empty(), "a file that changed later is read");
            cases++;
        }
#endif

        // The list of the menu
        folder.write(".part/rt64.json", list);
        packCheck(listPacks(folder.root / "nothing").empty(), "a missing folder has packs");
        const auto names = listPacks(folder.root);
        auto has = [&](const char *name) { return std::find(names.begin(), names.end(), name) != names.end(); };
        packCheck(has("folder") && has("stored.rtz") && has("deflate.RTZ") && !has(".part") && !has("empty") && !has("secret.dds") &&
                  std::is_sorted(names.begin(), names.end(), [](const std::string &a, const std::string &b) {
                      return strcasecmp(a.c_str(), b.c_str()) < 0; }), "the list of packs");
        cases++;
        printf("texture packs, reader passed (%u)\n", cases);
    }

    // Files in memory. A read can wait until the case lets it go on.
    struct MemoryFiles : PackFiles {
        std::vector<PackBytes> bytes;
        std::shared_ptr<std::atomic<int>> reads = std::make_shared<std::atomic<int>>(0);
        std::shared_ptr<std::atomic<bool>> counted = std::make_shared<std::atomic<bool>>(true); // the main memory, within its limit
        std::shared_ptr<std::atomic<bool>> fail = std::make_shared<std::atomic<bool>>(false); // The computer has no free memory.
        std::string failing;                                                                         // Only for this picture, or for all.
        std::shared_ptr<std::atomic<int>> fails = std::make_shared<std::atomic<int>>(0);
        std::chrono::microseconds delay{0};
        void add(const std::string &path, PackBytes data) {
            files.push_back({path, data.size()});
            bytes.push_back(std::move(data));
        }
        bool read(size_t index, uint8_t *to) const override {
            if (files[index].path != ReplacementDatabaseFilename) {
                ++*reads;
                const uint64_t memory = PictureMemory::used();
                if (memory < files[index].size || memory > PictureMemory::limit) *counted = false;
                std::this_thread::sleep_for(delay);
                if (*fail && (failing.empty() || failing == files[index].path)) {
                    ++*fails;
                    throw std::bad_alloc();
                }
            }
            std::copy(bytes[index].begin(), bytes[index].end(), to);
            return true;
        }
    };

    // The main memory over several threads: small pictures together up to the limit, a large one alone, and a picture that
    // needs more after its header is read.
    inline void probePictureMemory() {
        std::atomic<uint64_t> now = 0, most = 0;
        std::atomic<bool> alone = true;
        std::vector<std::thread> threads;
        const uint64_t limit = PictureMemory::limit;
        for (int t = 0; t < 8; ++t) threads.emplace_back([&, t] {
            for (int i = 0; i < 200; ++i) {
                PictureMemory memory;
                packCheck(PictureMemory::current() == &memory, "the memory of this thread");
                const auto take = [&](uint64_t bytes) {
                    memory.need(bytes);
                    const uint64_t sum = now += bytes;
                    uint64_t old = most;
                    while (old < sum && !most.compare_exchange_weak(old, sum)) {}
                    if (bytes > limit && sum != bytes) alone = false;
                    std::this_thread::sleep_for(std::chrono::microseconds(20));
                    now -= bytes;
                };
                take(limit / 3);
                if ((i + t) % 5 == 0) take(limit * 2);
                if ((i + t) % 3 == 0) take(limit / 2);
            }
        });
        for (std::thread &thread : threads) thread.join();
        packCheck(alone && most == limit * 2 && !PictureMemory::used() && !PictureMemory::current(), "the limit of the main memory does not hold");
#ifdef __GLIBC__
        // The buffers themselves: four threads read a PNG file of 16 MiB. Each one alone needs about 50 MiB here.
        mallopt(M_MMAP_THRESHOLD, 1 << 20); // Large buffers go back to the system at once.
        auto files = std::make_unique<MemoryFiles>();
        files->add(ReplacementDatabaseFilename, packText(packJson({"p.png"})));
        files->add("p.png", plainPng(2048, 2048, PackBytes(2048 * (2048 * 4 + 1))));
        Pack pack(std::move(files));
        const auto memory = [](const char *name) {
            std::ifstream status("/proc/self/status");
            for (std::string line; std::getline(status, line);)
                if (!line.compare(0, strlen(name), name)) return strtoull(line.c_str() + strlen(name), nullptr, 10) >> 10;
            throw std::runtime_error("texture pack: no memory numbers");
        };
        std::ofstream("/proc/self/clear_refs") << 5; // VmHWM starts again
        const uint64_t before = memory("VmRSS:");
        PictureMemory::limit = 140u << 20;
        std::atomic<int> good = 0;
        threads.clear();
        for (int t = 0; t < 4; ++t) threads.emplace_back([&] {
            PictureMemory memory;
            std::vector<uint8_t> bytes;
            good += loadPicture(pack, "p.png", bytes, memory);
            std::vector<uint8_t>().swap(bytes);
        });
        for (std::thread &thread : threads) thread.join();
        PictureMemory::limit = limit;
        const uint64_t peak = memory("VmHWM:") - before;
        packCheck(good == 4 && peak < 70, "four PNG files take " + std::to_string(peak) + " MiB at once");
        packCheck(knownPictureMemory(pack, "p.png") == uint64_t(2048) * 2048 * 4, "the size of the picture on the card");
#endif
        const std::runtime_error card("the graphics card has no free memory (x)"), computer("the computer has no free memory (x)"),
            lost("the graphics device was lost (x)");
        packCheck(cardFull(card) && !computerFull(card) && computerFull(computer) && !cardFull(computer) && computerFull(std::bad_alloc()) &&
                  !cardFull(std::bad_alloc()) && !cardFull(lost) && !computerFull(lost), "the kinds of errors");
        {
            PictureMemory own;
            void *bytes = pictureAlloc(nullptr, 16);
            packCheck(bytes && !own.failed, "memory for stb_image");
            volatile size_t much = SIZE_MAX / 2;
            packCheck(!pictureAlloc(nullptr, much) && own.failed, "no memory for stb_image");
            free(bytes);
        }
        puts("texture packs, main memory passed");
    }

    // The fake card with memory that a copy can write. All its blocks are the same bytes, and nothing reads them.
    struct PackCard : FakeDevice {
        static inline std::atomic<int> wait = 0; // milliseconds that each work for the card takes
        // The images of the pack (8 x 8 and more), their bytes, and the bytes that the card has.
        static inline std::mutex mutex;
        static inline std::unordered_map<uintptr_t, uint64_t> images;
        static inline uint64_t taken = 0, room = UINT64_MAX;
        static inline unsigned refusals = 0;
        PackCard() {
            vkWaitForFences = [](VkDevice, uint32_t, const VkFence *, VkBool32, uint64_t) {
                std::this_thread::sleep_for(std::chrono::milliseconds(wait));
                return VK_SUCCESS;
            };
            static std::vector<uint8_t> shared(size_t(256) << 20);
            vkCmdCopyBufferToImage = [](auto...) {};
            VmaVulkanFunctions f = fakeMemory();
            f.vkMapMemory = [](VkDevice, VkDeviceMemory, VkDeviceSize offset, VkDeviceSize, VkMemoryMapFlags, void **data) {
                *data = shared.data() + offset;
                return VK_SUCCESS;
            };
            f.vkCreateImage = [](VkDevice, const VkImageCreateInfo *info, const VkAllocationCallbacks *, VkImage *image) {
                const uint64_t bytes = std::min(info->extent.width, info->extent.height) >= 8 ? uint64_t(info->extent.width) * info->extent.height * 4 : 0;
                std::lock_guard lock(mutex);
                if (bytes > room - std::min(room, taken)) {
                    refusals++;
                    return VK_ERROR_OUT_OF_DEVICE_MEMORY;
                }
                const VkResult result = fakeCreate("vkCreateImage", image);
                if (result == VK_SUCCESS && bytes) {
                    images[uintptr_t(*image)] = bytes;
                    taken += bytes;
                }
                return result;
            };
            f.vkDestroyImage = [](VkDevice, VkImage image, const VkAllocationCallbacks *) {
                std::lock_guard lock(mutex);
                if (const auto at = images.find(uintptr_t(image)); at != images.end()) {
                    taken -= at->second;
                    images.erase(at);
                }
            };
            allocator = fakeAllocator(f);
        }
    };

    // RT64's texture cache with a pack: its threads and the maps run as in play.
    inline void probePackCache(uint32_t threads) {
        const Quiet quiet;
        unsigned cases = 0;
        // It lives until the process ends, as in probeOneFilePack.
        struct Card {
            PackCard device;
            RenderWorker direct{&device, "test direct", RenderCommandListType::DIRECT}, copy{&device, "test copy", RenderCommandListType::COPY};
            TextureCache cache;
            explicit Card(uint32_t threads) : cache(&direct, &copy, threads, nullptr) {}
        };
        TextureCache &cache = (new Card(threads))->cache;
        cache.setReplacementPoolMaxSize(1 << 20);
        uint64_t frame = 1;
        auto upload = [&](uint64_t hash) {
            const uint8_t bytes[16] = {};
            cache.queueGPUUploadTMEM(hash, frame, bytes, sizeof bytes, 4, 4, 0, LoadTile{}, false);
        };
        // Whether the texture of the game has a picture of the pack now, and its scale.
        auto replaced = [&](uint64_t hash) {
            uint32_t index;
            interop::float2 scale;
            interop::float3 size;
            bool on = false, mips, half;
            packCheck(cache.useTexture(hash, frame, index, scale, size, on, mips, half), "a texture of the game is lost");
            return on ? scale.x : 0.0f;
        };
        auto soon = [&](const std::string &what, const std::function<bool()> &done) {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
            while (!done()) {
                packCheck(std::chrono::steady_clock::now() < end, what);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        };
        auto idle = [&] { soon("RT64 does not come to rest", [&] {
                // Both locks at once, because a texture goes from one thread to the other.
                std::scoped_lock lock(cache.streamDescStackMutex, cache.uploadQueueMutex);
                return !cache.streamDescStackActiveCount && cache.streamDescStack.empty() && !cache.conkerUploading &&
                       cache.uploadQueue.empty() && cache.resolvedPathQueue.empty() && cache.streamResultQueue.empty();
            }); };
        auto load = [&](std::unique_ptr<MemoryFiles> files, PackKeep keep = nullptr) {
            auto pack = std::make_unique<Pack>(std::move(files), PackEnd{}, keep);
            packCheck(pack->failure.empty(), pack->failure);
            cache.waitForGPUUploads();
            cache.conkerPacks.push_back(std::move(pack));
            packCheck(cache.loadReplacementDirectories({ReplacementDirectory("memory")}) && !cache.conkerPacks[0], "RT64 refuses the pack");
            cache.conkerPacks.clear();
        };
        // Hash 1 has a picture of 8 x 8, hash 2 a broken file, hash 3 names a file that is not there, hash 4 has 16 x 16.
        auto files = [&] {
            auto files = std::make_unique<MemoryFiles>();
            files->add(ReplacementDatabaseFilename, packText(packJson({"a.dds", "bad.dds", "gone.dds", "d.dds"})));
            files->add("a.dds", plainDds(8, 8));
            files->add("bad.dds", packText("no picture at all, only a few words in a file of this name"));
            files->add("d.dds", plainDds(16, 16));
            return files;
        };
        for (uint64_t hash = 1; hash <= 5; ++hash) upload(hash);
        cache.waitForGPUUploads();
        packCheck(!replaced(1) && !replaced(4), "a picture without a pack");
        // The pack comes when the textures are already there, as from the menu.
        auto first = files();
        const auto reads = first->reads;
        load(std::move(first));
        idle();
        packCheck(replaced(1) == 2 && replaced(4) == 4, "the pictures of the pack are not there");
        packCheck(!replaced(2) && !replaced(3) && !replaced(5), "a picture that the pack does not have");
        packCheck(*reads == 3, "other reads than one for each picture");
        cases++;
        // The game uploads a texture again after RT64 removed it. The broken file is not read again.
        std::vector<uint64_t> gone;
        auto renew = [&] {
            frame += 1000;
            cache.evict(frame, gone);
            packCheck(gone.size() == 5, "the textures stay");
            for (uint64_t hash = 1; hash <= 5; ++hash) upload(hash);
            cache.waitForGPUUploads();
            idle();
        };
        renew();
        packCheck(replaced(1) == 2 && !replaced(2) && *reads == 3, "a picture is lost, or a broken file is read again");
        packCheck(cache.textureMap.replacementMap.fileSystemStreamResolvedPaths[0].empty(), "a broken file keeps its wait list");
        cases++;
        // Off
        cache.waitForGPUUploads();
        packCheck(cache.loadReplacementDirectories({}), "off");
        idle();
        packCheck(!replaced(1) && !replaced(4), "a picture stays after the pack is off");
        uint64_t used, cached, limit;
        cache.getReplacementPoolStats(used, cached, limit);
        packCheck(!used && !cached && cache.textureMap.replacementMap.fileSystems.empty(), "memory stays after the pack is off");
        renew();
        packCheck(!replaced(1), "a new texture of the game gets a picture of a pack that is off");
        cases++;
        // The names for keep have hash version 5. A pack with older names would lose all pictures, so it is refused with the reason.
        for (int version = 1; version <= 5; ++version) {
            const PackBytes list = packText("{\"configuration\":{\"configurationVersion\":3,\"hashVersion\":" + std::to_string(version) +
                                            "},\"textures\":[{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"1\"}}]}");
            std::string reason;
            size_t in, bad;
            cleanDatabase(list, reason, in, bad, 1024, {}, [](uint64_t) { return true; });
            packCheck(version == 5 ? reason.empty() && in == 1 : reason.find("older version of RT64") != reason.npos,
                      "text and menus only with hash version " + std::to_string(version) + ": " + reason);
            reason.clear();
            cleanDatabase(list, reason, in, bad);
            packCheck(reason.empty() && in == 1, "a whole pack with hash version " + std::to_string(version));
        }
        cases++;
        // Only some names: the other pictures are never read and do not count as memory. RT64 has the whole pack again after it.
        {
            const PackKeep fourth = [](uint64_t name) { return name == 4; };
            const uint64_t large = plainDds(16, 16).size(), all = Pack(files()).pictureBytes;
            packCheck(Pack(files(), {}, fourth).pictureBytes == large && all > large, "the memory of a part of the pack");
            auto part = files();
            const auto reads = part->reads;
            load(std::move(part), fourth);
            idle();
            packCheck(!replaced(1) && replaced(4) == 4 && *reads == 1, "a picture that is left out is read");
            load(files());
            idle();
            packCheck(replaced(1) == 2 && replaced(4) == 4, "the whole pack does not come back");
            packCheck(cache.loadReplacementDirectories({}), "off");
            idle();
        }
        cases++;
        // Too little room: only the smaller of the two pictures (2,048 and 4,096 bytes) fits.
        cache.setReplacementPoolMaxSize(3500);
        auto limited = files();
        const auto cacheReads = limited->reads;
        load(std::move(limited));
        idle();
        packCheck(replaced(1) == 2 && !replaced(4), "the limit of the pack does not hold");
        cache.getReplacementPoolStats(used, cached, limit);
        packCheck(used <= limit && cached <= limit && !cache.conkerPending, "more memory than the limit");
        cases++;
        // The game goes on and uses the same textures in each frame. The file is not read before there is room.
        auto play = [&](std::initializer_list<uint64_t> hashes, int frames) {
            for (int i = 0; i < frames; ++i) {
                frame++;
                for (const uint64_t hash : hashes) replaced(hash);
                cache.evict(frame, gone);
                idle();
            }
        };
        int before = *cacheReads;
        play({1, 2, 3, 4, 5}, 100);
        packCheck(*cacheReads == before && !replaced(4), "a picture without room is read again and again");
        cache.setReplacementPoolMaxSize(1 << 20);
        play({1, 2, 3, 4, 5}, 2);
        packCheck(replaced(1) == 2 && replaced(4) == 4 && *cacheReads == before + 1, "a picture without room does not come later");
        cases++;
        // Room for one of the two. The other picture comes when the game no longer uses the first texture.
        packCheck(cache.loadReplacementDirectories({}), "off");
        play({4}, 1000);
        cache.setReplacementPoolMaxSize(5000);
        load(files());
        idle();
        upload(1);
        cache.waitForGPUUploads();
        idle();
        packCheck(replaced(4) == 4 && !replaced(1), "the second picture is there without room");
        play({1}, 1000);
        packCheck(replaced(1) == 2 && cache.textureMap.replacementMap.conkerRefused.empty(), "a picture does not come when there is room");
        cases++;
        // The limit also holds while a picture is on its way: many pictures at once on a slow card.
        auto many = [&] {
            auto files = std::make_unique<MemoryFiles>();
            std::vector<std::string> paths;
            for (int i = 1; i <= 8; ++i) paths.push_back("p" + std::to_string(i) + ".dds");
            files->add(ReplacementDatabaseFilename, packText(packJson(paths)));
            for (const std::string &path : paths) files->add(path, plainDds(8, 8));
            files->delay = std::chrono::milliseconds(2);
            return files;
        };
        auto within = [&](const std::string &what) {
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(used <= limit && cached <= limit && !cache.conkerPending && cache.conkerGranted.empty(), what);
        };
        packCheck(cache.loadReplacementDirectories({}), "off");
        play({}, 1000);
        for (uint64_t hash = 1; hash <= 8; ++hash) upload(hash);
        cache.waitForGPUUploads();
        cache.setReplacementPoolMaxSize(5000);
        PackCard::wait = 10;
        const uint64_t mainLimit = PictureMemory::limit;
        for (const uint64_t limitNow : {mainLimit, uint64_t(3000)}) { // 3,000: main memory for two of these pictures at once
            PictureMemory::limit = limitNow;
            auto eight = many();
            const auto counted = eight->counted;
            load(std::move(eight));
            idle();
            within("pictures that come together take more than the limit");
            int there = 0;
            for (uint64_t hash = 1; hash <= 8; ++hash) there += replaced(hash) != 0;
            packCheck(there == 2, "not two of eight pictures");
            packCheck(*counted && !PictureMemory::used(), "a picture loads without room in the main memory");
            cases++;
        }
        PictureMemory::limit = mainLimit;
        PackCard::wait = 0;
        // Exactly enough room, for each kind of file, after a refusal.
        for (const auto &[name, bytes] : {std::pair<std::string, PackBytes>("a.dds", plainDds(256, 256)), {"a.dds", plainDds(256, 256, 9)},
                                          {"a.png", plainPng(256, 256, PackBytes(256 * 1025))}}) {
            packCheck(cache.loadReplacementDirectories({}), "off");
            play({}, 1000);
            size_t size = bytes.size();
            PackBytes clean = bytes;
            clean.resize(size + 20);
            packCheck(checkPicture(clean.data(), size, clean.size()).empty(), "the picture of the case");
            clean.resize(size);
            const uint64_t exact = pictureMemory(clean);
            auto single = std::make_unique<MemoryFiles>();
            single->add(ReplacementDatabaseFilename, packText(packJson({name})));
            single->add(name, bytes);
            const auto singleReads = single->reads;
            cache.setReplacementPoolMaxSize(exact - 1);
            load(std::move(single));
            upload(1);
            cache.waitForGPUUploads();
            idle();
            unsigned tries = 0;
            for (int i = 0; i < 20; ++i) {
                cache.evict(++frame, gone);
                {
                    std::lock_guard lock(cache.textureMapMutex);
                    tries += cache.conkerPending || !cache.conkerGranted.empty();
                }
                play({1}, 1);
            }
            packCheck(!tries, "a picture without room takes room from others");
            packCheck(!replaced(1) && *singleReads <= 2, "a picture with one byte too little room"); // A PNG file is read twice.
            cache.setReplacementPoolMaxSize(exact);
            play({1}, 2);
            packCheck(replaced(1) == 64, "a picture with exactly enough room");
            within("a picture with exactly enough room takes more");
        }
        cases++;
        // Other pictures load all the time. The refused one takes the room when the first texture goes.
        packCheck(cache.loadReplacementDirectories({}), "off");
        play({}, 1000);
        {
            auto busy = std::make_unique<MemoryFiles>();
            std::vector<std::string> paths = {"large.dds", "d.dds"};
            for (int i = 3; i <= 900; ++i) paths.push_back("s" + std::to_string(i) + ".dds");
            busy->add(ReplacementDatabaseFilename, packText(packJson(paths)));
            for (size_t i = 0; i < paths.size(); ++i) busy->add(paths[i], plainDds(i == 0 ? 32 : i == 1 ? 16 : 8, i == 0 ? 32 : i == 1 ? 16 : 8));
            cache.setReplacementPoolMaxSize(8192 + 2048 + 1); // With one byte free, a picture of unknown size is read.
            busy->delay = std::chrono::milliseconds(10);
            load(std::move(busy));
            upload(1);
            cache.waitForGPUUploads();
            idle();
            upload(2);
            cache.waitForGPUUploads();
            idle();
            packCheck(replaced(1) == 8 && !replaced(2), "the second picture has no room");
            int next = 3, frames = 0, quiet = 0;
            for (; next + 8 < 900 && !replaced(2); ++frames) {
                frame++;
                // One new picture whenever none waits, so the reading threads never rest at the end of a frame.
                soon("the pictures do not load", [&] {
                    std::lock_guard lock(cache.streamDescStackMutex);
                    return cache.streamDescStack.empty();
                });
                for (uint32_t i = 0; i <= threads; ++i, ++next)
                    upload(std::stoull(std::to_string(next), nullptr, 16)); // packJson writes the number as the text of the hash.
                cache.waitForGPUUploads();
                {
                    std::lock_guard lock(cache.streamDescStackMutex);
                    quiet += !cache.streamDescStackActiveCount && cache.streamDescStack.empty();
                }
                cache.evict(frame, gone);
            }
            packCheck(next + 8 < 900 && !quiet, "a refused picture waits for ever while others load, or the case is too quiet: " +
                      std::to_string(frames) + " frames, " + std::to_string(quiet) + " quiet");
            idle();
            within("busy pictures take more than the limit");
            cases++;
        }
        // The card has less room than the limit: the picture stays original, and the game goes on.
        packCheck(cache.loadReplacementDirectories({}), "off");
        play({}, 1000);
        cache.setReplacementPoolMaxSize(1 << 20);
        for (uint64_t hash = 1; hash <= 5; ++hash) upload(hash);
        cache.waitForGPUUploads();
        idle();
        const auto now = [] { return std::chrono::steady_clock::now(); };
        const auto remove = [&] { // RT64 deletes the removed textures when nothing locks the cache.
            cache.incrementLock();
            cache.decrementLock();
        };
        const auto stepTime = TextureCache::conkerStepTime, pauseTime = TextureCache::conkerPauseTime;
        for (const char *call : {"vkCreateImage", "vkCreateImageView", "vkCreateBuffer"}) {
            packCheck(cache.loadReplacementDirectories({}), "off");
            remove();
            const size_t images = PackCard::images.size();
            fault = {call, VK_ERROR_OUT_OF_DEVICE_MEMORY};
            load(files());
            idle();
            const unsigned hits = fault.hits;
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(hits && !limit && cache.conkerPauseEnd > now() && cache.conkerStepEnd > now() + std::chrono::seconds(5),
                      std::string("no lower limit after a failed allocation: ") + call);
            play({1, 2, 3, 4, 5}, 20);
            packCheck(fault.hits == hits, "a full card is asked again in each frame");
            fault = {};
            packCheck(!replaced(1) && !replaced(4), std::string("a failed allocation: ") + call);
            packCheck(PackCard::images.size() == images, std::string("a half-made image stays on the card: ") + call);
            within("a failed allocation keeps a reservation");
            cache.setReplacementPoolMaxSize(1 << 20); // The same limit again, as the player's rows give it.
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(!limit, "the same limit again ends the lower one");
            // The card has room again, and time goes by.
            cache.conkerPauseEnd = cache.conkerStepEnd = now();
            play({1, 2, 3, 4, 5}, 3);
            packCheck(replaced(1) == 2 && replaced(4) == 4, "the pictures do not come after a failed allocation");
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(limit == (1 << 17) + 1, "the limit rises more than one step");
            TextureCache::conkerStepTime = {};
            cache.conkerStepEnd = now();
            play({1, 2, 3, 4, 5}, 8);
            TextureCache::conkerStepTime = stepTime;
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(limit == 1 << 20, "the limit does not come back");
        }
        cases++;
        // A card with room for 20 pictures of 32 x 32, and a limit of 256. Each frame uses two pictures.
        {
            packCheck(cache.loadReplacementDirectories({}), "off");
            play({}, 1000);
            remove();
            auto many = std::make_unique<MemoryFiles>();
            std::vector<std::string> paths;
            for (int i = 1; i <= 90; ++i) paths.push_back("m" + std::to_string(i) + ".dds");
            many->add(ReplacementDatabaseFilename, packText(packJson(paths)));
            for (const std::string &path : paths) many->add(path, plainDds(32, 32));
            load(std::move(many));
            TextureCache::conkerPauseTime = {};
            PackCard::room = PackCard::taken + 20 * 4096;
            PackCard::refusals = 0;
            const auto hash = [](int i) { return std::stoull(std::to_string(i), nullptr, 16); };
            const auto show = [&](int i) { // One place of the game, with two textures
                frame += 100;
                cache.evict(frame, gone);
                remove();
                for (int k = i; k < i + 2; ++k) upload(hash(k));
                cache.waitForGPUUploads();
                for (int n = 0; n < 40 && !(replaced(hash(i)) && replaced(hash(i + 1))); ++n) {
                    play({hash(i), hash(i + 1)}, 1);
                    remove();
                }
                return replaced(hash(i)) && replaced(hash(i + 1));
            };
            int i = 1;
            for (; i < 80 && !PackCard::refusals; i += 2) packCheck(show(i), "a picture does not come, though the card has room");
            packCheck(i < 80, "the card is never full");
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(limit < 1 << 20 && limit >= 15 * 4096 && cached >= 14 * 4096,
                      "a full card loses the loaded pictures: limit " + std::to_string(limit) + ", loaded " + std::to_string(cached));
            for (int round = 0; round < 3; ++round)
                for (int k = 1; k < 80; k += 2) packCheck(show(k), "a picture does not come, though others are unused");
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(limit >= 12 * 4096 && PackCard::refusals < 40, "the limit goes down again and again: " + std::to_string(limit) + ", " +
                      std::to_string(PackCard::refusals) + " refusals");
            idle();
            within("a full card keeps a reservation");
            // Another program takes memory of the card. The unused pictures go before the next try.
            TextureCache::conkerPauseTime = pauseTime;
            PackCard::room = PackCard::taken;
            const unsigned refusals = PackCard::refusals;
            upload(hash(90));
            cache.waitForGPUUploads();
            idle();
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(PackCard::refusals == refusals + 1 && !replaced(hash(90)) && cached <= limit, "unused pictures stay on a full card");
            PackCard::room = UINT64_MAX;
            cases++;
        }
        // RT64's real time. 16 pictures are in use on a full card, and six more wait. Then the 16 go, and the six try again at
        // once. Each of them needs room that an unused one has.
        {
            packCheck(cache.loadReplacementDirectories({}), "off");
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(limit == 1 << 20, "a new pack keeps the lower limit");
            play({}, 1000);
            remove();
            auto many = std::make_unique<MemoryFiles>();
            std::vector<std::string> paths;
            for (int i = 1; i <= 22; ++i) paths.push_back("n" + std::to_string(i) + ".dds");
            many->add(ReplacementDatabaseFilename, packText(packJson(paths)));
            for (const std::string &path : paths) many->add(path, plainDds(32, 32));
            load(std::move(many));
            const auto hash = [](int i) { return std::stoull(std::to_string(i), nullptr, 16); };
            for (int i = 1; i <= 16; ++i) upload(hash(i));
            cache.waitForGPUUploads();
            idle();
            for (int i = 1; i <= 16; ++i) packCheck(replaced(hash(i)) == 8, "the first place");
            PackCard::room = PackCard::taken;
            for (int i = 17; i <= 22; ++i) upload(hash(i));
            cache.waitForGPUUploads();
            idle();
            for (int i = 17; i <= 22; ++i) packCheck(!replaced(hash(i)), "a picture on a full card");
            cache.setReplacementPoolMaxSize((1 << 20) + 1); // The player changes a setting. All six then try at once.
            frame += 100;
            for (int i = 17; i <= 22; ++i) replaced(hash(i));
            cache.evict(frame, gone);
            int on = 0;
            const auto start = now();
            while (on < 6 && now() < start + std::chrono::seconds(15)) {
                on = 0;
                for (int i = 17; i <= 22; ++i) on += replaced(hash(i)) != 0;
                cache.evict(++frame, gone);
                remove();
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            packCheck(on == 6, "unused pictures on a full card keep new ones away: " + std::to_string(on) + " of 6 came");
            idle();
            within("new pictures on a full card keep a reservation");
            PackCard::room = UINT64_MAX;
            cache.setReplacementPoolMaxSize(1 << 20); // for the next cases
            cases++;
        }
        // One picture finds no main memory. The small ones beside it come at once, and its tries get rare.
        {
            packCheck(cache.loadReplacementDirectories({}), "off");
            play({}, 1000);
            auto low = std::make_unique<MemoryFiles>();
            std::vector<std::string> paths;
            for (int i = 1; i <= 30; ++i) paths.push_back("o" + std::to_string(i) + ".dds");
            low->add(ReplacementDatabaseFilename, packText(packJson(paths)));
            for (const std::string &path : paths) low->add(path, plainDds(32, 32));
            *low->fail = true;
            low->failing = "o1.dds";
            low->delay = std::chrono::milliseconds(3);
            const auto fails = low->fails;
            load(std::move(low));
            const auto hash = [](int i) { return std::stoull(std::to_string(i), nullptr, 16); };
            for (int i = 1; i <= 30; ++i) upload(hash(i));
            cache.waitForGPUUploads();
            int on = 0;
            const auto start = now();
            const auto run = [&](std::chrono::steady_clock::duration time, int most) {
                while (now() < start + time && on < most) {
                    on = 0;
                    for (int i = 1; i <= 30; ++i) on += replaced(hash(i)) != 0;
                    cache.evict(++frame, gone);
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
            };
            // The limits are long, for a busy machine. The waits of 1, 2 and 4 seconds give the most tries for the real time.
            run(std::chrono::seconds(30), 29);
            packCheck(on == 29, "a picture without main memory holds back others: " + std::to_string(on) + " of 29 came");
            run(std::chrono::milliseconds(3600), 30);
            while (*fails < 2 && now() < start + std::chrono::seconds(30)) run(now() - start + std::chrono::milliseconds(50), 30);
            const int tries = *fails;
            const double seconds = std::chrono::duration<double>(now() - start).count();
            packCheck(on == 29 && tries >= 2 && tries <= 1 + int(std::log2(1 + seconds)),
                      "tries of a picture without main memory: " + std::to_string(tries) + " in " + std::to_string(seconds) + " s");
            cases++;
        }
        // The computer has no free memory for a moment: the picture is not a broken one, and the limit stays.
        packCheck(cache.loadReplacementDirectories({}), "off");
        play({}, 1000);
        for (uint64_t hash = 1; hash <= 5; ++hash) upload(hash);
        cache.waitForGPUUploads();
        {
            auto low = files();
            const auto fail = low->fail;
            *fail = true;
            load(std::move(low));
            idle();
            packCheck(!replaced(1) && cache.conkerWaits.size() == 3, "a picture without main memory");
            *fail = false;
            for (auto &wait : cache.conkerWaits) wait.second.first = now(); // Time goes by.
            play({1, 2, 3, 4, 5}, 3);
            packCheck(replaced(1) == 2 && replaced(4) == 4 && !replaced(2) && !cache.conkerWaits.count({0, "a.dds"}),
                      "a picture without main memory does not come later");
            cache.getReplacementPoolStats(used, cached, limit);
            packCheck(limit == 1 << 20, "low main memory changes the limit of the card");
            cases++;
        }
        // A picture that waits unused in the pool needs room again, also when another picture is on its way.
        packCheck(cache.loadReplacementDirectories({}), "off");
        play({}, 1000);
        cache.setReplacementPoolMaxSize(3000);
        load(many());
        upload(1);
        cache.waitForGPUUploads();
        idle();
        packCheck(replaced(1) == 2, "the first picture");
        play({}, 1000);
        PackCard::wait = 30;
        upload(2);
        soon("no picture reserves room", [&] {
            std::lock_guard lock(cache.textureMapMutex);
            return cache.conkerPending > 0;
        });
        upload(1);
        cache.waitForGPUUploads();
        idle();
        within("an unused picture comes back without room");
        packCheck((replaced(1) != 0) != (replaced(2) != 0), "not one of the two pictures");
        PackCard::wait = 0;
        cases++;
        // A lower limit (trimPack): the pictures that the game does not use leave the card at once. Those in use stay, and a workload
        // that RT64 still draws keeps all of them until it is done.
        packCheck(cache.loadReplacementDirectories({}), "off");
        play({}, 1000);
        cache.incrementLock();
        cache.decrementLock();
        const auto onCard = [] {
            std::lock_guard lock(PackCard::mutex);
            return PackCard::taken;
        };
        const uint64_t before8 = onCard();
        cache.setReplacementPoolMaxSize(1 << 20);
        load(many());
        for (uint64_t hash = 1; hash <= 8; ++hash) upload(hash);
        cache.waitForGPUUploads();
        idle();
        for (uint64_t hash = 1; hash <= 8; ++hash) packCheck(replaced(hash) == 2, "not all of the eight pictures");
        const uint64_t all8 = onCard() - before8, one = all8 / 8;
        play({1, 2}, 1000);
        packCheck(all8 == 8 * 8 * 8 * 4 && onCard() == before8 + all8, "the unused pictures do not stay below the limit");
        cache.getReplacementPoolStats(used, cached, limit);
        const uint64_t size8 = cached / 8;
        cache.setReplacementPoolMaxSize(5 * size8);
        play({1, 2}, 2);
        cache.incrementLock();
        cache.decrementLock();
        packCheck(onCard() == before8 + all8, "RT64 frees them itself now, so trimPack can go");
        cache.incrementLock();
        trimPack(cache);
        packCheck(onCard() == before8 + all8, "a picture goes while RT64 draws");
        cache.decrementLock();
        packCheck(onCard() == before8 + 5 * one, "a lower limit frees nothing, or too much");
        cache.setReplacementPoolMaxSize(1);
        trimPack(cache);
        packCheck(onCard() == before8 + 2 * one && replaced(1) == 2 && replaced(2) == 2, "a picture in use goes");
        cache.setReplacementPoolMaxSize(1 << 20);
        for (uint64_t hash = 3; hash <= 8; ++hash) upload(hash);
        cache.waitForGPUUploads();
        idle();
        packCheck(replaced(3) == 2 && replaced(8) == 2, "a freed picture does not come back");
        // While the upload thread works, it waits, and nothing is lost.
        for (int i = 0; i < 30; ++i) {
            play({1}, 200);
            for (uint64_t hash = 3; hash <= 8; ++hash) upload(hash);
            cache.setReplacementPoolMaxSize(i % 2 ? 1 << 20 : 1);
            trimPack(cache);
        }
        cache.waitForGPUUploads();
        cache.setReplacementPoolMaxSize(1 << 20);
        idle();
        play({1, 3, 4, 5, 6, 7, 8}, 3);
        within("pictures that come and go while the limit changes");
        for (const uint64_t hash : {1, 3, 4, 5, 6, 7, 8}) packCheck(replaced(hash) == 2, "a picture is lost when the limit changes");
        cases++;
        // A pack with an older hash version: the cache finds the texture under its own hash.
        {
            auto old = std::make_unique<MemoryFiles>();
            PackBytes tmem(4096);
            for (size_t i = 0; i < tmem.size(); ++i) tmem[i] = uint8_t(i * 7 + i / 256);
            LoadTile tile{};
            tile.line = 1;
            tile.siz = G_IM_SIZ_8b;
            const uint32_t palette = 2; // the newer versions also count the colors of a palette
            const auto hash = [&](uint32_t version) { return TMEMHasher::hash(tmem.data(), tile, 4, 4, palette, version); };
            const uint64_t now = hash(PackHashVersion), first = hash(1);
            packCheck(now != first, "two hash versions give the same hash");
            old->add(ReplacementDatabaseFilename,
                     packText("{\"configuration\":{\"hashVersion\":1},\"textures\":[{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"" +
                              ReplacementDatabase::hashToString(first) + "\"}}]}"));
            old->add("a.dds", plainDds(8, 8));
            load(std::move(old));
            idle();
            std::vector<ReplacementResolvedPath> paths;
            cache.addResolvedPaths(now, 4, 4, palette, tile, tmem, true, paths);
            packCheck(paths.size() == 1 && paths[0].textureHash == now, "a pack with an older hash version");
            cases++;
        }
        packCheck(cache.loadReplacementDirectories({}), "off");
        play({}, 1000);
        for (uint64_t hash = 1; hash <= 5; ++hash) upload(hash);
        cache.waitForGPUUploads();
        cache.setReplacementPoolMaxSize(1 << 20);
        // A change of the pack while the threads work.
        for (int i = 0; i < 200; ++i) {
            auto next = files();
            next->delay = std::chrono::microseconds(i % 7 * 40);
            load(std::move(next));
            std::this_thread::sleep_for(std::chrono::microseconds(i % 11 * 30));
            if (i % 3 == 0) packCheck(cache.loadReplacementDirectories({}), "off");
            if (i % 5 == 0) {
                cache.incrementLock();
                cache.decrementLock();
            }
        }
        load(files());
        idle();
        packCheck(replaced(1) == 2 && replaced(4) == 4 && !cache.conkerPending, "the last pack is not there");
        cases++;
        printf("texture packs, cache with %u threads passed (%u)\n", threads, cases);
    }
}
