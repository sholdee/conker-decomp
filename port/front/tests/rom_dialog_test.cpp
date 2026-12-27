// The file dialog of the first start (presenter --choose-rom) and the presenter's UTF-8 arguments.
//     rom_dialog_test ARGUMENT
// ARGUMENT must be the UTF-8 text "Jörg 日本". On Windows it arrives through the wide command line.
#include "rom_dialog.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#define REQUIRE(test) do { if (!(test)) throw std::runtime_error(#test); } while (0)

int main(int argc, char **argv) {
    try {
        auto arguments = utf8Arguments(argc, argv);
        REQUIRE(arguments.size() == 2);
        REQUIRE(arguments[1] == "J\xc3\xb6rg \xe6\x97\xa5\xe6\x9c\xac");
        std::string path = "unchanged", reason;
#ifdef _WIN32
        // Wine here has no display driver. The dialog then fails and must say why, or the player cancels it.
        int status = chooseRom(path, reason);
        std::fprintf(stderr, "chooseRom: status %d, reason \"%s\"\n", status, reason.c_str());
        REQUIRE(status == 1 || (status == 3 && !reason.empty()));
#else
        // No display: the presenter must not load GTK or crash. It says that it has no dialog.
        unsetenv("DISPLAY");
        unsetenv("WAYLAND_DISPLAY");
        REQUIRE(chooseRom(path, reason) == 3 && reason == "No display for a file dialog");
        // A display that is not there: GTK loads (if this system has it) and cannot open it.
        setenv("DISPLAY", ":97", 1);
        setenv("WAYLAND_DISPLAY", "missing-wayland-97", 1);
        REQUIRE(chooseRom(path, reason) == 3 && !reason.empty());
        std::fprintf(stderr, "chooseRom without a display server: \"%s\"\n", reason.c_str());
#endif
        REQUIRE(path == "unchanged");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
