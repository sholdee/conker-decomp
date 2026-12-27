// The local GBI for Conker. MIT license, see port/rt64/LICENSE.rt64.
#include "rt64_conker_sample.h"
#include "gbi/rt64_gbi_conker.h"
#include "rt64_conker_echo.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <chrono>
#include <thread>
#include <unordered_map>

#include "xxHash/xxh3.h"

namespace RT64::Conker {
    constexpr uint32_t List = 0x450000, Payload = 0x500000;
    // The longest wait of prepare for an early walk that has started: about two walks of the heaviest scene.
    constexpr auto EarlyWait = std::chrono::milliseconds(20);
    // The late look: the longest wait for a walk that a worker began.
    constexpr auto LateWait = std::chrono::milliseconds(8);
    using Matrix = hlslpp::float4x4;

    void SampleTask::capture(Groups &active, const uint32_t *h, const uint32_t *commands,
                             const uint8_t *bytes, const ConkerSideList &side) try {
        static std::atomic<uint64_t> captures{0}; // the video thread captures, but a test or a tool may use more
        serial = ++captures;
        active.record = nullptr;
        failure = "incomplete task";
        loads.clear();
        if (h[2] < 4 || (h[2] & 1) || h[2] > (Payload - List)/4 || h[3] > 0x300000 ||
            commands[h[2]-4] >> 24 != 0xe9 || commands[h[2]-2] >> 24 != 0xdf ||
            !side.matrixCount || !side.matrices || !side.groups || !side.submission.swap || side.restartIds) {
            failure = "unsupported task";
            return;
        }
        size_t count = 0;
        bool moving = false;
        for (unsigned i = 0; i < side.matrixCount; i++) moving |= side.groups[i].id != 0;
        if (!moving) {
            failure = "no moving groups";
            return;
        }
        for (unsigned i = 0; i < h[2]-4; i += 2) {
            const unsigned op = commands[i] >> 24;
            if (op == 1) count++;
        }
        // Conker echo: the reads that an in-between picture can do itself (feedback.h). The write of the copy is left out.
        words.assign(commands, commands + h[2]);
        if (!takeFeedback(words, h[2]-4, echo)) {
            failure = "sync or framebuffer texture";
            return;
        }
        data = h[5];
        layout = side.submission.layout;
        wide = active.wide;
        anchors.clear();
        if (wide && side.anchorCount) anchors.assign(side.anchors, side.anchors + side.anchorCount);
        payload.assign(bytes, bytes + h[3]);
        matrices.assign(side.matrices, side.matrices + side.matrixCount);
        groups.assign(side.groups, side.groups + side.matrixCount);
        for (auto &group : groups) group.reason = nullptr;
        sprites.assign(side.sprites, side.sprites + (side.sprites ? side.spriteCount : 0));
        std::copy(std::begin(side.spriteViews), std::end(side.spriteViews), spriteViews);
        points.capture(side, words, payload, Payload);
        slides.assign(side.slides, side.slides + (side.slides ? side.slideCount : 0));
        // A list that does not fit the packet moves nothing.
        for (const auto &s : slides) {
            if (s.index < words.size()/2 && words[2*s.index] >> 24 == 0xf2) continue;
            slides.clear();
            break;
        }
        look = side.submission.look;
        // The live walk must never allocate for the observer.
        loads.resize(count);
        active.record = &loads;
    }
    catch (const std::bad_alloc &) {
        failure = "capture allocation";
    }

    void SampleTask::finish(const Groups &active) {
        if (active.record != &loads) return;
        failure = active.failure;
        if (!failure && active.cursor != matrices.size()) failure = "missing matrix";
        if (!failure && active.load != loads.size()) failure = "missing vertex load";
    }

    // RT64 sees the sky as a single projection. Step 4 already proved
    // rotation * lens against the fixed load. Restore those components
    // in the private frame so the short arc applies only to the rotation.
    static bool splitSky(const SampleTask &input, DrawData &d) {
        for (unsigned i = 0; i < input.groups.size(); i++) {
            const auto &m = input.matrices[i];
            const auto &g = input.groups[i];
            if (m.source != SIDE_SKY || !g.id) continue;
            auto lens = std::find_if(input.matrices.begin(), input.matrices.end(), [&](const ConkerMatrix &p) {
                return p.source == SIDE_PROJECTION && p.command.view == m.command.view && p.reason == SIDE_RESOLVED;
            });
            if (lens == input.matrices.end() || lens->command.index >= input.words.size()/2) return false;
            uint32_t offset = input.words[2*lens->command.index+1] - Payload;
            if (input.payload.size() < 64 || offset > input.payload.size()-64) return false;
            int32_t fixed[16];
            readMatrix(input.payload.data()+offset, Layout::Console, fixed);
            Matrix rotation = Matrix::identity(), projection;
            for (int k = 0; k < 9; k++) rotation[k/3][k%3] = g.rotation[k];
            for (int k = 0; k < 16; k++) projection[k/4][k%4] = fixed[k] / 65536.0f;
            for (unsigned j = 1; j < d.viewProjTransformGroups.size(); j++) {
                if (d.transformGroups[d.viewProjTransformGroups[j]].matrixId != g.id) continue;
                d.viewTransforms[j] = rotation;
                d.projTransforms[j] = projection;
            }
        }
        return true;
    }

    // A sample repeats the picture that the live state submitted last. Its uploads
    // and uses get the stamp of that picture, and evict sees the same age. fullSync
    // then begins the next slot with the stamp that the live state gave it, so the
    // number of samples never ages a texture of the original pictures.
    void sampleFrame(State &sample, const State &live, Workload &work) {
        sample.workloadCounter = live.workloadCounter - 1;
        work.submissionFrame = sample.workloadCounter - 1;
    }

    // Re-walk only the immutable packet. In particular a face that produced
    // no endpoint draw call still has its original state and draw order here.
    // Stop before sync so we can discard an invalid sample before upload.
    static DisplayList *loadTask(const SampleTask &input, std::vector<uint8_t> &ram, const SpriteEdits *edits) {
        ram.resize(0x800000);
        copyReversed(ram.data() + Payload, input.payload.data(), input.payload.size());
        auto *list = reinterpret_cast<DisplayList *>(ram.data() + List);
        const size_t n = input.words.size() / 2;
        memcpy(list, input.words.data(), (n-2) * sizeof(DisplayList));
        list[n-2].w0 = 0xdf000000;
        if (edits) edits->apply(list);
        return list;
    }

    static bool sameLoads(const std::vector<VertexLoad> &observed, const std::vector<VertexLoad> &expected) {
        return observed.size() == expected.size() &&
               std::equal(observed.begin(), observed.end(), expected.begin(), [](VertexLoad a, VertexLoad b) {
                   return a.world == b.world && a.projection == b.projection &&
                          a.firstWorld == b.firstWorld && a.type == b.type;
               });
    }

    static const char *walkTask(const SampleTask &input, DisplayList *list, State &state, Interpreter &interpreter,
                                bool begin, unsigned index, const std::vector<VertexPose> *poses,
                                const SpriteEdits *edits, size_t loads,
                                std::vector<VertexLoad> &observed, const std::vector<VertexLoad> *expected,
                                std::vector<Shade> *keep, const std::vector<Shade> *known);

    void SamplePair::decode(const SampleTask &input, unsigned index, const std::vector<VertexPose> *poses,
                            const SpriteEdits *edits, State *live, const VI *vi) {
        walks++;
        auto *list = loadTask(input, ram, edits);
        uint32_t mi = 0;
        Interpreter interpreter;
        EmulatorConfiguration config{};
        UserConfiguration user{};
        EnhancementConfiguration enhancements{};
        State state(ram.data(), &mi, []{});
        state.ext = {};
        state.ext.interpreter = &interpreter;
        state.ext.emulatorConfig = &config;
        state.ext.userConfig = &user;
        state.ext.enhancementConfig = &enhancements;
        if (live) {
            state.ext = live->ext;
            state.ext.interpreter = &interpreter;
            state.renderFlagSampleCount = live->renderFlagSampleCount;
        }
        else {
            scratch->writeCursor = index;
            state.ext.workloadQueue = scratch.get();
        }
        std::vector<VertexLoad> observed;
        std::shared_ptr<std::vector<Shade>> made;
        if (!poses) made = std::make_shared<std::vector<Shade>>(32 * input.loads.size());
        failure = walkTask(input, list, state, interpreter, !live, index, poses, edits, input.loads.size(), observed,
                           &input.loads, made.get(), poses ? shades.get() : nullptr);
        if (made) shades = std::move(made);
        auto &queue = *state.ext.workloadQueue;
        Workload &work = queue.workloads[queue.writeCursor];
        if (!live) {
            work.updateDrawDataRanges();
            return;
        }
        if (failure) return;
        upload(state, work, *live, *vi);
    }

    // The walk of one task into the workload at the write cursor of the state's
    // queue. It stops before sync, so an invalid sample is never uploaded. Without
    // expected, the caller compares the observed vertex loads itself.
    static const char *walkTask(const SampleTask &input, DisplayList *list, State &state, Interpreter &interpreter,
                                bool begin, unsigned index, const std::vector<VertexPose> *poses,
                                const SpriteEdits *edits, size_t loads,
                                std::vector<VertexLoad> &observed, const std::vector<VertexLoad> *expected,
                                std::vector<Shade> *keep, const std::vector<Shade> *known) {
        const char *failure = nullptr;
        state.rdramCheckPending = false;
        interpreter.setup(&state);
        state.rdp->setGBI();
        auto &queue = *state.ext.workloadQueue;
        Workload &work = queue.workloads[queue.writeCursor];
        if (begin) work.begin(index);
        // Workload::begin keeps the debugger camera, and only State::advanceWorkload
        // sets it. A set flag makes ProjectionProcessor skip camera interpolation.
        work.debuggerCamera = {};
        work.transformIgnoredIds.clear();
        state.rsp->conkerScreen = true;
        ConkerSideList side{};
        side.submission.layout = input.layout;
        std::vector<ConkerAnchor> moved;
        const auto &anchors = edits ? edits->anchors(input.anchors, moved) : input.anchors;
        side.anchors = anchors.data();
        side.anchorCount = uint32_t(anchors.size());
        side.matrices = input.matrices.data();
        side.groups = input.groups.data();
        side.matrixCount = uint32_t(input.matrices.size());
        auto &active = state.rsp->conkerGroups;
        active.side = &side;
        active.wide = input.wide;
        active.list = list;
        active.poses = poses;
        active.matching = !poses;
        observed.assign(loads, {});
        active.record = &observed;
        active.keep = keep;
        active.known = known;
        active.slides = edits ? &input.slides : nullptr;
        active.slideWeight = edits ? edits->weight : 1;
        if (input.echo) knowEchoCopy(state.framebufferManager);
        // The walk ends here, so the list, the side list and the record stay private to it.
        struct Detach {
            Groups &active;
            ~Detach() {
                active.side = nullptr;
                active.list = nullptr;
                active.poses = nullptr;
                active.record = nullptr;
                active.keep = nullptr;
                active.known = nullptr;
                active.slides = nullptr;
            }
        } detach{active};
        interpreter.loadUCodeGBI(Payload, input.data, true);
        if (!interpreter.hleGBI || !interpreter.hleGBI->isConker()) return "unsupported microcode";
        interpreter.processDisplayLists(List, list);
        state.flush();
        if (active.failure || active.cursor != side.matrixCount) return "group mismatch";
        if (active.load != loads || (expected && !sameLoads(observed, *expected))) return "vertex load mismatch";
        if (!poses && !splitSky(input, work.drawData)) failure = "sky split";

        // State::fullSync normally sets the ranges on its way to upload.
        uint32_t face = 0, raw = 0;
        for (unsigned f = 0; f < work.fbPairCount; f++) {
            auto &fb = work.fbPairs[f];
            for (unsigned p = 0; p < fb.projectionCount; p++) {
                auto &proj = fb.projections[p];
                for (unsigned i = 0; i < proj.gameCallCount; i++) {
                    auto &call = proj.gameCalls[i];
                    call.lerpDesc.enabled = true;
                    if (proj.usesViewport()) {
                        call.meshDesc.faceIndicesStart = face;
                        face += call.callDesc.triangleCount * 3;
                    }
                    else {
                        call.meshDesc.rawVertexStart = raw;
                        raw += call.callDesc.triangleCount * 3;
                    }
                }
            }
        }
        if (face != work.drawData.faceIndices.size() || raw != work.drawData.rawTriVertexCount())
            failure = "draw range mismatch";
        for (auto i : work.drawData.faceIndices) {
            if (i >= work.drawData.posScreen.size()) return "missing screen position";
            const auto &v = work.drawData.posScreen[i];
            if (!std::isfinite(float(v.x)) || !std::isfinite(float(v.y)) || !std::isfinite(float(v.z)))
                return "nonfinite screen position";
        }
        return failure;
    }

    // One walk on a worker thread. The video thread fills its inputs. The walk
    // keeps its RAM, queue and State until the video thread uploads or drops
    // it, so fullSync sees the State of the walk, as on the caller.
    struct SampleWalk {
        enum Status { Idle, Queued, Walking, Done } status = Idle;
        uint64_t generation = 0;
        bool early = false; // the walk of a current task for prepare
        unsigned tick = 0;
        float weight = 0;
        uint64_t serial = 0;
        size_t loads = 0;
        std::chrono::steady_clock::duration took{};
        std::shared_ptr<const SampleTask> task;
        std::vector<int32_t> store;
        std::vector<VertexPose> poses;
        SpriteEdits edits;
        std::shared_ptr<const std::vector<Shade>> shades; // of the task: an early walk makes them, the others use them
        EmulatorConfiguration emulator{};
        UserConfiguration user{};
        EnhancementConfiguration enhancements{};
        TextureCache *textures = nullptr;
        uint32_t samples = 0;
        std::vector<uint8_t> ram;
        std::unique_ptr<WorkloadQueue> queue = std::make_unique<WorkloadQueue>();
        uint32_t mi = 0;
        std::unique_ptr<Interpreter> interpreter;
        std::unique_ptr<State> state;
        std::vector<VertexLoad> observed;
        const char *failure = nullptr;

        Workload &work() { return queue->workloads[2]; }

        void run(const SamplePlant &plant) {
            if (plant.lateMs) std::this_thread::sleep_for(std::chrono::milliseconds(plant.lateMs));
            auto *list = loadTask(*task, ram, early ? nullptr : &edits);
            mi = 0;
            interpreter = std::make_unique<Interpreter>();
            state = std::make_unique<State>(ram.data(), &mi, []{});
            state->ext = {};
            state->ext.interpreter = interpreter.get();
            state->ext.emulatorConfig = &emulator;
            state->ext.userConfig = &user;
            state->ext.enhancementConfig = &enhancements;
            state->ext.textureCache = textures;
            state->renderFlagSampleCount = samples;
            queue->writeCursor = 2;
            state->ext.workloadQueue = queue.get();
            std::shared_ptr<std::vector<Shade>> made;
            if (early) made = std::make_shared<std::vector<Shade>>(32 * loads);
            failure = walkTask(*task, list, *state, *interpreter, true, 2, early ? nullptr : &poses,
                               early ? nullptr : &edits, loads,
                               observed, early ? nullptr : &task->loads, made.get(), early ? nullptr : shades.get());
            if (made) shades = std::move(made);
            if (early) work().updateDrawDataRanges();
            if (plant.fail) failure = "planted failure";
        }

        void clear() {
            status = Idle;
            task.reset();
            shades.reset();
            state.reset();
            interpreter.reset();
        }
    };

    struct SamplePair::Workers {
        std::mutex mutex;
        std::condition_variable wake, finished;
        std::deque<SampleWalk *> queued;
        std::vector<std::unique_ptr<SampleWalk>> walks;
        std::vector<std::thread> threads;
        bool stop = false;
        uint64_t generation = 1;
        SamplePlant plant;
        // Only the video thread reads these.
        std::deque<unsigned> pending;
        unsigned span = 0;
        std::shared_ptr<const SampleTask> current;
        EmulatorConfiguration emulator{};
        UserConfiguration user{};
        EnhancementConfiguration enhancements{};
        TextureCache *textures = nullptr;
        uint32_t samples = 0;

        explicit Workers(unsigned count) {
            for (unsigned i = 0; i < count; i++) walks.push_back(std::make_unique<SampleWalk>());
            for (unsigned i = 0; i < count; i++) threads.emplace_back([this] { loop(); });
        }

        ~Workers() {
            {
                std::lock_guard lock(mutex);
                stop = true;
            }
            wake.notify_all();
            for (auto &thread : threads) thread.join();
        }

        void loop() {
            std::unique_lock lock(mutex);
            for (;;) {
                wake.wait(lock, [&] { return stop || !queued.empty(); });
                if (stop) return;
                SampleWalk *walk = queued.front();
                queued.pop_front();
                walk->status = SampleWalk::Walking;
                const SamplePlant fault = plant;
                lock.unlock();
                const auto start = std::chrono::steady_clock::now();
                try {
                    walk->run(fault);
                }
                catch (const std::bad_alloc &) {
                    walk->failure = "worker allocation";
                }
                catch (const std::exception &) {
                    walk->failure = "worker exception";
                }
                lock.lock();
                walk->took = std::chrono::steady_clock::now() - start;
                walk->status = SampleWalk::Done;
                // A late walk can hold the last reference to its task.
                walk->task.reset();
                finished.notify_all();
            }
        }

        // With the lock held. A queued walk leaves the queue unwalked.
        void unqueue(SampleWalk *walk) {
            queued.erase(std::find(queued.begin(), queued.end(), walk));
            walk->clear();
        }

        // With the lock held. Walks of an older schedule are no longer wanted.
        void reclaim() {
            for (auto &walk : walks) {
                if (walk->early || walk->generation == generation) continue;
                if (walk->status == SampleWalk::Queued) unqueue(walk.get());
                else if (walk->status == SampleWalk::Done) walk->clear();
            }
        }

        SampleWalk *idle() {
            for (auto &walk : walks) if (walk->status == SampleWalk::Idle) return walk.get();
            return nullptr;
        }
    };

    // Swap the CPU data of two workloads. A walk writes only these members.
    // Each workload keeps its GPU buffers, its framebuffer changes and its
    // RAM storage, which only fullSync and the GPU use.
    static void swapWalk(Workload &a, Workload &b) {
        // A new member of Workload must be sorted into one of the two groups.
        // RT64 is pinned, so its size changes only with patches/. The size
        // holds for libstdc++ on Linux. Other C++ libraries (the Windows build,
        // libc++) give other sizes, and they build the same patched RT64.
#if defined(__GLIBCXX__) && defined(__linux__)
        // DrawData::conkerPicture and conkerDecided (16 bytes, so no padding changes) move with drawData.
        static_assert(sizeof(Workload) == 4112, "new Workload member");
#endif
        std::swap(a.submissionFrame, b.submissionFrame);
        std::swap(a.drawData, b.drawData);
        std::swap(a.drawRanges, b.drawRanges);
        std::swap(a.fbPairs, b.fbPairs);
        std::swap(a.commandWarnings, b.commandWarnings);
        std::swap(a.spriteCommands, b.spriteCommands);
        std::swap(a.pointLights, b.pointLights);
        std::swap(a.fbPairCount, b.fbPairCount);
        std::swap(a.fbPairSubmitted, b.fbPairSubmitted);
        std::swap(a.gameCallCount, b.gameCallCount);
        std::swap(a.viOriginalRate, b.viOriginalRate);
        std::swap(a.viFbSize, b.viFbSize);
        std::swap(a.debuggerRenderer, b.debuggerRenderer);
        std::swap(a.debuggerCamera, b.debuggerCamera);
        std::swap(a.transformIdMap, b.transformIdMap);
        std::swap(a.physicalAddressTransformMap, b.physicalAddressTransformMap);
        std::swap(a.transformIgnoredIds, b.transformIgnoredIds);
        std::swap(a.workloadId, b.workloadId);
        std::swap(a.presentId, b.presentId);
        std::swap(a.conkerTick, b.conkerTick);
        std::swap(a.conkerPaced, b.conkerPaced);
        std::swap(a.paused, b.paused);
        std::swap(a.extended, b.extended);
    }

    static bool visibleIn(const Workload &work, const VI &vi) {
        for (unsigned i = 0; i < work.fbPairCount; ++i) {
            const auto &fb = work.fbPairs[i];
            if (fb.colorImage.address == vi.fbAddress() && fb.colorImage.width == vi.width &&
                fb.colorImage.siz == vi.fbSiz() && !fb.drawColorRect.isEmpty()) return true;
        }
        return false;
    }

    // Sync a walked sample in the live write slot of the queue.
    void SamplePair::upload(State &state, Workload &work, State &live, const VI &vi) {
        if (!visibleIn(work, vi)) {
            failure = "missing sample target";
            return;
        }
        // Use the same upload timeline and texture cache. The interpreter,
        // RAM, VI history and framebuffer tracking stay private to this walk.
        state.viHistory.pushVI(vi, vi.width);
        state.workloadId = live.workloadId;
        state.presentId = live.presentId;
        sampleFrame(state, live, work);
        std::swap(state.textureManager, live.textureManager);
        try {
            state.fullSync();
        }
        catch (const std::bad_alloc &) {
            std::swap(state.textureManager, live.textureManager);
            // The GPU can already own this slot. Never reset a slot after upload.
            throw std::runtime_error("RT64 upload allocation");
        }
        std::swap(state.textureManager, live.textureManager);
        live.workloadId = state.workloadId;
    }

    static bool same(const Matrix &a, const Matrix &b) {
        return hlslpp::all(a == b);
    }

    static bool valid(const Matrix &m) {
        const float det = hlslpp::determinant(m);
        return std::isfinite(det) && std::abs(det) > 1e-8f;
    }

    // The game hides a bone with a matrix of zeros and its position (bone_collapseMaskedBones).
    static bool hidden(const Matrix &m) {
        for (int k = 0; k < 12; k++) if (float(m[k/4][k%4]) != 0) return false;
        return float(m[3][3]) == 1;
    }

    // The translation row of a view matrix is the camera position turned by
    // the view, so a straight line between two rows leaves the camera's path.
    // The error grows with the distance from the world origin. Move the
    // position itself in a straight line, then turn it by the view of this
    // sample: t = -eye * R.
    static void moveCamera(Matrix &view, const Matrix &a, const Matrix &b, float weight) {
        const Matrix from = hlslpp::inverse(a), to = hlslpp::inverse(b);
        double eye[3];
        for (int k = 0; k < 3; k++) eye[k] = (1.0 - weight) * float(from[3][k]) + double(weight) * float(to[3][k]);
        for (int k = 0; k < 3; k++)
            view[3][k] = float(-(eye[0] * float(view[0][k]) + eye[1] * float(view[1][k]) + eye[2] * float(view[2][k])));
    }

    // The translation row of a view need not lie between its ends, because it
    // is the eye turned by the view (see moveCamera). So the trace gives the eye.
    CameraPose cameraPose(const Matrix &old, const Matrix &mid, const Matrix &cur) {
        CameraPose pose;
        auto &eye = pose.eye;
        const Matrix views[3] = {old, mid, cur};
        double r[3][3][3];
        for (int v = 0; v < 3; v++) {
            const Matrix inverse = hlslpp::inverse(views[v]);
            for (int k = 0; k < 3; k++) eye[v][k] = float(inverse[3][k]);
            for (int i = 0; i < 3; i++) {
                double n = 0;
                for (int k = 0; k < 3; k++) n += double(float(views[v][i][k])) * float(views[v][i][k]);
                for (int k = 0; k < 3; k++) r[v][i][k] = float(views[v][i][k]) / std::sqrt(n);
            }
        }
        // The small-angle turn from the old rotation: the skew part of R * old^T.
        double turn[2][3];
        for (int v = 1; v < 3; v++) {
            double m[3][3];
            for (int i = 0; i < 3; i++)
                for (int j = 0; j < 3; j++) m[i][j] = r[v][i][0] * r[0][j][0] + r[v][i][1] * r[0][j][1] + r[v][i][2] * r[0][j][2];
            turn[v - 1][0] = 0.5 * (m[2][1] - m[1][2]);
            turn[v - 1][1] = 0.5 * (m[0][2] - m[2][0]);
            turn[v - 1][2] = 0.5 * (m[1][0] - m[0][1]);
        }
        const double whole = turn[1][0] * turn[1][0] + turn[1][1] * turn[1][1] + turn[1][2] * turn[1][2];
        pose.fraction = whole > 0 ? (turn[0][0] * turn[1][0] + turn[0][1] * turn[1][1] + turn[0][2] * turn[1][2]) / whole : 0;
        pose.degrees = std::sqrt(whole) * 180.0 / 3.14159265358979323846;
        pose.axis = 0;
        for (int j = 1; j < 3; ++j)
            if (std::abs(eye[2][j] - eye[0][j]) > std::abs(eye[2][pose.axis] - eye[0][pose.axis])) pose.axis = j;
        // A view with a nonfinite end is logged, so that the check sees it.
        pose.logged = !(std::abs(eye[2][pose.axis] - eye[0][pose.axis]) < PoseMinimum && pose.degrees < PoseMinimum);
        return pose;
    }

    // GameFrame::match can see a pair without a third picture to seed
    // the previous decomposition. Never take RigidBody's component fallback.
    template<class Map>
    static void seed(Map &map, const Matrix &a, const Matrix &b) {
        auto &body = map.rigidBody;
        if (!valid(a) || !valid(b) || !body.lerpDecompose) {
            map.mapped = false;
            return;
        }
        body.updateDecomposition(a, true);
        body.updateDecomposition(b, true);
        body.conkerRotation = true;
        const auto &x = body.transforms[0], &y = body.transforms[1];
        map.mapped = x.valid && y.valid && x.coordinateFlip == y.coordinateFlip;
    }

    // The two ends of a hidden bone: only a position, with a scale of zero. The previous end can be a pose
    // of the game thread, which is not among the matrices of the previous picture.
    static void seedHidden(RigidBody &body, const Matrix &a, const Matrix &b) {
        for (int i = 0; i < 2; i++) {
            auto &end = body.transforms[i];
            end = {};
            end.rotation = hlslpp::quaternion(0.0f, 0.0f, 0.0f, 1.0f);
            end.scale = end.skew = hlslpp::float3(0.0f, 0.0f, 0.0f);
            end.translation = (i ? b : a)[3].xyz;
            end.perspective = hlslpp::float4(0.0f, 0.0f, 0.0f, 1.0f);
            end.valid = true;
        }
        body.transformIndex = 1;
        body.lerpDecompose = true;
    }

    // RT64 can recycle an empty framebuffer pair before the first draw.
    // Keep a projection for each missing camera in the private frame so
    // both match and process see it, even when the entire task clipped.
    static void setFrame(GameFrame &frame, WorkloadQueue &queue, uint32_t index, const SampleTask &input) {
        Workload &work = queue.workloads[index];
        const auto &d = work.drawData;
        std::vector<bool> seen(d.viewProjTransforms.size());
        const uint32_t count = work.fbPairCount;
        // RT64 reserves pair zero for vertex loads before the first draw.
        // Keep repeated uses of the same camera in the same scene.
        auto &first = work.fbPairs.front();
        const uint32_t projections = first.projectionCount;
        if (!count) work.fbPairCount = 1;
        for (unsigned f = 0; f < work.fbPairCount; f++) {
            const auto &fb = work.fbPairs[f];
            for (unsigned p = 0; p < fb.projectionCount; p++) {
                const auto &proj = fb.projections[p];
                if (proj.usesViewport()) seen[proj.transformsIndex] = true;
            }
        }
        for (auto l : input.loads) {
            if (seen[l.projection]) continue;
            seen[l.projection] = true;
            const auto id = d.transformGroups[d.viewProjTransformGroups[l.projection]].matrixId;
            if (id == G_EX_ID_IGNORE || id == G_EX_ID_AUTO) continue;
            first.changeProjection(l.projection, l.type);
        }
        frame.set(queue, &index, 1);
        // The scenes retain their indices into the projection storage.
        // Keep the extra entries out of the endpoint's draw list.
        first.projectionCount = projections;
        work.fbPairCount = count;
    }

    bool SamplePair::prepare(const SampleTask &previous, const SampleTask &current) try {
        task = nullptr;
        failure = previous.failure ? previous.failure : current.failure;
        if (failure) return false;
        if (!scratch) scratch = std::make_unique<WorkloadQueue>();
        frames[0] = {};
        frames[1] = {};
        // The previous task is usually the current task of the last pair.
        // Its walk is still in workload slots[1], so take it instead of a new walk.
        const bool reuse = previous.serial && walked[1] == previous.serial;
        walked[0] = walked[1] = 0;
        if (reuse) std::swap(slots[0], slots[1]);
        for (uint32_t i = 0; i < 2; i++) {
            const auto &input = i ? current : previous;
            // The current task can already have been walked by a worker, during the endpoint walk.
            if (i && takeEarly(input, scratch->workloads[slots[1]])) scratch->writeCursor = slots[1];
            else if (i || !reuse) decode(input, slots[i], nullptr);
            if (failure) return false;
            setFrame(frames[i], *scratch, slots[i], input);
        }
        walked[0] = previous.serial;
        walked[1] = current.serial;
        if (plant.noShades) shades.reset();
        if (plant.wrongShade && shades && !shades->empty()) {
            auto wrong = std::make_shared<std::vector<Shade>>(*shades);
            wrong->front().rgba[0] ^= 0x80;
            shades = std::move(wrong);
        }
        auto &prev = scratch->workloads[slots[0]];
        frames[0].buildTransformIdMap(prev, prev.transformIdMap, prev.transformIgnoredIds);
        bool velocity, tiles, look;
        frames[1].match(nullptr, *scratch, frames[0], nullptr, velocity, tiles, look);
        auto &map = frames[1].frameMap.workloads[slots[1]];
        if (!map.mapped || velocity || tiles || look) {
            failure = "unsupported match";
            return false;
        }
        auto &a = prev.drawData;
        auto &b = scratch->workloads[slots[1]].drawData;
        // After a change of the detail level no command of the previous
        // picture belongs to this one. The game thread found the bone.
        // Nothing is allocated when no group is posed.
        std::unordered_map<uint32_t, const ConkerGroup *> posed;
        for (const auto &g : current.groups) if (g.id && g.posed) posed.emplace(g.id, &g);
        std::vector<Matrix> poses;
        std::vector<const Matrix *> bones;
        if (!posed.empty()) {
            poses.reserve(map.transforms.size());
            bones.assign(map.transforms.size(), nullptr);
        }
        for (unsigned i = 0; i < map.transforms.size() && !posed.empty(); i++) {
            const auto &group = b.transformGroups[b.worldTransformGroups[i]];
            const auto it = posed.find(group.matrixId);
            if (it == posed.end()) continue;
            int32_t fixed[16];
            readMatrix(it->second->pose, Layout::Console, fixed);
            Matrix &old = poses.emplace_back();
            for (int k = 0; k < 16; k++) old[k/4][k%4] = fixed[k] / 65536.0f;
            auto &body = map.transforms[i].rigidBody;
            body.updateLinear(old, b.worldTransforms[i], group.positionInterpolation);
            body.updateAngular(old, b.worldTransforms[i], group.rotationInterpolation,
                               group.scaleInterpolation, group.skewInterpolation);
            body.updatePerspective(old, b.worldTransforms[i], group.perspectiveInterpolation);
            body.updateDecomposition(b.worldTransforms[i], group.decompose);
            // RT64's transform processor forms a reference to this index, so it
            // must stay valid. Transform 0 is always the identity. It is never
            // read: seed keeps the group mapped only when both decompositions are valid.
            map.transforms[i].prevTransformIndex = 0;
            map.transforms[i].mapped = true;
            bones[i] = &old;
        }
        // The ends of the strips on their bones. A bone that this picture does not draw leaves its end on the line.
        ends.assign(2 * current.points.strips.size(), {});
        for (size_t e = 0; e < ends.size(); e++)
            if (current.points.strips[e/2].ties[e%2].held) ends[e].state = PointEnd::Held;
        auto attach = [&](uint32_t transform, const Matrix *old, const Matrix &now, bool held) {
            const auto id = b.transformGroups[b.worldTransformGroups[transform]].matrixId;
            for (size_t e = 0; e < ends.size(); e++) {
                const auto &tie = current.points.strips[e/2].ties[e%2];
                auto &end = ends[e];
                if (!tie.id || tie.id != id || end.state == PointEnd::Moving) continue;
                if (held) end.state = PointEnd::Held;
                if (!old) continue;
                end.state = PointEnd::Moving;
                end.transform = transform;
                PointMatrix from, to;
                for (int k = 0; k < 16; k++) {
                    from[k/4][k%4] = (*old)[k/4][k%4];
                    to[k/4][k%4] = now[k/4][k%4];
                }
                PointEnd::place(end.previous, tie.offset, from);
                PointEnd::place(end.current, tie.offset, to);
            }
        };
        unsigned heldModels = 0, heldViews = 0;
        for (unsigned i = 0; i < map.transforms.size(); i++) {
            auto &m = map.transforms[i];
            if (!m.mapped && !ends.empty()) attach(i, nullptr, b.worldTransforms[i], true);
            if (m.mapped) {
                const Matrix old = !bones.empty() && bones[i] ? *bones[i] : Matrix(a.worldTransforms[m.prevTransformIndex]);
                if (same(old, b.worldTransforms[i])) m.mapped = false;
                else {
                    // Faces of other bones can end in a hidden bone, so its position moves with them.
                    if (hidden(old) && hidden(b.worldTransforms[i])) seedHidden(m.rigidBody, old, b.worldTransforms[i]);
                    else seed(m, old, b.worldTransforms[i]);
                    if (!m.mapped) ++heldModels;
                    if (!ends.empty()) attach(i, m.mapped ? &old : nullptr, b.worldTransforms[i], !m.mapped);
                }
            }
        }
        for (unsigned i = 0; i < map.viewProjections.size(); i++) {
            auto &m = map.viewProjections[i];
            if (!m.mapped) continue;
            unsigned j = m.prevTransformIndex;
            seed(m, a.viewTransforms[j], b.viewTransforms[i]);
            if (!valid(a.projTransforms[j]) || !valid(b.projTransforms[i])) m.mapped = false;
            if (!m.mapped) ++heldViews;
            if (same(a.viewProjTransforms[j], b.viewProjTransforms[i])) m.mapped = false;
        }
        if (heldModels || heldViews)
            fprintf(stderr, "Conker: invalid or incompatible transforms held (models=%u views=%u)\n",
                    heldModels, heldViews);
        spritePair.prepare(previous, current, a, b, map);
        task = &current;
        return true;
    }
    catch (const std::bad_alloc &) {
        failure = "pair allocation";
        return false;
    }

    struct Fixed {
        int32_t values[16];
        bool moving = false;

        void set(const Matrix &matrix) {
            if (!valid(matrix) && !hidden(matrix)) return;
            for (int i = 0; i < 16; i++) {
                const double x = std::round(double(matrix[i/4][i%4]) * 65536.0);
                if (!std::isfinite(x) || x < INT32_MIN || x > INT32_MAX) return;
                values[i] = int32_t(x);
            }
            moving = true;
        }
        const int32_t *data() const { return moving ? values : nullptr; }
    };

    const Workload *SamplePair::build(float weight) {
        return sample(weight, nullptr, nullptr);
    }

    bool SamplePair::submit(State &live, const VI &vi, const Presentation &tick, unsigned at) {
        const float weight = tick.weight;
        auto &queue = *live.ext.workloadQueue;
        auto &slot = queue.workloads[queue.writeCursor];
        waited = false;
        SampleWalk *walk = pool && at != UINT32_MAX ? take(at, false) : nullptr;
        if (walk && (walk->weight != weight || !visibleIn(walk->work(), vi))) {
            release(walk);
            walk = nullptr;
        }
        ahead = walk ? walk->took : decltype(ahead){};
        if (walk) {
            swapWalk(slot, walk->work());
            slot.conkerTick = tick;
            State &state = *walk->state;
            state.ext = live.ext;
            state.ext.interpreter = walk->interpreter.get();
            failure = nullptr;
            upload(state, slot, live, vi);
            release(walk);
            if (failure) throw std::logic_error("checked sample target");
            uploads++;
            // The trace below reads the poses of this weight.
            if (tick.trace) pose(weight, store, poses, edits);
        }
        else {
            if (pool) fallbacks++;
            slot.conkerTick = tick;
            if (!sample(weight, &live, &vi)) {
                // The failed walk leaves this thread's books of faces on the live slot.
                RT64::GBI_CONKER::clearFaces();
                slot.begin(slot.submissionFrame);
                return false;
            }
        }
        if (tick.trace) {
            const auto &n = spritePair.counts;
            fprintf(stderr, "Conker sprites task=%u weight=%.8f shown=%u moved=%u fresh=%u jumped=%u held=%u\n",
                    tick.task, weight, n.shown, n.moved, n.fresh, n.jumped, n.held);
            // Capture one moving translation component per role. Use only
            // transforms consumed at a vertex load, with the previous ID
            // proved on the game thread and matched by the private GBI.
            const auto &a = scratch->workloads[slots[0]].drawData;
            const auto &b = scratch->workloads[slots[1]].drawData;
            const auto &map = frames[1].frameMap.workloads[slots[1]];
            for (bool camera : {true, false}) {
                for (auto l : task->loads) {
                    const unsigned i = camera ? l.projection : l.firstWorld;
                    if (!(camera ? map.viewProjections[i].mapped : map.transforms[i].mapped)) continue;
                    const auto id = b.transformGroups[camera ? b.viewProjTransformGroups[i] : b.worldTransformGroups[i]].matrixId;
                    auto tag = std::find_if(task->groups.begin(), task->groups.end(),
                        [id](const auto &g) { return g.id == id && g.previous != UINT32_MAX; });
                    if (tag == task->groups.end()) continue;
                    const auto source = task->matrices[tag - task->groups.begin()].source;
                    if (camera ? source != SIDE_PROJECTION && source != SIDE_VIEW : source != SIDE_ACTOR) continue;
                    const auto &old = camera ? a.viewTransforms[map.viewProjections[i].prevTransformIndex] :
                                               a.worldTransforms[map.transforms[i].prevTransformIndex];
                    const auto &cur = camera ? b.viewTransforms[i] : b.worldTransforms[i];
                    const auto &mid = camera ? b.modViewTransforms[i] : b.lerpWorldTransforms[i];
                    if (camera) {
                        // A camera logs its eye, which moves in a straight line, and its turn.
                        // A camera that turns about a still eye logs its turn.
                        const CameraPose pose = cameraPose(old, mid, cur);
                        if (!pose.logged) continue;
                        const int axis = pose.axis;
                        fprintf(stderr, "Conker pose task=%u weight=%.8f camera id=%u axis=%d %.9g %.9g %.9g turn=%.6f deg=%.9g\n",
                                tick.task, weight, id, axis, pose.eye[0][axis], pose.eye[1][axis], pose.eye[2][axis],
                                pose.fraction, pose.degrees);
                        break;
                    }
                    int axis = 0;
                    for (int j = 1; j < 3; ++j)
                        if (std::abs(float(cur[3][j] - old[3][j])) > std::abs(float(cur[3][axis] - old[3][axis]))) axis = j;
                    if (std::abs(float(cur[3][axis] - old[3][axis])) < 0.01f) continue;
                    fprintf(stderr, "Conker pose task=%u weight=%.8f actor id=%u axis=%d %.9g %.9g %.9g\n",
                            tick.task, weight, id, axis,
                            float(old[3][axis]), float(mid[3][axis]), float(cur[3][axis]));
                    break;
                }
            }
        }
        // After the trace: refill poses the next ticks into the scratch
        // endpoint, which the trace above reads as the pose of this tick.
        if (pool) refill();
        auto &presents = *live.ext.presentQueue;
        Present &present = presents.presents[presents.writeCursor];
        present.fbOperations.clear();
        present.storage.clear();
        present.screenVI = vi;
        present.conker = tick;
        live.advancePresent(present, false);
        presents.advanceToNextPresent();
        return true;
    }

    // The late look: turns the player's view, the player's sky and every other view with the same direction and a place in the
    // scratch endpoint, after RT64 set the views of this weight there. The side list names the sky, because its direction can
    // be another one: the game turns the world by Camera.YawAngle about the axis of the eye (viewmatrix.c), but the sky about
    // the axis of the world (sky.c). A sky without a group cannot turn, and then the world does not turn either.
    void SamplePair::turn(float weight) {
        auto &d = scratch->workloads[slots[1]].drawData;
        const auto &map = frames[1].frameMap.workloads[slots[1]];
        turned.assign(d.viewTransforms.size(), false);
        lateMain = 0;
        uint32_t id = 0;
        std::vector<uint32_t> skies;
        for (size_t i = 0; i < task->groups.size(); i++) {
            const auto &m = task->matrices[i];
            if (m.command.view != 0) continue;
            if (m.source == SIDE_PROJECTION && !id) id = task->groups[i].id;
            if (m.source == SIDE_SKY) skies.push_back(task->groups[i].id);
        }
        if (std::find(skies.begin(), skies.end(), 0u) != skies.end()) return;
        for (unsigned i = 1; i < d.viewProjTransformGroups.size() && id && !lateMain; i++)
            if (d.transformGroups[d.viewProjTransformGroups[i]].matrixId == id) lateMain = i;
        if (!lateMain) return;
        const auto moving = [&](unsigned i) { return i < map.viewProjections.size() && map.viewProjections[i].mapped; };
        // After a cut, each picture shows the whole new view, so its turn counts from the new view only.
        const LateTurn turn = late(weight, !moving(lateMain));
        if (!turn.on) {
            lateMain = 0;
            return;
        }
        const Matrix main = d.viewTransforms[lateMain];
        for (unsigned i = 1; i < turned.size(); i++) {
            const Matrix whole = d.viewTransforms[i];
            float off = 0;
            for (int k = 0; k < 9; k++) off = std::max(off, std::abs(float(whole[k/3][k%3]) - float(main[k/3][k%3])));
            const uint32_t group = d.transformGroups[d.viewProjTransformGroups[i]].matrixId;
            // The HUD has no place. Its direction is the one of a level view to yaw 0.
            const bool place = float(whole[3][0]) != 0 || float(whole[3][1]) != 0 || float(whole[3][2]) != 0;
            if (group != id && (off > 0.002f || !place) && std::find(skies.begin(), skies.end(), group) == skies.end()) continue;
            const bool moves = moving(i);
            Matrix view = moves ? Matrix(d.modViewTransforms[i]) : whole;
            const Matrix lens = moves ? Matrix(d.modProjTransforms[i]) : Matrix(d.projTransforms[i]);
            turnView(view, turn);
            d.modViewTransforms[i] = view;
            d.modProjTransforms[i] = lens;
            d.modViewProjTransforms[i] = hlslpp::mul(view, lens);
            turned[i] = true;
        }
    }

    // The fixed poses of the vertex loads at this weight. Store keeps their
    // values, so the poses stay valid after the next call on another weight.
    const char *SamplePair::pose(float weight, std::vector<int32_t> &store, std::vector<VertexPose> &poses,
                                 SpriteEdits &edits) {
        if (!(weight >= 0 && weight <= 1)) return "invalid weight";
        auto &d = scratch->workloads[slots[1]].drawData;
        const auto &map = frames[1].frameMap.workloads[slots[1]];
        std::vector<Fixed> world(map.transforms.size()), projection(map.viewProjections.size());
        // At weight one use the exact fixed-point loads and multiplies.
        // Rebuild the entire mesh, even for this control.
        if (weight != 1) {
            const char *failure = nullptr;
            TransformProcessor::ProcessParams models;
            models.workloadQueue = scratch.get();
            models.curFrame = &frames[1];
            models.prevFrame = &frames[0];
            models.curFrameWeight = weight;
            models.positionsOnly = true;
            scratch->transformProcessor.process(models);
            ProjectionProcessor::ProcessParams cameras;
            cameras.workloadQueue = scratch.get();
            cameras.curFrame = &frames[1];
            cameras.prevFrame = &frames[0];
            cameras.curFrameWeight = weight;
            cameras.includeClipped = true;
            scratch->projectionProcessor.process(cameras);
            for (unsigned i = 0; i < world.size(); i++) {
                if (!map.transforms[i].mapped) continue;
                world[i].set(d.lerpWorldTransforms[i]);
                if (!world[i].moving) failure = "invalid model sample";
            }
            for (unsigned i = 0; i < projection.size(); i++) {
                const auto &m = map.viewProjections[i];
                if (!m.mapped) continue;
                // Groups::apply sets the position of each moving group to
                // G_EX_COMPONENT_INTERPOLATE, so this is true for every mapped
                // view but one: the sky projection is rotation only, its
                // position is G_EX_COMPONENT_SKIP, and splitSky gives its view
                // no translation, so there is no eye to move. The test keeps
                // the camera path off any group that RT64 does not move.
                if (m.rigidBody.lerpTranslation) {
                    Matrix view = d.modViewTransforms[i];
                    moveCamera(view, scratch->workloads[slots[0]].drawData.viewTransforms[m.prevTransformIndex],
                               d.viewTransforms[i], weight);
                    d.modViewTransforms[i] = view;
                    d.modViewProjTransforms[i] = hlslpp::mul(view, Matrix(d.modProjTransforms[i]));
                }
                projection[i].set(d.modViewProjTransforms[i]);
                if (!projection[i].moving) failure = "invalid camera sample";
            }
            if (failure) return failure;
            if (late) {
                turn(weight);
                for (unsigned i = 0; i < projection.size(); i++)
                    if (turned[i]) projection[i].set(d.modViewProjTransforms[i]);
            }
        }
        const auto &points = task->points;
        const size_t corners = 16 * (world.size() + projection.size());
        store.resize(corners + (weight == 1 ? 0 : 3 * points.corners()));
        poses.clear();
        poses.reserve(task->loads.size());
        auto keep = [&](const Fixed &f, size_t at) -> const int32_t * {
            if (!f.moving) return nullptr;
            std::copy_n(f.values, 16, &store[16 * at]);
            return &store[16 * at];
        };
        for (auto l : task->loads) {
            if (l.firstWorld >= world.size() || l.projection >= projection.size()) return "transform index";
            poses.push_back({keep(world[l.firstWorld], l.firstWorld), keep(projection[l.projection], world.size() + l.projection)});
        }
        spritePair.sample(weight, d, edits, late && lateMain);
        edits.weight = weight;
        // At weight one the packet's own corners are the exact ones.
        for (size_t i = 0; weight != 1 && i < points.loads.size(); i++) {
            const auto &l = points.loads[i];
            if (l.load >= poses.size()) return "point load";
            float bends[2][3]{};
            for (int e = 0; e < 2 && l.strip != POINTS_FREE; e++) {
                const auto &end = ends[2*l.strip + e];
                PointMatrix bone;
                for (int k = 0; k < 16 && end.state == PointEnd::Moving; k++)
                    bone[k/4][k%4] = d.lerpWorldTransforms[end.transform][k/4][k%4];
                end.bend(bends[e], points.strips[l.strip].ties[e], &bone, weight);
            }
            int32_t *out = &store[corners + 3 * POINT_CORNERS * i];
            samplePoints(out, l, bends, weight);
            poses[l.load].points = out;
        }
        return nullptr;
    }

    const Workload *SamplePair::sample(float weight, State *live, const VI *vi) try {
        if (!task) return nullptr;
        failure = pose(weight, store, poses, edits);
        if (failure) return nullptr;
        auto *result = live ? &live->ext.workloadQueue->workloads[live->ext.workloadQueue->writeCursor] :
                             &scratch->workloads[2];
        decode(*task, 2, &poses, &edits, live, vi);
        return failure ? nullptr : result;
    }
    catch (const std::bad_alloc &) {
        failure = "scratch allocation";
        return nullptr;
    }

    SamplePair::SamplePair() = default;

    SamplePair::~SamplePair() {
        // It waits for a walk that still runs, because the walk reads the texture cache of RT64's Application, which ends
        // next. In play, the video thread does this while conker_gpu_end waits for it in ordinary code of the game. So no
        // thread waits for the end of another one while a DLL unloads. An error on the video thread also waits here. An error
        // on another thread ends the program at once.
        delete pool;
    }

    unsigned SamplePair::defaultWorkers() {
        if (const char *value = getenv("CONKER_SAMPLE_WORKERS")) {
            char *end = nullptr;
            const unsigned long count = strtoul(value, &end, 10);
            if (*value >= '0' && *value <= '9' && !*end && count <= 8) return unsigned(count);
            fprintf(stderr, "Conker: CONKER_SAMPLE_WORKERS must be a number from 0 to 8\n");
        }
        return unsigned(std::clamp(int(std::thread::hardware_concurrency()) - 2, 1, 4));
    }

    void SamplePair::start(unsigned count) {
        if (!pool && count) pool = new Workers(count);
    }

    unsigned SamplePair::workers() const {
        return pool ? unsigned(pool->threads.size()) : 0;
    }

    void SamplePair::early(std::shared_ptr<const SampleTask> current) {
        if (!pool || !current) return;
        std::lock_guard lock(pool->mutex);
        pool->reclaim();
        for (auto &walk : pool->walks) {
            if (!walk->early) continue;
            if (walk->status == SampleWalk::Queued) pool->unqueue(walk.get());
            else if (walk->status == SampleWalk::Done) walk->clear();
        }
        SampleWalk *walk = pool->idle();
        if (!walk) return;
        walk->early = true;
        walk->serial = current->serial;
        walk->loads = current->loads.size();
        walk->task = std::move(current);
        // The same configuration as a walk of prepare on the caller.
        walk->emulator = {};
        walk->user = {};
        walk->enhancements = {};
        walk->textures = nullptr;
        walk->samples = 0;
        walk->failure = nullptr;
        walk->status = SampleWalk::Queued;
        pool->plant = plant;
        pool->queued.push_back(walk);
        pool->wake.notify_one();
    }

    bool SamplePair::takeEarly(const SampleTask &current, Workload &into) {
        if (!pool) return false;
        std::unique_lock lock(pool->mutex);
        SampleWalk *walk = nullptr;
        for (auto &w : pool->walks)
            if (w->early && w->status != SampleWalk::Idle && w->serial == current.serial) walk = w.get();
        if (!walk) return false;
        if (walk->status == SampleWalk::Queued) {
            pool->unqueue(walk);
            return false;
        }
        // It started with the endpoint walk, so it is close to its end. A
        // walk that is still not done after EarlyWait is late: it ends on its
        // own, and prepare walks the task here as before.
        if (!pool->finished.wait_for(lock, EarlyWait, [&] { return walk->status == SampleWalk::Done; })) return false;
        const bool used = !walk->failure && sameLoads(walk->observed, current.loads);
        if (used) {
            swapWalk(into, walk->work());
            shades = walk->shades;
            into.submissionFrame = slots[1]; // as Workload::begin in decode
            earlyWalks++;
        }
        walk->clear();
        return used;
    }

    void SamplePair::schedule(std::shared_ptr<const SampleTask> current, unsigned first, unsigned span,
                              const State &live, unsigned step) {
        if (!pool || !task || current.get() != task) return;
        pool->pending.clear();
        for (unsigned tick = first; tick < span + (late ? 1 : 0); tick += step ? step : 60) pool->pending.push_back(tick);
        pool->span = span;
        pool->current = std::move(current);
        pool->emulator = *live.ext.emulatorConfig;
        pool->user = *live.ext.userConfig;
        pool->enhancements = *live.ext.enhancementConfig;
        pool->textures = live.ext.textureCache;
        pool->samples = live.renderFlagSampleCount;
        {
            std::lock_guard lock(pool->mutex);
            pool->generation++;
            pool->plant = plant;
            pool->reclaim();
        }
        refill();
    }

    // Give the next ticks to idle walks. The poses come from this thread.
    void SamplePair::refill() {
        while (!pool->pending.empty() && pool->current) {
            SampleWalk *walk;
            {
                std::lock_guard lock(pool->mutex);
                pool->reclaim();
                if (late) {
                    unsigned ahead = 0;
                    for (const auto &w : pool->walks)
                        ahead += w.get() != shown && !w->early && w->status != SampleWalk::Idle && w->generation == pool->generation;
                    if (ahead >= lead) return;
                }
                walk = pool->idle();
            }
            if (!walk) return;
            const unsigned tick = pool->pending.front();
            pool->pending.pop_front();
            const float weight = tick >= pool->span ? LateEnd : float(tick) / pool->span;
            // A failed pose fails again in sample, at its tick.
            if (pose(weight, walk->store, walk->poses, walk->edits)) continue;
            walk->early = false;
            walk->tick = tick;
            walk->weight = weight;
            walk->task = pool->current;
            walk->loads = task->loads.size();
            walk->shades = shades;
            walk->emulator = pool->emulator;
            walk->user = pool->user;
            walk->enhancements = pool->enhancements;
            walk->textures = pool->textures;
            walk->samples = pool->samples;
            walk->failure = nullptr;
            std::lock_guard lock(pool->mutex);
            walk->generation = pool->generation;
            walk->status = SampleWalk::Queued;
            pool->queued.push_back(walk);
            pool->wake.notify_one();
        }
    }

    // The finished walk of this tick, or null. Earlier ticks are no longer
    // wanted. A walk that is still running at its tick is late: it ends on its
    // own and the caller walks the tick.
    SampleWalk *SamplePair::take(unsigned tick, bool wait) {
        while (!pool->pending.empty() && pool->pending.front() < tick) pool->pending.pop_front();
        {
            std::lock_guard lock(pool->mutex);
            pool->reclaim();
            for (auto &walk : pool->walks) {
                if (walk->early || walk->generation != pool->generation || walk->tick >= tick) continue;
                if (walk->status == SampleWalk::Queued) pool->unqueue(walk.get());
                else if (walk->status == SampleWalk::Done) walk->clear();
            }
        }
        // A test waits, so its tick must get a walk. At play the tick walks here.
        if (wait) refill();
        if (!pool->pending.empty() && pool->pending.front() == tick) pool->pending.pop_front();
        std::unique_lock lock(pool->mutex);
        SampleWalk *found = nullptr;
        for (auto &walk : pool->walks)
            if (!walk->early && walk->status != SampleWalk::Idle && walk->generation == pool->generation &&
                walk->tick == tick) found = walk.get();
        if (!found) return nullptr;
        if (wait) pool->finished.wait(lock, [&] { return found->status == SampleWalk::Done; });
        // The late look: a walk that a worker started is nearer to its end than a new one on this thread.
        else if (late && lead && found->status == SampleWalk::Walking) {
            waited = true;
            pool->finished.wait_for(lock, LateWait, [&] { return found->status == SampleWalk::Done; });
        }
        if (found->status == SampleWalk::Queued) {
            pool->unqueue(found);
            return nullptr;
        }
        if (found->status != SampleWalk::Done) return nullptr;
        if (found->failure) {
            found->clear();
            return nullptr;
        }
        return found;
    }

    void SamplePair::release(SampleWalk *walk) {
        std::lock_guard lock(pool->mutex);
        walk->clear();
    }

    const Workload *SamplePair::walkedAt(unsigned tick, bool wait) {
        if (!pool) return nullptr;
        if (shown) release(shown);
        shown = take(tick, wait);
        refill();
        return shown ? &shown->work() : nullptr;
    }

    void SamplePair::drop() {
        if (!pool) return;
        if (shown) release(shown);
        shown = nullptr;
        pool->pending.clear();
        pool->current.reset();
        std::lock_guard lock(pool->mutex);
        pool->generation++;
        pool->reclaim();
    }

    void SamplePair::settle(bool started) {
        if (!pool) return;
        std::unique_lock lock(pool->mutex);
        // A worker signals only the end of a walk, so look again each millisecond for its start.
        while (!pool->finished.wait_for(lock, std::chrono::milliseconds(1), [&] {
            return pool->queued.empty() && (started || std::none_of(pool->walks.begin(), pool->walks.end(), [](const auto &walk) {
                return walk->status == SampleWalk::Walking;
            }));
        })) {}
    }

    uint64_t drawDigest(const Workload &work) {
        XXH3_state_t h;
        XXH3_64bits_reset(&h);
        auto add = [&](const auto &v) {
            const uint64_t n = v.size();
            XXH3_64bits_update(&h, &n, sizeof n);
            XXH3_64bits_update(&h, v.data(), n * sizeof(v[0]));
        };
        auto put = [&](uint64_t v) { XXH3_64bits_update(&h, &v, sizeof v); };
        // LoadTile, DrawCallTile and LoadOperation have padding, so their fields are hashed one by one.
        auto tile = [&](const LoadTile &t) {
            for (uint64_t v : {uint64_t(t.fmt), uint64_t(t.siz), uint64_t(t.line), uint64_t(t.tmem), uint64_t(t.palette),
                               uint64_t(t.cms), uint64_t(t.cmt), uint64_t(t.masks), uint64_t(t.maskt), uint64_t(t.shifts),
                               uint64_t(t.shiftt), uint64_t(t.uls), uint64_t(t.ult), uint64_t(t.lrs), uint64_t(t.lrt)})
                put(v);
        };
        const auto &d = work.drawData;
        add(d.posFloats); add(d.velFloats); add(d.tcFloats); add(d.tcVelFloats); add(d.normColBytes);
        add(d.viewProjIndices); add(d.worldIndices); add(d.fogIndices); add(d.lightIndices); add(d.lightCounts);
        add(d.lookAtIndices); add(d.faceIndices); add(d.modifyPosUints); add(d.posTransformed); add(d.posScreen);
        add(d.rdpParams); add(d.extraParams); add(d.renderParams); add(d.viewTransforms); add(d.projTransforms);
        add(d.viewProjTransforms); add(d.modViewTransforms); add(d.modProjTransforms); add(d.modViewProjTransforms);
        add(d.prevViewTransforms); add(d.prevProjTransforms); add(d.prevViewProjTransforms); add(d.worldTransforms);
        add(d.prevWorldTransforms); add(d.invTWorldTransforms); add(d.lerpWorldTransforms); add(d.rdpTiles);
        add(d.lerpRdpTiles); add(d.gpuTiles); add(d.rspViewports); add(d.viewportClipRatios);
        add(d.viewportOrigins); add(d.rspFog); add(d.rspLights); add(d.rspLookAt); add(d.lerpRspLookAt);
        put(d.callTiles.size());
        for (const auto &c : d.callTiles) {
            tile(c.loadTile);
            for (uint64_t v : {c.tmemHashOrID, uint64_t(c.sampleWidth), uint64_t(c.sampleHeight), uint64_t(c.lineWidth),
                               uint64_t(c.tlut), uint64_t(uint32_t(c.minTexcoord.x)), uint64_t(uint32_t(c.minTexcoord.y)),
                               uint64_t(uint32_t(c.maxTexcoord.x)), uint64_t(uint32_t(c.maxTexcoord.y)),
                               uint64_t(c.syncRequired), uint64_t(c.tileCopyUsed), uint64_t(c.tileCopyWidth),
                               uint64_t(c.tileCopyHeight), uint64_t(c.reinterpretTile), uint64_t(c.reinterpretSiz),
                               uint64_t(c.reinterpretFmt), uint64_t(c.rawTMEM), uint64_t(c.valid),
                               uint64_t(c.softensShadow)})
                put(v);
        }
        put(d.loadOperations.size());
        for (const auto &o : d.loadOperations) {
            // The three operations of the union have the same fields.
            tile(o.tile);
            for (uint64_t v : {uint64_t(o.type), uint64_t(o.texture.address), uint64_t(o.texture.fmt),
                               uint64_t(o.texture.siz), uint64_t(o.texture.width), uint64_t(o.operationTile.tile),
                               uint64_t(o.operationTile.uls), uint64_t(o.operationTile.ult),
                               uint64_t(o.operationTile.lrs), uint64_t(o.operationTile.lrt)})
                put(v);
        }
#ifdef RT64_PRIMITIVE_DEPTH_DELTA
        add(d.rawDeltaCodes); add(d.indexedDeltaCodes);
#endif
        add(d.triPosFloats); add(d.triTcFloats); add(d.triColorFloats);
        // TransformGroup has two bytes of padding, so its fields are hashed one by one.
        for (const auto &g : d.transformGroups) {
            const uint8_t bytes[18] = {uint8_t(g.matrixId), uint8_t(g.matrixId >> 8), uint8_t(g.matrixId >> 16),
                uint8_t(g.matrixId >> 24), uint8_t(g.decompose), g.positionInterpolation, g.rotationInterpolation,
                g.scaleInterpolation, g.skewInterpolation, g.perspectiveInterpolation, g.vertexInterpolation,
                g.texcoordInterpolation, g.tileInterpolation, g.lookAtInterpolation, g.ordering, g.aspectMode,
                g.editable, 0};
            XXH3_64bits_update(&h, bytes, sizeof bytes);
        }
        add(d.worldTransformGroups); add(d.viewProjTransformGroups); add(d.worldTransformSegmentedAddresses);
        add(d.worldTransformPhysicalAddresses); add(d.worldTransformVertexIndices);
        for (unsigned f = 0; f < work.fbPairCount; f++) {
            const auto &fb = work.fbPairs[f];
            for (unsigned p = 0; p < fb.projectionCount; p++) {
                const auto &proj = fb.projections[p];
                for (unsigned i = 0; i < proj.gameCallCount; i++) {
                    const auto &c = proj.gameCalls[i];
                    const auto &call = c.callDesc;
                    for (uint64_t v : {uint64_t(call.triangleCount), uint64_t(call.otherMode.L), uint64_t(call.otherMode.H),
                                       uint64_t(call.geometryMode), uint64_t(call.tileIndex), uint64_t(call.callIndex),
                                       uint64_t(proj.usesViewport() ? c.meshDesc.faceIndicesStart : c.meshDesc.rawVertexStart)})
                        XXH3_64bits_update(&h, &v, sizeof v);
                }
            }
        }
        return XXH3_64bits_digest(&h);
    }
}
