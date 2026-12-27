// The crash report (launcher/crash.h).
#include "launcher/crash.h"

#include "launcher/movie.h"
#include "launcher/paths.h"

#include <cctype>
#include <chrono>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace launcher::crash {

namespace {

std::string escaped(const std::string &value) {
    std::string out;
    for (char c : value) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out;
}

std::string unescaped(const std::string &value) {
    std::string out;
    for (std::size_t i = 0; i < value.size(); i++) {
        if (value[i] != '\\' || i + 1 == value.size()) {
            out += value[i];
            continue;
        }
        const char next = value[++i];
        out += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
    }
    return out;
}

bool startsWith(const std::string &text, const char *start) { return text.rfind(start, 0) == 0; }

// A frame of backtrace_symbols_fd. glibc writes "PROGRAM(SYMBOL+0xOFFSET)[0xADDRESS]" and, for a program that is
// not PIE, "PROGRAM[0xADDRESS]"; other versions write "PROGRAM() [0xADDRESS]". So: the line ends with "[0x", hex
// digits and "]", the program part before it is not empty, and it is no message of the game. The program's path
// can hold any text, ": " too.
bool frame(const std::string &line) {
    const std::size_t open = line.rfind("[0x");
    if (open == std::string::npos || open == 0 || line.size() < open + 5 || line.back() != ']') return false;
    for (std::size_t i = open + 3; i + 1 < line.size(); i++)
        if (!std::isxdigit(static_cast<unsigned char>(line[i]))) return false;
    const std::string program = line.substr(0, open);
    return program.find_first_not_of(' ') != std::string::npos && !startsWith(line, "conker: ");
}

// "0x" and the hex digits after " at 0x" in a fault line of the game.
std::string address(const std::string &line) {
    const std::size_t at = line.find(" at 0x");
    if (at == std::string::npos) return "";
    std::size_t end = at + 6;
    while (end < line.size() && std::isxdigit(static_cast<unsigned char>(line[end]))) end++;
    return end > at + 6 ? line.substr(at + 4, end - at - 4) : "";
}

bool faultLine(const std::string &line) {
    if (!startsWith(line, "conker: ")) return false;
    for (const char *kind : {"conker: segmentation fault", "conker: bus error", "conker: trap stub"})
        if (startsWith(line, kind)) return !address(line).empty();
    return false;
}

std::string hex8(unsigned long long value) {
    char text[32];
    std::snprintf(text, sizeof text, "0x%08llX", value);
    return text;
}

const char *signalName(int number) {
#ifndef _WIN32
    switch (number) {
    case SIGHUP: return "SIGHUP";
    case SIGINT: return "SIGINT";
    case SIGQUIT: return "SIGQUIT";
    case SIGILL: return "SIGILL";
    case SIGTRAP: return "SIGTRAP";
    case SIGABRT: return "SIGABRT";
    case SIGBUS: return "SIGBUS";
    case SIGFPE: return "SIGFPE";
    case SIGKILL: return "SIGKILL";
    case SIGSEGV: return "SIGSEGV";
    case SIGPIPE: return "SIGPIPE";
    case SIGTERM: return "SIGTERM";
    case SIGSYS: return "SIGSYS";
    default: return nullptr;
    }
#else
    (void)number;
    return nullptr;  // a Windows status is never a signal
#endif
}

const char *exceptionName(unsigned long long code) {
    switch (code) {
    case 0x80000003: return "breakpoint";
    case 0xC0000005: return "access violation";
    case 0xC0000006: return "in-page error";
    case 0xC000001D: return "illegal instruction";
    case 0xC0000094: return "integer division by zero";
    case 0xC0000096: return "privileged instruction";
    case 0xC00000FD: return "stack overflow";
    case 0xC0000374: return "heap corruption";
    case 0xC0000409: return "fast fail";
    default: return nullptr;
    }
}

bool exceptionStatus(long long status) {
    return status == 0x80000003 || (status >= 0xC0000000LL && status <= 0xFFFFFFFFLL);
}

// The file's bytes, whole. The error's text if it cannot be written.
bool writeFile(const fs::path &path, const std::string &data, std::string &error) {
#ifdef _WIN32
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "Windows error " + std::to_string(GetLastError());
        return false;
    }
    std::size_t done = 0;
    while (done < data.size()) {
        DWORD wrote = 0;
        if (!WriteFile(file, data.data() + done, DWORD(data.size() - done), &wrote, nullptr) || !wrote) {
            error = "Windows error " + std::to_string(GetLastError());
            CloseHandle(file);
            return false;
        }
        done += wrote;
    }
    if (!CloseHandle(file)) {
        error = "Windows error " + std::to_string(GetLastError());
        return false;
    }
    return true;
#else
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) {
        error = std::strerror(errno);
        return false;
    }
    std::size_t done = 0;
    while (done < data.size()) {
        const ssize_t wrote = ::write(fd, data.data() + done, data.size() - done);
        if (wrote < 0 && errno == EINTR) continue;
        if (wrote <= 0) {
            error = wrote < 0 ? std::strerror(errno) : "no space";
            ::close(fd);
            return false;
        }
        done += std::size_t(wrote);
    }
    if (::close(fd) != 0) {
        error = std::strerror(errno);
        return false;
    }
    return true;
#endif
}

// Rename, and replace a file of the new name.
bool move(const fs::path &from, const fs::path &to, std::string &error) {
#ifdef _WIN32
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    error = "Windows error " + std::to_string(GetLastError());
#else
    if (::rename(from.c_str(), to.c_str()) == 0) return true;
    error = std::strerror(errno);
#endif
    return false;
}

bool present(const fs::path &path) {
    std::error_code error;
    return fs::exists(fs::symlink_status(path, error));
}

}  // namespace

std::string encode(const Facts &facts) {
    std::string out;
    const auto line = [&out](const char *key, const std::string &value) {
        out += std::string(key) + " " + escaped(value) + "\n";
    };
    line("session", facts.session);
    line("recording", facts.recording);
    line("recover", facts.recover);
    line("replay", facts.replay);
    line("stopped", facts.stopped ? "1" : "0");
    line("reason", facts.reason);
    line("window", facts.window);
    line("body", facts.body);
    line("recorded", facts.recorded ? "1" : "0");
    line("off", facts.recordingOff ? "1" : "0");
    line("status", facts.status ? std::to_string(*facts.status) : "");
    return out;
}

Facts decode(const std::string &text) {
    Facts facts;
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(start, end - start);
        start = end + 1;
        const std::size_t space = line.find(' ');
        if (space == std::string::npos) continue;
        const std::string key = line.substr(0, space), value = unescaped(line.substr(space + 1));
        if (key == "session") facts.session = value;
        else if (key == "recording") facts.recording = value;
        else if (key == "recover") facts.recover = value;
        else if (key == "replay") facts.replay = value;
        else if (key == "stopped") facts.stopped = value == "1";
        else if (key == "reason") facts.reason = value;
        else if (key == "window") facts.window = value;
        else if (key == "body") facts.body = value;
        else if (key == "recorded") facts.recorded = value == "1";
        else if (key == "off") facts.recordingOff = value == "1";
        else if (key == "status" && !value.empty()) {
            try {
                facts.status = std::stoll(value);
            } catch (const std::exception &) {
            }
        }
    }
    return facts;
}

bool write(const fs::path &path, const Facts &facts) {
    // Whole or not at all: a write that fails part way must not leave a stop that looks complete. The rename keeps
    // the facts before it until the new ones are whole.
    std::string error;
    fs::path temporary = path;
    temporary += ".tmp";
    if (writeFile(temporary, encode(facts), error) && move(temporary, path, error)) return true;
    std::error_code ignored;
    fs::remove(temporary, ignored);
    return false;
}

void settle(Facts &facts) {
    if (facts.session.empty() || (facts.recording != "open" && facts.recording != "incomplete")) return;
    const fs::path journal = fs::u8path(facts.session) / movie::JOURNAL_NAME;
    std::error_code error;
    const fs::file_status status = fs::symlink_status(journal, error);
    if (status.type() == fs::file_type::not_found) {
        if (facts.recording == "open") {
            facts.recording = "empty";  // the launcher stopped before the journal's first line
        } else {
            facts.recording = "unreadable";  // play had confirmed pads, and the journal is gone
            facts.journalError = paths::text(journal) + " is missing";
        }
        return;
    }
    try {
        movie::load_prefix(fs::u8path(facts.session));
        facts.recording = "incomplete";
    } catch (const std::exception &failure) {
        // --recover would fail. Its texts (movie.cpp load_prefix) tell an empty journal from one that cannot be read.
        const std::string why = failure.what();
        const bool empty = fs::is_regular_file(status) &&
                           (why.find("has no complete journal header") != std::string::npos ||
                            why.find("has no confirmed game input") != std::string::npos);
        facts.recording = empty ? "empty" : "unreadable";
        if (!empty) facts.journalError = why;
    }
}

std::string stopWindow(const Facts &facts, bool reported) {
    if (!facts.recorded) return facts.body.empty() ? facts.window : facts.body;
    return facts.body + "\n\n" + recordingSentence(facts, reported);
}

std::optional<Facts> read(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    std::ostringstream data;
    data << file.rdbuf();
    return decode(data.str());
}

std::string shortStatus(long long status, bool windows) {
    if (!windows && status < 0) return "signal " + std::to_string(-status);
    if (windows && exceptionStatus(status)) return "exception " + hex8(static_cast<unsigned long long>(status));
    return "status " + std::to_string(status);
}

std::string statusText(long long status, bool windows) {
    const char *name = nullptr;
    if (!windows && status < 0) name = signalName(int(-status));
    if (windows && exceptionStatus(status)) name = exceptionName(static_cast<unsigned long long>(status));
    return shortStatus(status, windows) + (name ? std::string(" (") + name + ")" : "");
}

bool crashStatus(long long status, bool windows) {
    // 0xC000013A (STATUS_CONTROL_C_EXIT): Ctrl+C, or the player closed the console window. It is a stop, not a crash.
    if (windows) return exceptionStatus(status) && status != 0xC000013ALL;
#ifndef _WIN32
    if (status >= 0) return false;
    switch (int(-status)) {
    case SIGSEGV: case SIGBUS: case SIGABRT: case SIGILL: case SIGFPE: case SIGTRAP: case SIGSYS:
        return true;
    default:
        return false;
    }
#else
    return false;
#endif
}

Output readOutput(const std::vector<std::string> &lines) {
    Output out;
    std::size_t fault = lines.size();
    for (std::size_t i = 0; i < lines.size(); i++) {
        if (startsWith(lines[i], "conker: ")) out.lastMessage = lines[i];
        if (faultLine(lines[i])) fault = i;
    }
    if (fault == lines.size()) return out;
    out.faultAddress = address(lines[fault]);
    for (std::size_t i = fault + 1; i < lines.size() && out.backtrace.size() < 64; i++)
        if (frame(lines[i])) out.backtrace.push_back(lines[i]);
    return out;
}

std::string recordingSentence(const std::optional<Facts> &facts, bool reported) {
    // play report(): ending.recording.
    if (!facts || facts->session.empty() || facts->recording == "none")
        return std::string("This session has no recording.") +
               (facts && facts->recordingOff ? std::string(" ") + RECORD_NEXT : "");
    if (facts->recording == "saved") return "Your recording is saved.";
    if (facts->recording == "empty") return "Your recording holds no game input yet, so it cannot be recovered.";
    if (facts->recording == "unreadable")
        return std::string("Your recording cannot be read, so it cannot be recovered.") +
               (reported ? " The crash report names the reason." : "");
    return "Your recording is not complete. To get it back, start the game again with these options:\n" +
           facts->recover;
}

std::string text(const Report &report, const std::vector<std::string> &outputLines) {
    const Output output = readOutput(outputLines);
    std::string out = "Sloprano 64 crash report\n";
    out += "Version: " + report.version + "\n";
    out += "Started: " + report.started + "\n";
    out += "System: " + report.system + "\n";
    out += "Stop: " + report.stop + "\n";
    out += "Exit: " + report.exit + "\n";
    if (!output.lastMessage.empty()) out += "Last game message: " + output.lastMessage + "\n";
    if (!output.faultAddress.empty()) out += "Fault address: " + output.faultAddress + "\n";
    if (!output.backtrace.empty()) {
        out += "Backtrace:\n";
        for (const auto &line : output.backtrace) out += "    " + line + "\n";
    }
    const std::optional<Facts> &facts = report.facts;
    if (!facts || facts->session.empty() || facts->recording == "none") {
        out += "Recording: none. This session has no recording.\n";
    } else if (facts->recording == "saved") {
        out += "Recording: " + facts->session + "\n";
        out += "    It is complete. To replay it, start Sloprano 64 with this option:\n";
        out += "    " + facts->replay + "\n";
    } else if (facts->recording == "empty") {
        out += "Recording: " + facts->session + "\n";
        out += "    It holds no game input yet, so it cannot be recovered.\n";
    } else if (facts->recording == "unreadable") {
        out += "Recording: " + facts->session + "\n";
        out += "    Its journal cannot be read (" + facts->journalError + "), so it cannot be recovered.\n";
    } else {
        out += "Recording: " + facts->session + "\n";
        out += "    It is not complete. To replay the input that it holds, start Sloprano 64 with these options:\n";
        out += "    " + facts->recover + "\n";
    }
    out += "Start log: " + report.startLog + "\n";
    out += "\nThe last lines of the output:\n";
    for (const auto &line : report.tail) out += line + "\n";
    return out;
}

Saved save(const fs::path &folder, const fs::path &fallback, const std::string &text, const std::string &tag) {
    Saved saved;
    std::vector<fs::path> folders = {folder};
    if (fallback.lexically_normal() != folder.lexically_normal()) folders.push_back(fallback);
    for (const fs::path &place : folders) {
        std::string error;
        const fs::path temporary = place / ("sloprano64-crash." + tag + ".tmp");
        const fs::path report = place / REPORT_NAME, old = place / OLD_NAME;
        // Something other than a file with the report's name or the older copy's: leave it, and try the next folder.
        std::string taken;
        for (const fs::path &name : {report, old}) {
            std::error_code ignored;
            const fs::file_status status = fs::symlink_status(name, ignored);
            if (taken.empty() && fs::exists(status) && !fs::is_regular_file(status))
                taken = name.filename().u8string() + " is not a file";
        }
        if (!taken.empty()) {
            if (saved.error.empty()) saved.error = paths::text(place) + ": " + taken;
            continue;
        }
        bool done = writeFile(temporary, text, error);
        if (done && present(report)) done = move(report, old, error);
        if (done) done = move(temporary, report, error);
        if (done) {
            saved.file = report;
            saved.error.clear();
            return saved;
        }
        std::error_code ignored;
        fs::remove(temporary, ignored);
        if (saved.error.empty()) saved.error = paths::text(place) + ": " + error;
    }
    return saved;
}

std::string windowText(const Saved &saved) {
    if (!saved.file) return "A crash report could not be saved (" + saved.error + ").";
    return std::string("A crash report is saved as ") + REPORT_NAME + " in this folder:\n" +
           paths::text(saved.file->parent_path());
}

bool processAlive(long long pid) {
#ifdef _WIN32
    if (pid <= 0 || pid > 0xFFFFFFFFLL) return true;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!process) return GetLastError() != ERROR_INVALID_PARAMETER;  // no such process; else no access: it runs
    DWORD code = 0;
    const bool alive = !GetExitCodeProcess(process, &code) || code == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
#else
    if (pid <= 0 || pid != static_cast<long long>(static_cast<pid_t>(pid))) return true;
    return kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH;
#endif
}

namespace {

// The PID of a facts file's name STAMP-PID.stop, or nothing for any other name.
std::optional<long long> stalePid(const fs::path &name) {
    std::string plain;
    for (const auto c : name.native()) {
        if (static_cast<unsigned long>(c) > 0x7F) return std::nullopt;
        plain += static_cast<char>(c);
    }
    const std::string suffix = ".stop";
    if (plain.size() < 17 + suffix.size() || plain.compare(plain.size() - suffix.size(), suffix.size(), suffix) != 0)
        return std::nullopt;
    const std::string pid = plain.substr(16, plain.size() - 16 - suffix.size());
    for (std::size_t i = 0; i < 16; i++) {
        const bool dash = i == 8 || i == 15;
        if (dash ? plain[i] != '-' : !std::isdigit(static_cast<unsigned char>(plain[i]))) return std::nullopt;
    }
    if (pid.empty() || pid.size() > 10 || pid[0] == '0') return std::nullopt;
    for (const char c : pid)
        if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
    return std::stoll(pid);
}

}  // namespace

std::vector<fs::path> removeStale(const fs::path &logs, const std::function<bool(long long)> &alive) {
    std::vector<fs::path> removed;
    std::error_code error;
    const auto oldest = fs::file_time_type::clock::now() - std::chrono::hours(24);
    for (fs::directory_iterator it(logs, error), end; !error && it != end; it.increment(error)) {
        const fs::path path = it->path();
        const std::optional<long long> pid = stalePid(path.filename());
        std::error_code failure;
        if (!pid || !fs::is_regular_file(fs::symlink_status(path, failure))) continue;
        const auto written = fs::last_write_time(path, failure);
        if (failure || written >= oldest || alive(*pid)) continue;
        if (fs::remove(path, failure)) removed.push_back(path);
    }
    return removed;
}

}  // namespace launcher::crash
