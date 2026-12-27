// The mouse as the look input of the modern controls (port/src/play/play_look.h). The window holds the mouse only
// during play, adds up its movement, and the game takes the sum at each controller read (conker_gpu_mouse). The
// movement stays in this process. On the menu channel it could fill the channel and so end the menu.
#pragma once

#include "../front/game_menu.h"
#include <SDL.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace {
    class LiveMouse {
        // The game's thread takes what the video thread adds.
        static inline std::atomic<int> sum[2] = {0, 0};
        static inline std::atomic<bool> play = false; // The game said at its last read that the player plays.
        static inline std::atomic<std::chrono::steady_clock::rep> read = 0; // The time of that read.

        [[maybe_unused]] SDL_Window *window; // The fake SDL of the tests drops it.
        const bool wanted = getenv("PORT_LIVE_LOOK") != nullptr; // The launcher sets it only for a modern control.
        bool capture = false, failed = false, first = false;

        // All counts that the game took. The mutex keeps it equal with sum. Only the late look needs it. It
        // holds in the whole session, because the row can turn the late look on at any time.
        static inline std::mutex exact;
        static std::unique_lock<std::mutex> hold() {
            return most() > 0 ? std::unique_lock(exact) : std::unique_lock<std::mutex>();
        }
        static inline long long given[2] = {0, 0};

        static inline std::atomic<bool> row = false; // Fast camera response
        static bool forced() {
            static const bool set = getenv("CONKER_LATE_LOOK") != nullptr;
            return set;
        }

        static void clear() {
            const auto lock = hold();
            sum[0] = sum[1] = 0;
        }

        // A game that hangs or loads for long says nothing more. The player needs the mouse then.
        static bool playing() {
            const std::chrono::steady_clock::time_point last{std::chrono::steady_clock::duration(read)};
            return play && std::chrono::steady_clock::now() - last < Silence;
        }

        // The player looks at this window, and the game said at its last reads that the player plays.
        bool wants() const { return playing() && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS); }

        // One pass of a wait for RT64. The display can stop for long, and then no pass of the menu frees the mouse:
        // not for Escape, a lost focus or a launcher that ends, also while the game still reads its pads.
        void waits(std::chrono::steady_clock::time_point start) {
            pump();
            if (!wants() || std::chrono::steady_clock::now() - start >= Silence) set(false);
        }

        void set(bool on) {
            if (on == capture || (on && failed)) return;
            if (SDL_SetRelativeMouseMode(on ? SDL_TRUE : SDL_FALSE) != 0 && on) {
                failed = true;
                fprintf(stderr, "Warning: SDL cannot hold the mouse (%s). The mouse does not turn the view.\n", SDL_GetError());
                return;
            }
            capture = first = on;
            clear();
        }

    public:
        // The late look: the largest turn of a picture in degrees that this session can have (0: never on). CONKER_LATE_LOOK
        // is for tests and always wins. The launcher allows the row "Fast camera response" with CONKER_FAST_CAMERA=1.
        static double most() {
            static const double degrees = getenv("PORT_RT64_COMPARE_FD") ? 0 : forced() ? atof(getenv("CONKER_LATE_LOOK")) :
                                          GameMenu::fastCamera() ? 30 : 0;
            return degrees;
        }
        // The largest turn now: the row can change during play. Off until the first pass of the menu.
        static double late() { return forced() || row ? most() : 0; }
        // The row, once for each pass of the menu.
        static void fast(bool on) { row = on; }

        // While the mouse is held, the window reads its events this often, because each wait makes the view later.
        static constexpr auto Pass = std::chrono::milliseconds(2);
        // Without a controller read for this long, or if RT64 lets the video thread wait for this long, the window frees
        // the mouse. The next pass of the menu in play takes it back.
        static constexpr auto Silence = std::chrono::seconds(1);

        explicit LiveMouse(SDL_Window *window) : window(window) {}
        ~LiveMouse() {
            set(false);
            play = false;
        }

        bool held() const { return capture; }

        // Once for each pass of the video thread. open: the menu is not closed.
        void tick(bool open) {
            if (wanted) set(!open && wants());
        }

        // There is no menu any more (LiveMenuOf::pass).
        void release() { set(false); }

        void moved(const SDL_MouseMotionEvent &event) {
            if (!capture) return;
            if (first) { // It can hold the way from the old place of the pointer.
                first = false;
                return;
            }
            const auto lock = hold();
            sum[0] += event.xrel;
            static const bool log = getenv("CONKER_LATE_LOG") != nullptr;
            if (log) fprintf(stderr, "LATE move at=%lld x=%d\n",
                             (long long)std::chrono::steady_clock::now().time_since_epoch().count(), event.xrel);
            sum[1] += event.yrel;
        }

        // Read only the mouse movement, and leave all other events in the queue for the next pass.
        void pump() {
            SDL_Event event;
            SDL_PumpEvents();
            while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_MOUSEMOTION, SDL_MOUSEMOTION) == 1) moved(event.motion);
        }

        // The waits of the video thread for RT64: as RT64's own waits, but a held mouse goes on, and at the limit it is
        // free. mouse can be null.
        template <class Ready>
        static void wait(LiveMouse *mouse, std::mutex &mutex, std::condition_variable &changed, Ready ready) {
            const auto start = std::chrono::steady_clock::now();
            std::unique_lock lock(mutex);
            while (mouse && mouse->capture) {
                if (changed.wait_for(lock, Pass, ready)) return;
                lock.unlock();
                mouse->waits(start);
                lock.lock();
            }
            changed.wait(lock, ready);
        }

        // PresentQueue::waitForPresentId
        template <class Queue>
        static void present(LiveMouse *mouse, Queue &queue, uint64_t id) {
            wait(mouse, queue.presentIdMutex, queue.presentIdCondition,
                 [&] { return id <= queue.presentId || !queue.presentThreadRunning; });
        }

        // WorkloadQueue::waitForWorkloadId
        template <class Queue>
        static void workload(LiveMouse *mouse, Queue &queue, uint64_t id) {
            wait(mouse, queue.workloadIdMutex, queue.workloadIdCondition,
                 [&] { return id <= queue.workloadId || !queue.threadsRunning; });
        }

        // waitForIdle of both queues
        static void idle(LiveMouse *mouse, std::mutex &thread) {
            const auto start = std::chrono::steady_clock::now();
            while (mouse && mouse->capture) {
                if (thread.try_lock()) return thread.unlock();
                std::this_thread::sleep_for(Pass);
                mouse->waits(start);
            }
            std::lock_guard lock(thread);
        }

        // Before each submission. A full queue of RT64 spins inside advanceToNextPresent or advanceToNextWorkload, where
        // nothing reads the mouse. While it is held, wait here for the same place first. A finished ID is not enough: the
        // place is free only after the barrier moved, at the end of the present.
        template <class App>
        static void submits(LiveMouse *mouse, App &app) {
            const auto full = [](auto &queue, size_t places) {
                std::lock_guard lock(queue.cursorMutex);
                return (queue.writeCursor + 1) % int(places) == queue.barrierCursor;
            };
            const auto start = std::chrono::steady_clock::now();
            auto &tasks = *app.workloadQueue;
            auto &pictures = *app.presentQueue;
            while (mouse && mouse->capture && (full(tasks, tasks.workloads.size()) || full(pictures, pictures.presents.size()))) {
                std::this_thread::sleep_for(std::chrono::microseconds(200));
                mouse->waits(start);
            }
        }

        // The game's thread, at a controller read (conker_gpu_mouse).
        static void take(int movement[2], bool playing) {
            play = playing;
            read = std::chrono::steady_clock::now().time_since_epoch().count();
            const auto lock = hold();
            for (int i = 0; i < 2; i++) movement[i] = sum[i].exchange(0);
            if (!playing) movement[0] = movement[1] = 0;
            for (int i = 0; i < 2; i++) given[i] += movement[i];
        }

        // The late look: all counts until now, also those that the game did not take yet.
        void now(long long counts[2]) {
            pump();
            const auto lock = hold();
            for (int i = 0; i < 2; i++) counts[i] = given[i] + sum[i];
        }
    };
}
