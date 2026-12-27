// The journal with the real SDL of the package (built only with the static SDL, port/launcher/sdl/build.sh): SDL's
// controllers start (start_controllers) with SIGTERM at its default, so SDL has its own SIGTERM handler, which marks
// a quit and returns. Then the session's owner of the signals (launcher/session_signals.h) comes after it. Linux: a
// SIGTERM during a recording goes through the session, which writes the journal's waiting rows, to SDL's handler, and
// the journal goes on: the next boundaries return, SDL has its quit, and close() writes every row. Then the order of
// play: the session first, then SDL's controllers. SDL takes SIGTERM only from the default, so the session keeps it,
// and a SIGTERM during a recording ends the process by SIGTERM after the journal's rows are written. Each case runs in
// a child process with a time limit, so that a hang fails the test. Windows has no SIGTERM: there the test starts
// SDL's controllers and records with the journal, as a smoke test.
#include "launcher/movie.h"
#include "launcher/sdl_pad.h"
#include "launcher/session_signals.h"

#include <SDL.h>

#include <chrono>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <thread>

#ifndef _WIN32
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace movie = launcher::movie;
namespace fs = std::filesystem;

namespace {

#ifndef _WIN32
double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
#endif

// The sample of pad n in the current version (7): port 1 alone answers. None at the first boundary.
std::optional<launcher::json::Value> pad_of(int n) {
    if (!n) return std::nullopt;
    movie::Ports ports;
    ports[0] = movie::Pad{n, 0, 0};
    return movie::sample_value(ports, movie::CURRENT_VERSION);
}

// Records 21 pads with SDL's controllers started, and on Linux SIGTERM after pad 5. Returns 0 when all is well.
int record(const fs::path &directory) {
#ifndef _WIN32
    unsetenv("SDL_NO_SIGNAL_HANDLERS");  // SDL takes SIGTERM, as in the launcher
#endif
    launcher::set_controller_hints();
    launcher::start_controllers();
#ifndef _WIN32
    struct sigaction current {};
    sigaction(SIGTERM, nullptr, &current);
    if (!(current.sa_flags & SA_SIGINFO) && (current.sa_handler == SIG_DFL || current.sa_handler == SIG_IGN)) {
        std::fprintf(stderr, "FAIL SDL did not take SIGTERM: the test cannot check the journal with it\n");
        return 2;
    }
#endif
    launcher::signals::Session session;
    movie::RecordJournal journal(directory, std::nullopt, movie::Bytes(movie::EEPROM_SIZE, '\xff'));
    journal.open();
    session.set_journal([&journal](double seconds) { journal.drain(seconds); });
    int n = 0;
    for (; n <= 5; n++) journal.boundary(movie::state_value(1, 0, 0, 0, 0.0, 0.0, n), pad_of(n));
#ifndef _WIN32
    kill(getpid(), SIGTERM);
    const double deadline = now() + 20;
    bool quit = false;
    while (!quit && now() < deadline) {
        SDL_PumpEvents();
        quit = SDL_PeepEvents(nullptr, 0, SDL_PEEKEVENT, SDL_QUIT, SDL_QUIT) > 0;
        if (!quit) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!quit) {
        std::fprintf(stderr, "FAIL SIGTERM did not reach SDL: no SDL_QUIT in 20 s\n");
        return 3;
    }
#endif
    for (; n <= 20; n++) journal.boundary(movie::state_value(1, 0, 0, 0, 0.0, 0.0, n), pad_of(n));  // the hang was here
    journal.close();
    session.set_journal(nullptr);
    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    return journal.pad_count() == 20 ? 0 : 4;
}

#ifndef _WIN32
// Play's order: the session, then SDL's controllers. SIGTERM after pad 5 ends the process by SIGTERM. Returns only if
// something is wrong.
int play_order(const fs::path &directory) {
    unsetenv("SDL_NO_SIGNAL_HANDLERS");
    launcher::signals::Session session;
    struct sigaction before {}, after{};
    sigaction(SIGTERM, nullptr, &before);
    launcher::set_controller_hints();
    launcher::start_controllers();
    sigaction(SIGTERM, nullptr, &after);
    if (after.sa_handler != before.sa_handler || after.sa_flags != before.sa_flags) {
        std::fprintf(stderr, "FAIL SDL took SIGTERM from the session\n");
        return 2;
    }
    movie::RecordJournal journal(directory, std::nullopt, movie::Bytes(movie::EEPROM_SIZE, '\xff'));
    journal.open();
    session.set_journal([&journal](double seconds) { journal.drain(seconds); });
    for (int n = 0; n <= 5; n++) journal.boundary(movie::state_value(1, 0, 0, 0, 0.0, 0.0, n), pad_of(n));
    kill(getpid(), SIGTERM);
    std::this_thread::sleep_for(std::chrono::seconds(20));
    std::fprintf(stderr, "FAIL SIGTERM did not end the process in 20 s\n");
    return 3;
}

// Runs body in a child process. Returns its status, or -1 after 60 s.
int in_child(const std::function<int()> &body) {
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child == 0) std::_Exit(body());
    const double deadline = now() + 60;
    int status = 0;
    while (waitpid(child, &status, WNOHANG) == 0) {
        if (now() > deadline) {
            kill(child, SIGKILL);
            waitpid(child, &status, 0);
            return -1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return status;
}
#endif

}  // namespace

int main(int argc, char **argv) {
    const fs::path work = argc > 1 ? fs::u8path(argv[1]) : fs::path("journal-sdl");
    const fs::path directory = work / "session";
    fs::remove_all(directory);
    fs::create_directories(directory);
    movie::write_file(directory / "start.eep", movie::Bytes(movie::EEPROM_SIZE, '\xff'));
#ifdef _WIN32
    int result = record(directory);
#else
    int result = 0;
    const int status = in_child([&] { return record(directory); });
    if (status == -1) {
        std::fprintf(stderr, "FAIL the journal hung after SIGTERM went to SDL's handler (60 s)\n");
        result = 1;
    } else {
        result = WIFEXITED(status) ? WEXITSTATUS(status) : 5;
    }
#endif
    if (!result) {
        const auto prefix = movie::load_prefix(directory);
        if (prefix.find("endpoint")->find("pad_count")->as_int() != 20) result = 6;
    }
#ifndef _WIN32
    if (!result) {
        const fs::path order = work / "play-order";
        fs::remove_all(order);
        fs::create_directories(order);
        movie::write_file(order / "start.eep", movie::Bytes(movie::EEPROM_SIZE, '\xff'));
        const int ended = in_child([&] { return play_order(order); });
        if (ended == -1 || !WIFSIGNALED(ended) || WTERMSIG(ended) != SIGTERM) {
            std::fprintf(stderr, "FAIL play's order: the process did not end by SIGTERM (status %d)\n", ended);
            result = 7;
        } else if (movie::load_prefix(order).find("endpoint")->find("pad_count")->as_int() != 5) {
            std::fprintf(stderr, "FAIL play's order: the journal does not have the 5 pads\n");
            result = 8;
        }
    }
#endif
    std::printf("journal_sdl_test: %s\n", result ? ("FAILED (" + std::to_string(result) + ")").c_str() : "OK");
    return result;
}
