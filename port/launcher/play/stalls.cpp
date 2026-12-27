// stalls.log of a recorded session (Linux).
#include "launcher_impl.h"

namespace launcher::play {

namespace {

#ifndef _WIN32
constexpr long long STALL_MAX = 1000000;
#endif

}  // namespace

// --- Stalls (play stall_write, stall, stall_field): stalls.log of a recorded session on Linux ---

#ifdef _WIN32
void stall(double, const char *, double) {}
void stall_field() {}
void stall_end(bool) {}
void stall_close(const std::optional<fs::path> &) {}
#else
int gStallFd = -1;
std::mutex gStallHold;
int gStallFile = -1;  // with gStallHold: the open stalls.log, also after the launcher stopped writing it
long gStallFaults = 0;

long major_faults() {
    struct rusage usage {};
    getrusage(RUSAGE_SELF, &usage);
    return usage.ru_majflt;
}

void stall_write(std::string line) {
    if (gStallFd < 0) return;
    struct stat info {};
    if (fstat(gStallFd, &info) == 0) {
        if (info.st_size >= STALL_MAX) line = "stall log full thread=launcher\n";
        if (::write(gStallFd, line.data(), line.size()) == static_cast<ssize_t>(line.size()) &&
            line.find("log full") == std::string::npos)
            return;
    }
    gStallFd = -1;
}

std::string fixed(double value, int digits) {
    char text[64];
    std::snprintf(text, sizeof text, "%.*f", digits, value);
    return text;
}

void stall(double start, const char *call, double threshold) {
    if (gStallFd < 0) return;
    const double end = proc::monotonic();
    if (end - start >= threshold)
        stall_write("stall t=" + fixed(end, 3) + " ms=" + fixed((end - start) * 1000, 1) +
                    " thread=launcher call=" + call + " faults=" + std::to_string(major_faults() - gStallFaults) +
                    "\n");
}

void stall_field() {
    if (gStallFd < 0) return;
    const long faults = major_faults();
    if (faults > gStallFaults)
        stall_write("faults t=" + fixed(proc::monotonic(), 3) + " thread=launcher count=" +
                    std::to_string(faults - gStallFaults) + "\n");
    gStallFaults = faults;
}

// The recording is over: stalls.log takes no new line. The game and the renderer inherited this open file, so they share
// its position: at the largest offset each later write fails, and a failed write ends their log. give: the disk is full,
// and its blocks are for the player's save.
void stall_end(bool give) {
    std::lock_guard<std::mutex> hold(gStallHold);
    if (gStallFile < 0) return;  // closed already, or there is none
    const int flags = ::fcntl(gStallFile, F_GETFL);
    if (flags >= 0) ::fcntl(gStallFile, F_SETFL, flags & ~O_APPEND);
    // The file system has its own limit: the largest position that it takes.
    std::int64_t low = 0, high = std::numeric_limits<std::int64_t>::max();
    if (::lseek(gStallFile, off_t(high), SEEK_SET) < 0) {
        while (low < high) {
            const std::int64_t middle = low + (high - low) / 2 + 1;
            if (::lseek(gStallFile, off_t(middle), SEEK_SET) < 0)
                high = middle - 1;
            else
                low = middle;
        }
        ::lseek(gStallFile, off_t(low), SEEK_SET);
    }
    if (give && ::ftruncate(gStallFile, 0) != 0) return;  // then its blocks stay
}

// discard_empty_file: a session without a long wait keeps no stalls.log.
void discard_empty_file(const fs::path &path) {
    struct stat info {};
    if (::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && info.st_size == 0) ::unlink(path.c_str());
}

// The launcher's end of stalls.log. It stays open until the journal ended, so that a signal can still empty it.
// session: its folder, or nothing if the folder is gone.
void stall_close(const std::optional<fs::path> &session) {
    int fd;
    {
        std::lock_guard<std::mutex> hold(gStallHold);
        fd = std::exchange(gStallFile, -1);
    }
    if (fd < 0) return;
    ::close(fd);  // it can hang with the drive, so without the lock
    if (session) discard_empty_file(*session / STALL_NAME);
}
#endif

}  // namespace launcher::play
