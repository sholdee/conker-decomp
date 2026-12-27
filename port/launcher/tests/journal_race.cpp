// The signal state of a recording under ThreadSanitizer (Linux, where the compiler has it), as play sets it up with
// the session's owner of SIGTERM and SIGHUP (launcher/session_signals.h):
//   - SIGHUP comes again and again while play makes the session and the journal, records and removes them, so that
//     the session's signal thread drains the journal while the game's thread records and closes it. A handler that
//     returns comes before the session's, so the signals end nothing. The test's own thread blocks SIGHUP, so the
//     handler runs on the thread that sends it, as a signal from outside can. ThreadSanitizer ends the test with
//     status 66 at a data race.
//   - the player's save: SIGHUP while play connects the save to the game, with a row that
//     waits for a slow disk, so that the signal thread works while the save connects. The signal ends the process, so
//     this part runs in a child process, and the test reads the child's stderr: no report of ThreadSanitizer may be
//     there.
//   - the player's save again: SIGHUP while close() waits for the save's last write, whose rename comes 300 ms late.
//     The signal must end the process only after the rename, and the save must have the game's block.
//   - two signals of one end, as a logout can send them: SIGTERM, whose handler before the session's returns (SDL's, if
//     SDL starts first), and SIGHUP 350 ms later. The journal's disk does not answer. The save's last write starts
//     within one time limit from the first signal (20 s before the repair).
#include "launcher/movie.h"
#include "launcher/player_save.h"
#include "launcher/session_signals.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <thread>

#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>

namespace movie = launcher::movie;
namespace fs = std::filesystem;

namespace {
std::atomic<int> gCaught{0};
void returning(int) { gCaught++; }

// The child of save_race(): play's setup with SIGHUP before the save connects. It ends by the signal.
void save_child(const fs::path &directory, const movie::Bytes &blank) {
    launcher::signals::Session session;
    launcher::save::Options options;
    options.catchSignals = false;
    options.report = [](const std::string &) {};
    launcher::save::PlayerSave save(directory / "player.eep", false, options);
    movie::RecordJournal journal(directory, std::nullopt, blank);
    journal.open();
    session.set_journal([&journal](double seconds) { journal.drain(seconds); });
    // A row waits for a slow disk, so that the signal thread drains it while the save connects.
    journal.boundary(movie::state_value(1, 0, 0, 0, 0.0, 0.0, 0.0), std::nullopt);
    movie::set_test_write_delay(100);
    movie::Ports ports;  // version 7: port 1 answers
    ports[0] = movie::Pad{1, 0, 0};
    journal.boundary(movie::state_value(1, 0, 0, 0, 0.0, 0.0, 1.0), movie::sample_value(ports, journal.version));
    kill(getpid(), SIGHUP);
    std::map<std::string, std::string> env;
    auto end = save.connect(env);
    session.set_save([&save] { save.finishForSignal(); });
    std::this_thread::sleep_for(std::chrono::seconds(5));
    std::_Exit(3);
}

// The child of save_race() with `closing`: SIGHUP while the save closes, its last rename 300 ms late.
void close_child(const fs::path &directory) {
    launcher::signals::Session session;
    launcher::save::Options options;
    options.catchSignals = false;
    options.report = [](const std::string &) {};
    options.fault = [](const char *call) {
        if (std::string(call) == "rename") std::this_thread::sleep_for(std::chrono::milliseconds(300));
        return 0;
    };
    launcher::save::PlayerSave save(directory / "player.eep", false, options);
    std::map<std::string, std::string> env;
    auto end = save.connect(env);
    session.set_save([&save] { save.finishForSignal(); });
    unsigned char block[9] = {7, 1, 2, 3, 4, 5, 6, 7, 8};  // slot 7, as the game sends it
    end.send(block, sizeof block);
    end.close();
    std::thread hup([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        kill(getpid(), SIGHUP);
    });
    save.close();
    hup.join();
    std::this_thread::sleep_for(std::chrono::seconds(5));
    std::_Exit(3);
}

// The child of two_signals(). It ends by SIGHUP, or with status 4 if the save's last write starts too late.
void two_signals_child() {
    std::signal(SIGTERM, returning);
    launcher::signals::Session session;
    // A disk that does not answer: the journal's step takes all the time that it gets.
    session.set_journal([](double seconds) { std::this_thread::sleep_for(std::chrono::duration<double>(seconds)); });
    const auto start = std::chrono::steady_clock::now();
    session.set_save([start] {
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("journal_race: SIGTERM, then SIGHUP: the save's last write starts %.1f s after the first\n", seconds);
        std::fflush(stdout);
        // 3 s of room for a busy computer. A time limit for each of the two signals takes END_WAIT_SECONDS more.
        if (seconds > launcher::signals::END_WAIT_SECONDS + 3) std::_Exit(4);
    });
    kill(getpid(), SIGTERM);
    std::this_thread::sleep_for(std::chrono::milliseconds(350));
    kill(getpid(), SIGHUP);
    std::this_thread::sleep_for(std::chrono::seconds(40));
    std::_Exit(3);
}

// Returns whether the child did not end as it must.
bool two_signals() {
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child == 0) {
        std::signal(SIGHUP, SIG_DFL);
        sigset_t all;
        sigemptyset(&all);
        sigaddset(&all, SIGHUP);
        pthread_sigmask(SIG_UNBLOCK, &all, nullptr);
        two_signals_child();
    }
    int status = 0;
    waitpid(child, &status, 0);
    if (WIFSIGNALED(status) && WTERMSIG(status) == SIGHUP) return false;
    std::fprintf(stderr, "two signals: the process did not end by SIGHUP in one time limit (status %d)\n", status);
    return true;
}

// Returns whether ThreadSanitizer found a race in the child, or the child did not end as it must.
bool save_race(const fs::path &work, const movie::Bytes &blank, int round, bool closing = false) {
    const fs::path directory = work / "save-race";
    fs::remove_all(directory);
    fs::create_directories(directory);
    movie::write_file(directory / "start.eep", blank);
    int err[2];
    if (pipe(err) != 0) return true;
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child == 0) {
        dup2(err[1], 2);
        close(err[0]);
        close(err[1]);
        std::signal(SIGHUP, SIG_DFL);
        sigset_t all;
        sigemptyset(&all);
        sigaddset(&all, SIGHUP);
        pthread_sigmask(SIG_UNBLOCK, &all, nullptr);
        if (closing)
            close_child(directory);
        else
            save_child(directory, blank);
    }
    close(err[1]);
    std::string text;
    char buffer[4096];
    for (ssize_t got; (got = read(err[0], buffer, sizeof buffer)) > 0;) text.append(buffer, std::size_t(got));
    close(err[0]);
    int status = 0;
    waitpid(child, &status, 0);
    const bool race = text.find("ThreadSanitizer") != std::string::npos;
    bool saved = true;
    if (closing) {
        // The save has the block in slot 7 after the signal: the signal waited for the rename.
        const movie::Bytes image = fs::exists(directory / "player.eep") ? movie::read_file(directory / "player.eep")
                                                                         : movie::Bytes();
        saved = image.size() > 64 && image.substr(56, 8) == std::string("\x01\x02\x03\x04\x05\x06\x07\x08");
        if (!saved) text += "the save does not have the game's block after the signal\n";
    }
    if (race || !saved || !WIFSIGNALED(status) || WTERMSIG(status) != SIGHUP) {
        std::fprintf(stderr, "save race, round %d: status %d\n%s\n", round, status, text.c_str());
        return true;
    }
    return false;
}
}  // namespace

int main(int argc, char **argv) {
    const fs::path work = argc > 1 ? fs::u8path(argv[1]) : fs::path("journal-race");
    const movie::Bytes blank(movie::EEPROM_SIZE, '\xff');
    struct sigaction mine {};
    mine.sa_handler = returning;
    sigemptyset(&mine.sa_mask);
    sigaction(SIGHUP, &mine, nullptr);
    sigset_t hup;
    sigemptyset(&hup);
    sigaddset(&hup, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &hup, nullptr);  // the journal's threads start with it blocked too
    for (int round = 0; round < 40; round++) {
        const fs::path directory = work / "race";
        fs::remove_all(directory);
        fs::create_directories(directory);
        movie::write_file(directory / "start.eep", blank);
        std::atomic<bool> going{true};
        std::optional<launcher::signals::Session> session;
        session.emplace();
        movie::RecordJournal journal(directory, std::nullopt, blank);
        journal.open();
        session->set_journal([&journal](double seconds) { journal.drain(seconds); });
        std::thread spam([&going, &hup] {
            pthread_sigmask(SIG_UNBLOCK, &hup, nullptr);
            while (going) {
                kill(getpid(), SIGHUP);
                std::this_thread::sleep_for(std::chrono::microseconds(300));
            }
        });
        journal.boundary(movie::state_value(1, 0, 0, 0, 0.0, 0.0, 0.0), std::nullopt);
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
        journal.close();
        session->set_journal(nullptr);
        session.reset();  // gives the signals back
        going = false;
        spam.join();
    }
    std::printf("journal_race: 40 rounds, %d signals reached the handler before the session's\n", gCaught.load());
    int bad = 0;
    for (int round = 0; round < 10; round++) bad += save_race(work, blank, round);
    std::printf("journal_race: the save with SIGHUP while it connects: %d of 10 rounds bad\n", bad);
    int closing = 0;
    for (int round = 0; round < 10; round++) closing += save_race(work, blank, round, true);
    std::printf("journal_race: the save with SIGHUP while it closes: %d of 10 rounds bad\n", closing);
    const bool late = two_signals();
    return bad || closing || late ? 1 : 0;
}
