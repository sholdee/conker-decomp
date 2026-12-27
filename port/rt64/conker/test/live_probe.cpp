// CPU cases for the rows of the menu that RT64 takes at once (Renderer::live in inproc.cpp). The real
// function runs with a stand-in for RT64's Application, the color targets of rescale_cases.h and RT64's real update of
// the configuration (WorkloadQueue::threadConfigurationUpdate). No card and no window. It has a file of its own,
// because inproc.cpp and gbi_probe.cpp use the same names. Linux only: on Windows inproc.cpp needs the launcher's pipe.
#include "made_font.h"
#include "rescale_cases.h"
#include "session_cases.h"
#include <SDL.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>

namespace RT64::Conker {
    static int windowWidth, windowHeight;
    static void windowSize(int *w, int *h) { *w = windowWidth, *h = windowHeight; }
    // Stands for the renderer's start on the video thread.
    static std::function<void()> videoThread;
    static int startVideo(Uint32) {
        videoThread();
        return 0;
    }
}
#define SDL_GetWindowSizeInPixels(window, w, h) RT64::Conker::windowSize(w, h)
#define SDL_Init(flags) RT64::Conker::startVideo(flags)
#include "../../inproc.cpp"
#undef SDL_Init
#undef SDL_GetWindowSizeInPixels
#include "compare_cases.h"

namespace RT64::Conker {
    void probeLive();

    // The parts of RT64's Application that the start of the renderer and live() use.
    struct LiveApp {
        template <class T> struct Pointer {
            T *at;
            T *get() const { return at; }
            T *operator->() const { return at; }
            T &operator*() const { return *at; }
        };
        struct Rsp { bool conkerScreen = false; } rspValue;
        // interpolate() gives the state only to the walks of in-between pictures. A held picture has none.
        struct Parts {
            Pointer<Rsp> rsp;
            uint64_t workloadId = 0, presentId = 0;
            operator State &() { abort(); }
        } stateValue{{&rspValue}};
        // The parts of RT64's two queues that interpolate() uses.
        struct Queue {
            SampleRun conkerRun;
            std::mutex cursorMutex, presentIdMutex;
            std::condition_variable presentIdCondition;
            uint64_t presentId = 0;
            bool presentThreadRunning = true;
            int writeCursor = 0, barrierCursor = 0;
            std::array<int, 4> workloads{}, presents{};
            RenderTarget *conkerShown = nullptr;
            bool conkerPresented = false;
            void waitForIdle() {}
        } workloadQueueValue, presentQueueValue;
        Pointer<Queue> workloadQueue{&workloadQueueValue}, presentQueue{&presentQueueValue};
        struct Description { std::string name = "stand-in"; uint64_t dedicatedVideoMemory = 0; };
        struct Device {
            Description description;
            const Description &getDescription() const { return description; }
            std::unique_ptr<plume::RenderBuffer> createBuffer(const plume::RenderBufferDesc &) { abort(); } // only the play probe reads back
        } deviceValue;

        RescaleCase &test;
        int threadsAvailable = 0;
        UserConfiguration userConfig;
        EmulatorConfiguration emulatorConfig;
        EnhancementConfiguration enhancementConfig;
        Pointer<Parts> state{&stateValue};
        Pointer<Device> device{&deviceValue};
        Pointer<SharedQueueResources> sharedQueueResources;
        Pointer<RenderWorker> workloadGraphicsWorker;
        Pointer<ShaderLibrary> shaderLibrary;
        unsigned updates = 0;
        // The part of RT64's texture cache that a texture pack uses (live_pack.h).
        struct Cache {
            std::vector<std::unique_ptr<FileSystem>> conkerPacks;
            size_t loads = 0, packs = 0, limits = 0; // the calls, and the packs of the last one
            uint64_t limit = 0, conkerSetLimit = 0;
            size_t trims = 0;
            std::pair<uint64_t, size_t> atTargets; // limit and trims when RT64 last made targets for a new sample count
            std::mutex textureMapMutex;
            bool conkerFullNoted = false;
            void waitForGPUUploads() {}
            int64_t waited = 0; // the longest wait of the last load for the new letters
            bool conkerReady(std::chrono::milliseconds longest) { return waited = longest.count(); }
            bool loadReplacementDirectories(const std::vector<ReplacementDirectory> &list) {
                loads++;
                waited = 0;
                packs = list.size();
                if (list.size() != conkerPacks.size()) throw std::runtime_error("RT64 gets a pack without its files");
                conkerPacks.clear();
                return true;
            }
            void setReplacementPoolMaxSize(uint64_t size) { limit = conkerSetLimit = size, limits++; }
            void getReplacementPoolStats(uint64_t &used, uint64_t &cached, uint64_t &most) { used = cached = 0, most = limit; }
        } cacheValue;
        Pointer<Cache> textureCache{&cacheValue};

        // cardMiB: the memory of the card. 0 is an unknown size, so there is no limit.
        LiveApp(RescaleCase &test, int cardMiB) : test(test), sharedQueueResources{&test.shared},
            workloadGraphicsWorker{&test.worker}, shaderLibrary{&test.shaders} {
            deviceValue.description.dedicatedVideoMemory = uint64_t(cardMiB) << 20;
        }

        Application::SetupResult setup(uint32_t) {
            test.shared.setUserConfig(userConfig, false);
            return Application::SetupResult::Success;
        }
        void updateUserConfig(bool discard) {
            updates++;
            test.shared.setUserConfig(userConfig, discard);
        }
        // As Application::updateMultisampling: it empties the target map and makes the copy pipelines again. failCopies
        // leaves out the pipelines of the new count.
        void updateMultisampling() {
            cacheValue.atTargets = {cacheValue.limit, cacheValue.trims};
            RenderMultisampling multisampling;
            multisampling.sampleCount = int(userConfig.msaaSampleCount());
            test.shared.updateMultisampling(multisampling);
            test.copyPipelines(test.failCopies ? 0 : int(userConfig.msaaSampleCount()));
        }
    };

    // Stands for rt64_conker_trim.h, which pack_cases.h runs with RT64's real cache.
    inline void trimPack(LiveApp::Cache &cache) { cache.trims++; }

    // The game's pictures at the scale of the window or of the player's resolution, and the renderer of play.
    struct LiveCase {
        RescaleCase test;
        LiveApp app;
        PrivateCore memory{nullptr};
        RendererOf<LiveApp> renderer;

        static ConkerGraphics graphics(int factor, int resolution, int interpolation) {
            ConkerGraphics g{};
            g.interpolation = interpolation;
            g.rate = interpolation ? 60 : 0;
            g.supersample = factor;
            g.resolution = resolution;
            return g;
        }

        // aspect: 292 x 216 is the original aspect. scale: the whole scale of the targets, with the factor.
        // chosen: the player's factor, when the card (cardMiB) gives a smaller one.
        LiveCase(WideAspect aspect, int scale, int factor, int resolution, int interpolation = 0, int chosen = 0,
                 int cardMiB = 0) : test(aspect, scale), app(test, cardMiB),
            renderer(memory, app, nullptr, false, graphics(chosen ? chosen : factor, resolution, interpolation),
                     aspect.width == 292 ? WideAspect{} : aspect) {
            if (renderer.viewport.supersample != factor) throw std::runtime_error("the start runs another factor");
            renderer.sampleCounts = 2 | 4 | 8;
            // As the first picture in this window leaves it (draw).
            app.userConfig.resolutionMultiplier = scale;
            app.updateUserConfig(true);
            test.update();
            test.remember();
            test.shared.framebufferManager.tileCopies[1].id = 1;
            app.updates = 0;
        }

        // The menu's rows as they are now, for the case to change.
        static Options rows(int factor) {
            Options options;
            options.msaa = 0;
            options.supersampling = factor - 1;
            options.frameRateMatch = 0;
            options.frameRate = 60;
            return options;
        }

        // The next picture: RT64 takes the configuration. Every target has the scale, the factor and the sample count,
        // and still its picture, and the tile copies of the old targets are gone.
        void next(int scale, int factor, int samples) {
            test.update();
            auto require = [](bool ok, const char *what) { if (!ok) throw std::runtime_error(what); };
            require(card.fault.empty(), card.fault.c_str());
            require(float(test.config.resolutionScale.y) == float(scale), "the next picture has another scale");
            require(test.config.downsampleMultiplier == uint32_t(factor), "the next picture has another supersampling factor");
            require(!test.tileCopiesKept(), "a tile copy of the old targets stays");
            for (const Drawn &image : drawnImages) {
                const PairScale want = pairScale(test.config.resolutionScale, image.address, image.width, image.rows, TallRows,
                                                 uint32_t(factor));
                require(test.shared.renderTargetManager.targetMap.count(RescaleCase::key(image).hash()), "a target is gone");
                const RenderTarget &t = test.color(image);
                require(t.texture && !t.isEmpty(), "a target lost its picture");
                require(hlslpp::all(t.resolutionScale == want.scale) && t.downsampleMultiplier == want.downsample,
                        "a target has another scale or factor");
                require(int(t.multisampling.sampleCount) == samples, "a target has another sample count");
            }
            test.draw(true);
        }
    };

    // The size of the card comes from each case, not from the environment of the person who runs the probe.
    struct WithoutTestCard {
        static constexpr const char *Name = "CONKER_TEST_CARD_MIB";
        const char *was = getenv(Name);
        const std::string saved = was ? was : "";
        WithoutTestCard() { unsetenv(Name); }
        ~WithoutTestCard() { if (was) setenv(Name, saved.c_str(), 1); }
    };

    // A folder with two texture packs: Small has one picture of 256 bytes, Large has 800 MiB of holes. The launcher's
    // two variables name the folder and the saved pack.
    struct TexturePacks {
        std::filesystem::path root;
        explicit TexturePacks(const char *saved) {
            char name[] = "/tmp/conker-live-cases-XXXXXX";
            if (!mkdtemp(name)) throw std::runtime_error("no folder for the packs");
            root = name;
            for (const char *pack : {"Small", "Large"}) {
                std::filesystem::create_directory(root / pack);
                std::ofstream(root / pack / "rt64.json") << "{\"textures\":[{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"1\"}}]}";
                std::ofstream(root / pack / "a.dds") << "DDS ";
            }
            std::filesystem::resize_file(root / "Small/a.dds", 256);
            std::filesystem::resize_file(root / "Large/a.dds", uint64_t(400) << 20);
            std::ofstream(root / "Large/b.dds") << "DDS ";
            std::filesystem::resize_file(root / "Large/b.dds", uint64_t(400) << 20);
            setenv("CONKER_TEXTURE_PACKS", name, 1);
            setenv("CONKER_TEXTURE_PACK", saved, 1);
        }
        ~TexturePacks() {
            unsetenv("CONKER_TEXTURE_PACKS");
            unsetenv("CONKER_TEXTURE_PACK");
            unsetenv("CONKER_TEXTURE_PACK_TEXT_ONLY");
            unsetenv("CONKER_TEXTURE_PACK_CONVERT");
            unsetenv("CONKER_SHARP_TEXT");
            unsetenv("CONKER_SHARP_TEXT_ROM");
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
    };

    // A library calls exit() while the renderer runs, as Xlib does when the desktop is gone. The real functions of
    // inproc.cpp run in a child, with a stand-in for the video thread.
    static void probeExit() {
        using namespace std::chrono_literals;
        const std::string stopped = "RT64 preview: the desktop closed the connection to the game\n2";
        auto check = [](const char *name, const std::string &expected, const std::function<void()> &body) {
            const std::string actual = endOf([&] {
                alarm(10); // A hang ends the child with -14.
                body();
            });
            if (actual != expected) throw std::runtime_error(std::string("exit, ") + name + ": " + actual);
        };
        auto start = [] {
            int aspect[2];
            conker_gpu_start(0, ConkerGraphics{}, aspect);
        };
        auto isReady = [] {
            std::lock_guard lock(mutex);
            publishReady(-1, "1");
        };
        // The game thread waits in enqueue() for a place in the full queue.
        auto fill = [] { for (int i = 0; i < 9; ++i) enqueue([](Renderer &) {}); };
        auto full = [] {
            for (bool waits = false; !waits; std::this_thread::sleep_for(100ms)) {
                std::lock_guard lock(mutex);
                waits = copies.size() == 8;
            }
        };
        check("during play", stopped, [&] {
            videoThread = [&] { isReady(); full(); exit(1); };
            start();
            fill();
        });
        check("before the renderer is ready", stopped, [&] {
            videoThread = [] { std::this_thread::sleep_for(100ms); exit(1); };
            start();
        });
        check("on two threads", stopped, [&] {
            videoThread = [&] { isReady(); full(); exit(1); };
            start();
            std::thread([&] { full(); exit(1); }).detach();
            fill();
        });
        check("on the game thread", stopped, [&] {
            videoThread = [&] { isReady(); for (;;) pause(); };
            start();
            exit(1);
        });
        // A handler of the graphics driver, which can wait for a thread that never ends.
        auto driver = [] { atexit([] { for (;;) pause(); }); };
        check("with a handler of the driver", stopped, [&] {
            videoThread = [&] { driver(); isReady(); full(); exit(1); };
            start();
            fill();
        });
        check("directly after ready", stopped, [&] {
            videoThread = [&] {
                driver();
                std::lock_guard lock(mutex); // The game thread cannot go on yet.
                publishReady(-1, "1");
                exit(1);
            };
            start();
        });
        // The launcher's pipe is full, so the ready byte waits in write().
        check("during the ready byte", stopped, [&] {
            int ends[2];
            if (pipe2(ends, O_NONBLOCK)) _exit(1);
            while (write(ends[1], "x", 1) == 1) {}
            fcntl(ends[1], F_SETFL, 0);
            videoThread = [&] {
                driver();
                std::thread([] { std::this_thread::sleep_for(300ms); exit(1); }).detach();
                std::lock_guard lock(mutex);
                publishReady(ends[1], "1");
            };
            start();
        });
        // A driver can register its handler during play, after the last one of the game. Xlib calls its handler of a lost
        // desktop before exit().
        check("with a late handler of the driver", stopped, [&] {
            using Handler = int (*)(void *);
            void *const x11 = dlopen("libX11.so.6", RTLD_LAZY); // as SDL loads it
            const auto set = x11 ? reinterpret_cast<Handler (*)(Handler)>(dlsym(x11, "XSetIOErrorHandler")) : nullptr;
            if (!set) _exit(1);
            set([](void *) { return 0; }); // the one of Xlib needs a connection
            videoThread = [=] {
                isReady();
                full();
                driver();
                set(nullptr)(nullptr);
                exit(1);
            };
            start();
            fill();
        });
        // A child of the game that calls exit(), for example after a failed exec: only the child ends.
        check("in a child process", "exit handlers\n3", [&] {
            int channel[2];
            if (pipe(channel)) _exit(1);
            setenv("CONKER_READY_FD", std::to_string(channel[1]).c_str(), 1);
            videoThread = [&] { isReady(); for (;;) pause(); };
            start();
            const pid_t child = fork();
            if (!child) {
                alarm(3);
                exit(3);
            }
            int status = 0;
            waitpid(child, &status, 0);
            fcntl(channel[0], F_SETFL, O_NONBLOCK);
            char told;
            if (read(channel[0], &told, 1) == 1) fprintf(stderr, "the launcher got %c\n", told);
            _exit(WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status) + 100);
        });
        // The normal end: main() returns after conker_gpu_end(), and its status and all exit handlers stay.
        check("after the normal end", "exit handlers\n7", [&] {
            videoThread = [&] { isReady(); for (;;) pause(); };
            start();
            video.detach();
            video = std::thread([] {});
            conker_gpu_end();
            exit(7);
        });
        puts("exit during play passed (10)");
    }

    void probeLive() {
        probeExit();
        probeCompare();
        const Quiet quiet;
        const WithoutTestCard environment;
        unsigned cases = 0;
        const WideAspect original{292, 216}, wide = wide_target(1920, 1080);
        auto require = [](bool ok, const char *what) { if (!ok) throw std::runtime_error(what); };
        auto run = [&](const std::string &name, int width, int height, const std::function<void()> &body) {
            windowWidth = width, windowHeight = height;
            try {
                body();
            } catch (const std::exception &e) {
                throw std::runtime_error("live settings, " + name + ": " + e.what());
            }
            cases++;
        };
        run("nothing new", 876, 648, [&] {
            LiveCase t(original, 3, 1, 3);
            require(!t.renderer.live(LiveCase::rows(1)), "the pictures start again");
            require(!t.app.updates && card.draws.empty() && t.test.sameTargets(), "a change without a cause");
        });
        // The player's resolution holds in any window: this window has scale 6.
        run("supersampling 2x at the resolution 3x", 1752, 1296, [&] {
            LiveCase t(original, 3, 1, 3);
            require(!t.renderer.live(LiveCase::rows(2)), "the pictures start again");
            require(t.app.updates > 0, "RT64 does not get the configuration");
            t.next(6, 2, 1);
        });
        run("supersampling 2x on Auto, 4:3", 876, 648, [&] {
            LiveCase t(original, 3, 1, 0);
            require(!t.renderer.live(LiveCase::rows(2)), "the pictures start again");
            t.next(6, 2, 1);
        });
        run("supersampling 2x on Auto, wide", 1920, 1080, [&] {
            LiveCase t(wide, 5, 1, 0);
            require(!t.renderer.live(LiveCase::rows(2)), "the pictures start again");
            t.next(10, 2, 1);
        });
        // At the limit of 32 the scale stays and only the factor changes, so nothing but live() tells RT64.
        run("supersampling 2x to 4x at the limit", 4672, 3456, [&] {
            LiveCase t(original, 32, 2, 0);
            require(!t.renderer.live(LiveCase::rows(4)), "the pictures start again");
            t.next(32, 4, 1);
        });
        run("supersampling 2x to off", 876, 648, [&] {
            LiveCase t(original, 6, 2, 3);
            require(!t.renderer.live(LiveCase::rows(1)), "the pictures start again");
            t.next(3, 1, 1);
        });
        // The text of Auto in the row Resolution: the scale of the pictures in this window, also while another resolution runs.
        // At the limit of 32, supersampling 4x leaves 8x of the window's 10x, and the picture has 8 x 216 lines.
        for (const auto &[width, height, aspect, auto1, auto4] :
             {std::tuple{876, 648, original, 3, 3}, {1920, 1080, original, 5, 5}, {2560, 1440, original, 7, 7}, {500, 2000, original, 2, 2},
              {3840, 2160, original, 10, 8}, {1280, 720, wide, 4, 4}, {2560, 1440, wide, 7, 7}, {3840, 2160, wide, 10, 8},
              {1000, 2160, wide, 3, 3}, {864, 648, original, 3, 3}, {1168, 876, original, 5, 5}}) {
            run("the scale of Auto, " + std::to_string(width) + "x" + std::to_string(height), width, height, [&, width = width, height = height, aspect = aspect,
                                                                                                         auto1 = auto1, auto4 = auto4] {
                for (const auto &[factor, want] : {std::pair{1, auto1}, {4, auto4}}) {
                    LiveCase t(aspect, want * factor, factor, 0);
                    require(t.renderer.autoScale() == want, "another scale in the menu");
                    t.renderer.applySupersample(false);
                    require(!t.app.updates && t.app.userConfig.resolutionMultiplier == want * factor, "the pictures have another scale");
                    LiveCase fixed(aspect, 2 * factor, factor, 2);
                    require(fixed.renderer.autoScale() == want, "another scale while 2x runs");
                }
                LiveCase t(aspect, auto1, 1, 0);
                windowWidth = 292, windowHeight = 216;
                require(t.renderer.autoScale() == 1, "the text does not follow the window");
            });
        }
        run("a window that loses its size, wide", 1920, 1080, [&] {
            LiveCase t(wide, 5, 1, 0);
            windowWidth = 1, windowHeight = 0;
            require(!t.renderer.live(LiveCase::rows(2)), "the pictures start again");
            t.next(10, 2, 1);
        });
        run("a window without a size, wide", 0, 0, [&] {
            LiveCase t(wide, 5, 1, 0);
            t.renderer.live(LiveCase::rows(2));
            require(t.app.userConfig.resolutionMultiplier == 5 && t.app.userConfig.downsampleMultiplier == 2,
                    "the scale does not stay");
        });
        run("multisampling 4x", 876, 648, [&] {
            LiveCase t(original, 3, 1, 3);
            Options rows = LiveCase::rows(1);
            rows.msaa = 2;
            require(t.renderer.live(rows), "the caller does not hear of the new targets");
            require(t.app.userConfig.antialiasing == UserConfiguration::Antialiasing::MSAA4X, "RT64 has another count");
            t.test.checkResampled(4);
            t.next(3, 1, 4);
        });
        run("multisampling 4x that RT64 cannot copy", 876, 648, [&] {
            LiveCase t(original, 3, 1, 3);
            t.test.failCopies = true;
            Options rows = LiveCase::rows(1);
            rows.msaa = 2;
            require(!t.renderer.live(rows), "a refused change reports new targets");
            require(t.app.userConfig.antialiasing == UserConfiguration::Antialiasing::None, "the refused count stays");
            require(t.test.shared.renderTargetManager.multisampling.sampleCount == 1 && t.test.sameTargets(),
                    "a refused change loses the old targets");
            require(!t.app.updates, "a refused change discards the targets");
        });
        // The limit on a card of 4 GiB: 4x is chosen at the resolution 7x, and 3x runs. 8x samples fit only without
        // supersampling. The targets with the new count get the smaller scale at once, before the next picture.
        run("multisampling 8x on a small card", 876, 648, [&] {
            LiveCase t(original, 21, 3, 7, 0, 4, 4096);
            Options rows = LiveCase::rows(4);
            rows.msaa = 3;
            require(t.renderer.live(rows), "the caller does not hear of the new targets");
            for (const Drawn &image : drawnImages) {
                const PairScale want = pairScale({7.0f, 7.0f}, image.address, image.width, image.rows, TallRows, 1);
                const RenderTarget &target = t.test.color(image);
                require(int(target.multisampling.sampleCount) == 8 && hlslpp::all(target.resolutionScale == want.scale),
                        "a target gets the new count at the old scale");
            }
            require(t.renderer.chosenSupersample == 4 && t.renderer.viewport.supersample == 1, "another factor runs");
            require(t.renderer.refusedMsaa == -1, "a change that happened is refused");
            t.next(7, 1, 8);
        });
        run("multisampling 8x on a small card that RT64 cannot copy", 876, 648, [&] {
            LiveCase t(original, 21, 3, 7, 0, 4, 4096);
            t.test.failCopies = true;
            Options rows = LiveCase::rows(4);
            rows.msaa = 3;
            require(!t.renderer.live(rows), "a refused change reports new targets");
            require(t.renderer.refusedMsaa == 0, "the menu does not hear of the count that stays");
            require(t.renderer.viewport.supersample == 3 && t.app.userConfig.resolutionMultiplier == 21 && !t.app.updates &&
                    t.test.sameTargets(), "a refused change makes the pictures smaller");
        });
        run("supersampling 4x on a small card", 876, 648, [&] {
            LiveCase t(original, 7, 1, 7, 0, 0, 4096);
            require(!t.renderer.live(LiveCase::rows(4)), "the pictures start again");
            require(t.renderer.chosenSupersample == 4, "the choice of the player is lost");
            t.next(21, 3, 1);
        });
        run("a sample count that the card lacks", 876, 648, [&] {
            LiveCase t(original, 3, 1, 3);
            t.renderer.sampleCounts = 2 | 4;
            Options rows = LiveCase::rows(1);
            rows.msaa = 3;
            require(!t.renderer.live(rows) && !t.app.updates && t.test.sameTargets(), "a change without a cause");
        });
        run("multisampling 4x and supersampling 2x", 876, 648, [&] {
            LiveCase t(original, 3, 1, 3);
            Options rows = LiveCase::rows(2);
            rows.msaa = 2;
            require(t.renderer.live(rows), "the caller does not hear of the new targets");
            t.test.checkResampled(4);
            t.next(6, 2, 4);
        });
        // Texture packs. Without one, RT64's cache gets no call and the memory limits stay.
        run("no texture pack", 876, 648, [&] {
            const TexturePacks packs("");
            LiveCase t(original, 21, 3, 7, 0, 4, 3500);
            t.renderer.live(LiveCase::rows(4));
            const auto &cache = t.app.cacheValue;
            require(!cache.loads && !cache.limit && !t.renderer.packTakes, "a call without a pack");
            require(t.renderer.pack.list() == std::vector<std::string>{"Large", "Small"}, "the list of the menu");
        });
        run("a saved texture pack on a small card", 876, 648, [&] {
            const TexturePacks packs("Large");
            // 512 MiB stay for the pack, so 2x runs where 3x ran.
            LiveCase t(original, 14, 2, 7, 0, 4, 3500);
            const auto &cache = t.app.cacheValue;
            require(cache.loads == 1 && cache.packs == 1 && t.renderer.pack.running(), "the pack is not there");
            require(t.renderer.packTakes && !t.renderer.tooLittle, "the menu does not name the pack");
            const int64_t play = scaleMemoryMiB(7, 2, UserConfiguration::ResolutionMultiplierLimit, WideAspect{}, 1);
            require(cache.limit == uint64_t(2476 - play) << 20 && cache.limit >= uint64_t(512) << 20, "the limit of the pack");
            // Off again from the menu: 3x runs again.
            Options rows = LiveCase::rows(4);
            require(!t.renderer.live(rows), "the pictures start again");
            require(cache.loads == 2 && !cache.packs && !t.renderer.pack.running() && !t.renderer.packTakes, "the pack stays");
            t.next(21, 3, 1);
            // The small pack takes nothing from supersampling.
            rows.texturePack = "Small";
            t.renderer.live(rows);
            require(cache.packs == 1 && t.renderer.pack.leastMiB() == 1 && t.renderer.viewport.supersample == 3, "the small pack");
            t.renderer.live(rows);
            require(cache.loads == 3, "the same pack is loaded again");
            // Each picture of play asks for the factor again. RT64 gets only a new limit.
            const size_t limits = cache.limits;
            for (int i = 0; i < 5; ++i) t.renderer.applySupersample(false);
            require(cache.limits == limits, "RT64 gets the same limit again");
            require(t.renderer.pack.problem().empty(), "a line for a pack that works");
            t.app.cacheValue.conkerFullNoted = true;
            require(t.renderer.pack.problem() == "Not enough free memory. Some pictures stayed original for a time.", "the line for a full card");
        });
        // More samples need more memory. The pack gives it back before RT64 makes the targets with the new count, and gets it again when the
        // count is refused or goes down. A fixed resolution, because then no later picture asks for the limit.
        run("multisampling beside a texture pack", 876, 648, [&] {
            const TexturePacks packs("Large");
            LiveCase t(original, 3, 1, 3, 0, 0, 4096);
            const auto &cache = t.app.cacheValue;
            const auto limit = [&](int samples) {
                return uint64_t(cardBudgetMiB(4096) - scaleMemoryMiB(3, 1, UserConfiguration::ResolutionMultiplierLimit, WideAspect{}, samples)) << 20;
            };
            require(limit(4) < limit(1) && cache.limit == limit(1) && !cache.trims, "the limit at the start");
            Options rows = LiveCase::rows(1);
            rows.texturePack = "Large";
            rows.msaa = 2;
            t.test.failCopies = true;
            require(!t.renderer.live(rows), "the change is not refused");
            require(cache.limit == limit(1), "the pack does not get its memory back after a refusal");
            require(cache.trims == 1, "a lower limit frees nothing");
            t.test.failCopies = false;
            t.app.cacheValue.atTargets = {};
            require(t.renderer.live(rows), "the change is refused");
            require(cache.atTargets == std::pair(limit(4), size_t(2)), "RT64 makes the targets before the pack frees its memory");
            require(cache.limit == limit(4), "another limit after the change");
            rows.msaa = 0;
            require(t.renderer.live(rows), "the change back is refused");
            require(cache.atTargets == std::pair(limit(4), size_t(2)), "the pack takes the memory before the old targets are gone");
            require(cache.limit == limit(1) && cache.trims == 2, "the pack does not get its memory back");
        });
        // 4x samples bring 4x supersampling to 3x here, and the targets of 3x are 4 columns wider than the ones
        // of 4x. The pack must make room for the targets that come.
        run("multisampling that lowers supersampling beside a texture pack", 1920, 1080, [&] {
            const TexturePacks packs("Large");
            const WideAspect wide = wide_target(1920, 1080);
            LiveCase t(wide, 20, 4, 5, 0, 0, 8192);
            const auto &cache = t.app.cacheValue;
            Options rows = LiveCase::rows(4);
            rows.texturePack = "Large";
            rows.msaa = 2;
            require(t.renderer.live(rows), "the change is refused");
            require(t.renderer.viewport.supersample == 3, "another factor runs");
            const RenderTarget &target = t.test.color(drawnImages[0]);
            require(target.width == 5844 && target.height == 216 * 15, "another size of the targets");
            const auto left = [](int64_t columns) { return uint64_t(cardBudgetMiB(8192) - playMemoryMiB(columns, 216 * 15, 4)) << 20; };
            require(left(5844) < left(5840) && cache.atTargets.first == left(5844), "the pack keeps memory of the new targets");
        });
        // The shape goes to the targets and to the window, and at 4:3 only to the window.
        run("the shape of the picture", 1920, 1080, [&] {
            const auto same = [](WideAspect a, WideAspect b) { return a.width == b.width && a.height == b.height; };
            const LiveCase wide(wide_target(1920, 1080), 5, 1, 5), narrow(original, 5, 1, 5);
            require(same(wide.app.userConfig.conkerTarget, {146, 81}) && same(wide.app.userConfig.conkerWindowShape, {146, 81}), "wide play has another shape");
            require(!narrow.app.userConfig.conkerTarget.height && same(narrow.app.userConfig.conkerWindowShape, original), "4:3 has another shape");
            // A comparison shows and captures all 292 columns.
            const auto folder = std::filesystem::temp_directory_path() / ("conker-shape-" + std::to_string(getpid()));
            setenv("CONKER_LIVE_COMPARE", folder.c_str(), 1);
            {
                RescaleCase test(original, 1);
                LiveApp app(test, 0);
                PrivateCore memory{nullptr};
                const RendererOf<LiveApp> compared(memory, app, nullptr, true, ConkerGraphics{}, WideAspect{});
                require(!app.userConfig.conkerTarget.height && !app.userConfig.conkerWindowShape.height, "a comparison has a shape");
            }
            unsetenv("CONKER_LIVE_COMPARE");
            std::filesystem::remove_all(folder);
        });
        run("the stop of an opening", 876, 648, [&] {
            // SDL's own events. The look takes none of them away.
            require(!SDL_InitSubSystem(SDL_INIT_EVENTS), "SDL has no events");
            const TexturePacks packs("");
            LiveCase t(original, 21, 3, 7, 0, 4, 3500);
            const auto &cache = t.app.cacheValue;
            Options rows = LiveCase::rows(4);
            SDL_Event close{}, escape{}, other{}, quit{};
            close.type = SDL_WINDOWEVENT, close.window.event = SDL_WINDOWEVENT_CLOSE;
            escape.type = SDL_KEYDOWN, escape.key.keysym.sym = SDLK_ESCAPE;
            other.type = SDL_KEYDOWN, other.key.keysym.sym = SDLK_a;
            quit.type = SDL_QUIT;
            for (SDL_Event *event : {&close, &escape, &quit}) {
                SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
                SDL_PushEvent(&other);
                rows.texturePack = "Small";
                t.renderer.live(rows);
                require(t.renderer.pack.running(), "another key stops the opening");
                rows.texturePack = "";
                t.renderer.live(rows);
                SDL_PushEvent(event);
                rows.texturePack = "Small";
                t.renderer.live(rows);
                require(!t.renderer.pack.running() && !cache.packs, "the opening does not stop");
                require(t.renderer.pack.problem() == "Not used: the opening was stopped.", "the line for a stopped opening");
                SDL_Event found;
                require(SDL_PeepEvents(&found, 1, SDL_GETEVENT, event->type, event->type) == 1 || event == &escape, "the event is gone");
                rows.texturePack = "";
                t.renderer.live(rows);
            }
            SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
            SDL_QuitSubSystem(SDL_INIT_EVENTS);
        });
        // Text and menus only: the pack is loaded again when only this row changes.
        run("a texture pack for text and menus only", 876, 648, [&] {
            const TexturePacks packs("Small");
            {   // Large: one picture of the menus, and a large one for the scene that takes no memory now.
                char text[200];
                snprintf(text, sizeof text, "{\"textures\":[{\"path\":\"a.dds\",\"hashes\":{\"rt64\":\"1\"}},"
                                            "{\"path\":\"c.dds\",\"hashes\":{\"rt64\":\"%016llx\"}}]}", (unsigned long long)screenNames[0]);
                std::ofstream(packs.root / "Large/rt64.json") << text;
                std::ofstream(packs.root / "Large/c.dds") << "DDS ";
                std::filesystem::resize_file(packs.root / "Large/c.dds", 2 << 20);
            }
            setenv("CONKER_TEXTURE_PACK_TEXT_ONLY", "1", 1);
            LiveCase t(original, 21, 3, 7, 0, 4, 3500);
            const auto &cache = t.app.cacheValue;
            require(!t.renderer.pack.running() && !cache.packs, "a pack without pictures for text runs");
            require(t.renderer.pack.problem() == "Not used: it has no pictures for text and menus.", "the line of the menu");
            Options rows = LiveCase::rows(4);
            rows.texturePack = "Small";
            rows.packTextOnly = 0;
            t.renderer.live(rows);
            require(t.renderer.pack.running() && t.renderer.pack.problem().empty(), "all of the pack");
            rows.texturePack = "Large";
            rows.packTextOnly = 1;
            t.renderer.live(rows);
            require(t.renderer.pack.running() && t.renderer.pack.leastMiB() == 2 && !t.renderer.packTakes,
                    ("the memory of the scene counts: " +
                    std::to_string(t.renderer.pack.leastMiB()) + " MiB, " + t.renderer.pack.problem()).c_str());
            rows.packTextOnly = 0;
            t.renderer.live(rows);
            require(t.renderer.pack.leastMiB() == 512 && t.renderer.packTakes, "the whole pack does not come back");
            const size_t loads = cache.loads;
            rows.texturePack.clear();
            t.renderer.live(rows);
            rows.packTextOnly = 1;
            t.renderer.live(rows);
            require(cache.loads == loads + 1, "the row changes something without a pack");
        });
        // Sharper text: new letters below the pack, from the start or when the menu closes.
        run("sharper text beside a texture pack", 876, 648, [&] {
            const TexturePacks packs("Small");
            const std::filesystem::path rom = packs.root / "made.z64";
            {
                const std::vector<uint8_t> font = madeFont();
                std::ofstream file(rom, std::ios::binary);
                file.seekp(FontStart);
                file.write(reinterpret_cast<const char *>(font.data()), std::streamsize(font.size()));
            }
            std::filesystem::resize_file(rom, FontEnd);
            setenv("CONKER_SHARP_TEXT_ROM", rom.c_str(), 1);
            setenv("CONKER_SHARP_TEXT", "1", 1);
            LiveCase t(original, 21, 3, 7, 0, 4, 3500);
            const auto &cache = t.app.cacheValue;
            auto &pack = t.renderer.pack;
            require(pack.running() && cache.packs == 2 && cache.loads == 1, "the start does not load both");
            Options rows = LiveCase::rows(4);
            rows.texturePack = "Small";
            rows.sharpText = 1;
            t.renderer.live(rows);
            require(cache.loads == 1, "a menu without a change loads again");
            rows.texturePack.clear();
            t.renderer.live(rows);
            require(!pack.running() && cache.packs == 1 && pack.problem().empty(), "the letters go off with the pack");
            // Two bubbles of 512x512 and two of 128x128 are 2.1 MiB, the made letters less than 0.5 MiB, and the painted
            // pictures count 48 MiB.
            require(pack.leastMiB() == 51, "the memory of the letters");
            require(cache.waited == 100, "play goes on before the letters are there");
            rows.texturePack = "Gone";
            t.renderer.live(rows);
            require(!pack.running() && cache.packs == 1 && pack.problem() == "Not used: it is missing.", "a bad pack takes the letters away");
            rows.sharpText = 0;
            t.renderer.live(rows);
            require(!cache.packs && !pack.leastMiB(), "the letters stay after the row is off");
            rows.texturePack = "Small";
            t.renderer.live(rows);
            require(pack.running() && cache.packs == 1 && !cache.waited, "the pack alone");
            rows.sharpText = 1;
            std::filesystem::remove(rom);
            t.renderer.live(rows);
            require(pack.running() && cache.packs == 1, "a ROM that is gone takes the pack away");
            rows.texturePack.clear();
            t.renderer.live(rows);
            require(!pack.running() && !cache.packs && !pack.leastMiB(), "letters without a ROM");
        });
        run("a texture pack that cannot be used", 876, 648, [&] {
            const TexturePacks packs("Gone");
            LiveCase t(original, 21, 3, 7, 0, 4, 3500);
            const auto &cache = t.app.cacheValue;
            require(!t.renderer.pack.running() && !cache.packs && !cache.limit, "a missing pack runs");
            require(t.renderer.pack.problem() == "Not used: it is missing.", "the line of the menu");
            // The same name again: only a new choice of the player opens it again. Now the pack is there.
            Options rows = LiveCase::rows(4);
            rows.texturePack = "Gone";
            std::filesystem::copy(packs.root / "Small", packs.root / "Gone");
            t.renderer.live(rows);
            require(!t.renderer.pack.running(), "another row opens the pack again");
            rows.packAgain++;
            t.renderer.live(rows);
            require(t.renderer.pack.running() && t.renderer.pack.problem().empty(), "another try with the same pack");
            const size_t loads = cache.loads;
            t.renderer.live(rows);
            require(cache.loads == loads, "one try gives two openings");
            rows.texturePack = "../Small";
            t.renderer.live(rows);
            require(!t.renderer.pack.running() && !t.renderer.pack.problem().empty(), "a path is no name");
            rows.texturePack = "Small";
            t.renderer.live(rows);
            require(t.renderer.pack.running() && t.renderer.pack.problem().empty(), "a good pack after a bad one");
        });
        run("a texture pack that the launcher converts first", 876, 648, [&] {
            const TexturePacks packs("Old");
            std::ofstream(packs.root / "Old.htc") << "x";
            std::ofstream(packs.root / "Small.htc") << "x"; // converted already
            {   // An automatic run: the launcher converts nothing.
                LiveCase t(original, 21, 3, 7, 0, 4, 3500);
                const auto &pack = t.renderer.pack;
                require(pack.toConvert().empty() && pack.line("New", false, 0).empty(), "a pack to convert without a converter");
                require(pack.problem() == "Not used: it is not converted yet, and this run converts nothing.", "the line without a converter");
            }
            setenv("CONKER_TEXTURE_PACK_CONVERT", "1", 1);
            LiveCase t(original, 21, 3, 7, 0, 4, 3500);
            auto &pack = t.renderer.pack;
            require(pack.toConvert() == std::set<std::string>{"Old"} && pack.list().size() == 2, "the packs to convert");
            require(!pack.running() && pack.problem() == "The conversion starts now.", "the first line of the menu");
            const auto look = [&] { // It looks twice a second.
                for (int i = 0; i < 12; ++i, std::this_thread::sleep_for(std::chrono::milliseconds(100)))
                    if (pack.arrived()) return true;
                return false;
            };
            std::ofstream(packs.root / ".converting") << "Sloprano 64 converts\nOld\n40";
            require(!look() && pack.problem() == "Converting: 40%. The original textures stay until then.", "the progress");
            for (const char *other : {"Sloprano 64 converts\nSmall\n50", "mine\nOld\n50", ""}) {
                std::ofstream(packs.root / ".converting") << other;
                require(!look() && pack.problem() == "The conversion starts now.", "the state of another pack or a file of the player");
            }
            std::ofstream(packs.root / ".converting") << "Sloprano 64 converts\nOld\n!The disk is full.";
            require(!look() && pack.problem() == "The disk is full.", "the reason of a failure");
            // A reason with a long name of the pack in it.
            for (size_t length : {300, 301}) {
                const std::string reason(length - 1, 'x');
                std::ofstream(packs.root / ".converting") << "Sloprano 64 converts\nOld\n!" << reason;
                require(!look() && pack.problem() == (length == 300 ? reason : "The conversion starts now."), "a long reason");
            }
            std::ofstream(packs.root / ".converting") << "Sloprano 64 converts\nOld\n!The disk is full.";
            require(!look(), "the reason again");
            require(pack.line("Old", false, 1) == "The disk is full." && pack.line("Small", false, 1).empty(), "the line of a new choice");
            require(pack.line("Old", false, 0) == "The disk is full." && pack.line("Small", false, 0).empty() && pack.line("", false, 0).empty(), "the line of the open menu");
            std::filesystem::copy(packs.root / "Small", packs.root / "Old");
            require(look() && !pack.running(), "the converted pack is not seen");
            pack.arrive();
            require(pack.running() && t.app.cacheValue.packs == 1 && pack.problem().empty() && !pack.arrived(), "the converted pack is off");
            std::ofstream(packs.root / "New.htc") << "x";
            pack.choose("New", false);
            std::filesystem::copy(packs.root / "Small", packs.root / "New");
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
            require(!pack.arrived(), "the opening of a pack must not hold the game"); // It starts now.
            pack.choose("", false);
            require(!pack.running() && !pack.arrived() && pack.problem().empty(), "a pack goes on although the player chose none");
            std::ofstream(packs.root / "Text.htc") << "x";
            pack.choose("Text", true);
            std::filesystem::copy(packs.root / "Small", packs.root / "Text");
            require(look(), "the second converted pack is not seen");
            pack.arrive();
            require(pack.problem() == "Not used: it has no pictures for text and menus.", "a converted pack forgets Text and menus only");
        });
        run("the frame rate", 876, 648, [&] {
            LiveCase t(original, 3, 1, 3, 1);
            t.renderer.rateHz = 60;
            Options rows = LiveCase::rows(1);
            rows.frameRate = 120;
            require(!t.renderer.live(rows) && !t.app.updates && t.test.sameTargets(), "a new rate changes the targets");
            require(t.renderer.rate == 120 && t.renderer.rateHz == -1, "the new rate does not start");
            // With a modern control, the renderer keeps every refresh when the menu closes.
            t.renderer.rate = 0;
            setenv("CONKER_EVERY_REFRESH", "1", 1);
            t.renderer.live(rows);
            unsetenv("CONKER_EVERY_REFRESH");
            require(t.renderer.rate == 0, "the saved rate comes back while a modern control is on");
        });
        // Fast camera response: the renderer takes the row between two pictures of the game. Off leaves what a session
        // without it has, and on starts without the times of an earlier part of play. In a child, because the session is fixed.
        for (const bool allowed : {true, false})
            run(allowed ? "fast camera response" : "fast camera response, not allowed", 876, 648, [&] {
                const std::string on = "RT64 fast camera response: on\n", off = "RT64 fast camera response: off\n",
                                  held = "Conker hold task=0 reason=black detail=black\n";
                LiveCase t(original, 3, 1, 3); // here, because RT64 can write a line of its own
                const std::string got = endOf([&] {
                    const auto must = [](bool ok, const char *what) { if (!ok) { fprintf(stderr, "%s\n", what); _exit(1); } };
                    unsetenv("CONKER_LATE_LOOK");
                    if (allowed) setenv("CONKER_FAST_CAMERA", "1", 1);
                    else unsetenv("CONKER_FAST_CAMERA");
                    auto &r = t.renderer;
                    const auto fresh = [&] {
                        return r.pair.lead == SamplePair::Lead && !r.pair.late && !r.lateAhead.lead && !r.lateMouse.used &&
                               r.lateAge.last == decltype(r.lateAge.last){} && r.lateTurns.empty();
                    };
                    r.takeLate();
                    must(!r.late && fresh(), "on without the row");
                    // The stick counts while the row is off, or the first picture after "on" would turn by all of it.
                    const double turned[2] = {3, 1};
                    conker_gpu_stick(turned, 2, 0);
                    must(liveStick.goal[0] == (allowed ? 3 : 0) && liveStick.goal[1] == (allowed ? 1 : 0), "the stick does not count");
                    for (int turn = 0; turn < 2; turn++) {
                        LiveMouse::fast(true);
                        r.takeLate();
                        must(r.late == (allowed ? 30 : 0) && fresh(), "the row does not start it");
                        if (!allowed) continue;
                        // Some seconds of play.
                        const long long counts[2] = {5, 5};
                        r.pair.lead = r.lateAhead.lead = 3;
                        r.pair.late = [](float, bool) { return LateTurn{}; };
                        r.lateMouse.put(std::chrono::steady_clock::now(), counts);
                        r.lateAge.last = std::chrono::steady_clock::now();
                        r.lateTurns[0.5f] = {};
                        r.takeLate();
                        must(r.pair.lead == 3 && r.pair.late && r.lateMouse.used == 1, "the same row starts it again");
                        LiveMouse::fast(false);
                        r.takeLate();
                        must(!r.late && fresh(), "a part of it stays");
                    }
                    // Each picture of the game asks for the row, also one that is held.
                    r.rateHz = t.test.shared.swapChainRate; // no line for a new display rate
                    const Word header[8] = {};
                    for (const bool row : {true, false}) {
                        LiveMouse::fast(row);
                        r.interpolate(VI{}, header, nullptr, false, std::chrono::steady_clock::now());
                        must(r.late == (row && allowed ? 30 : 0), "a picture of the game does not take the row");
                    }
                });
                if (got != (allowed ? on + off + on + off + on + held + off + held : held + held) + "0") throw std::runtime_error(got);
            });
        printf("live settings passed (%u)\n", cases);
    }
}
