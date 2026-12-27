// A fake presenter for the launcher's tests, copied as "presenter" into the test packages. Its --settings and --set
// are those of port/front/presenter.cpp (Python play asks the presenter for the settings; the native launcher reads
// the file itself with the same code). As the renderer of N64 mode it reads the pictures on stdin until the game
// closes the stream, writes its start into FAKEGAME_LOG as the fake game does, and ends with status 0, or with
// FAKEPRESENTER_EXIT. With FAKEPRESENTER_AFTER it ends after this number of milliseconds, during play, as without a
// desktop. With FAKEPRESENTER_MENU ("open+mix 40 100 7+close") it first sends these messages, one by one, on its menu
// channel (CONKER_FRONT_FD), as the menu of N64 mode sends them.
// With FAKEPRESENTER_MENU=stay (Linux), its menu answers the launcher on CONKER_FRONT_FD as
// tests/fake_menu.h says, and the launcher's messages go into FAKEGAME_LOG.menu, one line each. With
// FAKEPRESENTER_KEYS=MESSAGE;MESSAGE... (Linux) it sends these messages on CONKER_FRONT_FD at its start, as the
// window sends key presses (front/keys.h, tests/keyboard_play.py).
#include "fake_menu.h"
#include "settings.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/socket.h>
#include <unistd.h>
extern char **environ;
#endif

// Send the scripted menu messages, each one message of the channel.
static void menu(const char *script, const char *fd) {
    const std::string text = script;
    for (std::size_t from = 0; from <= text.size();) {
        std::size_t plus = text.find('+', from);
        if (plus == std::string::npos) plus = text.size();
        const std::string message = text.substr(from, plus - from);
#ifdef _WIN32
        DWORD done = 0;
        WriteFile(reinterpret_cast<HANDLE>(std::strtoull(fd, nullptr, 10)), message.data(), DWORD(message.size()),
                  &done, nullptr);
#else
        ::send(int(std::strtol(fd, nullptr, 10)), message.data(), message.size(), 0);
#endif
        from = plus + 1;
    }
}

int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--settings")) {
        Settings settings;
        settings.load(Settings::path());
        std::fputs(settings.ini(false).c_str(), stdout);
        return 0;
    }
    if (argc > 2 && !std::strcmp(argv[1], "--set")) {
        Settings settings;
        settings.load(Settings::path());
        for (int i = 2; i < argc; i++) {
            if (settings.set(argv[i])) continue;
            std::fprintf(stderr, "Unknown setting: %s\n", argv[i]);
            return 2;
        }
        return settings.save(Settings::path()) ? 0 : 1;
    }
    if (const char *path = std::getenv("FAKEGAME_LOG")) {
        std::vector<std::string> names;
#ifdef _WIN32
        char **env = _environ;
#else
        char **env = environ;
#endif
        for (; *env; ++env) {
            const std::string entry = *env;
            const std::string name = entry.substr(0, entry.find('='));
            if (name.rfind("PORT_", 0) && name.rfind("CONKER_", 0) && name.rfind("SDL_", 0)) continue;
            std::string value = entry.substr(name.size() + 1);
            if (name.size() > 3 && name.compare(name.size() - 3, 3, "_FD") == 0) value = "#";
            if (name == "CONKER_SESSIONS" || name == "CONKER_PLAY" || name == "CONKER_NATIVE") value = "<set>";
            names.push_back(name + "=" + value);
        }
        std::sort(names.begin(), names.end());
        std::string line = "presenter";
        for (int i = 1; i < argc; i++) line += std::string(" [") + argv[i] + "]";
        for (const auto &item : names) line += " " + item;
        std::ofstream(path, std::ios::app) << line << "\n";
    }
    const char *script = std::getenv("FAKEPRESENTER_MENU"), *fd = std::getenv("CONKER_FRONT_FD");
    const bool stay = script && !std::strcmp(script, "stay");
    if (script && !stay && fd) menu(script, fd);
    // The fake game waits for this file before its first pad request (fake_game.cpp, wait_for_presenter()).
    if (const char *log = std::getenv("FAKEGAME_LOG"); log && script && !stay)
        std::ofstream(std::string(log) + ".sent") << "sent\n";
#ifndef _WIN32
    const char *log = std::getenv("FAKEGAME_LOG");
    if (const char *keys = std::getenv("FAKEPRESENTER_KEYS"); keys && fd) {
        std::vector<std::string> messages;
        for (std::string rest = keys; !rest.empty();) {
            const std::size_t end = rest.find(';');
            messages.push_back(rest.substr(0, end));
            rest = end == std::string::npos ? "" : rest.substr(end + 1);
        }
        const int channel = std::atoi(fd);
        for (const auto &message : messages) ::send(channel, message.data(), message.size(), MSG_NOSIGNAL);
    }
    if (stay && fd && log) {
        std::thread([channel = std::atoi(fd), path = std::string(log) + ".menu"] {
            StayingMenu staying;
            auto send = [channel](const std::string &text) { ::send(channel, text.data(), text.size(), MSG_NOSIGNAL); };
            for (;;) {
                char data[512];
                const ssize_t size = ::recv(channel, data, sizeof data, MSG_DONTWAIT);
                if (size == 0) return;
                if (size < 0) {
                    if (staying.timed_out()) {
                        std::ofstream(path, std::ios::app) << "timeout\n";
                        send("close");
                    }
                    ::usleep(2000);
                    continue;
                }
                const std::string message(data, std::size_t(size));
                std::ofstream(path, std::ios::app) << message << "\n";
                const std::string answer = staying.answer(message);
                if (!answer.empty()) send(answer);
            }
        }).detach();
    }
#endif
    const char *exit = std::getenv("FAKEPRESENTER_EXIT");
    const int status = exit ? std::atoi(exit) : 0;
    if (const char *after = std::getenv("FAKEPRESENTER_AFTER")) {
        std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(after)));
        return status;
    }
    char buffer[65536];
#ifdef _WIN32
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD count = 0;
    while (ReadFile(input, buffer, sizeof buffer, &count, nullptr) && count) {
    }
#else
    while (::read(0, buffer, sizeof buffer) > 0) {
    }
#endif
    return status;
}
