// The texture pack of RT64 play. The launcher names the folder of the packs in CONKER_TEXTURE_PACKS and the
// pack in CONKER_TEXTURE_PACK. With CONKER_TEXTURE_PACK_TEXT_ONLY=1, only its pictures for text and menus are used:
// the scene keeps the original textures, and RT64 never reads the other pictures. With CONKER_SHARP_TEXT=1,
// RT64 also gets the new letters, speech bubbles and menu pictures that the port makes from the font of the ROM
// CONKER_SHARP_TEXT_ROM and from the game's textures. A pack with its own letters wins, and the new letters
// fill its gaps. The menu can change all this while the game waits (live). A pack changes only RT64's pictures. A comparison
// has none. App is RT64's Application, or the stand-in of conker/test/live_probe.cpp. The file that takes this one includes
// conker/rt64_conker_pack.h first.
#pragma once

#include "../front/pack_name.h"
#include "screen_names.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace {
    // The least card memory for a pack that needs it. While a pack is on, it counts in the estimate of the memory use.
    constexpr uint64_t PackLeastBytes = uint64_t(512) << 20;

    // A variable of the environment as a path. Windows gives the text of any language only in its wide form.
    inline std::filesystem::path pathVariable(const char *name) {
#ifdef _WIN32
        const wchar_t *value = _wgetenv(std::filesystem::path(name).c_str());
#else
        const char *value = getenv(name);
#endif
        return value ? std::filesystem::path(value) : std::filesystem::path();
    }

    template <class App>
    class LivePackOf {
        App &app;
        const std::filesystem::path folder = pathVariable("CONKER_TEXTURE_PACKS");
        const bool converts = pathVariable("CONKER_TEXTURE_PACK_CONVERT") == "1"; // The launcher converts .htc files.
        const std::function<bool()> stop;
        std::string name, note;
        bool on = false, text = false; // text: only the pictures for text and menus
        bool sharp = false;        // The player wants the new letters.
        uint64_t letterBytes = 0;  // The most card memory of the new letters that RT64 has now. 0: it has none.
        unsigned again = 0; // Options::packAgain of the last choice
        uint64_t given = 0; // The last limit that RT64 got.
        // The chosen pack is only there as NAME.htc. The launcher converts it (launcher/packs.h), and the pack goes on when
        // its folder exists. Another thread opens it, because the check of a large pack takes about a second.
        bool converting = false;
        std::future<std::unique_ptr<RT64::Conker::Pack>> opening;
        std::shared_ptr<std::atomic<bool>> enough; // Ends that opening early.
        std::chrono::steady_clock::time_point looked{};

        std::filesystem::path file(const std::string &pack, const char *before = "", const char *after = "") const {
            return folder / std::filesystem::u8path(before + pack + after);
        }
        // Whether the pack is only there as NAME.htc.
        bool unconverted(const std::string &pack) const {
            std::error_code error;
            return !std::filesystem::exists(file(pack), error) &&
                   std::filesystem::is_regular_file(file(pack, "", ".htc"), error);
        }
        // The launcher's word about the conversion: the percent, or "!" and a reason.
        std::string progress(const std::string &pack) const {
            std::string text;
            if (std::ifstream in(folder / ".converting", std::ios::binary); in) {
                std::string first, name;
                std::getline(in, first), std::getline(in, name);
                if (first == "Sloprano 64 converts" && name == pack) std::getline(in, text);
            }
            if (text.size() > 300 || !cleanText(text)) text.clear();
            if (!text.empty() && text[0] == '!') return text.substr(1);
            const bool number = !text.empty() && text.size() < 4 && text.find_first_not_of("0123456789") == text.npos;
            return number ?
                "Converting: " + text + "%. The original textures stay until then." : "The conversion starts now.";
        }
        uint64_t most = 0; // The card memory of the whole pack, or the largest number if its pictures do not tell it.

        // Ends the opening on the other thread, if there is one. The reader asks each 20 milliseconds.
        void forget() {
            if (opening.valid()) *enough = true;
            opening = {};
        }
        void refuse(const std::string &reason) {
            note = "Not used: " + reason + ".";
            std::cerr << "RT64 texture pack \"" << name << "\" is not used: " << reason << ". The original textures stay.\n";
        }

    public:
        // stop: whether the opening of a pack must end now, because the player closes the window or presses Escape
        // (openingStops). choose runs on the thread that reads the events of the window, so nothing else can see them.
        explicit LivePackOf(App &app, std::function<bool()> stop = {}) : app(app), stop(std::move(stop)) {}
        ~LivePackOf() { forget(); }

        static std::string saved() { return pathVariable("CONKER_TEXTURE_PACK").u8string(); }
        static bool savedTextOnly() {
            const char *value = getenv("CONKER_TEXTURE_PACK_TEXT_ONLY");
            return value && std::string(value) == "1";
        }
        static bool savedSharp() { return pathVariable("CONKER_SHARP_TEXT") == "1"; }
        std::vector<std::string> list() const {
            return folder.empty() ? std::vector<std::string>() : RT64::Conker::listPacks(folder);
        }
        // Whether the rows of the menu ask for another pack than now, or for the same one once more. Without a pack, the
        // second row changes nothing.
        bool differs(const std::string &next, bool textOnly, unsigned once, bool letters) const {
            return letters != sharp || differs(next, textOnly, once);
        }
        bool differs(const std::string &next, bool textOnly, unsigned once) const {
            return next != name || once != again || (!next.empty() && textOnly != text);
        }
        // The packs that are only there as an .htc file, without the ending.
        std::set<std::string> toConvert() const {
            std::set<std::string> names;
            if (!converts) return names;
            try {
                std::error_code error;
                std::filesystem::directory_iterator at(folder, error);
                for (const std::filesystem::directory_iterator end; !error && at != end && names.size() < 1000; at.increment(error)) {
                    std::string pack = at->path().filename().u8string();
                    if (pack.size() < 5 || pack.compare(pack.size() - 4, 4, ".htc") != 0) continue;
                    pack.resize(pack.size() - 4);
                    if (packName(pack) && unconverted(pack)) names.insert(pack);
                }
            } catch (const std::exception &) {} // A name that is no text: the packs before it stay.
            return names;
        }
        // True when the converted pack is ready to go on: call arrive() with RT64 idle. It looks twice a second.
        bool arrived() {
            if (!converting) return false;
            if (opening.valid()) return opening.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
            const auto now = std::chrono::steady_clock::now();
            if (now - looked < std::chrono::milliseconds(500)) return false;
            looked = now;
            std::error_code error;
            if (std::filesystem::exists(file(name), error)) {
                enough = std::make_shared<std::atomic<bool>>(false);
                opening = std::async(std::launch::async, [path = file(name), names = text ? screenName : nullptr, enough = enough] {
                    return RT64::Conker::openPack(path, [enough] { return enough->load(); }, RT64::Conker::PackOpenSeconds, names);
                });
            }
            else note = progress(name);
            return false;
        }
        void arrive() {
            converting = false;
            note.clear();
            take(opening.get(), false);
        }
        // The line below the row of the menu, or empty.
        std::string problem() const {
            if (!on || !note.empty()) return note;
            auto &cache = *app.textureCache;
            std::lock_guard lock(cache.textureMapMutex);
            return cache.conkerFullNoted ? "Not enough free memory. Some pictures stayed original for a time." : "";
        }
        // The same line while the menu is open and shows these rows. A new choice comes here only when the menu closes, so
        // until then its line is only about a conversion.
        std::string line(const std::string &shown, bool textOnly, unsigned once) const {
            if (!differs(shown, textOnly, once)) return problem();
            return converts && packName(shown) && unconverted(shown) ? progress(shown) : std::string();
        }
        bool running() const { return on; }

        // Card memory that the estimate of the memory must leave for the pack and the new letters, in MiB. 0 without both.
        int64_t leastMiB() const {
            return int64_t(((on ? std::min(most, PackLeastBytes) : 0) + letterBytes + (uint64_t(1) << 20) - 1) >> 20);
        }

        // The limit of the pack: what the pictures of play leave of the budget. Without a known card, RT64 keeps its
        // own limit. It runs for each picture of play, and RT64 gets only a new number. A lower one frees pictures at once
        // (conker/rt64_conker_trim.h, which the file that takes this one also includes first).
        void limit(int64_t budgetMiB, int64_t playMiB) {
            if ((!on && !letterBytes) || budgetMiB < 0) return;
            const uint64_t next = uint64_t(std::max(budgetMiB - playMiB, leastMiB())) << 20;
            if (next == given) return;
            const bool less = next < given;
            app.textureCache->setReplacementPoolMaxSize(given = next);
            using RT64::Conker::trimPack;
            if (less) trimPack(*app.textureCache); // before RT64 makes larger targets
        }

        // Take the pack next, or none for an empty name. RT64 must be idle: at the start, or when the menu has closed.
        // A pack that cannot be used gives the original textures, a line in the log and a line in the menu.
        // once: Options::packAgain. seconds: the longest time for the opening. letters: the new letters too.
        void choose(const std::string &next, bool textOnly, unsigned once = 0, int seconds = RT64::Conker::PackOpenSeconds,
                    bool letters = false) {
            const bool before = on;
            sharp = letters;
            name = next;
            text = textOnly;
            again = once;
            note.clear();
            on = false;
            converting = false;
            forget();
            std::unique_ptr<RT64::Conker::Pack> pack;
            if (!next.empty()) {
                if (!packName(next)) refuse("this is not the name of a pack");
                else if (folder.empty()) refuse("there is no folder for packs");
                else if (unconverted(next) && !converts) refuse("it is not converted yet, and this run converts nothing");
                else if (unconverted(next)) {
                    converting = true;
                    note = progress(next);
                    std::cerr << "RT64 texture pack \"" << name << "\" is converted first."
                                 " The original textures stay until then.\n";
                }
                else pack = RT64::Conker::openPack(file(next), stop, seconds, text ? screenName : nullptr);
            }
            take(std::move(pack), before);
        }

    private:
        // Gives RT64 the new letters, if the player wants them, and this pack. RT64 looks for a picture in the last one first.
        bool load(std::unique_ptr<RT64::Conker::Pack> pack) {
            auto &cache = *app.textureCache;
            std::vector<RT64::ReplacementDirectory> places;
            const bool had = letterBytes;
            letterBytes = 0;
            if (sharp) {
                const auto start = std::chrono::steady_clock::now();
                const auto rom = pathVariable("CONKER_SHARP_TEXT_ROM");
                auto letters = RT64::Conker::openLetters(rom);
                if (!letters->failure.empty())
                    std::cerr << "RT64 sharper text is not used: " << letters->failure << ". The original letters stay.\n";
                else {
                    letterBytes = letters->pictureBytes + RT64::Conker::PaintedCardBytes;
                    std::cerr << "RT64 sharper text: " << letters->entries << " pictures of letters, speech bubbles and menus. The letters took "
                              << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()
                              << " ms\n";
                    cache.conkerPacks.push_back(std::move(letters));
                    places.emplace_back(rom);
                }
            }
            else if (had) std::cerr << "RT64 sharper text: off, the original letters\n";
            if (pack) {
                cache.conkerPacks.push_back(std::move(pack));
                places.emplace_back(file(name));
            }
            const bool loaded = cache.loadReplacementDirectories(places);
            cache.conkerPacks.clear();
            if (!loaded) letterBytes = 0;
            // Otherwise the original letters show once more after the menu.
            if (letterBytes) cache.conkerReady(std::chrono::milliseconds(100));
            return loaded;
        }

        // Gives an opened pack to RT64, or turns the pack before off.
        void take(std::unique_ptr<RT64::Conker::Pack> pack, bool before) {
            auto &cache = *app.textureCache;
            cache.waitForGPUUploads();
            most = 0;
            if (pack && !pack->failure.empty()) refuse(pack->failure);
            else if (pack) {
                const size_t entries = pack->entries, dropped = pack->dropped;
                const uint64_t bytes = pack->pictureBytes;
                most = pack->png ? UINT64_MAX : bytes;
                on = load(std::move(pack));
                if (!on) {
                    most = 0;
                    refuse("RT64 cannot read it");
                }
                else {
                    std::cerr << "RT64 texture pack \"" << name << "\": " << entries << " textures"
                              << (text ? " for text and menus only, " : ", ") << (bytes >> 20) << " MiB of DDS pictures";
                    if (dropped) std::cerr << ", " << dropped << " bad entries left out";
                    std::cerr << "\n";
                }
            }
            // Off. RT64 also keeps parts of a pack after a load that failed.
            if (!on && (before || !name.empty() || sharp || letterBytes)) load({});
            if (before && name.empty()) std::cerr << "RT64 texture pack: none, the original textures\n";
        }

    public:
        // One line at the end of play.
        void report() const {
            if (!on && !letterBytes) return;
            uint64_t used, cached, limit;
            auto &cache = *app.textureCache;
            cache.getReplacementPoolStats(used, cached, limit);
            std::cerr << "RT64 texture pack memory: in use " << (used >> 20) << " MiB, loaded " << (cached >> 20)
                      << " MiB, limit " << (limit >> 20) << " MiB";
            const uint64_t set = [&] {
                std::lock_guard lock(cache.textureMapMutex);
                return cache.conkerSetLimit;
            }();
            if (limit < set)
                std::cerr << " (lowered from " << (set >> 20) << " MiB, because the graphics card was full)";
            std::cerr << "\n";
        }
    };
}
