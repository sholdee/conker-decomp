// The presenter that start.py asks in the comparison test (compare_start.py): the helper runs of
// port/front/presenter.cpp (--settings, --set and --choose-rom) with the same code and the same answers, without SDL.
// With START_TEST_DIALOG set, --choose-rom answers from that script (start_probe.cpp reads the same script) and never
// opens a window; without it, it calls front_rom's chooseRom, which the test runs only without a display.
#include "rom_dialog.h"
#include "settings.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

namespace {

// One answer of the script: "STATUS PATH" for each call, in order. The number of calls so far is in SCRIPT.n.
int scripted(const char *script, std::string &path, std::string &reason) {
    std::string counter = std::string(script) + ".n";
    int done = 0;
    if (std::FILE *in = std::fopen(counter.c_str(), "rb")) {
        if (std::fscanf(in, "%d", &done) != 1) done = 0;
        std::fclose(in);
    }
    std::ifstream file(script, std::ios::binary);
    std::string line;
    int index = 0;
    bool found = false;
    while (std::getline(file, line))
        if (index++ == done) {
            found = true;
            break;
        }
    if (std::FILE *out = std::fopen(counter.c_str(), "wb")) {
        std::fprintf(out, "%d", done + 1);
        std::fclose(out);
    }
    if (!found) return 1;
    int status = line.empty() ? 1 : line[0] - '0';
    std::string rest = line.size() > 2 ? line.substr(2) : std::string();
    if (status == 0) path = rest;
    if (status == 3) reason = rest;
    return status;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--settings")) {
        Settings settings;
        settings.load(Settings::path());
        std::fputs(settings.ini(false).c_str(), stdout);
        return 0;
    }
    if (argc > 2 && !std::strcmp(argv[1], "--set")) {
        auto arguments = utf8Arguments(argc, argv);
        Settings settings;
        settings.load(Settings::path());
        for (size_t i = 2; i < arguments.size(); ++i) {
            if (settings.set(arguments[i])) continue;
            std::fprintf(stderr, "Unknown setting: %s\n", arguments[i].c_str());
            return 2;
        }
        return settings.save(Settings::path()) ? 0 : 1;
    }
    if (argc == 2 && !std::strcmp(argv[1], "--choose-rom")) {
        std::string path, reason;
        const char *script = std::getenv("START_TEST_DIALOG");
        int status = script && *script ? scripted(script, path, reason) : chooseRom(path, reason);
        if (status == 0) std::printf("%s\n", path.c_str());
        if (status == 3) std::fprintf(stderr, "%s\n", reason.c_str());
        return status;
    }
    std::fprintf(stderr, "usage: presenter [--settings | --set SECTION.KEY=VALUE... | --choose-rom]\n");
    return 2;
}
