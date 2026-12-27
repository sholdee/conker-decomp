// CPU cases for the menu of RT64 play (live_menu.h). Stand-ins replace RT64's Application and Inspector, and the
// stand-in for SDL of window_cases.h gives the keys. The test is the launcher on the menu channel.
#pragma once
#include "../../../front/menu_font.h"
#include "../../show_fps.h"
#include "window_cases.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <imgui.h>
#include <mutex>
#include <optional>
#include <sys/socket.h>
#include <thread>

namespace RT64::Conker::FakeRT64 {
    // Both queues of RT64 in one: the work of the workload threads, and the pictures of the present thread.
    struct Queue {
        struct Present {
            struct {
                uint32_t task = 0;
            } conker;
        };
        std::mutex workloadIdMutex, presentIdMutex, threadMutex;
        std::condition_variable workloadIdCondition, presentIdCondition;
        uint64_t workloadId = 0, presentId = 1;
        std::atomic<bool> threadsRunning = true, presentThreadRunning = true;
        // RT64 writes at writeCursor and spins if the next place is barrierCursor. A thread publishes the ID of its work
        // first and moves the barrier later. An empty workload queue keeps its barrier one place behind the write cursor.
        std::mutex cursorMutex;
        int writeCursor = 1, behind = 0, barrierCursor = 1;
        std::array<Present, 4> presents;
        std::array<int, 4> workloads;
        bool filled = false;
        void fill(int cursor) {
            filled = true;
            std::lock_guard lock(cursorMutex);
            writeCursor = cursor;
            barrierCursor = (writeCursor + 1) % 4;
        }
        void finish() {
            std::lock_guard lock(cursorMutex);
            barrierCursor = (writeCursor + 4 - behind) % 4;
        }
        unsigned repeats = 0;
        // RT64's log of the presents (ProfilingTimer), a ring as there. A test calls present() for each.
        struct {
            uint32_t at = 0;
            std::chrono::high_resolution_clock::time_point startedTimestamp{}; // The last present.
            uint32_t index() const { return at; }
            size_t size() const { return 120; }
        } presentProfiler;
        void present(std::chrono::high_resolution_clock::time_point time = std::chrono::high_resolution_clock::now()) {
            presentProfiler.at = (presentProfiler.at + 1) % 120;
            presentProfiler.startedTimestamp = time;
        }
        uint32_t previousWriteCursor() const { return 0; }
        void repeatLastPresent() { repeats++; }
        void waitForPresentId(uint64_t id) {
            std::unique_lock lock(presentIdMutex);
            presentIdCondition.wait(lock, [&] { return id <= presentId || !presentThreadRunning; });
        }
    };

    struct State {
        uint64_t workloadId = 0, presentId = 1; // RT64 showed one picture.
        void advancePresent(Queue::Present &, bool) {}
    };

    // The display rate of RT64's swap chain.
    struct Shared {
        std::mutex configurationMutex;
        unsigned swapChainRate = 240;
    };

    struct SwapChain {
        uint32_t width = 876, height = 648;
        uint32_t getWidth() const { return width; }
        uint32_t getHeight() const { return height; }
    };

    struct Application {
        std::unique_ptr<Shared> sharedQueueResources = std::make_unique<Shared>();
        std::unique_ptr<Queue> workloadQueue = std::make_unique<Queue>(), presentQueue = std::make_unique<Queue>();
        std::unique_ptr<State> state = std::make_unique<State>();
        std::unique_ptr<int> device, framebufferGraphicsWorker;
        std::unique_ptr<SwapChain> swapChain = std::make_unique<SwapChain>();
        int chosenGraphicsAPI = 0;
        Application() {
            workloadQueue->behind = 1;
            workloadQueue->finish();
        }
    };

    // What the draw hook drew into the window, in order: "edge", "letters" and "menu".
    struct Paint {
        static inline std::string drawn;
        static inline std::vector<FpsRect> letters;
        static void fill(plume::RenderCommandList *, float grey, const std::vector<FpsRect> &rects) {
            drawn += grey ? "letters " : "edge ";
            if (grey) letters = rects;
        }
    };

    // ImGui without a GPU, as in front/tests/game_menu_test.cpp.
    struct Inspector {
        static inline unsigned made = 0, frames = 0;
        Inspector(int *, SwapChain *, int, SDL_Window *) {
            made++;
            ImGui::CreateContext();
            addMenuFont();
            auto &io = ImGui::GetIO();
            io.DisplaySize = {876, 648};
            io.DeltaTime = 1 / 60.f;
            unsigned char *pixels;
            int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        }
        ~Inspector() { ImGui::DestroyContext(); }
        void newFrame(int *) {
            frames++;
            ImGui::NewFrame();
        }
        void endFrame() { ImGui::Render(); }
        void draw(plume::RenderCommandList *) { Paint::drawn += "menu "; }
        bool handleSdlEvent(SDL_Event *) { return false; }
    };
}

#define SDL_SetWindowFullscreen RT64::Conker::FakeSDL::change
#define SDL_PollEvent RT64::Conker::FakeSDL::poll
#define SDL_GetError() "planted"
#define SDL_GetWindowFlags(window) RT64::Conker::FakeSDL::state
#define SDL_SetRelativeMouseMode RT64::Conker::FakeSDL::relative
#define SDL_PumpEvents() (void)0
#define SDL_PeepEvents RT64::Conker::FakeSDL::peep
#include "../../live_menu.h"
#undef SDL_SetRelativeMouseMode
#undef SDL_PumpEvents
#undef SDL_PeepEvents
#undef SDL_SetWindowFullscreen
#undef SDL_PollEvent
#undef SDL_GetError
#undef SDL_GetWindowFlags

namespace RT64::Conker {
    inline void probeMenu() {
        using Menu = LiveMenuOf<FakeRT64::Application, FakeRT64::Inspector, FakeRT64::Paint>;
        using Clock = std::chrono::steady_clock;
        // Each case runs in a child. A wait without a limit ends it at the alarm, and a failed check with status 1.
        auto check = [](const char *name, const std::string &expected, const std::function<void()> &body) {
            const std::string actual = endOf([&] {
                alarm(5);
                try {
                    body();
                } catch (const std::exception &error) {
                    fprintf(stderr, "%s\n", error.what());
                    _exit(1);
                }
            });
            if (actual != expected) throw std::runtime_error(std::string("menu, ") + name + ": " + actual);
        };
        auto require = [](bool right, const char *what) { if (!right) throw std::runtime_error(what); };
        // The launcher's end of the channel. The window gets the other end, as from tools/play.
        struct Launcher {
            int end = -1;
            Launcher() {
                int pair[2];
                if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair)) throw std::runtime_error("menu test socket");
                end = pair[0];
                setenv("CONKER_FRONT_FD", std::to_string(pair[1]).c_str(), 1);
            }
            void send(const char *message) const {
                if (::send(end, message, strlen(message), 0) < 0) throw std::runtime_error("menu test send");
            }
            std::string get() const {
                char data[64];
                const ssize_t size = recv(end, data, sizeof data, MSG_DONTWAIT);
                return size > 0 ? std::string(data, size) : "";
            }
        };
        // Escape, then the launcher holds the game.
        auto ask = [&](Menu &menu, const Launcher &launcher) {
            FakeSDL::press(SDLK_ESCAPE);
            menu.tick(true);
            require(launcher.get() == "open", "no open");
            launcher.send("pad 0");
            launcher.send("held");
        };
        // A pass of the video thread must end soon, also if RT64 never finishes.
        auto timed = [&](Menu &menu) {
            const auto start = Clock::now();
            menu.tick(true);
            return Clock::now() - start;
        };
        auto closing = [](Uint8 kind) {
            SDL_Event event{};
            event.type = kind == SDL_WINDOWEVENT_CLOSE ? Uint32(SDL_WINDOWEVENT) : Uint32(SDL_QUIT);
            event.window.event = kind;
            FakeSDL::events.push_back(event);
        };
        using std::chrono::milliseconds;

        check("open and close", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            Menu menu(app, FakeSDL::window);
            require(menu.available(), "no menu");
            ask(menu, launcher);
            menu.tick(true);
            require(FakeRT64::Inspector::frames == 1 && app.presentQueue->repeats == 1, "the menu is not drawn");
            FakeSDL::press(SDLK_ESCAPE);
            menu.tick(true);
            require(launcher.get() == "close" && app.presentQueue->repeats == 2, "the menu does not close");
        });
        // Player 1's keyboard and mouse buttons (front/keys.h): sent while the menu is closed, not while it is open,
        // "keys clear" on a focus loss, and none in a replay.
        for (const bool replay : {false, true}) {
            check(replay ? "keys in a replay" : "keys", "0", [&] {
                if (replay) setenv("CONKER_PLAY_MODE", "Replay", 1);
                Launcher launcher;
                FakeRT64::Application app;
                Menu menu(app, FakeSDL::window);
                auto key = [](Uint32 type, SDL_Scancode scan) {
                    SDL_Event event{};
                    event.type = type;
                    event.key.keysym.scancode = scan;
                    FakeSDL::events.push_back(event);
                };
                auto next = [&](const char *want) {
                    const std::string got = launcher.get();
                    if (got != (replay ? "" : want)) throw std::runtime_error("keys: got '" + got + "', want '" + want + "'");
                };
                key(SDL_KEYDOWN, SDL_SCANCODE_SPACE);
                key(SDL_KEYUP, SDL_SCANCODE_SPACE);
                SDL_Event click{};
                click.type = SDL_MOUSEBUTTONDOWN;
                click.button.button = SDL_BUTTON_RIGHT;
                FakeSDL::events.push_back(click);
                menu.tick(true);
                next("key 44 1");
                next("key 44 0");
                next("mouse 3 1");
                next("");
                ask(menu, launcher);
                menu.tick(true);
                key(SDL_KEYDOWN, SDL_SCANCODE_W);
                menu.tick(true);
                require(launcher.get().empty(), "a key went to the game while the menu was open");
                FakeSDL::press(SDLK_ESCAPE);
                menu.tick(true);
                require(launcher.get() == "close", "the menu does not close");
                SDL_Event lost{};
                lost.type = SDL_WINDOWEVENT;
                lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
                FakeSDL::events.push_back(lost);
                menu.tick(true);
                next("keys clear");
                next("");
            });
        }
        // The mouse as the look input (live_mouse.h): the window holds it only while the game says that the player
        // plays, the menu is closed and the window has the focus. A replay never holds it, and a refusal is no error.
        for (const std::string kind : {"play", "replay", "off", "refused"}) {
            check(("the mouse, " + kind).c_str(), kind == "refused" ?
                  "Warning: SDL cannot hold the mouse (planted). The mouse does not turn the view.\n0" : "0", [&] {
                if (kind == "replay") setenv("CONKER_PLAY_MODE", "Replay", 1);
                if (kind != "off") setenv("PORT_LIVE_LOOK", "1:3", 1);
                FakeSDL::refusesMouse = kind == "refused";
                FakeSDL::state = SDL_WINDOW_INPUT_FOCUS;
                Launcher launcher;
                FakeRT64::Application app;
                LiveMouse mouse(FakeSDL::window);
                Menu menu(app, FakeSDL::window);
                menu.onMouse(mouse);
                auto move = [](int x, int y) {
                    SDL_Event event{};
                    event.type = SDL_MOUSEMOTION;
                    event.motion.xrel = x;
                    event.motion.yrel = y;
                    FakeSDL::events.push_back(event);
                };
                auto taken = [](bool playing, int x, int y) {
                    int movement[2] = {99, 99};
                    LiveMouse::take(movement, playing);
                    if (movement[0] != x || movement[1] != y)
                        throw std::runtime_error("mouse: took " + std::to_string(movement[0]) + " " + std::to_string(movement[1]));
                };
                auto holds = [&](bool on, const char *what) { require(FakeSDL::held == on && mouse.held() == on, what); };
                move(5, 5);
                menu.tick(true);
                holds(false, "the mouse is held before the game plays");
                taken(true, 0, 0);
                menu.tick(true);
                if (kind != "play") {
                    menu.tick(true); // One warning only.
                    holds(false, "the mouse is held");
                    return;
                }
                holds(true, "the mouse is free in play");
                move(300, 0); // the way from the old place of the pointer
                move(3, -2);
                move(4, 1);
                menu.tick(true);
                taken(true, 7, -1);
                taken(true, 0, 0);
                // While the video thread waits for a picture, it reads the movement and leaves the other events.
                app.state->presentId = 2;
                FakeSDL::press(SDLK_F11);
                FakeSDL::events.back().key.keysym.scancode = SDL_SCANCODE_F11; // keyMessage goes by the scancode.
                move(10, 20);
                std::thread display([&] {
                    std::this_thread::sleep_for(milliseconds(20));
                    std::lock_guard lock(app.presentQueue->presentIdMutex);
                    app.presentQueue->presentId = 2;
                    app.presentQueue->presentIdCondition.notify_all();
                });
                LiveMouse::present(&mouse, *app.presentQueue, 2);
                display.join();
                taken(true, 10, 20);
                require(FakeSDL::events.size() == 1, "the wait took another event");
                menu.tick(true);
                require(FakeSDL::changes == 1, "F11 is lost");
                // A cutscene or the pause of the game, then play again: no movement from the time between.
                move(9, 9);
                menu.tick(true);
                taken(false, 0, 0);
                menu.tick(true);
                holds(false, "the mouse is held in a cutscene");
                move(8, 8);
                menu.tick(true);
                taken(true, 0, 0);
                menu.tick(true);
                holds(true, "the mouse is free after the cutscene");
                // The menu frees it at the request, and it stays free until the menu has closed.
                ask(menu, launcher);
                holds(false, "the mouse is held at the request for the menu");
                menu.tick(true);
                menu.tick(true);
                holds(false, "the mouse is held in the menu");
                FakeSDL::press(SDLK_ESCAPE);
                menu.tick(true);
                menu.tick(true);
                holds(true, "the mouse is free after the menu");
                SDL_Event lost{};
                lost.type = SDL_WINDOWEVENT;
                lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
                FakeSDL::events.push_back(lost);
                FakeSDL::state = 0;
                menu.tick(true);
                holds(false, "the mouse is held without the focus");
            });
        }
        // Three ways to lose the player's mouse. The game says "play" each time, and the window has the focus.
        struct Play {
            Launcher launcher;
            FakeRT64::Application app;
            std::optional<LiveMouse> mouse;
            std::optional<Menu> menu;
            Play() {
                setenv("PORT_LIVE_LOOK", "1:3", 1);
                FakeSDL::state = SDL_WINDOW_INPUT_FOCUS;
                mouse.emplace(FakeSDL::window);
                menu.emplace(app, FakeSDL::window);
                menu->onMouse(*mouse);
                read();
                menu->pass(true);
                if (!FakeSDL::held) throw std::runtime_error("the mouse is free in play");
            }
            int read() {
                int movement[2];
                LiveMouse::take(movement, true);
                return movement[0];
            }
            static void move(int x) {
                SDL_Event event{};
                event.type = SDL_MOUSEMOTION;
                event.motion.xrel = x;
                FakeSDL::events.push_back(event);
            }
        };
        const std::string gone = "The menu is off: Launcher closed the menu socket\n0";
        check("the mouse, no channel", gone, [&] {
            Play play;
            close(play.launcher.end);
            play.menu->pass(true);
            play.menu->pass(true);
            require(!FakeSDL::held, "the mouse is held without the menu");
            for (int pass = 0; pass < 3; pass++) {
                play.read();
                play.menu->pass(true);
            }
            require(!FakeSDL::held, "the mouse is held again without the menu");
            // The close button still ends the game.
            SDL_Event quit{};
            quit.type = SDL_QUIT;
            FakeSDL::events.push_back(quit);
            bool closed = false;
            try {
                play.menu->pass(true);
            } catch (const Quit &) {
                closed = true;
            }
            require(closed, "the window does not close without the menu");
        });
        // Fast camera response: the largest turn of the late look in degrees. The launcher allows the row for the session,
        // and the row then counts from the next pass on. CONKER_LATE_LOOK is for tests: it wins, and 0 is off. A comparison has none.
        struct Fast { const char *name, *allowed, *forced; bool compares; double on, off; };
        for (const Fast &c : {Fast{"allowed", "1", nullptr, false, 30, 0}, {"not allowed", nullptr, nullptr, false, 0, 0},
                              {"allowed with 0", "0", nullptr, false, 0, 0}, {"a test", nullptr, "12", false, 12, 12},
                              {"a test wins", "1", "12", false, 12, 12}, {"a test without it", "1", "0", false, 0, 0},
                              {"a comparison", "1", nullptr, true, 0, 0}, {"a test in a comparison", nullptr, "30", true, 0, 0}}) {
            check((std::string("fast camera response, ") + c.name).c_str(), "0", [&] {
                for (const auto &[name, value] : {std::pair{"CONKER_FAST_CAMERA", c.allowed}, {"CONKER_LATE_LOOK", c.forced},
                                                  {"PORT_RT64_COMPARE_FD", c.compares ? "9" : nullptr}}) {
                    if (value) setenv(name, value, 1);
                    else unsetenv(name);
                }
                require(LiveMouse::late() == c.off, "on before the first pass of the menu");
                Play play; // A settings file without the key: the launcher sends nothing.
                require(LiveMouse::late() == c.on && LiveMouse::most() == c.on, "the row is not on by default");
                for (const bool on : {false, true, false}) {
                    play.launcher.send(on ? "set input.fast_camera_response=true" : "set input.fast_camera_response=false");
                    play.menu->pass(true);
                    require(LiveMouse::late() == (on ? c.on : c.off), "the row has no effect");
                    require(LiveMouse::most() == c.on, "the row changes what the session can have");
                }
            });
        }
        // The counts of the mouse stay exact while the row is off, because it can turn on at any time.
        check("fast camera response, the counts", "0", [&] {
            setenv("CONKER_FAST_CAMERA", "1", 1);
            Play play;
            Play::move(1); // the way from the old place of the pointer
            long long total = 0;
            for (const bool on : {true, false, false, true}) {
                play.launcher.send(on ? "set input.fast_camera_response=true" : "set input.fast_camera_response=false");
                Play::move(30);
                play.menu->pass(true);
                require(play.read() == 30, "the game gets another movement");
                Play::move(4);
                long long counts[2];
                play.mouse->now(counts);
                require(counts[0] == (total += 34), "the late look loses a movement");
                require(play.read() == 4, "the game loses a movement");
            }
        });
        // The game does not read its pads. The launcher takes no message either, so nothing depends on the channel.
        check("the mouse, the game hangs", "0", [&] {
            Play play;
            const auto start = Clock::now();
            while (Clock::now() - start < milliseconds(700)) {
                play.menu->pass(true);
                std::this_thread::sleep_for(LiveMouse::Pass);
            }
            require(FakeSDL::held, "a short load frees the mouse");
            while (Clock::now() - start < milliseconds(1300)) {
                play.menu->pass(true);
                std::this_thread::sleep_for(LiveMouse::Pass);
            }
            require(!FakeSDL::held, "the mouse is held while the game hangs");
            play.read();
            play.menu->pass(true);
            require(FakeSDL::held, "the mouse does not come back with the game");
        });
        // The display stops, so the video thread waits for RT64 and no pass of the menu comes. The game still reads its
        // pads. Each wait of the video thread frees the mouse after one second and ends with the display.
        struct Stop {
            FakeRT64::Queue &tasks, &pictures;
            std::atomic<bool> done = false;
            std::thread game, display;
            const Clock::time_point start = Clock::now();
            // Both queues wait until the display goes on.
            Stop(FakeRT64::Application &app, bool reads, milliseconds length)
                : tasks(*app.workloadQueue), pictures(*app.presentQueue), game([this, reads] {
                      int movement[2];
                      while (reads && !done) {
                          LiveMouse::take(movement, true);
                          std::this_thread::sleep_for(milliseconds(20));
                      }
                  }),
                  display([this, length] {
                      std::this_thread::sleep_for(length);
                      tasks.finish();
                      pictures.finish();
                      std::scoped_lock lock(tasks.workloadIdMutex, pictures.presentIdMutex);
                      tasks.workloadId = pictures.presentId = 100;
                      tasks.workloadIdCondition.notify_all();
                      pictures.presentIdCondition.notify_all();
                  }) {}
            ~Stop() {
                done = true;
                game.join();
                display.join();
            }
            milliseconds passed(Clock::time_point time) const { return std::chrono::duration_cast<milliseconds>(time - start); }
        };
        using Wait = std::function<void(LiveMouse *, FakeRT64::Application &)>;
        const std::pair<const char *, Wait> waits[] = {
            {"the mouse, a picture waits", [](LiveMouse *mouse, FakeRT64::Application &app) {
                 LiveMouse::present(mouse, *app.presentQueue, 2);
             }},
            {"the mouse, a task waits", [](LiveMouse *mouse, FakeRT64::Application &app) {
                 LiveMouse::workload(mouse, *app.workloadQueue, 1);
             }},
            // The IDs are finished here, and only the barrier is not. From place 3, the next place is 0.
            {"the mouse, the pictures are full", [](LiveMouse *mouse, FakeRT64::Application &app) {
                 app.presentQueue->fill(1);
                 LiveMouse::submits(mouse, app);
             }},
            {"the mouse, the pictures are full at the last place", [](LiveMouse *mouse, FakeRT64::Application &app) {
                 app.presentQueue->fill(3);
                 LiveMouse::submits(mouse, app);
             }},
            {"the mouse, the tasks are full", [](LiveMouse *mouse, FakeRT64::Application &app) {
                 app.workloadQueue->fill(1);
                 LiveMouse::submits(mouse, app);
             }},
            {"the mouse, the tasks are full at the last place", [](LiveMouse *mouse, FakeRT64::Application &app) {
                 app.workloadQueue->fill(3);
                 LiveMouse::submits(mouse, app);
             }},
        };
        for (const auto &[name, wait] : waits)
            check(name, "0", [&, wait = wait] {
                Play play;
                const auto again = [&] { play.app.workloadQueue->workloadId = 0, play.app.presentQueue->presentId = 1; };
                {
                    Stop stop(play.app, true, milliseconds(300));
                    Play::move(1); // the way from the old place of the pointer
                    Play::move(30);
                    wait(&*play.mouse, play.app);
                    const auto end = stop.passed(Clock::now());
                    require(end >= milliseconds(290) && end < milliseconds(900), "a short stop: the wait ends too early or too late");
                    require(FakeSDL::held, "a short stop frees the mouse");
                    require(FakeSDL::events.empty(), "the wait does not read the mouse");
                }
                again();
                {
                    Stop stop(play.app, true, milliseconds(1500));
                    wait(&*play.mouse, play.app);
                    const auto end = stop.passed(Clock::now()), freed = stop.passed(FakeSDL::freed);
                    require(!FakeSDL::held && freed >= milliseconds(950) && freed < milliseconds(1400),
                            "the mouse is held while the display stops");
                    // After submits, RT64 itself waits for the place, with a free mouse.
                    const bool full = play.app.presentQueue->filled || play.app.workloadQueue->filled;
                    require(full ? end < milliseconds(1400) : end >= milliseconds(1490), "the wait ends at the wrong time");
                }
                play.read();
                play.menu->pass(true);
                require(FakeSDL::held, "the mouse does not come back with the display");
                // The focus is gone, or the game says that the player does not play: at once.
                for (const bool focus : {true, false}) {
                    again();
                    Stop stop(play.app, false, milliseconds(400));
                    int movement[2];
                    if (focus) FakeSDL::state = 0;
                    else LiveMouse::take(movement, false);
                    wait(&*play.mouse, play.app);
                    require(!FakeSDL::held && stop.passed(FakeSDL::freed) < milliseconds(200), "the wait holds the mouse for nothing");
                    FakeSDL::state = SDL_WINDOW_INPUT_FOCUS;
                    play.read();
                    play.menu->pass(true);
                    require(FakeSDL::held, "the mouse does not come back with the focus");
                }
            });
        // The wait for a thread of RT64, and the limits of the queues. Without a held mouse, RT64 waits itself.
        check("the mouse, a thread of RT64 is busy", "0", [&] {
            Play play;
            auto &queue = *play.app.presentQueue;
            std::atomic<bool> holds = false;
            std::thread busy([&] {
                std::lock_guard lock(queue.threadMutex);
                holds = true;
                const auto start = Clock::now();
                int movement[2];
                while (Clock::now() - start < milliseconds(1500)) {
                    LiveMouse::take(movement, true);
                    std::this_thread::sleep_for(milliseconds(20));
                }
            });
            while (!holds) std::this_thread::yield();
            const auto start = Clock::now();
            LiveMouse::idle(&*play.mouse, queue.threadMutex);
            const auto end = Clock::now();
            busy.join();
            require(!FakeSDL::held && FakeSDL::freed - start >= milliseconds(950) && FakeSDL::freed - start < milliseconds(1400),
                    "the mouse is held while the thread is busy");
            require(end - start >= milliseconds(1400), "the wait ends before the thread");
        });
        check("the mouse, room in the queues", "0", [&] {
            Play play;
            auto &app = play.app;
            app.state->presentId = app.state->workloadId = 9; // whatever the IDs say
            // From each place: one place is free, two are, and the queue is empty.
            for (int cursor = 0; cursor < 4; cursor++)
                for (int room : {2, 3, 4}) {
                    for (auto *queue : {&*app.presentQueue, &*app.workloadQueue}) {
                        queue->writeCursor = cursor;
                        queue->barrierCursor = (cursor + room) % 4;
                    }
                    const auto start = Clock::now();
                    LiveMouse::submits(&*play.mouse, app);
                    require(FakeSDL::held && Clock::now() - start < milliseconds(100), "a queue with room holds the picture");
                }
            app.presentQueue->fill(1);
            app.workloadQueue->fill(1);
            LiveMouse::submits(nullptr, app);
            play.mouse->release();
            LiveMouse::submits(&*play.mouse, app);
        });
        // The movement of one capture never reaches the next one, and the window's end frees the mouse.
        check("the mouse, a new capture", "0", [&] {
            Play play;
            Play::move(1); // the way from the old place of the pointer
            Play::move(30);
            play.menu->pass(true);
            play.mouse->release();
            play.menu->pass(true);
            require(FakeSDL::held && play.read() == 0, "the movement before the new capture reaches the game");
            play.menu.reset();
            play.mouse.reset();
            require(!FakeSDL::held, "the mouse is held after the window");
        });
        // A call of the game still waits in the queue (idle false). The menu opens only after the queue is empty.
        check("a call of the game waits", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            Menu menu(app, FakeSDL::window);
            ask(menu, launcher);
            for (int pass = 0; pass < 3; pass++) menu.tick(false);
            require(!FakeRT64::Inspector::made, "the menu opened while a call of the game waits");
            menu.tick(true);
            require(FakeRT64::Inspector::made == 1 && FakeRT64::Inspector::frames == 1, "the menu does not open when idle");
        });
        // A stand-in for RT64's present thread that stays inside a present until the case ends. The constructor
        // returns when the thread holds the lock. The destructor lets it go and joins it, so the thread ends
        // before the Application that holds the lock.
        struct BusyThread {
            std::mutex &busy;
            std::mutex gate;
            std::condition_variable changed;
            bool holding = false, done = false;
            std::thread thread;
            explicit BusyThread(std::mutex &busy) : busy(busy), thread([this] { run(); }) {
                std::unique_lock lock(gate);
                changed.wait(lock, [this] { return holding; });
            }
            ~BusyThread() {
                {
                    std::lock_guard lock(gate);
                    done = true;
                }
                changed.notify_all();
                thread.join();
            }
            void run() {
                std::lock_guard inside(busy);
                std::unique_lock lock(gate);
                holding = true;
                changed.notify_all();
                changed.wait(lock, [this] { return done; });
            }
        };
        // The frame rate slider moves over the even rates of RT64's display. At 144 Hz the saved 60 is
        // shown as 72 fps, and the next higher rate is 144. At 240 Hz it would be 80.
        check("the display rate", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            app.sharedQueueResources->swapChainRate = 144;
            Menu menu(app, FakeSDL::window);
            ask(menu, launcher);
            menu.tick(true);
            auto tap = [&](unsigned bit) {
                char message[16];
                snprintf(message, sizeof message, "pad %x", 1u << bit);
                launcher.send(message);
                launcher.send("pad 0");
                for (int pass = 0; pass < 4; pass++) menu.tick(true);
            };
            for (int row = 0; row < 5; row++) tap(12); // Down to the tab row and the preset row, then to Frame rate
            tap(0); // A selects the slider.
            require(launcher.get().empty(), "showing the display's rate saved a value");
            tap(14); // Right
            require(launcher.get() == "set video.frame_rate=144", "the slider does not use the display rate");
        });
        // The pages of the menu with RT64's own ImGui: RB (SDL button 10) goes to Audio, and LB (9) back
        // to Video. The focus is then on the tab row, and Down goes to the first row of the page. The menu opens
        // again on the last page.
        check("the pages", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            Menu menu(app, FakeSDL::window);
            ask(menu, launcher);
            menu.tick(true);
            auto tap = [&](unsigned bit) {
                char message[16];
                snprintf(message, sizeof message, "pad %x", 1u << bit);
                launcher.send(message);
                launcher.send("pad 0");
                for (int pass = 0; pass < 4; pass++) menu.tick(true);
            };
            for (unsigned bit : {10u, 12u, 0u}) tap(bit);
            require(launcher.get() == "set audio.enabled=false", "RB and Down do not reach Sound on the Audio page");
            for (unsigned bit : {9u, 12u, 12u, 0u}) tap(bit); // past the preset row
            require(launcher.get() == "set video.fullscreen=true", "LB does not go back to Video");
            for (unsigned bit : {10u, 10u, 10u, 12u, 0u}) tap(bit);
            require(launcher.get() == "set input.invert_camera_x=true", "RB does not reach the Camera page");
            for (unsigned bit : {10u, 12u, 0u}) tap(bit);
            require(launcher.get() == "set menu.pause_on_focus_loss=true", "RB does not reach the Game page");
            FakeSDL::press(SDLK_ESCAPE);
            for (int pass = 0; pass < 3; pass++) menu.tick(true);
            require(launcher.get() == "close", "the menu does not close");
            ask(menu, launcher);
            for (int pass = 0; pass < 3; pass++) menu.tick(true);
            for (unsigned bit : {12u, 12u, 0u}) tap(bit);
            require(launcher.get() == "set menu.pause_on_focus_loss=false", "the menu does not keep its last page");
        });
        // A live row: the frame rate goes to RT64 once, when the menu has closed and RT64 is idle, and
        // before the picture without the menu. A change of a next-start row gives RT64 nothing.
        check("a live change at the close", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            app.sharedQueueResources->swapChainRate = 144;
            Menu menu(app, FakeSDL::window);
            std::vector<std::string> applied;
            menu.onLive([&](const Options &options) {
                applied.push_back(std::to_string(options.frameRate) + "/" + std::to_string(options.frameRateMatch) +
                                  " repeats=" + std::to_string(app.presentQueue->repeats));
                return false; // The targets stay.
            });
            auto tap = [&](unsigned bit) {
                char message[16];
                snprintf(message, sizeof message, "pad %x", 1u << bit);
                launcher.send(message);
                launcher.send("pad 0");
                for (int pass = 0; pass < 4; pass++) menu.tick(true);
            };
            ask(menu, launcher);
            menu.tick(true);
            tap(12); // Down to the tab row
            tap(12); // the preset row
            tap(12); // Fullscreen
            tap(12); // Frame interpolation
            tap(0);
            require(launcher.get() == "set video.frame_interpolation=false", "interpolation did not change");
            FakeSDL::press(SDLK_ESCAPE);
            menu.tick(true);
            require(launcher.get() == "close" && applied.empty(), "a next-start row reached RT64");
            ask(menu, launcher);
            menu.tick(true);
            for (int row = 0; row < 5; row++) tap(12); // the tab row and the preset row, then Frame rate
            tap(0);
            tap(14); // Right: 144 fps
            require(launcher.get() == "set video.frame_rate=144", "the rate did not change");
            require(applied.empty(), "RT64 took the rate while the menu is open");
            FakeSDL::press(SDLK_ESCAPE);
            menu.tick(true);
            require(launcher.get() == "close", "the menu does not close");
            require(applied.size() == 1 && applied[0] == "144/0 repeats=" +
                    std::to_string(app.presentQueue->repeats - 1), "RT64 did not take the rate once before the repeat");
        });
        // A live change of the sample count: no repeat after the close, because the in-between pictures
        // start again. The game's next picture replaces the menu. The rescale cases "live samples" check that every
        // picture is kept with the new count.
        check("a live change of the sample count", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            app.sharedQueueResources->swapChainRate = 144;
            Menu menu(app, FakeSDL::window);
            int calls = 0;
            menu.onLive([&](const Options &) { return ++calls > 0; });
            auto tap = [&](unsigned bit) {
                char message[16];
                snprintf(message, sizeof message, "pad %x", 1u << bit);
                launcher.send(message);
                launcher.send("pad 0");
                for (int pass = 0; pass < 4; pass++) menu.tick(true);
            };
            ask(menu, launcher);
            menu.tick(true);
            for (int row = 0; row < 9; row++) tap(12); // the tab row, the preset row, then six rows above Multisampling
            tap(0); // Open the list of Multisampling, a live row
            tap(12); // 2x
            tap(0);
            require(launcher.get() == "set video.msaa=2x", "the sample count did not change");
            const auto repeats = app.presentQueue->repeats;
            FakeSDL::press(SDLK_ESCAPE);
            menu.tick(true);
            require(launcher.get() == "close", "the menu does not close");
            require(calls == 1, "RT64 did not take the change once");
            require(app.presentQueue->repeats == repeats, "the menu repeated a picture after a new sample count");
        });
        // Show FPS. hooked: what RT64's present thread draws over one picture.
        auto hooked = [] {
            FakeRT64::Paint::drawn.clear();
            RT64::GetRenderHookDraw()(nullptr, nullptr);
            return FakeRT64::Paint::drawn;
        };
        // One pass of the video thread, with the number of finished game pictures.
        auto pass = [](Menu &menu, uint32_t games) {
            menu.gamePictures(games); // The order of inproc.cpp: a change of the row counts from the next pass on.
            menu.tick(true);
        };
        // A value from the launcher, and the pass after it.
        auto set = [&](Menu &menu, Launcher &launcher, bool on, uint32_t games) {
            launcher.send(on ? "set menu.show_fps=true" : "set menu.show_fps=false");
            pass(menu, games);
            pass(menu, games);
        };
        check("show FPS, the saved value", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            Menu menu(app, FakeSDL::window);
            pass(menu, 3);
            require(hooked().empty(), "Show FPS off draws");
            app.presentQueue->present();
            require(menu.fpsTotals().empty(), "Show FPS off counts");
            set(menu, launcher, true, 3); // The launcher sends the saved values at the start.
            require(hooked() == "edge letters ", "the text is not there");
            set(menu, launcher, false, 3);
            require(hooked().empty(), "the text does not go away");
        });
        // The display number counts presents, not draws: an in-between picture that expired after its draw is drawn
        // over and never presented. RT64's log goes round after 120.
        check("show FPS, presents", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            app.presentQueue->presentProfiler.at = 100;
            Menu menu(app, FakeSDL::window);
            pass(menu, 7); // 7 game pictures came before the option.
            set(menu, launcher, true, 7);
            for (uint32_t i = 0; i < 300; ++i) {
                hooked();
                if (i % 3 != 1) app.presentQueue->present();
                pass(menu, 7 + i / 4);
            }
            const auto totals = menu.fpsTotals();
            if (totals != "RT64 show FPS: shown=200 game=74") throw std::runtime_error(totals);
        });
        // The rate comes from the times of the presents, not of the draws: here the log says 10 ms from one to the next.
        check("show FPS, the times of the presents", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            Menu menu(app, FakeSDL::window);
            set(menu, launcher, true, 0);
            const auto start = std::chrono::high_resolution_clock::now();
            for (int i = 0; std::chrono::high_resolution_clock::now() - start < milliseconds(700); ++i) {
                app.presentQueue->present(start + milliseconds(10 * i));
                hooked();
                std::this_thread::sleep_for(milliseconds(2));
            }
            const auto want = FpsPicture("100 fps, game 0", 876, 648).letters, &got = FakeRT64::Paint::letters;
            require(std::equal(got.begin(), got.end(), want.begin(), want.end(), [](const FpsRect &x, const FpsRect &y) {
                return x.left == y.left && x.top == y.top && x.right == y.right && x.bottom == y.bottom;
            }), "not 100 fps");
        });
        // The menu hides the text, and its pictures do not count. The text is back when it closes.
        check("show FPS with the menu", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            Menu menu(app, FakeSDL::window);
            set(menu, launcher, true, 0);
            hooked();
            app.presentQueue->present();
            ask(menu, launcher);
            pass(menu, 1);
            for (int i = 0; i < 5; ++i) {
                require(hooked() == "menu ", "not the menu alone");
                app.presentQueue->present();
                pass(menu, 1);
            }
            FakeSDL::press(SDLK_ESCAPE);
            pass(menu, 1);
            require(launcher.get() == "close", "the menu does not close");
            require(hooked() == "edge letters ", "the text does not come back after the menu");
            app.presentQueue->present();
            const auto totals = menu.fpsTotals();
            if (totals != "RT64 show FPS: shown=2 game=1") throw std::runtime_error(totals);
        });
        // The time of the menu does not count: after it the text is the same as before it.
        check("show FPS, the numbers in the menu", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            Menu menu(app, FakeSDL::window);
            set(menu, launcher, true, 0);
            uint32_t games = 0;
            auto play = [&](bool held) { // 700 ms: the text changes every 500 ms.
                const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
                while (std::chrono::steady_clock::now() < end) {
                    pass(menu, held ? games : ++games);
                    hooked();
                    app.presentQueue->present();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                return FakeRT64::Paint::letters;
            };
            auto same = [](const std::vector<FpsRect> &a, const std::vector<FpsRect> &b) {
                return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const FpsRect &x, const FpsRect &y) {
                    return x.left == y.left && x.top == y.top && x.right == y.right && x.bottom == y.bottom;
                });
            };
            hooked();
            const auto dashes = FakeRT64::Paint::letters, numbers = play(false);
            require(!same(dashes, numbers), "no number after 700 ms");
            ask(menu, launcher);
            pass(menu, games);
            play(true);
            FakeSDL::press(SDLK_ESCAPE);
            pass(menu, games);
            FakeRT64::Paint::letters.clear();
            hooked();
            require(same(numbers, FakeRT64::Paint::letters), "the numbers change in the menu");
        });
        // The row, the second one of the Game page: the choice counts when the menu closes.
        for (const bool on : {true, false}) {
            check(on ? "show FPS, the row on" : "show FPS, the row off", "0", [&] {
                Launcher launcher;
                FakeRT64::Application app;
                Menu menu(app, FakeSDL::window);
                set(menu, launcher, !on, 0);
                ask(menu, launcher);
                pass(menu, 0);
                auto tap = [&](unsigned bit) {
                    char message[16];
                    snprintf(message, sizeof message, "pad %x", 1u << bit);
                    launcher.send(message);
                    launcher.send("pad 0");
                    for (int i = 0; i < 4; i++) pass(menu, 0);
                };
                for (unsigned bit : {10u, 10u, 10u, 10u, 12u, 12u, 0u}) tap(bit);
                require(launcher.get() == (on ? "set menu.show_fps=true" : "set menu.show_fps=false"), "the row does not change");
                require(hooked() == "menu ", "not the menu alone");
                FakeSDL::press(SDLK_ESCAPE);
                pass(menu, 0);
                require(hooked() == (on ? "edge letters " : ""), "the row has no effect");
            });
        }
        // The text follows the size of the window at the next picture. After the end of the menu object the hook draws
        // nothing, because RT64's present thread runs longer than it.
        check("show FPS, resize and end", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            auto menu = std::make_unique<Menu>(app, FakeSDL::window);
            set(*menu, launcher, true, 0);
            auto right = [] {
                int most = 0;
                for (const auto &r : FakeRT64::Paint::letters) most = std::max(most, r.right);
                return most;
            };
            hooked();
            const int before = right();
            *app.swapChain = {1920, 1080};
            hooked();
            require(before > 800 && before <= 876 && right() > 1860 && right() <= 1920, "the text does not follow the window");
            menu.reset();
            require(hooked().empty(), "the text outlives the menu object");
        });
        // The present thread draws while the video thread changes the option.
        check("show FPS, two threads", "0", [&] {
            Launcher launcher;
            FakeRT64::Application app;
            auto menu = std::make_unique<Menu>(app, FakeSDL::window);
            std::atomic<bool> done = false;
            std::thread present([&] {
                while (!done) {
                    RT64::GetRenderHookDraw()(nullptr, nullptr);
                    app.presentQueue->present();
                }
            });
            for (uint32_t i = 0; i < 400; ++i) {
                launcher.send(i % 2 ? "set menu.show_fps=false" : "set menu.show_fps=true");
                pass(*menu, i);
            }
            menu.reset();
            done = true;
            present.join();
        });
        // RT64 makes no progress. The menu does not open, and the window can still close.
        for (const bool thread : {false, true}) {
            check(thread ? "a busy thread of RT64" : "unfinished work", "0", [&] {
                Launcher launcher;
                FakeRT64::Application app;
                std::optional<BusyThread> busy; // Declared after app: it ends first.
                if (thread) {
                    busy.emplace(app.presentQueue->threadMutex);
                } else {
                    app.state->workloadId = 1;
                }
                Menu menu(app, FakeSDL::window);
                ask(menu, launcher);
                for (int pass = 0; pass < 3; pass++) require(timed(menu) < milliseconds(500), "a pass waits too long");
                require(!FakeRT64::Inspector::made, "the menu opened");
                closing(SDL_WINDOWEVENT_CLOSE);
                try {
                    menu.tick(true);
                } catch (const Quit &) {
                    return;
                }
                throw std::runtime_error("the window does not close");
            });
        }
        // CONKER_MENU_TEST_STUCK: RT64 never finishes a picture while the menu is open. Each pass waits for the
        // time limit, the menu draws nothing, and the window still closes. The end waits 2 s.
        for (const Uint8 kind : {Uint8(SDL_WINDOWEVENT_CLOSE), Uint8(0)}) {
            check(kind ? "stuck, window close" : "stuck, quit", "Warning: RT64 did not finish its last picture. The menu ends anyway.\n0", [&] {
                setenv("CONKER_MENU_TEST_STUCK", "1", 1);
                Launcher launcher;
                FakeRT64::Application app;
                auto menu = std::make_unique<Menu>(app, FakeSDL::window);
                ask(*menu, launcher);
                for (int pass = 0; pass < 3; pass++) {
                    const auto took = timed(*menu);
                    require(took >= milliseconds(40) && took < milliseconds(500), "the hook does not wait its time");
                }
                require(FakeRT64::Inspector::made == 1 && !FakeRT64::Inspector::frames, "the stuck RT64 drew the menu");
                closing(kind);
                try {
                    menu->tick(true);
                    throw std::runtime_error("the window does not close");
                } catch (const Quit &) {
                }
                const auto start = Clock::now();
                menu.reset();
                const auto took = Clock::now() - start;
                require(took >= milliseconds(1900) && took < std::chrono::seconds(3), "the end does not wait 2 s");
            });
        }
        printf("menu passed\n");
    }
}
