// A test program: one game's use of the player's save through the native code, with the same command line and output
// as python_save.py, which does the same through port/tools/player_save.py. compare_save.py runs both on twin folders
// and compares the output and the files.
//
//     save_tool save PATH [--repair] [--stamp YYYYMMDD-HHMMSS] [--quiet S] [--last-wait S] [--blocks "B:V ..."]
//                         [--raw HEX] [--recording FILE] [--full-disk] [--hang-disk] [--no-connect]
//                         [--hold] [--retry S] [--fail-syncs N] [--stderr-report]
//                         save_tool only: [--appdata DIR] [--hang-until FILE] [--hang-rename-until FILE] [--linger]
//     save_tool paths --system linux|mac|windows --launcher DIR [NAME=VALUE ...]
//
// Output lines: "report: TEXT" for each text for the player, in order, then the results. --hold prints "ready" after the
// blocks were sent and waits for a line on standard input (or a signal) before the game's end closes.
// --hang-until FILE: each fsync after the game started waits until FILE exists (a disk that answers again).
// --hang-rename-until FILE: each rename after the game started waits until FILE exists, after its check for a give-up.
// --linger: after the results, print "lingering" and wait for another line before the end, so that a thread that
// close() left alone can go on. Then print "late syncs: N" (the fsync calls that began after close() returned) and
// "late loss: TEXT" (lost() at that time).
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

#include "launcher/paths.h"
#include "launcher/player_save.h"
#include "launcher/sha.h"

#ifdef _WIN32
#include "../files.h"
namespace files = launcher::save::files;
#endif

namespace fs = std::filesystem;
using launcher::save::PlayerSave;

namespace {

std::mutex outLock;

void line(const std::string &text) {
    std::lock_guard<std::mutex> hold(outLock);
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

fs::path pathOf(const std::string &utf8) { return fs::u8path(utf8); }

int usage() {
    std::fputs("usage: save_tool save PATH [options] | save_tool paths --system S --launcher DIR [NAME=VALUE ...]\n",
               stderr);
    return 2;
}

int paths(const std::vector<std::string> &args) {
    using namespace launcher::paths;
    System system = nativeSystem();
    fs::path launcher = ".";
    std::map<std::string, fs::path::string_type> env;
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--system" && i + 1 < args.size()) {
            const std::string &name = args[++i];
            system = name == "windows" ? System::Windows : name == "mac" ? System::Mac : System::Linux;
        } else if (args[i] == "--launcher" && i + 1 < args.size()) {
            launcher = pathOf(args[++i]);
        } else if (args[i].find('=') != std::string::npos) {
            size_t at = args[i].find('=');
            env[args[i].substr(0, at)] = pathOf(args[i].substr(at + 1)).native();
        } else {
            return usage();
        }
    }
    Env lookup = mapEnv(env);
    auto show = [](const char *name, auto get) {
        try {
            line(std::string(name) + ": " + launcher::paths::text(get()));
        } catch (const launcher::PathError &error) {
            line(std::string(name) + "! " + error.what());
        }
    };
    show("sessions", [&] { return sessions(launcher, lookup, system); });
    show("logs", [&] { return logs(lookup, system); });
    show("save", [&] { return playerSave(lookup, system); });
    line(std::string("packaged: ") + (packaged(launcher, system) ? "True" : "False"));
    line("session_help: " + sessionHelp(launcher, system));
    line("save_help: " + saveHelp(system));
    return 0;
}

int save(const std::vector<std::string> &args) {
    if (args.empty()) return usage();
    fs::path file = pathOf(args[0]);
    bool repair = false, connect = true, hold = false, linger = false;
    std::string blocks, raw;
    std::optional<fs::path> recording;
    static std::atomic<bool> fullDisk{false}, hangDisk{false}, armed{false};
    static std::atomic<int> failSyncs{0}, syncs{0};
    static fs::path hangUntil, hangRename;  // set before the thread starts
    launcher::save::Options options;
    options.report = [](const std::string &text) { line("report: " + text); };
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string &a = args[i];
        auto value = [&]() -> std::string { return i + 1 < args.size() ? args[++i] : std::string(); };
        if (a == "--repair") {
            repair = true;
        } else if (a == "--stamp") {
            std::string stamp = value();
            options.stamp = [stamp] { return stamp; };
        } else if (a == "--quiet") {
            options.quiet = std::atof(value().c_str());
        } else if (a == "--last-wait") {
            options.lastWait = std::atof(value().c_str());
        } else if (a == "--blocks") {
            blocks = value();
        } else if (a == "--raw") {
            raw = value();
        } else if (a == "--recording") {
            recording = pathOf(value());
        } else if (a == "--full-disk") {
            fullDisk = true;
        } else if (a == "--appdata") {
            // The default place of the save for ownCopy (Wine sets APPDATA itself).
            options.env = launcher::paths::mapEnv({{"APPDATA", pathOf(value()).native()}});
        } else if (a == "--retry") {
            options.retry = std::atof(value().c_str());
        } else if (a == "--fail-syncs") {
            failSyncs = std::atoi(value().c_str());
        } else if (a == "--stderr-report") {
            options.report = nullptr;  // the launcher's own: one line on stderr
        } else if (a == "--hang-disk") {
            hangDisk = true;
        } else if (a == "--hang-until") {
            hangUntil = pathOf(value());
        } else if (a == "--hang-rename-until") {
            hangRename = pathOf(value());
        } else if (a == "--linger") {
            linger = true;
        } else if (a == "--no-connect") {
            connect = false;
        } else if (a == "--hold") {
            hold = true;
        } else {
            return usage();
        }
    }
    // The full disk of the Python test: each fsync fails after the game started.
    // A disk that does not answer: each fsync waits for ever after the game started.
    options.fault = [](const char *call) {
        if (armed && std::string(call) == "rename") {
            std::error_code error;
            while (!hangRename.empty() && !fs::exists(hangRename, error))
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            return 0;
        }
        if (!armed || std::string(call) != "fsync") return 0;
        ++syncs;
        while (hangDisk) std::this_thread::sleep_for(std::chrono::seconds(1));
        std::error_code error;
        while (!hangUntil.empty() && !fs::exists(hangUntil, error))
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (failSyncs > 0) {
            --failSyncs;
            return ENOSPC;
        }
        return fullDisk ? ENOSPC : 0;
    };
    std::unique_ptr<PlayerSave> player;
    try {
        player = std::make_unique<PlayerSave>(file, repair, options);
    } catch (const launcher::SaveError &error) {
        line(std::string("error: ") + error.what());
        return 1;
    }
    line("path: " + launcher::paths::text(player->path()));
    line("notice: " + player->notice());
    line(std::string("start: ") + (player->hasStart() ? "yes" : "no"));
    auto image = player->image();
    line("image: " + launcher::sha256_hex(std::string(image.begin(), image.end())));
    if (connect) {
        std::map<std::string, std::string> env;
        launcher::save::ChildEnd child = player->connect(env);
        auto eeprom = env.find("PORT_LIVE_EEPROM");
        line("eeprom: " + (eeprom == env.end() ? std::string("-") : eeprom->second));
        armed = fullDisk || hangDisk || failSyncs > 0 || !hangUntil.empty() || !hangRename.empty();
        bool sent = true;
        std::istringstream words(blocks);
        std::string word;
        while (words >> word) {
            size_t at = word.find(':');
            unsigned char message[9];
            message[0] = static_cast<unsigned char>(std::stoi(word.substr(0, at)));
            for (int k = 1; k < 9; ++k) message[k] = static_cast<unsigned char>(std::stoi(word.substr(at + 1)));
            sent = child.send(message, sizeof message) && sent;
        }
        std::string bytes;
        for (size_t k = 0; k + 1 < raw.size(); k += 2) bytes.push_back(static_cast<char>(std::stoi(raw.substr(k, 2), nullptr, 16)));
        if (!bytes.empty()) sent = child.send(bytes.data(), bytes.size()) && sent;
        if (!sent) line("send failed");  // The test would then compare nothing: its output differs from Python's.
        if (hold) {
            line("ready");
            std::string answer;
            std::getline(std::cin, answer);
        }
        child.close();
    }
    int syncsAtClose = 0;
    try {
        struct Count {
            int &at;
            ~Count() { at = syncs; }
        } count{syncsAtClose};
        player->close(recording ? &*recording : nullptr);
        line("closed");
    } catch (const launcher::SaveError &error) {
        line(std::string("close error: ") + error.what());
    }
    line("loss: " + player->loss());
    if (linger) {
        line("lingering");
        std::string answer;
        std::getline(std::cin, answer);
        line("late syncs: " + std::to_string(syncs - syncsAtClose));
        line("late loss: " + player->lost());
    }
    return 0;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(fs::path(argv[i]).u8string());
#else
int main(int argc, char **argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
#endif
    if (args.empty()) return usage();
    std::string command = args[0];
    args.erase(args.begin());
    if (command == "save") return save(args);
    if (command == "paths") return paths(args);
#ifdef _WIN32
    if (command == "winerrors") {  // for each number: "NUMBER ERRNO TEXT"
        for (const std::string &number : args) {
            const unsigned long error = std::stoul(number);
            std::printf("%lu %d %s\n", error, files::errnoOf(error),
                        fs::path(files::windowsText(error)).u8string().c_str());
        }
        return 0;
    }
#endif
    return usage();
}
