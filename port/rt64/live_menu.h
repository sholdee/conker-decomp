// The menu of RT64 play in the game's own window. front/game_menu.h decides what happens, and this part draws it
// with RT64's ImGui over the last picture, on the video thread (ADR 0022). conker/test/menu_cases.h runs it with
// stand-ins for RT64's Application and Inspector.
#pragma once

#include "../front/game_menu.h"
#include "../front/keys.h"
#include "gui/rt64_inspector.h"
#include "live_mouse.h"
#include "live_title.h"
#include "live_window.h"
#include "show_fps.h"
#include "rhi/rt64_render_hooks.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace RT64 {
    struct Application;
}

namespace {
    // Fills rectangles of the window in the pass that drew the picture. It needs no object of the graphics card.
    struct FillRects {
        static void fill(plume::RenderCommandList *list, float grey, const std::vector<RT64::Conker::FpsRect> &rects) {
            std::vector<plume::RenderRect> all;
            for (const auto &r : rects) all.emplace_back(r.left, r.top, r.right, r.bottom);
            if (!all.empty()) list->clearColor(0, plume::RenderColor(grey, grey, grey, 1.0f), all.data(), uint32_t(all.size()));
        }
    };

    template <class App, class Imgui, class Paint = FillRects>
    class LiveMenuOf {
        // RT64's present thread calls the hook in the pass that drew the picture.
        static inline std::mutex drawing;
        static inline Imgui *shown = nullptr;
        static inline LiveMenuOf *counting = nullptr; // Only while Show FPS is on.

        App &app;
        SDL_Window *window;
        GameMenu menu;
        LiveMouse *mouse = nullptr;
        // Test only: RT64 never finishes a picture while the menu is open.
        const bool stuck = getenv("CONKER_MENU_TEST_STUCK") != nullptr;
        std::unique_ptr<Imgui> imgui; // Only while the menu is open.
        // The renderer's part of the rows that change at once. True if it discarded its targets.
        std::function<bool(const Options &)> live;
        std::function<void()> opening; // Before the menu opens.
        std::function<void()> closing; // Before the launcher knows that the menu closed. It can end the game then.

        static void hook(plume::RenderCommandList *list, plume::RenderFramebuffer *) {
            std::lock_guard lock(drawing);
            if (counting) counting->drawFps(list);
            if (shown) shown->draw(list);
        }

        // Show FPS. drawing guards these, except games, which only the video thread uses.
        RT64::Conker::FpsMeter meter;
        RT64::Conker::FpsPicture text;
        std::string textDrawn;
        int textWidth = 0, textHeight = 0;
        uint32_t presentIndex = 0; // presentProfiler's index at the last picture.
        bool presentKnown = false, menuDrawn = false; // The last picture: there was one, and it showed the menu.
        uint32_t games = 0;

        // The pictures that the display got since the last call, and the time of the last one. RT64's present thread logs
        // each one that the display took (patches/05-interpolation.patch), so an in-between picture that expired after
        // its draw does not count, and a present that failed at a resize does not either. The pictures of the menu do
        // not count.
        void countPresents() {
            const auto &log = app.presentQueue->presentProfiler;
            const uint32_t index = log.index(), size = uint32_t(log.size());
            // The log has the time of its last entry, on a clock that is not steady on Linux.
            if (const auto last = log.startedTimestamp; last != decltype(last){})
                meter.shown(presentKnown && !menuDrawn ? (index + size - presentIndex) % size : 0,
                            Clock::now() - std::chrono::duration_cast<Clock::duration>(decltype(last)::clock::now() - last));
            presentIndex = index;
        }

        void drawFps(plume::RenderCommandList *list) {
            countPresents();
            presentKnown = true;
            menuDrawn = shown != nullptr;
            if (menuDrawn) { // The launcher holds the game, and in a small window the menu would cover a part of the text.
                meter.pause();
                return;
            }
            meter.update(Clock::now());
            const int width = int(app.swapChain->getWidth()), height = int(app.swapChain->getHeight());
            if (meter.text != textDrawn || width != textWidth || height != textHeight) {
                text = RT64::Conker::FpsPicture(meter.text, textWidth = width, textHeight = height);
                textDrawn = meter.text;
            }
            Paint::fill(list, 0.0f, text.edge);
            Paint::fill(list, 1.0f, text.letters);
        }

        void setFps(bool on) {
            if (on == (counting == this)) return; // Only the video thread changes counting.
            std::lock_guard lock(drawing);
            meter.pause();
            presentKnown = false;
            counting = on ? this : nullptr;
        }

        static std::string title() {
            return "Sloprano 64  /  " RT64_LIVE_API_NAME;
        }

        static bool replay() {
            const char *mode = getenv("CONKER_PLAY_MODE");
            return mode && !strcmp(mode, "Replay");
        }

        void show(Imgui *panel) {
            std::lock_guard lock(drawing);
            shown = panel;
        }

        using Clock = std::chrono::steady_clock;
        static constexpr auto patience = std::chrono::milliseconds(50);

        // True when RT64 finished all submitted work and pictures, false at the time limit. The menu never waits
        // without a limit: the video thread must go on reading window events, so that a window close or the
        // launcher can always end the game.
        bool finished(Clock::time_point until) {
            if (stuck && imgui) {
                std::this_thread::sleep_until(until);
                return false;
            }
            auto &work = *app.workloadQueue;
            auto &pictures = *app.presentQueue;
            const auto workload = app.state->workloadId, present = app.state->presentId;
            {
                std::unique_lock lock(work.workloadIdMutex);
                if (!work.workloadIdCondition.wait_until(lock, until,
                        [&] { return workload <= work.workloadId || !work.threadsRunning; })) return false;
            }
            {
                std::unique_lock lock(pictures.presentIdMutex);
                if (!pictures.presentIdCondition.wait_until(lock, until,
                        [&] { return present <= pictures.presentId || !pictures.presentThreadRunning; })) return false;
            }
            // Idle: no thread of RT64 is inside a workload or a present.
            for (std::mutex *busy : {&work.threadMutex, &pictures.threadMutex}) {
                while (!busy->try_lock()) {
                    if (Clock::now() >= until) return false;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                busy->unlock();
            }
            return true;
        }

        // Show the last picture again, without waiting. Call it only after finished(). The launcher holds the game,
        // so nothing else submits.
        void repeat() {
            if (!app.state->presentId) return; // No picture yet.
            auto &queue = *app.presentQueue;
            auto &last = queue.presents[queue.previousWriteCursor()];
            // Interpolation can leave this picture out (skip). If the last one is an in-between picture,
            // its VI shows the finished picture of the same task.
            const uint32_t task = std::max<uint32_t>(last.conker.task, 1);
            last.conker = {};
            last.conker.task = task; // With a due time in the past: show it now.
            app.state->advancePresent(last, true);
            queue.repeatLastPresent();
        }

        // The display rate of the swap chain in Hz, 0 if unknown. The frame rate slider offers its even rates.
        unsigned refresh() const {
            auto &shared = *app.sharedQueueResources;
            std::lock_guard lock(shared.configurationMutex);
            return shared.swapChainRate;
        }

        bool fullscreen() const {
            return SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN;
        }

        bool setFullscreen(bool on) {
            if (SDL_SetWindowFullscreen(window, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0) == 0) return true;
            // SDL then keeps the old state of the window.
            fprintf(stderr, "Warning: SDL refused to change fullscreen (%s). The window stays as it is.\n", SDL_GetError());
            return false;
        }

        void events() {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_QUIT) throw Quit{};
                if (event.type == SDL_WINDOWEVENT) {
                    if (event.window.event == SDL_WINDOWEVENT_CLOSE) throw Quit{};
                    if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) menu.focusLost();
                }
                if (event.type == SDL_MOUSEMOTION && mouse) mouse->moved(event.motion);
                if (event.type == SDL_KEYDOWN && !event.key.repeat) {
                    const auto &key = event.key.keysym;
                    if (key.sym == SDLK_ESCAPE) {
                        menu.toggle();
                        continue;
                    }
                    const bool enter = key.sym == SDLK_RETURN || key.sym == SDLK_KP_ENTER;
                    if (!menu.visible() && (key.sym == SDLK_F11 || (enter && (key.mod & KMOD_ALT))))
                        setFullscreen(!fullscreen());
                }
                // Player 1's keyboard and mouse buttons go to the launcher while the menu is closed.
                if (auto message = keyMessage(event)) menu.forward(*message);
                if (menu.visible()) imgui->handleSdlEvent(&event);
            }
        }

    public:
        LiveMenuOf(App &app, SDL_Window *window) : app(app), window(window), menu(title(), replay()) {
            if (menu.available()) RT64::SetRenderHooks(nullptr, hook, nullptr);
        }

        ~LiveMenuOf() {
            setFps(false);
            menu.receive(); // Leave no answer unread. Otherwise the launcher gets an error before our last messages.
            if (!imgui) return;
            show(nullptr); // The present thread draws no menu after this.
            if (!finished(Clock::now() + std::chrono::seconds(2)))
                fprintf(stderr, "Warning: RT64 did not finish its last picture. The menu ends anyway.\n");
        }

        // After a change of a row that RT64 takes at once (Process::Renderer), the video thread gives the
        // menu's values to apply when the menu has closed. RT64 is idle then, and the game waits at its controller read.
        void onLive(std::function<bool(const Options &)> apply) { live = std::move(apply); }

        // The mouse as the look input. A replay has the recorded movement, so it never holds the mouse.
        void onMouse(LiveMouse &look) {
            if (!replay()) mouse = &look;
        }

        // The packs of the row "Texture pack" (GameMenu::setPacks). open runs each time before the menu opens, so that
        // the row shows the packs of that moment.
        void onOpen(std::function<void()> open) { opening = std::move(open); }
        void onClose(std::function<void()> close) { closing = std::move(close); }
        void setPacks(std::vector<std::string> names, std::string note, std::set<std::string> convert) {
            menu.setPacks(std::move(names), std::move(note), std::move(convert));
        }
        // Once for each pass while the menu is open: the line of the pack that it shows, for example the progress of a
        // conversion.
        void setPackNote(const std::function<std::string(const Options &)> &line) {
            if (menu.visible()) menu.setPackNote(line(menu.values()));
        }

        // The launcher gives no menu channel with --record. Then Escape closes the window.
        bool available() const { return menu.available() || imgui; }

        // A row that RT64 could not take goes back (GameMenu::restore).
        void restore(int Options::*value, int number) { menu.restore(value, number); }

        // The supersampling factor that the player chose and the one that runs (Renderer::fitFactor). The
        // menu says so when the card gives a smaller one.
        // tooLittle: even 1x does not fit.
        // pack: the texture pack is the reason.
        void setSupersample(int chosen, int running, bool tooLittle, bool pack) {
            menu.setSupersample(chosen, running, tooLittle, pack);
        }

        // The multiple that Auto gives in the window of the moment (Renderer::autoScale), for the text of Resolution.
        void setAutoScale(int scale) { menu.setAutoScale(scale); }

        // The multisample counts of the card (Conker::sampleCounts). The menu offers only these.
        void setSampleCounts(unsigned counts) { menu.setSampleCounts(counts); }

        // Show FPS: the row takes effect here, and the renderer gives the number of game pictures that it
        // finished. Once for each pass of the video thread, also after the launcher is gone.
        void gamePictures(uint32_t finished) {
            setFps(menu.values().showFps != 0);
            if (counting && finished != games) {
                std::lock_guard lock(drawing);
                meter.game(finished - games, Clock::now());
            }
            games = finished;
        }

        // The line for the end of the log, or empty if Show FPS was never on. Call it when RT64 is idle.
        std::string fpsTotals() {
            std::lock_guard lock(drawing);
            if (counting) countPresents();
            presentKnown = false;
            if (!meter.pictures() && !meter.games()) return {};
            return "RT64 show FPS: shown=" + std::to_string(meter.pictures()) + " game=" + std::to_string(meter.games());
        }

        // Once for each pass of the video thread, also without the launcher's channel. The menu and its tick are gone
        // then, so the mouse stays free: Escape and the focus would not free it.
        void pass(bool idle) {
            if (available()) return tick(idle);
            if (mouse) mouse->release();
            pumpEvents(window);
        }

        // idle: no call of the game waits in the queue. The player's input never waits for idle, because interpolation
        // seldom empties the queue.
        void tick(bool idle) {
            events();
            menu.receive();
            if (mouse) {
                mouse->fast(menu.values().fastCamera != 0); // The game waits while the menu is open.
                mouse->tick(!menu.playing());
            }
            const auto until = Clock::now() + patience;
            if (menu.held() && idle && finished(until)) {
                imgui = std::make_unique<Imgui>(app.device.get(), app.swapChain.get(), app.chosenGraphicsAPI, window);
                if (opening) opening();
                menu.opened(); // Before the first frame, or ImGui writes a file of its own.
            }
            if (menu.visible() && finished(until)) {
                // newFrame locks the panel against the present thread until endFrame.
                imgui->newFrame(app.framebufferGraphicsWorker.get());
                menu.draw(fullscreen(), refresh(), [this](bool on) { return setFullscreen(on); });
                imgui->endFrame();
                show(imgui.get());
                if (!menu.leaving()) repeat();
            }
            if (menu.leaving() && finished(until)) {
                show(nullptr);
                imgui.reset();
                const bool discarded = menu.takeLive() && live && live(menu.values());
                // The picture without the menu. After new targets (multisampling) there is no picture to show again:
                // the game's next picture replaces the menu.
                if (!discarded) repeat();
                if (closing) closing();
                menu.closed(); // Now the launcher lets the game go on.
            }
        }
    };

    using LiveMenu = LiveMenuOf<RT64::Application, RT64::Inspector>;
}
