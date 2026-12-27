#pragma once

#include <SDL_stdinc.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <exception>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#include <unistd.h>
#endif

namespace {
struct Field {
    Uint32 number;
    int width, height;
    std::vector<Uint16> pixels;
};

struct Counts {
    unsigned received = 0, shown = 0;

    ~Counts() {
        if (received) std::fprintf(stderr, "Software video: fields=%u shown=%u\n", received, shown);
    }
};

// Drawing can stall the game and its audio if the pipe fills. Drain it on a
// separate thread and replace any pending field, except in a hash comparison.
class FieldReader {
    const bool compare;
    Counts &counts;
    std::mutex mutex;
    std::condition_variable ready;
    std::optional<Field> latest;
    std::exception_ptr error;
    bool finished = false;
    std::atomic<bool> stopping{false};
#ifdef _WIN32
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
#endif
    std::thread worker;

    size_t readBytes(void *data, size_t size) {
        size_t done = 0;
        while (done < size && !stopping) {
            // Escape must work even while the writer holds a partial packet.
#ifdef _WIN32
            DWORD n;
            if (!ReadFile(input, static_cast<char *>(data) + done, size - done, &n, nullptr)) {
                DWORD code = GetLastError();
                if (stopping || code == ERROR_BROKEN_PIPE) break;
                throw std::system_error(code, std::system_category(), "video read");
            }
            if (!n) break;
#else
            pollfd input{STDIN_FILENO, POLLIN, 0};
            int result = poll(&input, 1, 16);
            if (result == 0 || (result < 0 && errno == EINTR)) continue;
            if (result < 0) throw std::system_error(errno, std::generic_category(), "poll");
            ssize_t n = read(STDIN_FILENO, static_cast<char *>(data) + done, size - done);
            if (n == 0) break;
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) throw std::system_error(errno, std::generic_category(), "read");
#endif
            done += n;
        }
        return done;
    }

    void run() {
        try {
            while (!stopping) {
                Uint32 header[5];
                size_t n = readBytes(header, sizeof(header));
                if (!n || stopping) break;
                if (n != sizeof(header)) throw std::runtime_error("truncated software VI header");
                auto [magic, number, w, h, blank] = header;
                if (magic != 0x31574653 || !w || w > 1024 || !h || h > 512 || blank > 1)
                    throw std::runtime_error("invalid software VI header");
                Field field{number, int(w), int(h), {}};
                if (!blank) {
                    field.pixels.resize(w * h);
                    if (readBytes(field.pixels.data(), w * h * 2) != w * h * 2)
                        throw std::runtime_error("truncated software VI pixels");
                }
                std::unique_lock lock(mutex);
                if (compare) ready.wait(lock, [&] { return !latest || stopping; });
                if (stopping) break;
                latest = std::move(field);
                ++counts.received;
                ready.notify_one();
            }
        } catch (...) {
            error = std::current_exception();
        }
        std::lock_guard lock(mutex);
        finished = true;
        ready.notify_one();
    }

public:
    FieldReader(bool compare, Counts &counts)
        : compare(compare), counts(counts), worker(&FieldReader::run, this) {}

    ~FieldReader() {
        {
            std::unique_lock lock(mutex);
            stopping = true;
            ready.notify_one();
#ifdef _WIN32
            // The worker can pass its stop check just before cancellation.
            // Retry until it reports completion, even if no read was pending.
            while (!finished) {
                CancelIoEx(input, nullptr);
                ready.wait_for(lock, std::chrono::milliseconds(16));
            }
#endif
        }
        worker.join();
    }

    bool take(std::optional<Field> &field, std::chrono::steady_clock::time_point deadline) {
        std::unique_lock lock(mutex);
        ready.wait_until(lock, deadline, [&] { return latest || finished; });
        field = std::exchange(latest, std::nullopt);
        if (field) ready.notify_one();
        if (field || !finished) return true;
        if (error) std::rethrow_exception(error);
        return false;
    }
};
} // namespace
