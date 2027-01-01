// In-process RT64 renderer for the 64-bit play program.
#include "inproc.h"
#include "../front/frame_rate.h"
#include "../front/monitor.h"
#include "matrix_log.h"
#include "side_copy.h"
#include "screen_effects.h"
#include "conker/rt64_conker_antialias.h"
#include "conker/rt64_conker_pace.h"
#include "conker/rt64_conker_pack.h"
#include "conker/rt64_conker_rescale.h"
#include "conker/rt64_conker_sample.h"
#include "conker/rt64_conker_stall.h"
#include "conker/rt64_conker_trim.h"
#include "conker/rt64_conker_refresh.h"
#include "conker/rt64_conker_wait.h"
#include "hle/rt64_application.h"
#include "common/rt64_tmem_hasher.h"
#include "live_gbi.h"
#include "live_compare.h"
#include "live_menu.h"
#include "live_pack.h"
#include "session.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#ifdef _WIN32
#include "launcher_pipe.h"
#else
#include <dlfcn.h>
#include <poll.h>
#endif
#include <thread>
#include <unistd.h>
#include <utility>

namespace {
    using namespace RT64;
    constexpr Word Slot = 0x100000;
    using Conker::Clock;

    void validateTask(const Word *h, Word pixels) {
        if (h[0] != GBI1 || h[2] < 2 || h[2] > (Payload - List) / 4 || (h[2] & 1) ||
            h[3] > 0x300000 || (h[3] & 7) || pixels > Slot / 2 || (pixels & 1))
            throw std::runtime_error("invalid native task");
    }

    // Copy before the scheduler can reuse either task slot. The renderer
    // needs the layout, swap, group and anchor information of the side list.
    struct Task {
        std::array<Word, 6> header;
        std::vector<Word> commands;
        std::vector<uint8_t> payload;
        std::vector<uint16_t> color[2];
        // The CPU's bytes of each framebuffer before this task (conker_gpu_write), or none.
        std::vector<uint16_t> written[2];
        SideCopy side;
        std::string hold;
        Word address = 0;
        bool matched = false;

        Task(const Word *h, const Word *list, const uint8_t *data, const uint16_t *colors[2],
             Word pixels, const ConkerSideList *original) {
            validateTask(h, pixels);
            std::copy_n(h, 6, header.begin());
            commands.assign(list, list + h[2]);
            if (h[3]) payload.assign(data, data + h[3]);
            for (unsigned i = 0; i < 2; ++i) {
                if (!colors[i]) continue;
                color[i].assign(colors[i], colors[i] + pixels);
                address = address ? 0 : Slot * (i + 1);
            }
            if (!original) return;
            if (getenv("CONKER_MATRIX_LOG")) logMatrices(h[1], original);
            side.assign(*original);
            matched = side.summarize(hold);
        }
        Task(const Task &) = delete;
        Task &operator=(const Task &) = delete;
    };

    struct Field {
        std::array<Word, 14> regs;
        std::array<Word, 12> header{};
        std::vector<uint16_t> color;
        Clock::time_point time = Clock::now();

        Field(const Word *r, const uint16_t *pixels, const Word *h) {
            std::copy_n(r, regs.size(), regs.begin());
            if (h) std::copy_n(h, header.size(), header.begin());
            if (pixels) color.assign(pixels, pixels + 292 * 216);
        }
    };

    // The late look: the turn of the stick (conker_gpu_stick).
    std::mutex stickMutex;
    Conker::LateStick liveStick;
    Conker::RefreshWatch refreshWatch; // its thread can run until the process ends

    // App is RT64's Application. conker/test/live_probe.cpp runs live() with a stand-in.
    template <class App>
    struct RendererOf {
        PrivateCore &memory;
        App &app;
        const ConkerGraphics graphics;
        const WideAspect target; // The shape of wide play, none at the original one.
        const WideAspect windowShape; // The shape that the window shows, also at the original one. None in a comparison.
        ViewportOf<App> viewport;
        std::unique_ptr<FrameCompare> compare;
        std::vector<Word> words;
        std::shared_ptr<Task> staged;
        // Shared with the walks on worker threads. A late walk keeps its own task.
        std::shared_ptr<Conker::SampleTask> sample = std::make_shared<Conker::SampleTask>();
        std::shared_ptr<Conker::SampleTask> previous = std::make_shared<Conker::SampleTask>();
        Conker::SamplePair pair;
        Conker::DisplayClock clock;
        Conker::SlowScene slowScene;
        // The rate of the display that Windows reports, the whole rate that was measured for it, and the exact one of the last
        // log line. The measured one stays while the measurement starts again, because a new rate is a cut.
        unsigned reportedHz = 0, measuredHz = 0;
        double loggedHz = 0;
        Clock::time_point refreshLogged{};
        const bool showLate = Conker::switchOn("CONKER_SHOW_LATE");
        const bool trace = getenv("CONKER_SAMPLE_LOG") && (graphics.interpolation || getenv("CONKER_SAMPLE_TEST"));
        std::vector<uint8_t> capture;
        Word scale = 1, task = 0, shown = 0, field = 0;
        // The player's resolution, 1 to 7. Zero (Auto) follows the window, as does every comparison.
        int fixedScale = 0;
        // The display rate of the last frame rate line. None at the start, so an unknown rate (0) is logged too.
        int64_t rateHz = -1;
        // The frame rate of interpolation (graphics.rate). The menu changes it at once.
        int rate = graphics.rate;
        // Pictures that interpolation queued for the display, for the rate in the play log.
        uint64_t inBetween = 0, endpoints = 0;
        Clock::time_point firstLatch{}, lastLatch{};
        uint64_t bytes = 0;
        unsigned sampleCounts = 0; // The multisample counts of the card (Conker::sampleCounts), for the menu.
        // Card memory: the supersampling factor that the player chose, and the part of the card that play
        // may use in MiB (Conker::cardBudgetMiB, -1 for no limit). viewport.supersample is the factor that runs.
        int chosenSupersample = 1;
        int64_t cardMiB = 0, budgetMiB = -1;
        int noted = 0; // The chosen and the running factor of the last card memory line, and whether 1x is too large.
        bool notedQuiet = true; // The last check needed no line: the chosen factor fits.
        // The late look (LiveMouse::late), 0 while it is off. CONKER_LATE_LEAD: the walks ahead of their pictures (nothing:
        // LateAhead decides).
        double late = 0;
        static Conker::LateAhead newAhead() {
            Conker::LateAhead a;
            if (const char *lead = getenv("CONKER_LATE_LEAD")) a.lead = unsigned(atoi(lead)), a.fixed = true;
            return a;
        }
        Conker::LateAhead lateAhead = newAhead();
        Conker::LateAge lateAge;
        Conker::LateMouse lateMouse;
        Conker::LateSpan lateSpan;
        Clock::duration lateStep{};
        std::map<float, Conker::LateTurn> lateTurns; // of this interval: a picture that is calculated twice keeps its turn
        const bool lateLog = getenv("CONKER_LATE_LOG") != nullptr;
        const double lateFixed = getenv("CONKER_LATE_FIXED") ? atof(getenv("CONKER_LATE_FIXED")) : 0;
        LiveMouse *mouse = nullptr; // The look input, which a wait for the display must not stop.
        bool tooLittle = false; // Even 1x does not fit the card. The menu says so.
        int lastScale = 0; // The last valid scale of baseScale.
        LivePackOf<App> pack{app, openingStops}; // The texture pack. None in a comparison.
        bool packTakes = false; // Without the pack, supersampling would run at a larger factor, or 1x would fit.
        int refusedMsaa = -1; // After a refused sample count: the menu's choice of the count that stays (0 to 3).

        RendererOf(PrivateCore &memory, App &app, SDL_Window *window, bool comparing, ConkerGraphics options,
                   WideAspect target) :
            memory(memory), app(app), graphics(options), target(target),
            windowShape(comparing || target.height ? target : WideAspect{292, 216}), viewport(app, window) {
            if (comparing) {
                compare = std::make_unique<FrameCompare>(getenv("CONKER_LIVE_COMPARE"));
                const char *option = getenv("CONKER_COMPARE_SCALE");
                if (option && !strcmp(option, "2")) scale = 2;
            }
            app.threadsAvailable = 4;
            app.userConfig.resolution = UserConfiguration::Resolution::Manual;
            // Anti-aliasing is for play only. A comparison always draws without it. Supersampling draws at
            // the factor times the scale, and RT64 shrinks the picture by the factor before the VI.
            const int factor = comparing ? 1 : std::max(graphics.supersample, 1);
            viewport.supersample = factor;
            fixedScale = comparing ? 0 : Conker::playResolution(graphics.resolution);
            app.userConfig.resolutionMultiplier = comparing ? scale :
                Conker::superScale(fixedScale ? fixedScale : 3, factor, UserConfiguration::ResolutionMultiplierLimit);
            app.userConfig.downsampleMultiplier = factor;
            app.userConfig.antialiasing = Conker::antialiasing(comparing ? 0 : graphics.msaa);
            app.userConfig.aspectRatio = UserConfiguration::AspectRatio::Original;
            app.userConfig.conkerWindowShape = windowShape;
            if (target.height) {
                app.userConfig.conkerTarget = target;
                app.userConfig.aspectRatio = app.userConfig.extAspectRatio = UserConfiguration::AspectRatio::Expand;
            }
            app.userConfig.refreshRate = graphics.interpolation ? UserConfiguration::RefreshRate::Display :
                                                                 UserConfiguration::RefreshRate::Original;
            app.userConfig.internalColorFormat = UserConfiguration::InternalColorFormat::Standard;
            app.userConfig.idleWorkActive = false;
            app.emulatorConfig.framebuffer.renderToRAM = false;
            app.emulatorConfig.dither.postBlendNoise = false;
            app.enhancementConfig.presentation.mode = EnhancementConfiguration::Presentation::Mode::Console;
            app.enhancementConfig.presentation.removeBlackBorders = true;
            if (app.setup(0) != Application::SetupResult::Success) throw std::runtime_error("RT64 Vulkan setup");
            app.state->rsp->conkerScreen = true;
            std::cerr << "RT64 in process, device " << app.device->getDescription().name << "\n";
            if (graphics.interpolation) pair.start(Conker::SamplePair::defaultWorkers());
            if (graphics.interpolation || graphics.widescreen)
                std::cerr << "RT64 play options: interpolation=" << graphics.interpolation
                          << " widescreen=" << graphics.widescreen << " rate="
                          << (graphics.rate ? std::to_string(graphics.rate) : std::string("display"))
                          << " sample workers=" << pair.workers()
                          << " late pictures=" << showLate
#ifdef _WIN32
                          << " fine timer=" << (Conker::fineTimer() != nullptr)
#endif
                          << "\n";
            if (!comparing && (graphics.msaa > 1 || factor > 1)) {
                // Application::setup turns off a count that the card lacks.
                const unsigned samples = unsigned(app.sharedQueueResources->renderTargetManager.multisampling.sampleCount);
                std::cerr << "RT64 anti-aliasing: multisampling=" << samples << "x";
                if (graphics.msaa > 1 && samples != unsigned(graphics.msaa))
                    std::cerr << " (" << graphics.msaa << "x is not available on this card)";
                std::cerr << " supersampling=" << factor << "x\n";
            }
            if (fixedScale) std::cerr << "RT64 resolution: " << fixedScale << "x in any window\n";
            if (!comparing) {
                // The size of the card from its description, or CONKER_TEST_CARD_MIB for a card run. An
                // unknown size (0) changes nothing. The game does not see the factor, only RT64's targets do.
                const char *test = getenv("CONKER_TEST_CARD_MIB");
                cardMiB = test ? atoll(test) : int64_t(app.device->getDescription().dedicatedVideoMemory >> 20);
                budgetMiB = Conker::cardBudgetMiB(cardMiB);
                chosenSupersample = factor;
                if (const std::string saved = pack.saved(); !saved.empty() || pack.savedSharp())
                    pack.choose(saved, pack.savedTextOnly(), 0, Conker::PackStartSeconds, pack.savedSharp());
                const int running = fitFactor(baseScale());
                if (running != factor) {
                    viewport.supersample = running;
                    app.userConfig.downsampleMultiplier = running;
                    app.userConfig.resolutionMultiplier = Conker::superScale(fixedScale ? fixedScale : 3, running,
                                                                             UserConfiguration::ResolutionMultiplierLimit);
                    app.updateUserConfig(true);
                }
            }
        }

        // The scale that supersampling multiplies (Conker::baseScale) in the window of the moment.
        int baseScale() {
            int w, h;
            SDL_GetWindowSizeInPixels(viewport.window, &w, &h);
            return Conker::baseScale(fixedScale, windowShape, viewport.windowScale(), w, h,
                                     UserConfiguration::ResolutionMultiplierLimit, lastScale);
        }

        // The scale that Auto gives in the window of the moment, for the text of the row Resolution, also while a fixed
        // resolution runs. It is the scale before supersampling, which can take a part of it (Conker::superScale).
        int autoScale() {
            int w, h, last = 0;
            SDL_GetWindowSizeInPixels(viewport.window, &w, &h);
            const int limit = UserConfiguration::ResolutionMultiplierLimit;
            const int scale = Conker::baseScale(0, windowShape, viewport.windowScale(), w, h, limit, last);
            return Conker::superScale(scale, viewport.supersample, limit) / viewport.supersample;
        }

        // What the targets of play may use: the memory budget of the card without the least part of a texture pack.
        int64_t playBudget() const { return budgetMiB < 0 ? budgetMiB : std::max<int64_t>(budgetMiB - pack.leastMiB(), 0); }

        // The supersampling factor that runs at this scale, the chosen one or a smaller one that fits the
        // card. Each change of the chosen or the running factor gets one log line.
        int fitFactor(int scale) {
            if (compare) return chosenSupersample;
            const int limit = UserConfiguration::ResolutionMultiplierLimit;
            const int samples = std::max(int(app.sharedQueueResources->renderTargetManager.multisampling.sampleCount), 1);
            const int running = Conker::fitSupersample(chosenSupersample, scale, limit, target, samples, playBudget());
            const int64_t need = Conker::scaleMemoryMiB(scale, running, limit, target, samples);
            const bool over = budgetMiB >= 0 && scale > 0 && need > playBudget();
            tooLittle = over;
            packTakes = pack.running() && scale > 0 &&
                (over ? need <= budgetMiB :
                        running < Conker::fitSupersample(chosenSupersample, scale, limit, target, samples, budgetMiB));
            if (scale > 0) {
                // The in-between pictures of the frame echo come on top. If they do not fit, the effect holds.
                const int64_t echo = graphics.interpolation ? Conker::echoMemoryMiB(scale, running, limit, target) : 0;
                const bool fits = budgetMiB < 0 || need + echo <= playBudget();
                app.sharedQueueResources->conkerEcho.limit(need + echo, playBudget());
                pack.limit(budgetMiB, fits ? need + echo : need);
            }
            const std::string beside = pack.running() ? " beside " + std::to_string(pack.leastMiB()) +
                                                        " MiB for the texture pack" : std::string();
            const int key = ((chosenSupersample * 8 + running) * 2 + int(over)) * 2 + int(packTakes);
            const bool quiet = running == chosenSupersample && !over;
            if (key == noted || (quiet && notedQuiet)) {
                noted = key;
                notedQuiet = quiet;
                return running;
            }
            noted = key;
            notedQuiet = quiet;
            if (over && chosenSupersample == 1)
                std::cerr << "RT64 card memory: supersampling is off, and play still needs about " << need
                          << " MiB of the " << playBudget() << " MiB that play may use" << beside << " (" << cardMiB
                          << " MiB card)\n";
            else if (quiet)
                std::cerr << "RT64 card memory: supersampling " << running << "x fits again\n";
            else if (over)
                std::cerr << "RT64 card memory: supersampling " << chosenSupersample << "x chosen, 1x runs, and 1x "
                          << "also needs about " << need << " MiB of the " << playBudget() << " MiB that play may use"
                          << beside << " (" << cardMiB << " MiB card)\n";
            else
                std::cerr << "RT64 card memory: supersampling " << chosenSupersample << "x chosen, " << running
                          << "x runs: about " << need << " MiB of the " << playBudget() << " MiB that play may use"
                          << beside << " (" << cardMiB << " MiB card)\n";
            return running;
        }

        // Supersampling at the scale of the moment, with the factor that fits the card.
        // force: RT64 makes its targets again also when nothing changed (a choice of the menu).
        void applySupersample(bool force) {
            const int scale = baseScale();
            const int factor = fitFactor(scale);
            const int m = Conker::superScale(scale, factor, UserConfiguration::ResolutionMultiplierLimit);
            if (!force && factor == viewport.supersample && (!m || m == app.userConfig.resolutionMultiplier)) return;
            viewport.supersample = factor;
            app.userConfig.downsampleMultiplier = factor;
            if (m) app.userConfig.resolutionMultiplier = m;
            app.updateUserConfig(true);
        }

        void drain() {
            auto start = Conker::Clock::now();
            LiveMouse::workload(mouse, *app.workloadQueue, app.state->workloadId);
            Conker::stall(start, "video", "drain-workload");
            start = Conker::Clock::now();
            LiveMouse::present(mouse, *app.presentQueue, app.state->presentId);
            Conker::stall(start, "video", "drain-present");
            start = Conker::Clock::now();
            LiveMouse::idle(mouse, app.workloadQueue->threadMutex);
            Conker::stall(start, "video", "drain-workload-idle");
            start = Conker::Clock::now();
            LiveMouse::idle(mouse, app.presentQueue->threadMutex);
            Conker::stall(start, "video", "drain-present-idle");
        }

        // RT64 stores the two console halfwords of each word in reverse order.
        void copyColor(Word address, const uint16_t *color, Word pixels) {
            if (pixels > Slot / 2 || (pixels & 1)) throw std::runtime_error("invalid screen size");
            for (Word i = 0; i < pixels; ++i)
                memcpy(memory.ram.data() + address + 2 * (i ^ 1), color + i, 2);
        }

        // Until the shader of a draw is compiled, RT64 uses its general shader, which can
        // round a pixel differently. The play test compares pictures of two runs, so hold
        // the render thread until every shader of this task is ready.
        void drawTask(const Word *h) {
            LiveMouse::submits(mouse, app);
            if (!getenv("CONKER_SAMPLE_TEST")) return drawGBI(app, memory, h, words);
            drain(); // A full queue would wait for the thread that we hold.
            Conker::Clock::time_point compiling, compiled;
            {
                std::lock_guard hold(app.sharedQueueResources->workloadMutex);
                drawGBI(app, memory, h, words);
                auto &shaders = *app.rasterShaderCache;
                compiling = Conker::Clock::now();
                while (shaders.shaderCount() < shaders.shaderHashes.size())
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                compiled = Conker::Clock::now();
            }
            Conker::stallSpan(compiling, compiled, "video", "shader-compile"); // after the lock
        }

        // The CPU wrote a framebuffer before this task, for example a fill at a level change. RT64 draws into its own
        // framebuffer and never reads RAM back, so take the CPU's bytes now, at native resolution, as
        // State::checkRDRAM would: seed the comparison with the bytes that RT64 has, then queue the changed pixels
        // as operations that run before the first draw of the task. Pixels that the task then leaves, such as the
        // columns outside the scissor, keep the CPU's bytes.
        void takeWrites(const std::vector<uint16_t> (&written)[2]) {
            Framebuffer *changed[2];
            size_t count = 0;
            auto *worker = app.framebufferGraphicsWorker.get();
            for (unsigned i = 0; i < 2; ++i) {
                const auto &pixels = written[i];
                if (pixels.empty()) continue;
                if (pixels.size() > Slot / 2 || (pixels.size() & 1)) throw std::runtime_error("invalid native write");
                const Word address = Slot * (i + 1);
                auto *ram = memory.ram.data() + address;
                Word first = 0;
                for (; first < pixels.size(); ++first) {
                    uint16_t value;
                    memcpy(&value, ram + 2 * (first ^ 1), 2);
                    if (value != pixels[first]) break;
                }
                if (first == pixels.size()) continue; // RT64 has these bytes already (scanout).
                auto *fb = app.state->framebufferManager.find(address);
                if (fb && fb->siz == G_IM_SIZ_16b && fb->width && fb->width * fb->height <= pixels.size()) {
                    FramebufferChangePool scratch;
                    RenderWorkerExecution execution(worker);
                    fb->nativeTarget.readBufferHistoryCount = 0;
                    fb->readChangeFromBytes(worker, scratch, Framebuffer::Type::Color, fb->lastWriteFmt, ram, 0,
                                            fb->height, app.shaderLibrary.get());
                    changed[count++] = fb;
                }
                copyColor(address, pixels.data(), pixels.size());
            }
            if (!count) return;
            auto &state = *app.state;
            auto &workload = app.workloadQueue->workloads[app.workloadQueue->writeCursor];
            {
                RenderWorkerExecution execution(worker);
                state.framebufferManager.uploadRAM(worker, changed, count, workload.fbChangePool, memory.ram.data(),
                                                   false, state.drawFbOperations, state.drawFbDiscards,
                                                   app.shaderLibrary.get());
            }
            for (size_t i = 0; i < count; ++i)
                changed[i]->RAMHash = XXH3_64bits(memory.ram.data() + changed[i]->addressStart, changed[i]->RAMBytes);
        }

        void draw(const Word *h, const Word *commands, const uint8_t *payload,
                  const uint16_t *colors[2], Word pixels, const ConkerSideList *side,
                  const std::vector<uint16_t> (&written)[2]) {
            validateTask(h, pixels);
            if (h[1] != task + 1) throw std::runtime_error("out-of-order native task");
            takeWrites(written);
            words.assign(commands, commands + h[2]);
            if (!graphics.interpolation && side && getenv("CONKER_MATRIX_LOG")) logMatrices(h[1], side);
            if (compare) compare->task(h, commands, payload);
            Conker::copyReversed(memory.ram.data() + Payload, payload, h[3]);
            if (fixedScale) {} // The player's resolution stays in any window.
            else if (!compare) applySupersample(false); // The window's scale, and the factor that fits.
            else if (target.height) {
                int w, h;
                SDL_GetWindowSizeInPixels(viewport.window, &w, &h);
                const int limit = UserConfiguration::ResolutionMultiplierLimit;
                const int m = Conker::superScale(Conker::multiplier(target, w, h, limit), app.userConfig.downsampleMultiplier, limit);
                if (m && m != app.userConfig.resolutionMultiplier) {
                    app.userConfig.resolutionMultiplier = m;
                    app.updateUserConfig(true);
                }
            }
            memory.mi = 0;
            auto &groups = app.state->rsp->conkerGroups;
            ConkerSideList metadata{};
            if (target.height && !side) throw std::runtime_error("missing widescreen side list");
            if (target.height || (graphics.interpolation && side && side->groups)) {
                metadata = *side;
                if (!graphics.interpolation) metadata.groups = nullptr;
                if (metadata.groups && side->restartIds) drain();
                groups.side = &metadata;
                groups.wide = target.height != 0;
                groups.list = memory.ram.data() + List;
            }
            if (metadata.groups) {
                if (sample.use_count() > 1) sample = std::make_shared<Conker::SampleTask>();
                sample->capture(groups, h, commands, payload, metadata);
                // A worker walks it for prepare during the endpoint walk.
                if (groups.record == &sample->loads) pair.early(sample);
            }
            else sample->failure = "no groups";
            drawTask(h);
            if (metadata.groups) sample->finish(groups);
            groups = {};
            task = h[1];
            bytes += 24 + 4 * h[2] + h[3];

            // State::updateScreen tests RAMHash against the last software result.
            for (unsigned i = 0; i < 2; ++i) {
                if (!colors[i]) continue;
                const Word address = Slot * (i + 1);
                copyColor(address, colors[i], pixels);
                if (auto *fb = app.state->framebufferManager.find(address))
                    fb->RAMHash = XXH3_64bits(memory.ram.data() + address, fb->RAMBytes);
            }
        }

        bool scanout(const VI &vi, const uint16_t *pixels, bool &grey) {
            const Word address = vi.fbAddress();
            auto *previous = memory.ram.data() + address;
            for (Word i = 0; i < 292 * 216; ++i) {
                uint16_t value;
                memcpy(&value, previous + 2 * (i ^ 1), 2);
                if (value == pixels[i]) continue;

                // The game greyed the whole frame (particle_drawGreyscaleScreen). RT64 greys its own
                // picture at the present (RenderTarget::conkerGrey), in place of the upload of the 1x pixels. The
                // RAM copy and its hash take the CPU's bytes, so that neither updateScreen nor the next task's
                // comparison (takeWrites) uploads them.
                auto *screenFb = app.state->framebufferManager.find(address);
                if (screenFb && screenFb->width == vi.width && screenFb->siz == vi.fbSiz() &&
                    Conker::greysFrame(previous, pixels, 292 * 216)) {
                    copyColor(address, pixels, 292 * 216);
                    screenFb->RAMHash = XXH3_64bits(memory.ram.data() + address, screenFb->RAMBytes);
                    grey = true;
                    return true;
                }

                // With renderToRAM off, RT64 has no previous native image for its
                // pixel comparison. Seed it only on a CPU write. Discard this change
                // mask so updateScreen applies just the CPU edits at native resolution.
                auto *fb = app.state->framebufferManager.find(address);
                if (fb && fb->width == vi.width && fb->siz == vi.fbSiz()) {
                    FramebufferChangePool scratch;
                    auto *worker = app.framebufferGraphicsWorker.get();
                    RenderWorkerExecution execution(worker);
                    fb->nativeTarget.readBufferHistoryCount = 0;
                    fb->readChangeFromBytes(worker, scratch, Framebuffer::Type::Color, fb->lastWriteFmt,
                                            previous, 0, fb->height, app.shaderLibrary.get());
                }
                copyColor(address, pixels, 292 * 216);
                return true;
            }
            return false;
        }

        void flushTask(bool latched = false) {
            if (!staged) return;
            const auto &t = *staged;
            if (trace && !latched)
                fprintf(stderr, "Conker unlatched submission=%llu\n", (unsigned long long)t.side.metadata.submission.number);
            const uint16_t *colors[2] = {t.color[0].empty() ? nullptr : t.color[0].data(),
                                         t.color[1].empty() ? nullptr : t.color[1].data()};
            draw(t.header.data(), t.commands.data(), t.payload.data(), colors,
                 std::max(t.color[0].size(), t.color[1].size()), &t.side.metadata, t.written);
            staged.reset();
        }

        void stage(std::shared_ptr<Task> next) {
            const auto flushing = Conker::Clock::now();
            if (staged || !next->side.metadata.submission.swap) {
                flushTask();
                previous->failure = "task gap";
                clock.reset();
            }
            staged = std::move(next);
            if (!staged->side.metadata.submission.swap) flushTask();
            Conker::stall(flushing, "video", "stage-flush");
        }

        void logPresent(const Conker::Presentation &p, bool cpuUpdate = false) {
            auto &queue = *app.presentQueue;
            if (!queue.conkerPresented) return;
            if (!queue.conkerShown) throw std::runtime_error("no color target for visible present");
            viewport.readPresented(*queue.conkerShown, capture);
            const bool black = std::all_of(capture.begin(), capture.end(), [](uint8_t b) { return b == 0; });
            const auto hash = (unsigned long long)XXH3_64bits(capture.data(), capture.size());
            if (cpuUpdate) {
                // The control can already have drawn the next task. Both
                // runs still scan out the field of the last changed latch.
                fprintf(stderr, "Conker cpu-update after-field=%u gpu=%016llx black=%d\n", field, hash, black);
            } else {
                fprintf(stderr, "Conker present task=%u weight=%.8f scratch=%d gpu=%016llx black=%d\n",
                        p.task, p.weight, p.scratch, hash, black);
            }
        }

        // The late look: the counts of the mouse in a picture without the turn, and the time after its present.
        void logLate(float weight, int shown) {
            const auto &a = previous->look, &b = sample->look;
            fprintf(stderr, "LATE show task=%u weight=%.6f at=%lld shown=%d on=%d from=%lld to=%lld pitch=%.3f,%.3f hold=%s sticks=%.3f,%.3f\n", task, weight,
                    (long long)Clock::now().time_since_epoch().count(), shown, b.on, (long long)a.total[0], (long long)b.total[0],
                    a.pitch, b.pitch, previous->failure ? previous->failure : "-", a.stick[0], b.stick[0]);
        }

        // The row "Fast camera response" can turn the late look on or off between two pictures of the game. On
        // starts without the times of an earlier part of play. Off leaves what a session without the late look has.
        void takeLate() {
            const double now = LiveMouse::late();
            if (now == late) return;
            late = now;
            lateAhead = newAhead();
            lateAge = {};
            lateMouse = {};
            lateTurns.clear();
            pair.late = {};
            pair.lead = Conker::SamplePair::Lead;
            std::cerr << "RT64 fast camera response: " << (late > 0 ? "on" : "off") << "\n";
        }

        // Gives the clock the measured refreshes, and returns the rate to count with: 144 for a display of 143.856 Hz that
        // Windows calls 143 Hz.
        unsigned measureRefresh(unsigned hz, Clock::time_point now) {
            if (hz != reportedHz) reportedHz = hz, measuredHz = 0, loggedHz = 0;
            const auto refreshes = refreshWatch.now(hz, refreshStep(measuredHz ? measuredHz : hz, unsigned(rate)), Clock::now());
            clock.display(refreshes);
            const double exact = refreshes.period > 0 ? 1e9 / refreshes.period : 0;
            if (exact > 0) {
                // A rate near the middle between two whole ones keeps its first whole rate.
                if (!measuredHz || std::abs(exact - measuredHz) > .6) measuredHz = unsigned(std::lround(exact));
                if (std::abs(exact - loggedHz) > .1) {
                    loggedHz = exact;
                    fprintf(stderr, "RT64 display timing: measured %.3f Hz, reported %u Hz\n", exact, hz);
                }
                if (lateLog && now - refreshLogged >= std::chrono::seconds(1)) {
                    refreshLogged = now;
                    fprintf(stderr, "LATE refresh at=%lld index=%lld period=%.1f lead=%.2f\n", (long long)refreshes.at.time_since_epoch().count(),
                            (long long)refreshes.index, refreshes.period, refreshes.lead);
                }
            }
            else if (loggedHz > 0) {
                loggedHz = 0;
                fprintf(stderr, "RT64 display timing: no measurement, the pictures follow %u Hz\n", measuredHz);
            }
            return measuredHz ? measuredHz : hz;
        }

        Conker::Presentation interpolate(const VI &vi, const Word *h, const Task *current,
                                        bool cpu, Clock::time_point now) {
            Conker::Presentation endpoint{};
            endpoint.task = task;
            endpoint.trace = trace && vi.visible();
            if (!h) {
                // A repeated VI extends this picture. Keep feeding updateScreen
                // for VI history and CPU writes, but don't replay the endpoint.
                endpoint.skip = !cpu;
                if (cpu) previous->failure = "CPU edit on repeated field";
                return endpoint;
            }
            const char *cut = nullptr;
            if (!vi.visible()) cut = "black";
            else if (!current || current->address != vi.fbAddress() || h[7] != task) cut = "missing swap";
            else if (cpu) cut = "CPU edit";
            else if (current->side.metadata.submission.paused) cut = "pause";
            else if (sample->failure) cut = sample->failure;
            const bool keep = !cut;
            if (keep && !current->matched) cut = current->hold.empty() ? "no matches" : current->hold.c_str();
            if (!cut) cut = previous->failure;
            int width, height;
            SDL_GetWindowSizeInPixels(viewport.window, &width, &height);
            unsigned hz;
            {
                auto &shared = *app.sharedQueueResources;
                std::lock_guard lock(shared.configurationMutex);
                hz = shared.swapChainRate;
            }
            hz = measureRefresh(hz, now);
            auto &queue = *app.presentQueue;
            auto &run = queue.conkerRun;
            takeLate();
            const bool whole = late > 0 && mouse && mouse->held() && sample->look.on;
            lateStep = std::chrono::nanoseconds(1'000'000'000ll * refreshStep(hz, unsigned(rate)) / (hz ? hz : 60));
            lateSpan = {whole, &lateAhead.needs};
            unsigned lateIndex = 0;
            lateTurns.clear();
            Clock::duration firstWalk{};
            if (late > 0) {
                lateAhead.most = pair.workers();
                pair.lead = lateAhead.lead;
                pair.late = !whole ? decltype(pair.late){} : [this](float weight, bool held) {
                    if (const auto known = lateTurns.find(weight); known != lateTurns.end()) return known->second;
                    const auto now = Clock::now();
                    long long counts[2];
                    mouse->now(counts);
                    lateMouse.put(now, counts);
                    const auto due = lateSpan.start + std::chrono::duration_cast<Clock::duration>(lateSpan.length * double(weight));
                    const auto moment = lateAge.at(due, now, lateStep);
                    double shown[2], stick[2];
                    lateMouse.at(moment, shown);
                    {
                        std::lock_guard lock(stickMutex);
                        liveStick.at(moment, stick);
                    }
                    auto turn = Conker::lateTurn(held ? sample->look : previous->look, sample->look, weight, shown, stick, late);
                    if (lateFixed) turn.yaw = lateFixed; // for pictures of the edge
                    lateTurns[weight] = turn;
                    if (lateLog)
                        fprintf(stderr, "LATE turn task=%u weight=%.6f at=%lld x=%.2f yaw=%.4f pitch=%.4f stick=%.3f age=%.2f lead=%u\n", task, weight,
                                (long long)now.time_since_epoch().count(), shown[0], turn.yaw, turn.pitch, stick[0],
                                std::chrono::duration<double, std::milli>(lateAge.age).count(), lateAhead.lead);
                    return turn;
                };
            }
            const auto paced = Conker::pace(clock, h[1], hz, unsigned(rate), width, height, now, cut, task,
                trace, [] { return Clock::now(); },
                [&](unsigned tick, unsigned span) -> const char * {
                    run = {};
                    const auto preparing = Clock::now();
                    const char *failed = tick < span && !pair.prepare(*previous, *sample) ? pair.failure : nullptr;
                    Conker::stall(preparing, "video", "prepare");
                    return failed;
                },
                [&](unsigned first, unsigned span, unsigned step) {
                    pair.schedule(sample, first, span, *app.state, step);
                },
                [&](const Conker::Presentation &p, unsigned tick) -> const char * {
                    const auto sampling = Clock::now();
                    const bool earlier = std::exchange(run.shown, false); // the flag stays for the interval, but here only this picture counts
                    LiveMouse::submits(mouse, app); // It submits one task and one picture.
                    const auto walks = Clock::now();
                    if (!pair.submit(*app.state, vi, p, tick)) return pair.failure;
                    const auto walkEnd = Clock::now();
                    if (firstWalk == Clock::duration{}) firstWalk = walkEnd - now;
                    Conker::stall(sampling, "video", "sample");
                    // One scratch target set. Its next writer waits for the
                    // present fence. The scheduler can enqueue more fields.
                    const auto waiting = Clock::now();
                    LiveMouse::present(mouse, queue, app.state->presentId);
                    Conker::stall(waiting, "video", "sample-present-wait");
                    const bool shown = run.shown, inTime = slowScene.took(run, earlier, whole && p.weight == Conker::LateEnd);
                    if (whole && lateAhead.add(lateIndex++, inTime, walks, walkEnd, p.due, Clock::now(), lateStep, pair.ahead, pair.waited)) {
                        pair.lead = lateAhead.lead;
                        if (lateLog) {
                            const auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
                            fprintf(stderr, "LATE ahead lead=%u task=%u here=%.2f wait=%.2f took=%.2f refresh=%.2f rest=%.1f\n", lateAhead.lead, task,
                                    ms(lateAhead.here), ms(lateAhead.wait), ms(pair.ahead == Clock::duration{} ? walkEnd - walks : pair.ahead),
                                    ms(lateStep), ms(lateAhead.rest) / 1000);
                        }
                    }
                    if (lateLog) logLate(p.weight, shown);
                    if (trace) logPresent(p);
                    inBetween++;
                    if (!run.resized) return nullptr;
                    clock.reset();
                    return "resize";
                }, whole ? &lateSpan : nullptr, showLate ? &slowScene : nullptr);
            if (lateLog && !paced.cut) {
                // ms after the latch: the time when the first picture is due, and the time when its work on the processor was done.
                const auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
                fprintf(stderr, "LATE place task=%u at=%lld shift=%.2f due=%.2f walked=%.2f\n", task, (long long)now.time_since_epoch().count(),
                        ms(paced.interval.shift), ms(paced.interval.due(paced.interval.first) - now), ms(firstWalk));
            }
            // Every k-th display tick for the frame rate setting (ADR 0023). A new display rate cuts. The
            // line names the step that pace used, so each play log shows the k of the run.
            if (int64_t(hz) != rateHz) {
                rateHz = hz;
                std::cerr << Conker::frameRateLine(paced) << "\n";
            }
            cut = paced.cut;
            if (!cut) {
                endpoint.skip = run.skipEndpoint(paced.tick, paced.interval.span);
                if (whole && paced.tick == paced.interval.span) endpoint.skip = run.shown && !run.resized;
                if (lateLog && !endpoint.skip) logLate(1, true); // it reaches the screen after this
                endpoint.due = paced.interval.due(paced.interval.span);
            }
            pair.drop();
            if (trace && pair.workers())
                fprintf(stderr, "Conker workers task=%u uploads=%u fallbacks=%u early=%u\n", task, pair.uploads,
                        pair.fallbacks, pair.earlyWalks);
            if (cut) {
                const char *reason = current && !keep && !current->hold.empty() ? current->hold.c_str() : cut;
                fprintf(stderr, "Conker hold task=%u reason=%s detail=%s\n", task, reason, cut);
            }
            if (keep) std::swap(previous, sample);
            else previous->failure = "previous picture held";
            return endpoint;
        }

        // The menu's rows that RT64 takes at once, on the video thread when the menu has closed:
        // multisampling, supersampling, and the frame rate, which matters only with interpolation. A new rate starts a
        // new interval, as a new display rate does, and the next picture logs its frame rate line again. True after a
        // new sample count: the in-between pictures of the present thread start again only at the next picture, so the
        // menu does not show the last picture again.
        bool live(const Options &options) {
            bool discarded = false;
            // The texture pack first: its part of the card changes what the rows below can use.
            const bool repacked = !compare && pack.differs(options.texturePack, options.packTextOnly, options.packAgain, options.sharpText);
            if (repacked)
                pack.choose(options.texturePack, options.packTextOnly, options.packAgain, Conker::PackOpenSeconds, options.sharpText);
            const int current = int(app.sharedQueueResources->renderTargetManager.multisampling.sampleCount);
            const int samples = Conker::menuSamples(compare != nullptr, current, options.msaa, sampleCounts);
            // More samples that do not fit at the scale that the targets have get a smaller scale in the
            // same step (resampleTargets with scaleTo), so the new count is never made at the larger scale.
            std::optional<Conker::ScaleTo> scaleTo;
            int smaller = 0;
            if (samples > 0 && !compare) {
                const int scale = baseScale();
                const int limit = UserConfiguration::ResolutionMultiplierLimit;
                const auto now = app.sharedQueueResources->resolutionScale;
                const int live = int(std::lround(now.y));
                const int m = Conker::multiplierBeforeSamples(live, chosenSupersample, viewport.supersample, scale, limit, target,
                                                              current, samples, playBudget());
                if (m < live) {
                    smaller = Conker::factorBeforeSamples(chosenSupersample, viewport.supersample, scale, limit, target,
                                                          current, samples, playBudget());
                    scaleTo = Conker::ScaleTo{hlslpp::float2(target.height ? Conker::wideScaleX(target, m, smaller) : float(m), float(m)),
                                              now, uint32_t(smaller)};
                }
                // The texture pack makes room first. After a refusal, applySupersample below gives the room back.
                if (samples > current && m > 0) {
                    const int factor = scaleTo ? smaller : viewport.supersample;
                    pack.limit(budgetMiB, Conker::playMemoryMiB(Conker::wideColumns(target, m, factor), 216 * int64_t(m), samples));
                }
            }
            if (samples > 0) {
                // resampleTargets keeps every color picture in a target with the new count. The menu
                // holds the game, and updateMultisampling waits until RT64 is idle. updateUserConfig(true) then also
                // discards the scratch targets, the tile copies and the in-between pictures at the next picture, as a
                // new scale does.
                const auto before = app.userConfig.antialiasing;
                auto &shared = *app.sharedQueueResources;
                const bool changed = Conker::resampleTargets(app.workloadGraphicsWorker.get(), app.shaderLibrary.get(),
                                                             shared.framebufferManager, shared.renderTargetManager,
                                                             shared.workloadMutex, [&](bool next) {
                    app.userConfig.antialiasing = next ? Conker::antialiasing(samples) : before;
                    app.updateMultisampling();
                }, scaleTo ? &*scaleTo : nullptr);
                if (changed && scaleTo)
                    std::cerr << "RT64 card memory: supersampling " << smaller << "x with multisampling " << samples << "x\n";
                if (changed) {
                    app.updateUserConfig(true);
                    discarded = true;
                    std::cerr << "RT64 multisampling setting: " << samples << "x\n";
                }
                else {
                    std::cerr << "RT64 multisampling setting refused: " << samples << "x, the old count stays\n";
                    refusedMsaa = current >= 8 ? 3 : current >= 4 ? 2 : current >= 2 ? 1 : 0;
                }
            }
            const int factor = Conker::menuSupersample(compare != nullptr, chosenSupersample, options.supersampling);
            if (factor > 0) chosenSupersample = factor;
            // As at the start, then the player's resolution or the scale of the window, as
            // draw() finds it, with the factor that fits the card. A new sample count can change that
            // factor too. RT64 makes its targets again at the next picture, also when the scale stays equal at the
            // limit and only the factor changes.
            if (factor > 0 || repacked || (samples > 0 && !compare)) applySupersample(factor > 0);
            if (factor > 0) std::cerr << "RT64 supersampling setting: " << factor << "x\n";
            const int chosen = Conker::menuRate(compare != nullptr, graphics.interpolation, rate,
                                                options.frameRateMatch, options.frameRate, GameMenu::everyRefresh());
            if (chosen < 0) return discarded;
            rate = chosen;
            clock.reset();
            rateHz = -1;
            std::cerr << "RT64 frame rate setting: " << (rate ? std::to_string(rate) : std::string("display")) << "\n";
            return discarded;
        }

        void retrace(const Word *regs, const uint16_t *pixels, const Word *h, Clock::time_point now = {}) {
            // A paced field waits in the queue by design: about 70 ms in a replay, at most 108 ms. A latch
            // 150 ms or more after the game's copy is late.
            if (now != Clock::time_point{}) Conker::stall(now, "video", "latch", 150);
            Conker::stallField();
            const auto current = staged;
            const auto walking = Clock::now();
            if (h) flushTask(true);
            Conker::stall(walking, "video", "endpoint-walk");
            std::copy_n(regs, 14, memory.regs.begin() + 8);
            const VI vi = app.core.decodeVI();
            const Word address = vi.fbAddress();
            if ((address != Slot && address != 2 * Slot) || vi.width != 292 || vi.fbSize().y != 216 ||
                vi.visible() != (pixels != nullptr)) throw std::runtime_error("invalid native VI");
            bool grey = false;
            const bool cpu = pixels && scanout(vi, pixels, grey);
            Conker::Presentation endpoint{};
            if (graphics.interpolation || (trace && !compare)) {
                if (graphics.interpolation) {
                    endpoint = interpolate(vi, h, current.get(), cpu, now);
                    if (h) {
                        lastLatch = Clock::now();
                        if (firstLatch == Clock::time_point{}) firstLatch = lastLatch;
                        endpoints += !endpoint.skip;
                    }
                }
                else if (pixels && (h || cpu)) {
                    endpoint.task = task;
                    endpoint.trace = true;
                }
                if (trace && h) {
                    fprintf(stderr, "Conker latch task=%u submission=%llu visible=%d\n", task,
                            current ? (unsigned long long)current->side.metadata.submission.number : 0ULL, vi.visible());
                }
                auto &queue = *app.presentQueue;
                queue.presents[queue.writeCursor].conker = endpoint;
            }
            app.presentQueue->presents[app.presentQueue->writeCursor].conker.grey = grey;
            const auto before = app.state->presentId;
            const auto updating = Clock::now();
            LiveMouse::submits(mouse, app);
            app.updateScreen();
            Conker::stall(updating, "video", "update-screen");
            if (endpoint.trace && app.state->presentId != before) {
                LiveMouse::present(mouse, *app.presentQueue, app.state->presentId);
                logPresent(endpoint, !h && cpu);
            }
            if (!h) return; // A repeated field extends the current picture.
            field = h[1];
            shown++;
            if (getenv("CONKER_LIVE_TRACE"))
                std::cerr << "field=" << field << " task=" << task << " address=" << std::hex << address << std::dec << "\n";
            if (compare) {
                const CompareInfo info{field, h[2], h[3], h[4], h[5], h[6], h[7], h[8], h[9], h[10], h[11]};
                if (info.task != task || info.address != address) throw std::runtime_error("stale RT64 comparison");
                // Inspect the same target as the control after the present queue releases it.
                drain();
                // Before the first task the picture comes from the CPU, and RT64 uploads it at its native size.
                const unsigned size = task ? scale : 1;
                bool missing = pixels && !viewport.capture(address, info.width, info.height, size, capture);
                compare->compare(info, pixels, capture, missing);
            }
        }
    };
    using Renderer = RendererOf<Application>;

    // The original path borrows a single frozen call until submit returns.
    // Display pacing uses owned copies so only the video thread waits for ticks.
    // Nothing destroys these two. On Windows _exit runs the destructors of this DLL, and the one of a running thread would
    // abort and lose the exit status. On Linux a child process that calls exit() would stop there or wait forever.
    std::thread &video = *new std::thread;
    std::condition_variable &changed = *new std::condition_variable;
    std::mutex mutex;
    std::function<void(Renderer &)> pending;
    std::deque<std::function<void(Renderer &)>> copies;
    bool paced = false;
    bool ready = false, done = false;

#ifndef _WIN32
    // A library can call exit(): Xlib does when the desktop is gone. exit() then destroys objects that the other threads
    // still use. This handler runs first and ends the game as after an error of the renderer. A child process has the
    // handler too, but not the number of the game's process.
    std::atomic<pid_t> running{0};
    void endAtExit() {
        if (running == getpid()) Conker::stop("the desktop closed the connection to the game");
    }

    // The graphics driver can add an exit handler during play. That one runs before endAtExit and can wait forever. Xlib
    // calls this function before exit(). SDL loads Xlib itself, and with Wayland there is none.
    int endWithoutDesktop(void *) {
        endAtExit();
        return 0;
    }
    void watchDesktop() {
        void *const x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
        using Handler = int (*)(void *);
        const auto set = x11 ? reinterpret_cast<Handler (*)(Handler)>(dlsym(x11, "XSetIOErrorHandler")) : nullptr;
        if (set) set(endWithoutDesktop);
    }
#endif

    // Tells the launcher and the game thread that the renderer runs. The video thread holds the mutex. After this the
    // launcher waits without a time limit.
    void publishReady(int launcher, const std::string &started) {
#ifndef _WIN32
        std::atexit(endAtExit); // Again, because the last handler runs first: before those of the graphics driver.
        watchDesktop();
#endif
        if (launcher >= 0 && write(launcher, started.data(), started.size()) != ssize_t(started.size()))
            throw std::runtime_error("signaling RT64 startup");
        ready = true;
        changed.notify_one();
    }

    void submit(std::function<void(Renderer &)> call) {
        const auto start = Conker::Clock::now();
        {
            std::unique_lock lock(mutex);
            pending = std::move(call);
            changed.notify_one();
            changed.wait(lock, [] { return !pending; });
        }
        Conker::stall(start, "game", "renderer-call");
    }

    void enqueue(std::function<void(Renderer &)> call) {
        const auto start = Conker::Clock::now();
        {
            std::unique_lock lock(mutex);
            changed.wait(lock, [] { return copies.size() < 8; });
            copies.push_back(std::move(call));
            changed.notify_one();
        }
        Conker::stall(start, "game", "renderer-queue-full");
    }

    void run(bool comparing, ConkerGraphics graphics, int *aspect) try {
        Conker::reportThreadErrors();
#ifdef _WIN32
        const int launcher = launcherFD("CONKER_READY_FD");
        pollfd recording{launcherFD("CONKER_RECORDING_FD"), POLLIN, 0};
#endif
        // Keep SIGTERM effective in direct runs (including hidden replays) too.
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
#ifdef _WIN32
        // Draw at the display's real pixels. Windows then also scales the window size, not the picture.
        SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "1");
#endif
        checkSDL(SDL_Init(SDL_INIT_VIDEO));
        Uint32 flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
        if (comparing || getenv("CONKER_SAMPLE_TEST")) flags |= SDL_WINDOW_HIDDEN;
        else if (getenv("CONKER_FULLSCREEN") && !strcmp(getenv("CONKER_FULLSCREEN"), "1"))
            flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
        std::optional<WindowMonitor> monitor; // The hidden window of a comparison has none.
        if (!(flags & SDL_WINDOW_HIDDEN)) monitor.emplace();
        auto *window = openWindow(rt64WindowTitle(getenv("CONKER_PLAY_MODE")), graphics.widescreen ? 1152 : comparing ? 876 : 864, 648, flags,
                                  monitor ? monitor->place() : SDL_WINDOWPOS_CENTERED);
        if (monitor) monitor->pass(window);
        PrivateCore memory(window);
        Application app(memory.core, configuration());
        Conker::session(app, [&] {
            WideAspect target{};
            // Publish once through the ready handshake. Resizing must never change gameplay.
            if (graphics.widescreen) {
                int width = 0, height = 0;
                for (;;) {
                    SDL_GetWindowSizeInPixels(window, &width, &height);
                    if (width > 0 && height > 0) break;
                    try {
                        pumpEvents(window);
                    } catch (const Quit &) {
                        throw std::runtime_error("window closed before first drawable");
                    }
                    SDL_Delay(16);
                }
                // A movie's replay keeps the recorded view in any window.
                target = graphics.aspect[0] ? wide_stored(graphics.aspect[0], graphics.aspect[1])
                                            : wide_target(width, height);
                aspect[0] = target.width;
                aspect[1] = target.height;
                if (wide_scale(target) == 1.0f) target = {};
            }
#ifndef _WIN32
            // Also here, after the graphics driver set its handlers: the renderer opens the saved texture pack, and that looks
            // at the events of the window for up to 10 seconds.
            std::atexit(endAtExit);
#endif
            Renderer renderer(memory, app, window, comparing, graphics, target);
            if (!comparing) {
                // Before the ready byte, so the launcher starts N64 mode. RT64 for play has only Vulkan devices.
                const VkPhysicalDeviceProperties *properties = nullptr;
                vmaGetPhysicalDeviceProperties(static_cast<plume::VulkanDevice *>(app.device.get())->allocator, &properties);
                if (Conker::refuseDevice(properties->deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU, getenv("VK_DRIVER_FILES"),
                                         getenv("VK_ICD_FILENAMES")))
                    throw std::runtime_error("no graphics card was found, only a software driver");
            }
            // Other threads make the pipelines of the main shader. A driver that refuses one ends the process, and
            // before the ready byte the launcher then starts N64 mode.
            app.rasterShaderCache->shaderUber->waitForPipelineCreation();
            std::cerr << "RT64 pipelines ready\n";
#ifndef _WIN32
            const char *fd = getenv("CONKER_READY_FD");
            int launcher = fd ? atoi(fd) : -1;
            const char *record = getenv("CONKER_RECORDING_FD");
            pollfd recording{record ? atoi(record) : -1, POLLIN, 0};
#endif
            std::unique_lock lock(mutex);
            // Wide play also reports its view, which a recording stores.
            std::string started = "1";
            if (graphics.widescreen) started.append(reinterpret_cast<const char *>(aspect), 2 * sizeof(int));
            publishReady(launcher, started);
            bool closing = false;
#ifdef _WIN32
            if (graphics.interpolation && !(flags & SDL_WINDOW_HIDDEN)) refreshWatch.start(renderWindow(window));
#endif
            LiveMouse mouse(window);
            renderer.mouse = &mouse;
            LiveMenu menu(app, window);
            menu.onClose([&] { if (monitor) monitor->keep(window); });
            menu.onMouse(mouse);
            renderer.sampleCounts = Conker::sampleCounts(app.device.get(), app.shaderLibrary->usesHDR);
            menu.onLive([&renderer, &menu](const Options &options) {
                const bool discarded = renderer.live(options);
                // A refused sample count: the menu and the saved file take the count that stays.
                if (renderer.refusedMsaa >= 0) menu.restore(&Options::msaa, renderer.refusedMsaa);
                renderer.refusedMsaa = -1;
                return discarded;
            });
            menu.setSampleCounts(renderer.sampleCounts);
            menu.onOpen([&renderer, &menu] {
                auto packs = renderer.pack.list();
                const auto convert = renderer.pack.toConvert();
                packs.insert(packs.end(), convert.begin(), convert.end());
                menu.setPacks(std::move(packs), renderer.pack.problem(), convert);
            });
            while (!done || !copies.empty()) {
                changed.wait_for(lock, mouse.held() ? LiveMouse::Pass : std::chrono::milliseconds(16), [] { return pending || done || !copies.empty(); });
                if (!copies.empty()) {
                    auto call = std::move(copies.front());
                    copies.pop_front();
                    changed.notify_one();
                    lock.unlock();
                    call(renderer);
                    lock.lock();
                }
                if (pending) {
                    pending(renderer);
                    pending = {};
                    changed.notify_one();
                }
                if (renderer.pack.arrived()) { // A converted texture pack goes on, also during play.
                    renderer.drain();
                    mouse.release(); // The load can take long. The next pass takes the mouse back.
                    renderer.pack.arrive();
                    renderer.applySupersample(false);
                }
                menu.setPackNote([&renderer](const Options &shown) {
                    return renderer.pack.line(shown.texturePack, shown.packTextOnly, shown.packAgain);
                });
                try {
                    menu.gamePictures(renderer.shown);
                    menu.setSupersample(renderer.chosenSupersample, renderer.viewport.supersample, renderer.tooLittle,
                                         renderer.packTakes);
                    menu.setAutoScale(renderer.autoScale());
                    menu.pass(copies.empty());
                    if (monitor) monitor->pass(window);
                } catch (const Quit &) {
                    if (monitor) monitor->keep(window);
                    // The launcher closes a recording at the next pad boundary.
                    if (launcher < 0) throw std::runtime_error("window closed");
                    if (!closing && write(launcher, "Q", 1) != 1) throw std::runtime_error("signaling window close");
                    closing = true;
                }
                if (recording.fd >= 0 && poll(&recording, 1, 0) > 0) {
                    SDL_SetWindowTitle(window, rt64WindowTitle(nullptr));
                    recording.fd = -1;
                }
            }
            renderer.flushTask();
            renderer.drain();
            if (renderer.compare) renderer.compare->finish();
            renderer.pack.report();
            if (const std::string totals = menu.fpsTotals(); !totals.empty()) std::cerr << totals << "\n";
            std::cerr << "RT64 complete tasks=" << renderer.task << " presentations=" << renderer.shown
                      << " field=" << renderer.field << " feed=gbi task_bytes=" << renderer.bytes << "\n";
            if (renderer.graphics.interpolation) {
                // Queued for the display: the present thread can still skip an in-between picture that expired.
                const double seconds = std::chrono::duration<double>(renderer.lastLatch - renderer.firstLatch).count();
                std::cerr << "RT64 interpolation pictures: in-between=" << renderer.inBetween
                          << " endpoints=" << renderer.endpoints << " seconds=" << seconds << "\n";
            }
            // The viewport releases its Vulkan readback buffer here, before session ends app.
        });
        if (monitor) monitor->keep(window);
        SDL_DestroyWindow(window);
        SDL_Quit();
    } catch (...) {
        // The launcher falls back only if it never received the ready byte.
        Conker::stopOnError();
    }
}

#ifdef _WIN32
const char *conker_gpu_interface() {
    return CONKER_GPU_INTERFACE;
}
#endif

int conker_gpu_group_log() {
    const char *value = getenv("CONKER_GROUP_LOG");
    return value && !strcmp(value, "1");
}

int conker_gpu_start(int compare, ConkerGraphics graphics, int aspect[2]) {
    if (compare && !getenv("CONKER_LIVE_COMPARE")) {
        std::cerr << "RT64 replay needs a comparison directory\n";
        return 0;
    }
    Conker::stallStart();
    std::unique_lock lock(mutex);
    paced = graphics.interpolation;
#ifndef _WIN32
    running = getpid();
    std::atexit(endAtExit); // Before the thread: this wait for `ready` would hang an exit() too.
#endif
    video = std::thread(run, compare != 0, graphics, aspect);
    changed.wait(lock, [] { return ready; });
    return 1;
}

// The late look.
void conker_gpu_stick(const double turned[2], int ticks, unsigned long long read) {
    if (!(LiveMouse::most() > 0)) return; // also while the row is off, because it can turn on at any time
    const auto now = Clock::now();
    std::lock_guard lock(stickMutex);
    static const bool log = getenv("CONKER_LATE_LOG") != nullptr;
    if (log && (turned[0] != liveStick.goal[0] || turned[1] != liveStick.goal[1]))
        fprintf(stderr, "LATE stick at=%lld read=%llu right=%.3f\n", (long long)now.time_since_epoch().count(), read, turned[0]);
    liveStick.set(turned, ticks, now);
}

// Only the game thread calls these two, write first. The next task takes the writes.
static std::vector<uint16_t> written[2];

void conker_gpu_write(Word address, const uint16_t *pixels, Word count) {
    if (address == Slot || address == 2 * Slot) written[address / Slot - 1].assign(pixels, pixels + count);
}

void conker_gpu_task(const Word *h, const Word *commands, const uint8_t *payload, const uint16_t *colors[2],
                     Word pixels, const ConkerSideList *side) {
    if (paced) {
        auto copy = std::make_shared<Task>(h, commands, payload, colors, pixels, side);
        for (unsigned i = 0; i < 2; ++i) copy->written[i].swap(written[i]);
        enqueue([copy](Renderer &renderer) { renderer.stage(copy); });
    }
    else submit([=](Renderer &renderer) { renderer.draw(h, commands, payload, colors, pixels, side, written); });
    for (auto &pixels : written) pixels.clear();
}

void conker_gpu_vi(const Word *regs, const uint16_t *pixels, const Word *h) {
    if (paced) {
        auto copy = std::make_shared<Field>(regs, pixels, h);
        enqueue([copy](Renderer &renderer) {
            renderer.retrace(copy->regs.data(), copy->color.empty() ? nullptr : copy->color.data(),
                             copy->header[0] ? copy->header.data() : nullptr, copy->time);
        });
        return;
    }
    submit([=](Renderer &renderer) { renderer.retrace(regs, pixels, h); });
}

void conker_gpu_mouse(int movement[2], int playing) {
    LiveMouse::take(movement, playing != 0);
}

void conker_gpu_end() {
    {
        std::lock_guard lock(mutex);
        done = true;
        changed.notify_one();
    }
    video.join();
#ifndef _WIN32
    running = 0; // main() returns now, and its status stays.
#endif
}
