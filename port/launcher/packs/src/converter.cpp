#include <chrono>
#include <fstream>
#include <functional>
#include <optional>
#include <system_error>
#ifndef _WIN32
#include <csignal>
#endif

#include "launcher/packs.h"
#include "work.h"

namespace fs = std::filesystem;

namespace launcher {
namespace packs {
namespace {

constexpr const char *First = "Sloprano 64 converts\n";

fs::path stateFile(const fs::path &folder) { return folder / ".converting"; }

// Nothing is there, or a file of the converter. One without a byte can come from a full disk.
bool free(const fs::path &file) {
    if (!fs::exists(fs::symlink_status(file))) return true;
    if (!plainFile(file)) return false;
    std::string line;
    std::ifstream in(file, std::ios::binary);
    return in && (!std::getline(in, line) || line + "\n" == First);
}

// Windows: a file cannot get another name or go while the menu reads it, so try again for up to 100 ms.
template <typename Change>
bool again(Change change) {
    std::error_code error;
    for (int i = 0; i < 20; i++) {
        if (change(error), !error) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

// Whole or not at all, because the menu can read it at any moment. A full disk leaves the last state.
void write(const fs::path &folder, const std::string &name, const std::string &text) {
    try {
        const fs::path file = stateFile(folder);
        fs::path part = file;
        part += ".part";
        if (!free(file) || !free(part)) return;
        std::ofstream out(part, std::ios::binary);
        out << First << name << "\n" << text;
        out.close();
        if (!out || !again([&](std::error_code &error) { fs::rename(part, file, error); })) {
            std::error_code left;
            fs::remove(part, left);
        }
    } catch (const fs::filesystem_error &) {
    }
}

void clear(const fs::path &folder) {
    try {
        const fs::path file = stateFile(folder);
        if (free(file)) again([&](std::error_code &error) { fs::remove(file, error); });
    } catch (const fs::filesystem_error &) {
    }
}

// The signals of the launcher are for its own threads. The threads that this one starts take the same mask.
void withoutSignals() {
#ifndef _WIN32
    sigset_t all;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, nullptr);
#endif
}

}  // namespace

Converter::Converter(fs::path folder, unsigned threads, std::string_view names)
    : folder(std::move(folder)), threads(threads), names(names) {
    clear(this->folder);  // what a launcher left that did not end by itself
}

Converter::~Converter() {
    {
        std::lock_guard<std::mutex> lock(mutex);
        over = true;
    }
    changed.notify_all();
    if (thread.joinable()) thread.join();
}

void Converter::choose(const std::string &name) {
    std::lock_guard<std::mutex> lock(mutex);
    wanted = name;
    fresh = true;
    if (!name.empty() && !thread.joinable()) {
        try {
            thread = std::thread([this] { run(); });
        } catch (const std::system_error &) {
            write(folder, name, "!The pack cannot be converted: no thread is free.");
        }
    }
    changed.notify_all();
}

void Converter::run() {
    withoutSignals();
    std::unique_lock<std::mutex> lock(mutex);
    for (;;) {
        changed.wait(lock, [&] { return over || fresh; });
        if (over) return;
        fresh = false;
        const std::string name = wanted;
        if (name.empty()) continue;
        std::error_code error;
        const bool there = fs::exists(folder / fs::u8path(name), error);
        if (!there && fs::is_regular_file(folder / fs::u8path(name + ".htc"), error)) convert(name, lock);
    }
}

void Converter::convert(const std::string &name, std::unique_lock<std::mutex> &lock) {
    Progress progress;
    std::optional<std::string> failure;
    bool ended = false;
    int shown = 0;
    write(folder, name, "0");
    std::thread work;
    try {
        work = std::thread([&] {
            std::optional<std::string> problem;
            try {
                convertHtc(folder / fs::u8path(name + ".htc"), folder, threads, progress, names);
            } catch (const std::exception &e) {
                problem = e.what();
            }
            std::lock_guard<std::mutex> hold(mutex);
            failure = problem;
            ended = true;
            changed.notify_all();
        });
    } catch (const std::system_error &) {
        write(folder, name, "!The pack cannot be converted: no thread is free.");
        return;
    }
    while (!ended) {
        changed.wait_for(lock, std::chrono::milliseconds(500), [&] { return ended || over || fresh; });
        if (over || wanted != name) progress.stop = true;
        else if (!ended) fresh = false;  // the same pack once more: it runs already
        const int now = progress.percent;
        if (!ended && now != shown) write(folder, name, std::to_string(shown = now));
        if (!ended && progress.stop) changed.wait(lock, [&] { return ended; });
    }
    lock.unlock();
    work.join();
    if (failure) write(folder, name, "!" + *failure);
    else clear(folder);
    lock.lock();
}

}  // namespace packs
}  // namespace launcher
