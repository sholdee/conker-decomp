// The local GBI for Conker, ADR 0023 steps 5 and 6.
#pragma once

#include "hle/rt64_interpreter.h"
#include "rt64_conker_sprite.h"
#include "rt64_conker_points.h"
#include "rt64_conker_late.h"

#include <functional>
#include <memory>

namespace RT64::Conker {
    // The flat GBI packet is the pre-clip mesh and its ordered state changes.
    // It includes the original vertices of even a completely clipped draw.
    struct SampleTask {
        std::vector<uint32_t> words;
        std::vector<uint8_t> payload;
        std::vector<ConkerMatrix> matrices;
        std::vector<ConkerAnchor> anchors;
        std::vector<ConkerGroup> groups;
        std::vector<VertexLoad> loads;
        std::vector<ConkerSprite> sprites;
        ConkerSpriteView spriteViews[4]{};
        SamplePoints points;
        std::vector<ConkerSlide> slides;
        ConkerLook look{}; // The late look
        uint32_t data = 0;
        int32_t layout = 0;
        bool wide = false;
        bool echo = false; // the task draws the last picture over this one (feedback.h)
        const char *failure = "no task";
        uint64_t serial = 0; // a new value at each capture, so a pair can reuse the walk of its previous task

        // Input is a checked GBI1 task. Attach record before the endpoint walk.
        void capture(Groups &active, const uint32_t *header, const uint32_t *commands,
                     const uint8_t *bytes, const ConkerSideList &side);
        void finish(const Groups &active);
    };

    // Texture ages of a sample, before its fullSync. The live counter never moves.
    void sampleFrame(State &sample, const State &live, Workload &work);

    // A hash of every draw data array of a walk and the state of each draw.
    // Equal walks give equal hashes. Tests and the probe compare walks with it.
    uint64_t drawDigest(const Workload &work);

    // The pose trace of a camera: the eye of the old, middle and current
    // views, how far the middle view has turned along the turn from the old
    // view to the current one (0 at the old view, 1 at the current one), that
    // whole turn in degrees, and the axis of largest eye motion. The trace
    // logs the camera when its eye moves or its view turns by PoseMinimum.
    constexpr double PoseMinimum = 0.01;
    struct CameraPose {
        double eye[3][3];
        double fraction, degrees;
        int axis;
        bool logged;
    };
    CameraPose cameraPose(const hlslpp::float4x4 &old, const hlslpp::float4x4 &mid, const hlslpp::float4x4 &cur);

    struct SampleWalk;

    // Planted faults of the worker threads, for tests only.
    struct SamplePlant {
        unsigned lateMs = 0; // each walk waits this long before it starts
        bool fail = false;   // each walk fails
        bool noShades = false;   // each in-between works out its own light
        bool wrongShade = false; // the first kept shade is wrong
    };

    // A private CPU workspace. Only submit connects it to the GPU queues.
    // The caller keeps both frozen inputs alive through the last sample.
    class SamplePair {
    public:
        SamplePair();
        ~SamplePair();
        SamplePair(const SamplePair &) = delete;
        SamplePair &operator=(const SamplePair &) = delete;
        // Worker threads walk the in-betweens of a picture before their ticks
        // (ADR 0023). The count is clamp(processors - 2, 1, 4), or the value
        // of CONKER_SAMPLE_WORKERS from 0 to 8. Zero walks each in-between on
        // the caller at its tick.
        static unsigned defaultWorkers();
        void start(unsigned workers);
        unsigned workers() const;
        // Walk the current task of the next prepare while the endpoint walks.
        // Call it after capture: the walk never reads the vertex loads.
        void early(std::shared_ptr<const SampleTask> current);
        bool prepare(const SampleTask &previous, const SampleTask &current);
        // Walk the in-betweens at these ticks on the workers: first, first + step,
        // and so on below span, with weight tick / span. Step is 60 for every
        // display tick (rt64_conker_clock.h). Current is the task of the last
        // prepare. The configurations are copied from live.
        void schedule(std::shared_ptr<const SampleTask> current, unsigned first, unsigned span, const State &live,
                      unsigned step = 60);
        // The late look: the turn of the picture at this weight, asked as late as possible. The video thread
        // calls it when a walk starts. lead: so many walks run ahead of their pictures (0: each walk on the caller).
        std::function<LateTurn(float weight, bool held)> late;
        static constexpr unsigned Lead = 1;
        unsigned lead = Lead;
        std::chrono::steady_clock::duration ahead{}; // the time of the walk that the last submit() took from a worker, or 0
        bool waited = false; // the last submit() waited for a worker
        // Null means use the complete current picture. The result lives until
        // the next call. The real endpoint is never replaced, even at weight 1.
        const Workload *build(float weight);
        // The worker walk of this tick, for tests and the probe. Wait for it,
        // or give null when it is not ready, failed or was never scheduled.
        const Workload *walkedAt(unsigned tick, bool wait);
        // Upload the worker walk of this tick. Without one, walk the sample
        // here as before.
        bool submit(State &live, const VI &vi, const Presentation &tick, unsigned at = UINT32_MAX);
        // Forget the scheduled ticks. A late walk ends on its own copy of the task.
        void drop();
        // Wait until no walk is queued or walking, for tests. With started,
        // wait only until each queued walk has started.
        void settle(bool started = false);
        const char *failure = nullptr;
        unsigned walks = 0; // walks of a whole task on the caller, for tests and timing
        unsigned uploads = 0, fallbacks = 0, earlyWalks = 0; // worker walks used and ticks walked here
        SamplePlant plant;
        const SpritePair::Counts &sprites() const { return spritePair.counts; }
        const Workload &endpoint() const { return scratch->workloads[slots[1]]; }

    private:
        struct Workers;
        const SampleTask *task = nullptr;
        std::unique_ptr<WorkloadQueue> scratch;
        std::vector<uint8_t> ram;
        std::vector<int32_t> store;
        std::vector<VertexPose> poses;
        SpriteEdits edits;
        SpritePair spritePair;
        // The shades that the walk of the current task made. Its in-betweens use them, on this thread and on the workers.
        std::shared_ptr<const std::vector<Shade>> shades;
        GameFrame frames[2];
        std::vector<bool> turned; // The late look: the views with the late turn
        unsigned lateMain = 0;
        std::vector<PointEnd> ends; // two for each strip of the current task
        uint32_t slots[2] = {0, 1}; // scratch workloads of the previous and the current task
        uint64_t walked[2] = {}; // serials of the tasks in those workloads
        Workers *pool = nullptr;
        SampleWalk *shown = nullptr; // the walk that walkedAt gave
        void decode(const SampleTask &input, unsigned index, const std::vector<VertexPose> *poses,
                    const SpriteEdits *edits = nullptr, State *live = nullptr, const VI *vi = nullptr);
        const char *pose(float weight, std::vector<int32_t> &store, std::vector<VertexPose> &poses, SpriteEdits &edits);
        const Workload *sample(float weight, State *live, const VI *vi);
        void upload(State &state, Workload &work, State &live, const VI &vi);
        bool takeEarly(const SampleTask &current, Workload &into);
        void refill();
        void turn(float weight);
        SampleWalk *take(unsigned tick, bool wait);
        void release(SampleWalk *walk);
    };
}
