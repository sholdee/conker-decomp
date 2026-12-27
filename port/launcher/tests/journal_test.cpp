// The queue of RecordJournal (launcher/movie.h): a thread writes the journal's rows, so that a slow disk does not hold
// the game. tests/journal_queue.py tests it through the launchers; this test checks the class
// itself, also under Wine:
//   - on a slow disk (set_test_write_delay) the first boundary waits for the header and its row, the next
//     JOURNAL_QUEUE_ROWS boundaries do not wait, the one after them waits, and close() writes every row: the file
//     equals the file of a fast disk;
//   - Linux: a write error (the file size limit, RLIMIT_FSIZE) comes out of a later boundary() or flush() with its
//     text, the rows after it are not written, and pad_count() is then the number of pads in the file. Also if the
//     disk first takes a part of the row;
//   - with less free space than `reserve`, a row fails as on a full disk;
// The Linux cases set the journal up as play does, with the session's owner of SIGTERM and SIGHUP
// (launcher/session_signals.h):
//   - SIGTERM given to a handler before the session's that returns (as SDL's: it marks a quit and returns) does not
//     stop the journal: the next boundaries return, each after its row is written, and the next SIGTERM also ends
//     nothing;
//   - SIGHUP while close() writes the rows that wait (12 rows of 80 ms, the signal at 180 ms) ends the process only
//     after every row is in the file;
//   - the real player's save, whose last write comes up to 4 s after SIGHUP: every pad that a boundary confirmed
//     before the end is in the file, while the recording goes on, also with the signal while the save connects;
//   - no pipe for the session's signal thread: the journal writes each row before its boundary returns;
//   - the launcher dies (SIGKILL) after a caught signal, on one CPU: the crash report (crash::settle) finds the
//     journal with every confirmed pad, so --recover gets the last input that the game had.
// Version 6: the device changes of each read stay in their rows and in their order, through the queue and through the
// synchronous journal after a caught signal (Linux), and load_prefix gives them back as [read, ordinal] pairs.
// Each Linux case runs in a child process with a time limit, so that a hang fails the test.
#include "launcher/crash.h"
#include "launcher/movie.h"
#include "launcher/player_save.h"
#include "launcher/session_signals.h"
#include "launcher/sha.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <pthread.h>
#ifdef __linux__
#include <sched.h>
#endif
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace movie = launcher::movie;
namespace fs = std::filesystem;
using launcher::json::Array;
using launcher::json::Value;
namespace crash = launcher::crash;

namespace {

int failures = 0;

void expect(bool good, const std::string &what) {
    if (!good) {
        std::fprintf(stderr, "FAIL %s\n", what.c_str());
        failures++;
    }
}

double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

const movie::Bytes BLANK(movie::EEPROM_SIZE, '\xff');

fs::path session(const fs::path &work, const char *name) {
    const fs::path directory = work / name;
    fs::remove_all(directory);
    fs::create_directories(directory);
    movie::write_file(directory / "start.eep", BLANK);
    return directory;
}

Value state(int n) { return movie::state_value(n % 69, n % 3, 0, n % 2, n * 0.5, -n * 0.25, 1.0 + n); }

// The sample of pad n (none for n = 0, the first boundary). In version 7 (the current one) port 1 and port 2 answer,
// but port 2 not at every seventh pad, and ports 3 and 4 never. Before version 7 the sample is port 1's pad.
std::optional<Value> pad_of(int n, int version = movie::CURRENT_VERSION) {
    if (!n) return std::nullopt;
    movie::Ports ports;
    ports[0] = movie::Pad{n, n % 80, -(n % 80)};
    if (n % 7 != 3) ports[1] = movie::Pad{n % 13, -(n % 50), n % 60};
    return movie::sample_value(ports, version);
}

// A journal of `pads` pads. Returns the time that each boundary took.
std::vector<double> record(const fs::path &directory, int pads) {
    std::vector<double> took;
    movie::RecordJournal journal(directory, std::nullopt, BLANK);
    journal.open();
    for (int n = 0; n <= pads; n++) {
        const double start = now();
        journal.boundary(state(n), pad_of(n));
        took.push_back(now() - start);
    }
    journal.close();
    expect(journal.pad_count() == pads, "pad_count after close");
    return took;
}

void slow_disk(const fs::path &work) {
    const int pads = int(movie::JOURNAL_QUEUE_ROWS) + 3;
    movie::set_test_write_delay(0);
    const fs::path fast = session(work, "fast");
    record(fast, pads);
    movie::set_test_write_delay(300);
    const fs::path slow = session(work, "slow");
    const double start = now();
    const std::vector<double> took = record(slow, pads);
    const double total = now() - start;
    movie::set_test_write_delay(0);
    // The header and row 0: two writes of 300 ms before the first boundary returns.
    expect(took[0] >= .59, "the first boundary waits for the header and its row (" + std::to_string(took[0]) + " s)");
    double most = 0;
    for (std::size_t n = 1; n <= movie::JOURNAL_QUEUE_ROWS; n++) most = std::max(most, took[n]);
    // Each of them would take 300 ms on the game's thread.
    expect(most < .15, "the next JOURNAL_QUEUE_ROWS boundaries do not wait for the disk (the longest took " +
                           std::to_string(most) + " s)");
    expect(took[movie::JOURNAL_QUEUE_ROWS + 1] >= .15,
           "the queue is full: the next boundary waits for the disk (" +
               std::to_string(took[movie::JOURNAL_QUEUE_ROWS + 1]) + " s)");
    // close() waits for every row: pads + 2 writes of 300 ms in all.
    expect(total >= (pads + 2) * .3 - .01, "close writes every row first (" + std::to_string(total) + " s)");
    const movie::Bytes a = movie::read_file(fast / movie::JOURNAL_NAME);
    const movie::Bytes b = movie::read_file(slow / movie::JOURNAL_NAME);
    expect(a == b, "the journal of the slow disk equals the journal of the fast disk");
    expect(movie::load_prefix(slow).find("endpoint")->find("pad_count")->as_int() == pads, "load_prefix reads all");
}

std::int64_t pads_in(const fs::path &directory) {
    auto endpoint = movie::load_prefix(directory);
    return endpoint.find("endpoint")->find("pad_count")->as_int();
}

// A recording as play sets it up (play/play.cpp run()): the session's owner of SIGTERM and SIGHUP first, then the
// journal, which leaves the session's signal thread before it goes.
struct Recording {
    launcher::signals::Session session;
    movie::RecordJournal journal;
    explicit Recording(const fs::path &directory) : journal(directory, std::nullopt, BLANK) {
        journal.open();
        session.set_journal([this](double seconds) { journal.drain(seconds); });
        if (session.failed()) journal.write_through();
    }
    ~Recording() { session.set_journal(nullptr); }
};

#ifndef _WIN32
// pads_in, or -1 if the journal has no confirmed pad or no complete header.
std::int64_t pads_or_none(const fs::path &directory) {
    try {
        return pads_in(directory);
    } catch (const launcher::FormatError &) {
        return -1;
    }
}

// In a child process: the size limit stops the write of the row of pad `fail_at`. With `part`, the disk first takes
// that many bytes of the row (a short write, as at the end of a full disk): the error still has the disk's reason.
int write_error(const fs::path &work, int fail_at, bool at_end, std::size_t part = 0) {
    const fs::path reference = session(work, "reference");
    record(reference, fail_at + 40);
    const movie::Bytes data = movie::read_file(reference / movie::JOURNAL_NAME);
    std::size_t limit = 0;
    for (int line = 0; line < fail_at + 1; line++) limit = data.find('\n', limit) + 1;  // header and rows 0 to N-1
    limit += part;
    const fs::path directory = session(work, part ? "error-part" : at_end ? "error-end" : "error");
    const pid_t child = fork();
    if (child == 0) {
        std::signal(SIGXFSZ, SIG_IGN);
        rlimit size{rlim_t(limit), rlim_t(limit)};
        setrlimit(RLIMIT_FSIZE, &size);
        movie::RecordJournal journal(directory, std::nullopt, BLANK);
        journal.open();
        std::string text;
        int n = 0;
        try {
            for (; n <= (at_end ? fail_at : fail_at + 40); n++)
                journal.boundary(state(n), pad_of(n));
            journal.flush();
        } catch (const launcher::FileError &error) {
            text = error.what();
        }
        // A later boundary fails too, as each write call of the synchronous journal failed: nothing is written, and
        // play must not go on as if it were.
        bool again = false;
        try {
            journal.boundary(state(n + 1), pad_of(n + 1));
        } catch (const launcher::FileError &) {
            again = true;
        }
        journal.close();
        int bad = 0;
        if (!again) {
            std::fprintf(stderr, "FAIL a boundary after the write error returned as if its row were written\n");
            bad++;
        }
        if (text != "[Errno 27] File too large") {
            std::fprintf(stderr, "FAIL write error text: %s\n", text.c_str());
            bad++;
        }
        if (journal.pad_count() != fail_at - 1) {
            std::fprintf(stderr, "FAIL pad_count after the error: %lld\n", static_cast<long long>(journal.pad_count()));
            bad++;
        }
        std::_Exit(bad ? 1 : 0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    expect(WIFEXITED(status) && WEXITSTATUS(status) == 0, std::string("write error ") + (part ? "after a part of a row" : at_end ? "at the end" : ""));
    expect(movie::read_file(directory / movie::JOURNAL_NAME) == data.substr(0, limit),
           "the rows before the error are in the file, none after it");
    if (part) expect(pads_in(directory) == fail_at - 1, "--recover's reader takes the rows before the part of a row");
    return 0;
}

// Runs `body` in a child process. Returns its wait status, or -1 if it did not end within `seconds` (then it is
// killed).
int child_status(const std::function<int()> &body, double seconds) {
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child == 0) std::_Exit(body());
    const double deadline = now() + seconds;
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

// The session's thread calls the handler before it, and the test's thread reads the count.
std::atomic<int> gReturned{0};
static_assert(std::atomic<int>::is_always_lock_free);
void returning(int) { gReturned++; }

// SIGTERM to a handler that returns, twice: the journal goes on after each one.
void returning_handler(const fs::path &work) {
    const fs::path directory = session(work, "returning");
    const int status = child_status([&] {
        struct sigaction mine {};
        mine.sa_handler = returning;
        sigemptyset(&mine.sa_mask);
        sigaction(SIGTERM, &mine, nullptr);
        Recording recording(directory);
        movie::RecordJournal &journal = recording.journal;
        int n = 0;
        for (; n <= 5; n++) journal.boundary(state(n), pad_of(n));
        for (int round = 1; round <= 2; round++) {
            kill(getpid(), SIGTERM);
            const double deadline = now() + 20;
            while (gReturned < round && now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (gReturned < round) {
                std::fprintf(stderr, "FAIL returning handler: SIGTERM %d did not reach the handler before\n", round);
                return 3;
            }
            for (int k = 0; k < 5; k++, n++) journal.boundary(state(n), pad_of(n));  // the hang was here
        }
        journal.close();
        return journal.pad_count() == 15 ? 0 : 4;
    }, 60);
    expect(status != -1, "returning handler: the journal goes on after SIGTERM (the child hung for 60 s)");
    expect(status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
           "returning handler: the child ended with status " + std::to_string(status));
    if (status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0)
        expect(pads_in(directory) == 15, "returning handler: the journal has 15 pads");
}

// The player's save and the journal as play sets them up: the session first, then the save (it takes no signal
// itself) with a quiet interval of 4 s, then the journal, the save's connect(), and the save's step at a signal. Each
// confirmed pad goes to a marker file after its boundary returns, and the journal must have every one of them.
//   - playing: SIGHUP after pad 25. The session's thread waits for the save's last write, which comes up to 4 s later
//     (the save's thread waits for blocks in steps of its quiet interval), and the recording
//     goes on meanwhile (before the repair, the journal kept 33 of 52 pads).
//   - starting: SIGHUP before the save's connect(), while the game starts.
//   - connected: SIGHUP just after the save's connect(), before the save's step (37 of 69 pads were kept
//     when the journal took the signals after connect()).
enum class When { playing, starting, connected };
void save_ends_later(const fs::path &work, When when) {
    const std::string name = when == When::playing    ? "save-ends-later"
                             : when == When::starting ? "save-ends-later-starting"
                                                      : "save-ends-later-connected";
    const fs::path directory = session(work, name.c_str());
    const fs::path marker = work / (name + ".pads");
    fs::remove(marker);
    const int status = child_status([&] {
        launcher::signals::Session session;
        launcher::save::Options options;
        options.quiet = 4;
        options.report = [](const std::string &) {};
        options.catchSignals = false;
        launcher::save::PlayerSave save(directory / "player.eep", false, options);
        movie::RecordJournal journal(directory, std::nullopt, BLANK);
        journal.open();
        session.set_journal([&journal](double seconds) { journal.drain(seconds); });
        const int out = ::open(marker.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
        if (when == When::starting) {
            movie::set_test_write_delay(100);
            kill(getpid(), SIGHUP);
        }
        std::map<std::string, std::string> env;
        auto channel = save.connect(env);
        if (when == When::connected) {
            movie::set_test_write_delay(100);
            kill(getpid(), SIGHUP);
        }
        session.set_save([&save] { save.finishForSignal(); });
        for (int n = 0; n <= 2000; n++) {
            journal.boundary(state(n), pad_of(n ? 1 + (n - 1) % 30 : 0));
            const std::string line = std::to_string(n) + "\n";
            if (::write(out, line.data(), line.size()) < 0) return 8;
            if (n == 25 && when == When::playing) {
                journal.flush();
                movie::set_test_write_delay(100);  // rows wait in the queue from now on
                kill(getpid(), SIGHUP);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
        }
        return 7;  // the process did not end
    }, 120);
    expect(status != -1 && WIFSIGNALED(status) && WTERMSIG(status) == SIGHUP,
           name + ": the process ends by SIGHUP (status " + std::to_string(status) + ")");
    const movie::Bytes lines = movie::read_file(marker);
    long long last = -1;
    for (std::size_t at = 0, end; (end = lines.find('\n', at)) != std::string::npos; at = end + 1)
        last = std::stoll(lines.substr(at, end - at));
    const std::int64_t kept = pads_or_none(directory);
    if (when == When::playing)
        expect(last > 25, name + ": the recording went on after the signal (last pad " + std::to_string(last) + ")");
    expect(kept >= last, name + ": the journal has every confirmed pad (" + std::to_string(kept) + " of " +
                             std::to_string(last) + ")");
}

// SIGHUP while close() writes the waiting rows: the rows are written before the signal ends the process.
void sighup_during_close(const fs::path &work) {
    const fs::path directory = session(work, "sighup-close");
    const int status = child_status([&] {
        std::signal(SIGHUP, SIG_DFL);
        movie::set_test_write_delay(80);
        Recording recording(directory);
        movie::RecordJournal &journal = recording.journal;
        for (int n = 0; n <= 12; n++) journal.boundary(state(n), pad_of(n));
        std::thread hup([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(180));
            kill(getpid(), SIGHUP);
        });
        journal.close();
        hup.join();
        std::this_thread::sleep_for(std::chrono::seconds(5));
        return 5;  // SIGHUP did not end the process
    }, 60);
    expect(status != -1 && WIFSIGNALED(status) && WTERMSIG(status) == SIGHUP,
           "SIGHUP during close ends the process by SIGHUP (status " + std::to_string(status) + ")");
    const std::int64_t kept = pads_in(directory);
    expect(kept == 12, "SIGHUP during close: the journal has all 12 pads (it has " + std::to_string(kept) + ")");
}
#endif

// The device changes of read n in device_order(): none at most reads, one to four at every third.
std::vector<std::uint32_t> changes_of(int n, std::uint32_t &ordinal) {
    std::vector<std::uint32_t> device;
    if (n > 0 && n % 3 == 0)
        for (int k = 0; k <= n % 4; k++) device.push_back(ordinal += 7);
    return device;
}

// RecordJournal::reserve: with less free space than that, the first row fails as on a full disk. With more, all is
// written.
void reserve(const fs::path &work) {
    const fs::path none = session(work, "reserve-none"), some = session(work, "reserve-some");
    std::string text;
    {
        movie::RecordJournal journal(none, std::nullopt, BLANK);
        journal.reserve = std::uint64_t(1) << 62;
        journal.open();
        try {
            journal.boundary(state(0), pad_of(0));
        } catch (const launcher::FileError &error) {
            text = error.what();
        }
        journal.close();
        expect(journal.pad_count() == 0, "reserve: no pad is in the file");
    }
    expect(text.rfind("[Errno 28] ", 0) == 0, "reserve: the error of a full disk (" + text + ")");
    expect(movie::read_file(none / movie::JOURNAL_NAME).empty(), "reserve: no row is written");
    {
        movie::RecordJournal journal(some, std::nullopt, BLANK);
        journal.reserve = 1;
        journal.open();
        for (int n = 0; n <= 60; n++) journal.boundary(state(n), pad_of(n));
        journal.close();
    }
    expect(pads_in(some) == 60, "reserve: with free space every row is written");
}

// Version 6 and version 7 through the queue on a slow disk, and on Linux through the synchronous journal after SIGHUP
// to a handler that returns (pad 20 of 40): the rows keep their device changes in order, and load_prefix gives them
// all back. Version 7 also keeps the four pads of each read, boot_ports and paks: two controllers
// and a pak on port 2.
void device_order(const fs::path &work, int version) {
    const fs::path directory = session(work, version >= movie::PORTS_VERSION ? "device-order-7" : "device-order-6");
    auto record = [&] {
        movie::set_test_write_delay(20);
        {
            Recording recording(directory);
            movie::RecordJournal &journal = recording.journal;
            journal.audio = true;
            journal.version = version;
            if (version >= movie::PORTS_VERSION) {
                journal.boot_ports = 3;
                journal.paks = 2;
            }
            std::uint32_t ordinal = 0;
            for (int n = 0; n <= 40; n++) {
                journal.boundary(state(n), pad_of(n ? 1 + (n - 1) % 30 : 0, version), changes_of(n, ordinal));
#ifndef _WIN32
                if (n == 20) kill(getpid(), SIGHUP);
#endif
            }
        }
        movie::set_test_write_delay(0);
        return 0;
    };
#ifndef _WIN32
    const int status = child_status([&] {
        struct sigaction mine {};
        mine.sa_handler = returning;
        sigemptyset(&mine.sa_mask);
        sigaction(SIGHUP, &mine, nullptr);
        return record();
    }, 120);
    expect(status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
           "device order: the child ends (status " + std::to_string(status) + ")");
#else
    record();
#endif
    Array expected;
    std::uint32_t ordinal = 0;
    for (int n = 0; n <= 40; n++)
        for (std::uint32_t k : changes_of(n, ordinal)) expected.push_back(Value(Array{n, std::int64_t(k)}));
    const Value prefix = movie::load_prefix(directory);
    expect(prefix.find("version")->as_int() == version && prefix.find("audio")->as_bool(),
           "device order: version " + std::to_string(version) + " with the audio path");
    if (version >= movie::PORTS_VERSION) {
        expect(prefix.find("boot_ports")->as_int() == 3 && prefix.find("paks")->as_int() == 2,
               "device order: version 7 keeps boot_ports 3 and paks 2");
        Array samples;
        for (int n = 1; n <= 40; n++) samples.push_back(*pad_of(1 + (n - 1) % 30, version));
        expect(movie::canonical_json(*prefix.find("samples")) == movie::canonical_json(Value(samples)),
               "device order: version 7 keeps the four pads of each read in order");
    }
    expect(movie::canonical_json(*prefix.find("device")) == movie::canonical_json(Value(expected)),
           "device order: every change in its row and order (" + std::to_string(expected.size()) + " changes)");
    expect(pads_in(directory) == 40, "device order: 40 pads");
}

#ifndef _WIN32
// The calling thread, and the threads that it starts later, run on one CPU only (the one it runs on now). Linux only:
// the Mac has no such call, and there the case runs on every CPU.
void one_cpu() {
#ifdef __linux__
    cpu_set_t set;
    CPU_ZERO(&set);
    const int cpu = sched_getcpu();
    CPU_SET(cpu < 0 ? 0 : cpu, &set);
    sched_setaffinity(0, sizeof set, &set);
#endif
}

// A signal that came while the session had it goes to the handler before the session's, also when the session ends
// at once: a counting SIGTERM handler, a session, raise(SIGTERM), the session's end, 100 times (before the repair,
// 0 of 100 reached the handler).
// Signals from another thread while sessions start and end again and again: the counting handler before gets each
// signal once, whether the session's thread, the session's handler at the end or nobody between them takes it. Each
// signal waits until the handler counted the one before (signals of one number do not queue).
void signals_through_ends(const fs::path &work) {
    (void)work;
    const int status = child_status([&] {
        struct sigaction mine {};
        mine.sa_handler = returning;
        sigemptyset(&mine.sa_mask);
        sigaction(SIGTERM, &mine, nullptr);
        gReturned = 0;
        std::atomic<bool> stop{false};
        std::thread sessions([&] {
            while (!stop) launcher::signals::Session session;
        });
        int result = 0;
        for (int sent = 1; sent <= 3000 && !result; sent++) {
            ::kill(::getpid(), SIGTERM);
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (gReturned < sent && std::chrono::steady_clock::now() < limit) std::this_thread::yield();
            if (gReturned != sent) {
                std::fprintf(stderr, "FAIL signals through ends: signal %d, the handler before counted %d\n", sent,
                             gReturned.load());
                result = 3;
            }
        }
        stop = true;
        sessions.join();
        return result;
    }, 120);
    expect(status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
           "signals through ends: each of 3000 SIGTERM reaches the handler before once (status " +
               std::to_string(status) + ")");
}

void pending_at_end(const fs::path &work) {
    (void)work;
    const int status = child_status([&] {
        struct sigaction mine {};
        mine.sa_handler = returning;
        sigemptyset(&mine.sa_mask);
        sigaction(SIGTERM, &mine, nullptr);
        gReturned = 0;
        for (int round = 1; round <= 100; round++) {
            {
                launcher::signals::Session session;
                raise(SIGTERM);
            }
            if (gReturned != round) {
                std::fprintf(stderr, "FAIL pending at the end: round %d, the handler before ran %d times\n", round,
                             gReturned.load());
                return 3;
            }
        }
        return 0;
    }, 60);
    expect(status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
           "pending at the end: each SIGTERM reaches the handler before (status " + std::to_string(status) + ")");
}

// The session's handler on the session's own thread, while that thread runs a step: 70000 signals, more than its pipe
// holds (64 KiB). A handler that waited for room in the pipe would wait for itself.
void full_pipe(const fs::path &work) {
    (void)work;
    const int status = child_status([&] {
        struct sigaction mine {};
        mine.sa_handler = returning;
        sigemptyset(&mine.sa_mask);
        sigaction(SIGHUP, &mine, nullptr);
        sigset_t hup;
        sigemptyset(&hup);
        sigaddset(&hup, SIGHUP);
        pthread_sigmask(SIG_BLOCK, &hup, nullptr);  // only the session's thread takes SIGHUP
        std::atomic<int> steps{0};
        {
            launcher::signals::Session session;
            session.set_journal([&steps](double) {
                if (steps++ == 0)
                    for (int i = 0; i < 70000; i++) kill(getpid(), SIGHUP);
            });
            kill(getpid(), SIGHUP);
            const double deadline = now() + 30;
            while (gReturned < 1 && now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            session.set_journal(nullptr);
        }
        return steps > 0 && gReturned >= 1 ? 0 : 3;
    }, 60);
    expect(status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
           "full pipe: the session's thread goes on after 70000 signals (status " + std::to_string(status) + ")");
}

// No pipe for the session's signal thread (every file number is in use when play makes the session), so nothing can
// write the waiting rows at a signal: play makes the journal write each row before its boundary returns. 12 rows of
// 80 ms, then SIGHUP with the default end (none of the 12 pads were kept before the repair).
void no_pipe(const fs::path &work) {
    const fs::path directory = session(work, "no-pipe");
    const int status = child_status([&] {
        movie::RecordJournal journal(directory, std::nullopt, BLANK);
        journal.open();
        struct rlimit before {};
        getrlimit(RLIMIT_NOFILE, &before);
        struct rlimit low = before;
        low.rlim_cur = std::min<rlim_t>(before.rlim_cur, 256);
        setrlimit(RLIMIT_NOFILE, &low);
        std::vector<int> used;
        for (int fd; (fd = ::open("/dev/null", O_RDONLY | O_CLOEXEC)) >= 0;) used.push_back(fd);
        launcher::signals::Session session;  // no pipe
        for (int fd : used) ::close(fd);
        setrlimit(RLIMIT_NOFILE, &before);
        if (!session.failed()) return 6;
        session.set_journal([&journal](double seconds) { journal.drain(seconds); });
        journal.write_through();
        movie::set_test_write_delay(80);
        for (int n = 0; n <= 12; n++) journal.boundary(state(n), pad_of(n));
        kill(getpid(), SIGHUP);
        return 7;
    }, 60);
    expect(status != -1 && WIFSIGNALED(status) && WTERMSIG(status) == SIGHUP,
           "no pipe: the process ends by SIGHUP (status " + std::to_string(status) + ")");
    const std::int64_t kept = pads_or_none(directory);
    expect(kept == 12, "no pipe: the journal has all 12 pads (" + std::to_string(kept) + ")");
}

// SIGHUP to a handler that returns at pad 10, then each write 50 ms late, and the launcher dies by SIGKILL after pad
// 30 (a crash of the launcher). Without the synchronous journal the rows of up to 20 confirmed pads would still wait.
// The crash report's settle() keeps the incomplete recording, and its journal ends at the last confirmed pad. The child
// runs on one CPU, so the session's signal thread does not run before the next boundaries (before the repair:
// 4 of 30 with taskset -c 2): the handler itself must make the journal synchronous.
void crash_after_signal(const fs::path &work) {
    const fs::path directory = session(work, "crash-after-signal");
    const fs::path marker = work / "crash-after-signal.pads";
    fs::remove(marker);
    const int status = child_status([&] {
        one_cpu();
        struct sigaction mine {};
        mine.sa_handler = returning;
        sigemptyset(&mine.sa_mask);
        sigaction(SIGHUP, &mine, nullptr);
        const int out = ::open(marker.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
        Recording recording(directory);
        movie::RecordJournal &journal = recording.journal;
        for (int n = 0; n <= 30; n++) {
            journal.boundary(state(n), pad_of(n ? 1 + (n - 1) % 30 : 0));
            const std::string line = std::to_string(n) + "\n";
            if (::write(out, line.data(), line.size()) < 0) return 8;
            if (n == 10) {
                kill(getpid(), SIGHUP);
                movie::set_test_write_delay(50);
            }
        }
        kill(getpid(), SIGKILL);
        return 7;
    }, 120);
    expect(status != -1 && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL,
           "crash after signal: the launcher dies by SIGKILL (status " + std::to_string(status) + ")");
    crash::Facts facts;
    facts.session = fs::absolute(directory).u8string();
    facts.recording = "incomplete";
    facts.recover = "--recover S --out NEW_FOLDER";
    crash::settle(facts);
    expect(facts.recording == "incomplete" && facts.journalError.empty(),
           "crash after signal: the report keeps the incomplete recording (" + facts.recording + ")");
    const movie::Bytes lines = movie::read_file(marker);
    expect(lines.size() >= 3 && lines.substr(lines.size() - 3) == "30\n", "crash after signal: the game got pad 30");
    expect(pads_in(directory) == 30, "crash after signal: the journal ends at pad 30 (" +
                                         std::to_string(pads_in(directory)) + ")");
}
#endif

}  // namespace

int main(int argc, char **argv) {
    const fs::path work = argc > 1 ? fs::u8path(argv[1]) : fs::path("journal-test");
    fs::create_directories(work);
    slow_disk(work);
#ifndef _WIN32
    write_error(work, 5, false);
    write_error(work, 5, true);
    write_error(work, 5, false, 40);
    returning_handler(work);
    sighup_during_close(work);
    save_ends_later(work, When::playing);
    save_ends_later(work, When::starting);
    save_ends_later(work, When::connected);
    no_pipe(work);
    full_pipe(work);
    pending_at_end(work);
    signals_through_ends(work);
    crash_after_signal(work);
#endif
    reserve(work);
    device_order(work, movie::AUDIO_VERSION);
    device_order(work, movie::PORTS_VERSION);
    std::printf("journal_test: %s\n", failures ? "FAILED" : "OK");
    return failures ? 1 : 0;
}
