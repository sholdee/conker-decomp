// Texture packs of RT64 play. RT64 trusts the files of a pack. This reader stands between the pack and RT64
// and gives RT64 only checked data. A pack is a folder with rt64.json directly inside, or one .rtz file (a ZIP file).
#pragma once

#include "common/rt64_filesystem.h"
#include "common/rt64_load_types.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace RT64::Conker {
    constexpr int PackHashVersion = 5;                // TMEMHasher::CurrentHashVersion (pack_cases.h compares them)
    constexpr size_t PackDatabaseMax = 16 << 20;      // rt64.json
    constexpr size_t PackFilesMax = 200000;           // files of a pack that count
    constexpr uint32_t PackDdsSideMax = 8192, PackPngSideMax = 4096;
    constexpr size_t PackPictureMax = 400u << 20;     // one picture file
    constexpr size_t PackFiltersMax = 100;            // filters in rt64.json
    constexpr uint64_t PackFilterWork = 2500000000;   // characters of all filters times characters of all paths: below 1 second in RT64
    // The card memory for the painted pictures of "Sharper text" that are on the screen together or were a short time ago.
    // The largest measured number is 37 MiB.
    constexpr uint64_t PaintedCardBytes = 48u << 20;
    constexpr int PackDepthMax = 32;                  // brackets inside brackets in rt64.json
    constexpr int PackOpenSeconds = 20;               // one opening
    constexpr int PackStartSeconds = 10;              // the opening at the start: the launcher waits 30 seconds for the ready byte

    // The packs of a folder, sorted: each folder with rt64.json inside and each .rtz file, with a name that packName
    // (front/pack_name.h) takes.
    std::vector<std::string> listPacks(const std::filesystem::path &folder);

    // The end of an opening: stop says so (it can be empty), or the time is over. The reader asks often, and stop runs
    // only each 20 milliseconds, on the thread that opens the pack. So it can look at the events of the window.
    using PackStop = std::function<bool()>;
    struct PackEnd {
        using Clock = std::chrono::steady_clock;
        PackStop stop;
        Clock::time_point last = Clock::now() + std::chrono::seconds(PackOpenSeconds);
        const char *reason() const; // null: go on

    private:
        mutable Clock::time_point next{};
        mutable bool stopped = false;
    };

    // Where the pictures of a pack come from. Paths have forward slashes.
    struct PackFiles {
        struct File { std::string path; uint64_t size; };
        virtual ~PackFiles() = default;
        std::vector<File> files; // rt64.json and the pictures, nothing else
        std::string failure;     // not empty: the pack cannot be read
        bool made = false;       // The port made rt64.json and the pictures itself, so the pack takes them as they are.
        // The size of file number index. The port knows the size of a made picture only when the game has loaded the texture.
        virtual uint64_t size(size_t index) const { return files[index].size; }
        // Read file number index, all size(index) bytes. Any thread.
        virtual bool read(size_t index, uint8_t *to) const = 0;
        // Only made pictures use these three: keepTexture, startPicture and stopPictures below.
        virtual void keep(uint64_t, const std::vector<uint8_t> &, const LoadTile &, uint32_t, uint32_t, uint32_t) {}
        virtual void start(const std::string &) const {}
        virtual void stop() const {}
    };
    std::unique_ptr<PackFiles> openPackFolder(const std::filesystem::path &path, const PackEnd &end = {});
    std::unique_ptr<PackFiles> openPackArchive(const std::filesystem::path &path, const PackEnd &end = {});

    // The main memory of the pictures that all threads load at this time. A thread makes one object for each picture and
    // frees the memory of the picture before the object ends. A picture that is larger than the limit loads alone.
    struct PictureMemory {
        static inline uint64_t limit = 256u << 20;
        PictureMemory();
        ~PictureMemory();
        PictureMemory(const PictureMemory &) = delete;
        // Gives back what this object has, and waits until there is room for bytes. So the thread must hold no buffer.
        void need(uint64_t bytes);
        // Whether the object has bytes. If not, wanted keeps the number, and the reader stops.
        bool has(uint64_t bytes);
        uint64_t wanted = 0;
        bool failed = false;              // The computer had no free memory for the picture.
        static PictureMemory *current();  // the object of this thread, or null
        static uint64_t used();           // of all threads

    private:
        uint64_t held = 0;
    };

    // Checks one picture file of size bytes and gives the form that RT64 gets, in the same place and with the new size:
    // a DDS file always with the DX10 header and a plain format, a PNG file as it is. room must be 20 bytes more than size.
    // Empty reason: good.
    std::string checkPicture(uint8_t *bytes, size_t &size, size_t room);
    // RT64's load of a picture, with the main memory that it needs. A PNG file tells its size only after it is read: then
    // the buffer goes, memory waits for the full number, and the file is read again.
    bool loadPicture(FileSystem &files, const std::string &path, std::vector<uint8_t> &bytes, PictureMemory &memory);
    // The same for a small picture that RT64 needs at once: it never waits for the pictures of other threads. If the computer has
    // no free memory, memory.failed says so.
    bool loadPictureNow(FileSystem &files, const std::string &path, std::vector<uint8_t> &bytes, PictureMemory &memory);
    // The size on the card, if this pack has read the picture before. Otherwise 0.
    uint64_t knownPictureMemory(const FileSystem &files, const std::string &path);
    // Whether RT64 failed only because the card, or the computer, has no free memory (plume-stencil.patch).
    bool cardFull(const std::exception &error);
    bool computerFull(const std::exception &error);
    // The memory of stb_image (rt64_texture_cache.cpp).
    void *pictureAlloc(void *old, size_t size);
    // A clean copy of rt64.json. reason is not empty if RT64 cannot use the file. dropped counts the bad entries.
    // longest is the length of the longest path in the pack. keep: only textures with these names, or all of them without it
    // ("Text and menus only").
    using PackKeep = bool (*)(uint64_t name);
    std::string cleanDatabase(const std::vector<uint8_t> &bytes, std::string &reason, size_t &entries, size_t &dropped,
                              size_t longest = 1024, const PackEnd &end = {}, PackKeep keep = nullptr);

    // The size on the card of a picture that checkPicture passed. RT64 calls it before it makes the texture.
    uint64_t pictureMemory(const std::vector<uint8_t> &bytes);
    // For a test pack: with CONKER_TEXTURE_LIST=FILE, each new texture of the game adds its RT64 hash and its size.
    void noteTexture(uint64_t hash, int width, int height, bool decoded);
    // For "Sharper text": RT64 found a picture for this texture of the game. If the port makes that picture from the texture,
    // this keeps the texture. memory is the texture memory, and palette is RT64's form of the colors (tlut).
    void keepTexture(const FileSystem &files, uint64_t hash, const std::vector<uint8_t> &memory, const LoadTile &tile, uint32_t width,
                     uint32_t height, uint32_t palette);
    // RT64 will load this picture on its loading thread. If the port makes it, other threads begin now.
    void startPicture(const FileSystem &files, const std::string &path);
    // RT64 will take this pack away and waits for its loading threads. The pictures that the port makes now end early.
    void stopPictures(const FileSystem &files);
    size_t keptTextures(); // The number of textures that all packs keep now, for the probe.
    // A picture that the port makes waits for the tile beside it.
    struct NeighborWait {
        static inline std::chrono::milliseconds longest{50}; // for all neighbors of a picture together
        static inline std::atomic<int> active = 0;           // the number of pictures that wait now
    };

    // The FileSystem that RT64 gets.
    struct Pack : FileSystem {
        std::string failure;           // The whole pack cannot be used.
        size_t entries = 0, dropped = 0;
        uint64_t pictureBytes = 0;     // of the DDS pictures that RT64 can ask for: about their size on the card
        bool png = false;              // PNG pictures need more on the card than in the file

        explicit Pack(std::unique_ptr<PackFiles> files, const PackEnd &end = {}, PackKeep keep = nullptr);
        ~Pack() override;
        Iterator begin() const override;
        Iterator end() const override;
        bool load(const std::string &path, uint8_t *data, size_t count) const override;
        size_t getSize(const std::string &path) const override;
        bool exists(const std::string &path) const override;
        std::string makeCanonical(const std::string &path) const override;
        std::atomic<uint64_t> *cardSize(const std::string &path) const; // 0: not known. Null: no such picture.
        PackFiles &source() const;

    private:
        struct Data;
        std::unique_ptr<Data> data;
    };
    // Never throws. The caller looks at failure first. With stop, the opening can end early, for example because
    // the player closes the window.
    std::unique_ptr<Pack> openPack(const std::filesystem::path &path, PackStop stop = {}, int seconds = PackOpenSeconds,
                                   PackKeep keep = nullptr);
    // The new letters of "Sharper text" (rt64_conker_letters.h) as a pack in memory, made from the font in the
    // player's ROM, and the speech bubbles (rt64_conker_bubbles.h) and the painted words, numbers and icons
    // (rt64_conker_painted.h), made from the game's texture when RT64 first reads one.
    // Never throws, and the caller looks at failure first. Each start makes the letters again in about 0.1 seconds: no folder
    // keeps them, so nothing can be damaged, or belong to another ROM or to an older version of the method.
    std::unique_ptr<Pack> openLetters(const std::filesystem::path &rom);
}
