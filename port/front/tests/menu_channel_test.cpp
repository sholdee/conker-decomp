// The menu channel while the launcher reads nothing, as in a game that hangs: the window's thread never waits, and no
// message but those of keys and mouse buttons is lost.
#include "game_menu.h"
#include "launcher_end.h"

#include <atomic>
#include <chrono>
#include <thread>

static std::atomic<int> sent{0};
static std::atomic<bool> done{false};

static std::string key(int code, bool down) {
    return "key " + std::to_string(code) + (down ? " 1" : " 0");
}

int main() try {
    using namespace std::chrono_literals;
    // A send that waits would hold the test forever.
    std::thread([] {
        for (int last = -1; !done; std::this_thread::sleep_for(3s)) {
            if (sent == last) {
                std::printf("the window waits after %d messages\n", last);
                std::fflush(stdout);
                std::_Exit(1);
            }
            last = sent;
        }
    }).detach();

    Launcher launcher;
    GameMenu menu("test", false);
    constexpr int presses = 20000; // more than the channel of each system holds
    for (int i = 0; i < presses; ++i, ++sent) menu.forward(key(4 + i / 2 % 26, i % 2 == 0));
    menu.toggle(); // Escape
    menu.receive();
    ++sent;
    REQUIRE(menu.available() && !menu.playing());

    // The launcher reads again: the oldest keys, then every key is up, then Escape.
    int held = 0;
    std::string message;
    while ((message = launcher.get()).compare(0, 4, "key ") == 0) {
        REQUIRE(message == key(4 + held / 2 % 26, held % 2 == 0));
        ++held;
        menu.receive(); // the window's next pass
    }
    std::printf("the channel holds %d key messages\n", held);
    REQUIRE(held > 100 && held < presses);
    REQUIRE(message == "keys clear");
    REQUIRE(launcher.get() == "open");
    REQUIRE(launcher.get().empty());
    launcher.send("held");
    menu.receive();
    REQUIRE(menu.held());

    done = true;
    return 0;
} catch (const std::exception &error) {
    std::fprintf(stderr, "%s\n", error.what());
    return 1;
}
