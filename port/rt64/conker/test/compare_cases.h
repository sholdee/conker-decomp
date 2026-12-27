// The saved episodes of the frame comparison (live_compare.h), with small made pictures. No card. live_probe.cpp includes
// this file after inproc.cpp, which holds the comparison.
#pragma once
#include <unistd.h>

namespace RT64::Conker {
    struct CompareFolder {
        std::filesystem::path path = std::filesystem::temp_directory_path() / ("conker-compare-cases-" + std::to_string(getpid()));
        CompareFolder() { std::filesystem::remove_all(path); }
        ~CompareFolder() {
            unsetenv("CONKER_COMPARE_KEEP");
            unsetenv("CONKER_COMPARE_GAP");
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    };

    // Play: an ordinary episode, a larger one, a black one, and a small one at the end. Return the kept ones, as
    // "worst frame, hard" from saved/index.tsv, with the number of saved pictures.
    inline std::string compareRun(const char *keep) {
        const CompareFolder folder;
        setenv("CONKER_COMPARE_KEEP", keep, 1);
        setenv("CONKER_COMPARE_GAP", "1", 1);
        FrameCompare compare(folder.path.c_str());
        constexpr uint32_t side = 32; // 4 x 4 tiles
        uint32_t state = 0;
        // rows: the rows of tiles that differ. black: RT64 shows nothing at all.
        auto show = [&](uint32_t rows, bool black) {
            const std::vector<uint16_t> ref(side * side, 0x8421); // red, green and blue 16 of 31: 132 of 255
            std::vector<uint8_t> rt64(side * side * 4, black ? 0 : 132);
            if (!black) std::fill_n(rt64.begin(), rows * 8 * side * 4, uint8_t(232));
            CompareInfo info{};
            info.width = info.height = side;
            info.state = info.task = ++state;
            compare.compare(info, ref.data(), rt64, false);
        };
        auto pause = [&] { for (int i = 0; i < 3; i++) show(0, false); };
        show(2, false); // frame 0
        pause();
        show(3, false); // frame 4
        pause();
        show(0, true); // frame 8
        pause();
        show(1, false); // frame 12
        compare.finish();
        std::ifstream index(folder.path / "saved/index.tsv");
        std::string line, kept;
        std::getline(index, line);
        while (std::getline(index, line)) kept += line.substr(0, line.find('\t')) + (line.back() == '1' ? "h " : " ");
        size_t pictures = 0;
        for (const auto &file : std::filesystem::directory_iterator(folder.path / "saved")) pictures += file.path().extension() == ".ppm";
        return kept + "pictures " + std::to_string(pictures);
    }

    inline void probeCompare() {
        for (const auto &[keep, kept] : {std::pair{"0", "pictures 0"}, std::pair{"1", "4 8h pictures 4"},
                                         std::pair{"2", "0 4 8h pictures 6"}, std::pair{"40", "0 4 8h 12 pictures 8"}}) {
            const std::string got = compareRun(keep);
            if (got != kept) throw std::runtime_error("frame comparison, keep " + std::string(keep) + ": " + got);
        }
        puts("frame comparison passed (4)");
    }
}
