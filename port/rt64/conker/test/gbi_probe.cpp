//
// RT64: local changes for Conker. MIT license: see port/rt64/LICENSE.rt64.
//

// The RT64 side of test_ucode.ts: the tasks run through RT64's own interpreter with the Conker GBI
// (src/gbi/rt64_gbi_conker.cpp in the patched tree). After each task the probe prints the shade colour and
// texture coordinates that reached RT64's vertex streams, in the form of ucode_probe.
//
// Usage: conker-gbi-probe --groups baserom.us.z64 runs the cases for frame matching and sample geometry.
// The last line is then "all groups cases passed". A wrong call ends with status 2, a failed case with 1.
// Usage: conker-gbi-probe --samples baserom.us.z64 runs only the clock, the pacing, the wait and the sample geometry with its
// worker threads (a few seconds). The last line is then "sample cases passed".
// Without options, conker-gbi-probe reads tasks. The interpreter builds the draw calls without a GPU.
// Input, repeated:
//   "ram ADDRESS SIZE\n" (hex, decimal) then SIZE bytes in the console's byte order: copied to RDRAM.
//   "task TEXT DATA LIST COMMANDS\n" (hex, hex, hex, decimal): a task that starts on the microcode at TEXT
//     and DATA, with a flat display list of COMMANDS commands at LIST.
// Output for each task: "build N" (the build that RT64 recognised), one "vertex" line for each slot that
// each G_VTX of the list loaded, "texture TILE LEVELS ON" for the last draw if any, "triangles N" (the
// triangles that reached RT64's face list), then "end".

#include "hle/rt64_interpreter.h"
#include "hle/rt64_game_frame.h"
#include "conker/rt64_conker_decal.h"
#include "conker/rt64_conker_sample.h"
#include "session_cases.h"
#include "error_cases.h"
#include "echo_memory.h"
#ifdef _WIN32
#include "end_cases.h"
#else // These cases need fork.
#include "window_cases.h"
#include "menu_cases.h"
#endif
#include "rescale_cases.h"
#include "memory_cases.h"
#include "tile_cases.h"
#include "pack_cases.h"
#include "letter_cases.h"
#include "effect_cases.h"
#include "wide_present.h"
#include "side_copy.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/socket.h>
#endif
#include "conker/rt64_conker_stall.h"
#include "../../../front/frame_rate.h"

#ifndef _WIN32
namespace RT64::Conker { void probeLive(); } // live_probe.cpp
#endif

namespace {
    void interrupt() {}

    int buildOf(const RT64::GBI *gbi) {
        using RT64::GBIUCode;
        if (gbi == nullptr) {
            return -1;
        }

        switch (gbi->ucode) {
        case GBIUCode::ConkerActor:
            return 0;
        case GBIUCode::ConkerActorBS:
            return 1;
        case GBIUCode::ConkerBackground:
            return 4;
        case GBIUCode::ConkerBackgroundBS:
            return 5;
        default:
            return -1;
        }
    }

    uint32_t wordAt(const std::vector<uint8_t> &ram, uint32_t address) {
        uint32_t value;
        memcpy(&value, &ram[address], sizeof(value));
        return value;
    }

    void require(bool ok, const char *what) {
        if (!ok) throw std::runtime_error(what);
    }

    void probeClock() {
        using namespace RT64::Conker;
        for (unsigned hz : {60u, 120u, 144u}) {
            Clock::time_point now{};
            DisplayClock clock;
            uint32_t field = 0;
            auto latch = [&](unsigned gap, int width = 876, const char *cut = nullptr) {
                field += gap; // no latch on the intervening repeats
                now = Clock::time_point(std::chrono::nanoseconds(1'000'000'000LL * field / 60));
                return clock.latch(field, hz, width, 648, now, cut);
            };
            require(latch(1).hold, "first picture");
            unsigned ticks = 0, fields = 0;
            auto end = now;
            for (unsigned gap : {2, 3, 1, 2, 4, 5, 6, 2}) {
                auto interval = latch(gap);
                require(!interval.hold, "variable field gap");
                // On-time latches only: then each interval starts at the later of its latch and the previous
                // endpoint. A latch more than 2 ms late can start before that endpoint (rt64_conker_clock.h).
                require(interval.start == std::max(now, end), "on-time interval start");
                end = interval.due(interval.span);
                for (unsigned i = interval.first; i <= interval.span; i += 60) {
                    require(fields * hz + i == ++ticks * 60, "lost fractional tick");
                    require(i > 0 && i <= gap * hz, "predicted pose");
                }
                fields += gap;
                require(ticks == fields * hz / 60, "display count");
            }
            require(latch(2, 876, "pause").hold && latch(2, 876, "resume").hold, "pause");
            require(latch(2, 1152).hold && latch(2, 0).hold && latch(1).hold, "resize");
            require(latch(7).hold && latch(0).hold, "stall or duplicate");
            auto late = latch(4);
            require(late.first == 60 && late.next(60, late.due(120)) == 120 &&
                    late.next(60, late.due(late.span)) >= late.span, "late GPU");
            require(clock.latch(++field, 0, 876, 648, now).hold &&
                    clock.latch(++field, 30, 876, 648, now).hold &&
                    clock.latch(++field, 30, 876, 648, now).hold, "unknown or low display rate");
            printf("display clock %u Hz: %u fields, %u ticks passed\n", hz, fields, ticks);
        }

        // The frame rate setting (ADR 0023) shows every k-th tick. The weights for a game picture every
        // 2 fields, computed by a separate program; a slash separates the pictures. The endpoint at weight 1
        // shows only when a tick falls on it.
        auto weights = [](unsigned hz, unsigned rate, int pictures) {
            DisplayClock clock;
            uint32_t field = 1;
            auto at = [&] { return Clock::time_point(std::chrono::nanoseconds(1'000'000'000LL * field / 60)); };
            const unsigned step = refreshStep(hz, rate);
            require(clock.latch(field, hz, 876, 648, at(), nullptr, step).hold, "first picture of a frame rate");
            std::string text;
            for (int picture = 0; picture < pictures; ++picture) {
                field += 2;
                const auto interval = clock.latch(field, hz, 876, 648, at(), nullptr, step);
                require(!interval.hold && interval.step == 60 * step, "a frame rate cut");
                if (picture) text += "/ ";
                for (unsigned tick = interval.first; tick <= interval.span; tick += interval.step) {
                    unsigned a = tick, b = interval.span;
                    for (unsigned r; (r = a % b);) a = b, b = r; // b is the greatest common divisor
                    text += tick == interval.span ? "1 " : std::to_string(tick / b) + "/" +
                                                           std::to_string(interval.span / b) + " ";
                }
            }
            return text;
        };
        auto expect = [&](unsigned hz, unsigned rate, int pictures, const std::string &wanted) {
            const auto actual = weights(hz, rate, pictures);
            if (actual != wanted) {
                fprintf(stderr, "%u Hz, rate %u: %s\n", hz, rate, actual.c_str());
                throw std::runtime_error("frame rate weights");
            }
        };
        expect(60, 60, 3, "1/2 1 / 1/2 1 / 1/2 1 ");
        expect(120, 60, 3, "1/2 1 / 1/2 1 / 1/2 1 ");
        expect(240, 60, 3, "1/2 1 / 1/2 1 / 1/2 1 ");
        expect(240, 120, 2, "1/4 1/2 3/4 1 / 1/4 1/2 3/4 1 ");
        expect(144, 60, 5, "5/12 5/6 / 1/4 2/3 / 1/12 1/2 11/12 / 1/3 3/4 / 1/6 7/12 1 ");
        expect(165, 60, 4, "6/11 / 1/11 7/11 / 2/11 8/11 / 3/11 9/11 ");
        // Match refresh rate (0) is today's clock: every tick.
        expect(240, 0, 1, "1/8 1/4 3/8 1/2 5/8 3/4 7/8 1 ");
        expect(144, 0, 2, "5/24 5/12 5/8 5/6 / 1/24 1/4 11/24 2/3 7/8 ");
        // An unknown or low display rate gets no in-between picture, whatever the setting: a hold, or only the
        // endpoint.
        for (unsigned hz : {0u, 24u, 30u}) {
            DisplayClock clock;
            for (uint32_t field = 1; field < 12; field += 2) {
                const auto interval = clock.latch(field, hz, 876, 648, {}, nullptr, refreshStep(hz, 60));
                require(interval.hold || (interval.step == 60 && interval.first >= interval.span),
                        "a frame rate on an unknown or low display");
            }
        }
        // A step of 1 is the clock without a setting, tick for tick.
        for (unsigned hz : {120u, 144u, 165u}) {
            DisplayClock a, b;
            uint32_t field = 0;
            for (unsigned gap : {1, 2, 3, 1, 2, 4, 5, 6, 2}) {
                field += gap;
                const auto now = Clock::time_point(std::chrono::nanoseconds(1'000'000'000LL * field / 60));
                const auto x = a.latch(field, hz, 876, 648, now), y = b.latch(field, hz, 876, 648, now, nullptr, 1);
                require(x.start == y.start && x.span == y.span && x.first == y.first && x.step == y.step &&
                        !x.hold == !y.hold, "a step of 1");
            }
        }
        // A late GPU at every 4th tick of 240 Hz: an expired tick moves to the endpoint, which stays visible.
        {
            DisplayClock clock;
            clock.latch(1, 240, 876, 648, {}, nullptr, 4);
            const auto late = clock.latch(3, 240, 876, 648, {}, nullptr, 4);
            require(late.first == 240 && late.span == 480 && late.next(240, late.due(300)) == 240 &&
                    late.next(240, late.due(480)) == 480, "late GPU at a frame rate");
        }

        using namespace std::chrono_literals;
        DisplayClock clock;
        auto w3 = [&](unsigned field) {
            auto now = Clock::time_point(std::chrono::nanoseconds(1'000'000'000LL * field / 60));
            return clock.latch(field, 120, 876, 648, now);
        };
        w3(294);
        auto a = w3(298), b = w3(300);
        require(b.start == a.due(a.span) && b.due(b.first) == b.start + 8'333'333ns,
                "task 122 must follow task 121 at field 302");
        Presentation tick{b.due(60), b.due(120), 122, 0.25f, true};
        SampleRun run;
        require(run.accept(tick, false, b.start + 14ms) && !run.accept(tick, false, b.start + 21ms) &&
                !run.skipEndpoint(300, 288), "late GPU completion must leave the endpoint visible");
        run.shown = true;
        require(run.skipEndpoint(300, 288) && !run.accept(tick, true, b.start) &&
                !run.accept(tick, false, b.start) && !run.skipEndpoint(300, 288),
                "resize cancels remaining scratch draws and forces the real endpoint");
    }

    // Paced play draws from inproc.cpp's copy of the side list after the game
    // thread reuses the original. A field the copy drops is lost at the draw.
    void probeSideCopy() {
        ConkerMatrix m[2]{};
        m[0].command.index = 7;
        m[1].command.index = 9;
        m[1].source = SIDE_VIEW;
        ConkerGroup g[2]{};
        g[0].id = 3;
        g[1].id = 4;
        g[1].previous = 12;
        g[0].posed = 1;
        g[0].pose[5] = 9;
        ConkerAnchor a[2]{};
        a[0].index = 5;
        a[0].place.origin = 1.0f;
        a[1].index = 11;
        a[1].place.right = 40;
        ConkerSideList side{};
        side.submission.number = 418;
        side.submission.layout = 2;
        side.submission.swap = 1;
        side.submission.paused = 1;
        side.submission.look.total[1] = 77; // The late look
        side.submission.look.on = 1;
        side.restartIds = 1;
        side.matrixCount = 2;
        side.matrices = m;
        side.groups = g;
        side.anchorCount = 2;
        side.anchors = a;
        ConkerSprite sprite[2]{};
        sprite[1].lifetime = 6;
        side.spriteCount = 2;
        side.sprites = sprite;
        side.spriteViews[3].ticks = 2;
        ConkerPoints p[1]{};
        p[0].index = 13;
        p[0].from[3][2] = 6.0f;
        ConkerPointStrip s[1]{};
        s[0].ties[1].id = 21;
        side.pointCount = side.pointStripCount = 1;
        side.points = p;
        side.pointStrips = s;
        ConkerSlide l[2]{};
        l[1] = {17, {3, -4}};
        side.slides = l;
        side.slideCount = 2;
        SideCopy copy;
        copy.assign(side);
        memset(l, 0xff, sizeof l);
        // The game thread can overwrite its arrays as soon as the call returns.
        memset(m, 0xff, sizeof m);
        memset(g, 0xff, sizeof g);
        memset(a, 0xff, sizeof a);
        memset(sprite, 0xff, sizeof sprite);
        side.spriteViews[3].ticks = 9;
        memset(p, 0xff, sizeof p);
        memset(s, 0xff, sizeof s);
        const auto &c = copy.metadata;
        require(c.submission.number == 418 && c.submission.layout == 2 && c.submission.swap == 1 &&
                c.submission.paused == 1 && c.restartIds == 1, "side copy submission");
        require(c.submission.look.total[1] == 77 && c.submission.look.on == 1, "side copy look");
        require(c.matrixCount == 2 && c.matrices == copy.matrices.data() && c.matrices[1].command.index == 9 &&
                c.matrices[1].source == SIDE_VIEW, "side copy matrices");
        require(c.groups == copy.groups.data() && c.groups[0].id == 3 && c.groups[1].previous == 12 &&
                c.groups[0].posed == 1 && c.groups[0].pose[5] == 9, "side copy groups");
        require(c.anchorCount == 2 && c.anchors == copy.anchors.data() && c.anchors[0].index == 5 &&
                c.anchors[0].place.origin == 1.0f && c.anchors[1].place.right == 40, "side copy anchors");
        require(c.spriteCount == 2 && c.sprites == copy.sprites.data() && c.sprites[1].lifetime == 6 &&
                c.spriteViews[3].ticks == 2, "side copy sprites");
        require(c.pointCount == 1 && c.points == copy.points.data() && c.points[0].index == 13 &&
                c.points[0].from[3][2] == 6.0f && c.pointStripCount == 1 && c.pointStrips == copy.strips.data() &&
                c.pointStrips[0].ties[1].id == 21, "side copy points");
        require(c.slideCount == 2 && c.slides == copy.slides.data() && c.slides[1].index == 17 && c.slides[1].step[1] == -4,
                "side copy slides");
        // A wide task can carry anchors without any matrix.
        ConkerAnchor only{};
        only.index = 2;
        ConkerSideList screen{};
        screen.anchorCount = 1;
        screen.anchors = &only;
        copy.assign(screen);
        require(copy.metadata.anchorCount == 1 && copy.metadata.anchors[0].index == 2 &&
                !copy.metadata.matrices && !copy.metadata.groups, "side copy anchors without matrices");
        // A picture whose only moving groups are posed after a level change moves.
        ConkerMatrix pm[2]{};
        pm[1].source = SIDE_VIEW;
        ConkerGroup pg[2]{};
        pg[0].id = 5;
        pg[0].previous = pg[1].previous = UINT32_MAX;
        pg[0].posed = 1;
        pg[0].reason = "detail-level";
        pg[1].reason = "offscreen";
        ConkerSideList posed{};
        posed.matrixCount = 2;
        posed.matrices = pm;
        posed.groups = pg;
        std::string hold;
        copy.assign(posed);
        require(copy.summarize(hold) && hold == "offscreen" && !copy.groups[0].reason, "a posed group moves");
        pg[0].posed = 0;
        hold.clear();
        copy.assign(posed);
        require(!copy.summarize(hold) && hold == "offscreen", "without a pose the picture is held");
        printf("side list copy passed\n");
    }

    // RT64's texture map and the order of State::fullSync: upload or markReused, evict, begin
    // the next slot. The render thread uses the textures at the end. The GPU parts are left out.
    struct CacheRun {
        uint32_t mi = 0;
        std::vector<uint8_t> ram = std::vector<uint8_t>(64);
        RT64::State live{ram.data(), &mi, interrupt}, scratch{ram.data(), &mi, interrupt};
        std::unique_ptr<RT64::Workload> slot = std::make_unique<RT64::Workload>();
        RT64::TextureMap map;
        std::string log;

        void sync(RT64::State &state, uint32_t picture) {
            const uint64_t stamp = slot->submissionFrame;
            const auto uses = [&](auto call) {
                for (uint64_t id = 1; id <= 40; id++) if (picture % id == 0) call(id);
            };
            const auto use = [&](uint64_t id) {
                uint32_t index; interop::float2 scale; interop::float3 size; bool a, b, c;
                return map.use(id, stamp, index, scale, size, a, b, c);
            };
            uses([&](uint64_t id) {
                if (use(id)) return;
                auto *texture = new RT64::Texture();
                texture->width = texture->height = 1;
                map.add(id, stamp, texture);
            });
            std::vector<uint64_t> gone;
            map.evict(state.workloadCounter, gone);
            slot->submissionFrame = state.workloadCounter++;
            uses([&](uint64_t id) {
                if (!use(id)) throw std::runtime_error("a texture left the cache before its draw");
            });
        }

        // What an original picture depends on: its counter and stamp, and the texture in each slot.
        void note() {
            log += std::to_string(live.workloadCounter) + "," + std::to_string(slot->submissionFrame);
            for (uint64_t h : map.hashes) log += ":" + std::to_string(h);
            log += "\n";
        }
    };

#ifndef _WIN32
    // The renderer's stall lines (rt64_conker_stall.h): one write for each line, none for a short wait, one last
    // line in a full log, and a failed write ends the log.
    void probeStall() {
        using namespace RT64;
        int ends[2];
        if (socketpair(AF_UNIX, SOCK_DGRAM, 0, ends) != 0) throw std::runtime_error("stall: no socket pair");
        auto start = [](int fd) {
            setenv("PORT_STALL_FD", std::to_string(fd).c_str(), 1);
            Conker::stallStart();
        };
        auto next = [&](char *line, size_t size) {
            const ssize_t n = recv(ends[0], line, size - 1, MSG_DONTWAIT);
            line[n > 0 ? n : 0] = 0;
            return n > 0 ? size_t(n) : size_t(0);
        };
        char line[256], thread[32], call[32];
        double t, ms;
        long faults;
        unsetenv("PORT_STALL_FD");
        Conker::stallStart();
        Conker::stall(Conker::Clock::now() - std::chrono::milliseconds(100), "video", "none");
        if (next(line, sizeof line)) throw std::runtime_error("stall: a line without PORT_STALL_FD");
        start(ends[1]);
        Conker::stall(Conker::Clock::now(), "video", "short");
        if (next(line, sizeof line)) throw std::runtime_error("stall: a line for a short wait");
        Conker::stall(Conker::Clock::now() - std::chrono::milliseconds(60), "present", "present-fence");
        if (!next(line, sizeof line) ||
            sscanf(line, "stall t=%lf ms=%lf thread=%31s call=%31s faults=%ld", &t, &ms, thread, call, &faults) != 5 ||
            ms < 60 || ms > 1000 || strcmp(thread, "present") || strcmp(call, "present-fence") || faults < 0 ||
            strchr(line, '\n') != line + strlen(line) - 1)
            throw std::runtime_error(std::string("stall: the first write is not one stall line: ") + line);
        if (next(line, sizeof line)) throw std::runtime_error("stall: the line took two writes");
        Conker::stallField();
        if (next(line, sizeof line)) throw std::runtime_error("stall: the renderer wrote a faults line");
        char path[] = "/tmp/conker-stall.XXXXXX";
        const int file = mkstemp(path);
        if (file < 0 || ftruncate(file, 1000000) != 0 || fcntl(file, F_SETFL, O_APPEND) != 0)
            throw std::runtime_error("stall: no full log file"); // as the launcher opens stalls.log
        start(file);
        Conker::stall(Conker::Clock::now() - std::chrono::milliseconds(60), "video", "one");
        Conker::stall(Conker::Clock::now() - std::chrono::milliseconds(60), "video", "two");
        const char full[] = "stall log full thread=renderer\n";
        const bool ended = lseek(file, 0, SEEK_END) == off_t(1000000 + strlen(full)) &&
                           pread(file, line, sizeof line, 1000000) == ssize_t(strlen(full)) && !memcmp(line, full, strlen(full));
        close(file);
        unlink(path);
        if (!ended) throw std::runtime_error("stall: the full log did not end with one line");
        const int broken = open("/dev/full", O_WRONLY);
        start(broken);
        Conker::stall(Conker::Clock::now() - std::chrono::milliseconds(60), "video", "full");
        // The same descriptor now reaches the socket, but the log has ended.
        if (dup2(ends[1], broken) != broken) throw std::runtime_error("stall: no dup2");
        Conker::stall(Conker::Clock::now() - std::chrono::milliseconds(60), "video", "again");
        if (next(line, sizeof line)) throw std::runtime_error("stall: a write after a failed write");
        // A latch has its own limit.
        start(ends[1]);
        Conker::stall(Conker::Clock::now() - std::chrono::milliseconds(120), "video", "latch", 150);
        if (next(line, sizeof line)) throw std::runtime_error("stall: a latch under its limit");
        Conker::stall(Conker::Clock::now() - std::chrono::milliseconds(160), "video", "latch", 150);
        if (!next(line, sizeof line) || !strstr(line, " call=latch ")) throw std::runtime_error("stall: no late latch");
        close(broken);
        unsetenv("PORT_STALL_FD");
        Conker::stallStart();
        close(ends[0]);
        close(ends[1]);
        puts("stall lines passed");
    }
#endif

    void probeSampleAges() {
        auto run = [](unsigned samples) {
            auto r = std::make_unique<CacheRun>();
            r->slot->submissionFrame = 0;
            r->live.workloadCounter = 1;
            for (uint32_t picture = 1; picture <= 3000; picture++) {
                r->sync(r->live, picture);
                r->note();
                // A late GPU or another display rate changes the number of samples.
                for (unsigned k = samples ? picture * samples % 8 : 0; k; k--) {
                    RT64::Conker::sampleFrame(r->scratch, r->live, *r->slot);
                    r->sync(r->scratch, picture);
                }
            }
            return r->log;
        };
        const std::string off = run(0);
        for (unsigned samples : {1, 3, 5, 7})
            if (run(samples) != off) throw std::runtime_error("samples change the texture ages of the original pictures");
        puts("sample texture ages passed");
    }

    // The stencil byte of a draw that writes depth. Each dz goes through the float of RDP::setPrimDepth. The RDP's
    // encoder ORs the indices of all set bits.
    void probeStencilByte() {
        const interop::OtherMode primitive{1u << 2, 0}, face{0, 0}; // G_ZS_PRIM and G_ZS_PIXEL
        for (uint32_t dz = 0; dz <= 0xffff; dz++) {
            uint32_t code = 0;
            for (uint32_t bit = 0; bit < 16; bit++) code |= dz >> bit & 1 ? bit : 0;
            const uint32_t made = RT64::Conker::primitiveDeltaCode((dz & 0xffffU) * (1.0f / 65535.0f));
            const uint8_t raw = uint8_t(dz * 37);
            if (made != code || RT64::Conker::stencilByte(primitive, made, raw) != (code | (raw & 0xf0)) ||
                RT64::Conker::stencilByte(face, made, raw) != raw)
                throw std::runtime_error("the stencil byte of dz " + std::to_string(dz));
        }
        puts("stencil bytes passed");
    }

    void probeGroupErrors(RT64::RSP &rsp) {
        ConkerMatrix m{};
        ConkerGroup g{};
        g.id = 7;
        ConkerSideList side{};
        side.matrixCount = 1;
        side.matrices = &m;
        side.groups = &g;
        RT64::Conker::Groups groups;
        groups.side = &side;
        groups.list = &m;
        for (unsigned test = 0; test < 3; test++) {
            groups.reset(rsp);
            groups.camera = 7;
            groups.expanded = true;
            if (test == 0) groups.matrix(rsp, &g, 3);
            if (test == 1) {
                groups.depth = 10;
                groups.matrix(rsp, &m, 2);
            }
            if (test == 2) groups.pop(rsp, 1);
            groups.matrix(rsp, &m, 7);
            require(groups.failure && !groups.camera && !groups.expanded && !groups.cursor && groups.depth <= 10, "group hold");
        }
        groups.reset(rsp);
        groups.matrix(rsp, &m, 7);
        require(!groups.failure && groups.camera == 7 && groups.cursor == 1, "group recovery");
    }

    // Exercise the same interpreter, group hooks, vertex streams and
    // GameFrame maps as play. No rendering or mock matching here.
    void probeGroups(const char *path, RT64::Interpreter &interpreter, RT64::State &state,
                     RT64::WorkloadQueue &queue, std::vector<uint8_t> &ram) {
        using namespace RT64;
        probeGroupErrors(*state.rsp);
        std::ifstream rom(path, std::ios::binary);
        auto copy = [&](unsigned dst, unsigned offset, unsigned bytes) {
            rom.seekg(0x2d4b0 + offset);
            for (unsigned i = 0; i < bytes; i++) ram[(dst + i) ^ 3] = uint8_t(rom.get());
            require(bool(rom), "US microcode read");
        };
        // US gUcodeRomTable, as in test_ucode.ts.
        struct Code { unsigned build, text, size, data; };
        const Code codes[] = {{0, 0x4560, 0x1510, 0x10460}, {1, 0x6f80, 0x1530, 0x111e0},
                              {4, 0x99e0, 0x14a0, 0x11f60}, {5, 0xc320, 0x14a0, 0x12ce0}};
        for (unsigned i = 0; i < 4; i++) {
            copy(0x10000 + 0x4000*i, codes[i].text, codes[i].size);
            copy(0x12000 + 0x4000*i, codes[i].data, 0x800);
        }
        for (unsigned i = 0; i < 4; i++) ram[(0x30000 + 10*i + 1) ^ 3] = 1; // fixed identity
        // Four corners around the CPU anchor, shared by the two triangles.
        ram[0x31011 ^ 3] = ram[0x31023 ^ 3] = 1;
        ram[0x31030 ^ 3] = ram[0x31031 ^ 3] = ram[0x31042 ^ 3] = ram[0x31043 ^ 3] = 255;
        for (bool wide : {false, true}) for (unsigned code = 0; code < 4; code++) {
            GameFrame frames[2];
            unsigned world[2][4][10]{}, proj[2][4][10]{};
            for (unsigned f = 0; f < 2; f++) {
                queue.writeCursor = int(f);
                Workload &work = queue.workloads[f];
                auto &rsp = *state.rsp;
                std::vector<ConkerMatrix> matrices;
                std::vector<ConkerAnchor> anchors;
                std::vector<ConkerGroup> groups;
                std::vector<uint32_t> words;
                auto emit = [&](uint32_t w0, uint32_t w1) {
                    words.push_back(w0);
                    words.push_back(w1);
                };
                int player = 0;
                auto matrix = [&](unsigned flags, unsigned id) {
                    ConkerMatrix m{};
                    m.command.index = unsigned(words.size()/2);
                    m.command.view = id ? player : 4;
                    if (flags & 4) m.source = !id ? SIDE_HUD : flags == 7 ? SIDE_PROJECTION : SIDE_VIEW;
                    matrices.push_back(m);
                    ConkerGroup g{};
                    g.id = id;
                    groups.push_back(g);
                    emit(0xda380000 | flags, 0x30000);
                };
                auto vertex = [&]() { emit(0x01001002, 0x31000); };
                unsigned reload = (code + 1) % 4;
                for (unsigned i = 0; i < 4; i++) {
                    unsigned v = f ? 3-i : i;
                    player = int(v);
                    unsigned id = 10*v + ((f && v == 2) ? 100 : 10);
                    matrix(7, id);
                    matrix(5, id);
                    matrix(3, id+1);
                    vertex();
                    matrix(0, id+2); // push, multiply
                    emit(0xe1000000, 0x12000 + 0x4000*reload);
                    emit(0xdd0007ff, 0x10000 + 0x4000*reload);
                    vertex();
                    emit(0xd8380002, 64);
                    vertex(); // parent ID, second use
                    ConkerPlacement art{};
                    art.origin = 73;
                    art.right = 146;
                    art.bottom = 108;
                    anchors.push_back({unsigned(words.size()/2), art});
                    matrix(7, 0);
                    vertex(); // screen span, no model load
                    matrix(7, id);
                    matrix(5, id);
                    vertex(); // back to this view's model
                    if (!i) {
                        art.origin = 146;
                        anchors.push_back({unsigned(words.size()/2), art});
                    }
                    matrix(3, 0);
                    emit(0x01001002, 0x31000); // CPU anchor
                    matrix(3, 0);
                    emit(0x0100400a, 0x31010); // bone 4
                    emit(0x05000204, 0);
                    emit(0x05000608, 0);
                }
                ConkerPlacement strip{};
                strip.right = 292;
                strip.bottom = 216;
                strip.origin = 146;
                strip.cut = -8;
                strip.edge = -1;
                anchors.push_back({unsigned(words.size()/2), strip});
                emit(0xe4020020, 0);
                emit(0xe1000000, 64u << 16);
                emit(0xf1000000, 0x04000400);
                // A 16-pixel image centered at -16. Both X fields are zero.
                strip.edge = 0;
                strip.cut = -24 * 4;
                strip.cutRight = -8 * 4;
                anchors.push_back({unsigned(words.size()/2), strip});
                emit(0xe4000020, 0);
                emit(0xe1000000, (256u + 24u) << 21);
                emit(0xf1000000, 0x04000400);
                emit(0xf6020020, 0);
                // Wide play reads the software's copy of the screen: this rectangle is stretched to
                // the whole width. The next one has no anchor and keeps RT64's own choice.
                ConkerPlacement copy{};
                copy.stretch = 1;
                anchors.push_back({unsigned(words.size()/2), copy});
                emit(0xe4200040, 0);
                emit(0xe1000000, 0);
                emit(0xf1000000, 0x04000400);
                emit(0xe4200040, 0);
                emit(0xe1000000, 0);
                emit(0xf1000000, 0x04000400);
                emit(0xdf000000, 0);
                ConkerSideList side{};
                side.anchors = anchors.data();
                side.anchorCount = unsigned(anchors.size());
                side.submission.layout = 3;
                side.matrixCount = unsigned(matrices.size());
                side.matrices = matrices.data();
                auto *list = ram.data() + 0x80000;
                memcpy(list, words.data(), words.size()*4);
                auto run = [&](bool enabled, bool expand) {
                    work.begin(f);
                    work.addFramebufferPair(0x700000, G_IM_FMT_RGBA, G_IM_SIZ_16b, 320, 0x740000);
                    rsp.reset();
                    side.groups = enabled ? groups.data() : nullptr;
                    rsp.conkerGroups.side = enabled || expand ? &side : nullptr;
                    rsp.conkerGroups.wide = expand;
                    rsp.conkerGroups.list = list;
                    interpreter.loadUCodeGBI(0x10000 + 0x4000*code, 0x12000 + 0x4000*code, true);
                    require(buildOf(interpreter.hleGBI) == int(codes[code].build), "initial build");
                    interpreter.processDisplayLists(0x80000, reinterpret_cast<DisplayList *>(list));
                    state.flush();
                    require(rsp.conkerGroups.anchor == (expand ? side.anchorCount : 0) &&
                            !rsp.conkerGroups.screenModel.right, "HUD anchor count or world restore");
                    auto &pair = work.fbPairs[0];
                    unsigned models = 0;
                    for (unsigned p = 0; p + 1 < pair.projectionCount; ++p) {
                        const auto &projection = pair.projections[p];
                        for (unsigned j = 0; j < projection.gameCallCount; ++j) {
                            const auto &call = projection.gameCalls[j].callDesc;
                            if (!call.conkerArt.right) continue;
                            require(call.conkerArt.origin == 146, "stale HUD projection");
                            models += call.triangleCount;
                        }
                    }
                    require(models == (expand ? 2u : 0u), "HUD model draw ownership");
                    auto &rects = pair.projections[pair.projectionCount-1];
                    require(rects.gameCallCount == (expand ? 6u : 4u), "scope and strip call count");
                    require(!rects.gameCalls[rects.gameCallCount-1].callDesc.conkerArt.right &&
                            !rects.gameCalls[rects.gameCallCount-3].callDesc.conkerArt.right, "anchor leak");
                    const auto &copied = rects.gameCalls[rects.gameCallCount-2].callDesc;
                    const auto &after = rects.gameCalls[rects.gameCallCount-1].callDesc;
                    require(copied.rectAspect == (expand ? G_EX_ASPECT_STRETCH : G_EX_ASPECT_AUTO) &&
                            copied.conkerArt.stretch == (expand ? 1 : 0) && !copied.conkerArt.right,
                            "software copy stretched in wide play only");
                    require(after.rectAspect == G_EX_ASPECT_AUTO && !after.conkerArt.stretch, "stretch leak");
                    for (unsigned j = 0; j + 2 < rects.gameCallCount; ++j)
                        require(rects.gameCalls[j].callDesc.rectAspect == G_EX_ASPECT_AUTO, "stretch on HUD art");
                    if (expand) {
                        auto &edge = rects.gameCalls[0].callDesc;
                        auto &tile = rects.gameCalls[1].callDesc;
                        require(edge.conkerArt.edge == -1 && !edge.rectDsdx && !tile.conkerArt.edge &&
                                tile.rect.ulx == -8 && tile.rectDsdx == 1024, "scope cut or step");
                        const auto &image = rects.gameCalls[2].callDesc;
                        RenderViewport vp;
                        Conker::placeArt(vp, image.conkerArt, image.rect, 384, 1);
                        require(vp.x == 22 && vp.width == 16, "fully clipped strip at 16:9");
                    }
                    require(buildOf(interpreter.hleGBI) == int(codes[reload].build), "reload build");
                    require(rsp.conkerGroups.cursor == (enabled || expand ? side.matrixCount : 0), "matrix count");
                    for (unsigned j = 0; j < work.drawData.vertexCount(); ++j) {
                        const auto &data = work.drawData;
                        unsigned pi = data.viewProjIndices.at(j);
                        const auto &pg = data.transformGroups.at(data.viewProjTransformGroups.at(pi));
                        require(pg.aspectMode == (expand && j % 10 != 3 ? G_EX_ASPECT_STRETCH : G_EX_ASPECT_AUTO),
                                "projection aspect on reload or screen span");
                        if (expand && !enabled) require(pg.matrixId == G_EX_ID_IGNORE, "interpolation off");
                    }
                    rsp.conkerGroups = {};
                };
                run(false, false);
                const DrawData control = work.drawData;
                if (wide) run(false, true);
                run(true, wide);
                const auto &d = work.drawData;
                require(d.vertexCount() == 40, "group vertex count");
                auto equal = [](const auto &a, const auto &b) {
                    return a.size() == b.size() && (a.empty() || !memcmp(a.data(), b.data(), a.size()*sizeof(a[0])));
                };
                require(d.faceIndices.size() == 24 && d.faceIndices == control.faceIndices &&
                        d.worldIndices == control.worldIndices && d.viewProjIndices == control.viewProjIndices &&
                        d.posFloats == control.posFloats && d.tcFloats == control.tcFloats &&
                        d.normColBytes == control.normColBytes && d.modifyPosUints == control.modifyPosUints &&
                        equal(d.worldTransforms, control.worldTransforms) &&
                        equal(d.viewProjTransforms, control.viewProjTransforms), "endpoint changed");
                for (unsigned i = 0; i < 4; i++) {
                    unsigned v = f ? 3-i : i, id = 10*v + ((f && v == 2) ? 100 : 10);
                    for (unsigned j = 0; j < 10; j++) {
                        unsigned idx = d.worldIndices.at(10*i+j);
                        world[f][v][j] = idx;
                        const auto &g = d.transformGroups.at(d.worldTransformGroups.at(idx));
                        unsigned want = (j == 3 || j >= 5) ? 0 : id + (j == 1 ? 2 : 1);
                        require(g.matrixId == want, "wrong model, pop or quad group");
                        // Reload resets the clip ratios. A new viewport record
                        // can refer to the same camera.
                        auto pi = d.viewProjIndices.at(10*i+j);
                        proj[f][v][j] = pi;
                        const auto &pg = d.transformGroups.at(d.viewProjTransformGroups.at(pi));
                        require(pg.matrixId == (j == 3 ? 0 : id) && pg.ordering == G_EX_ORDER_LINEAR,
                                "lost projection on reload or screen span");
                        GfxCommand cmd[2]{};
                        unsigned m = want != 0;
                        gEXMatrixGroup(cmd, want, m, 0, 0, m, m, m, 0, 0, 0, 0, G_EX_ORDER_LINEAR, 0, 0, 0, 0);
                        unsigned fields = (g.decompose << 2) | (g.positionInterpolation << 3) |
                            (g.rotationInterpolation << 5) | (g.scaleInterpolation << 7) | (g.skewInterpolation << 9) |
                            (g.perspectiveInterpolation << 11) | (g.vertexInterpolation << 13) |
                            (g.tileInterpolation << 15) | (g.ordering << 17) | (g.editable << 19) |
                            (g.aspectMode << 20) | (g.texcoordInterpolation << 22) | (g.lookAtInterpolation << 24);
                        require(cmd[1].values.word0 == fields, "gEXMatrixGroup encoding");
                    }
                }
                uint32_t index = f;
                frames[f].set(queue, &index, 1);
                frames[f].buildTransformIdMap(work, work.transformIdMap, work.transformIgnoredIds);
            }
            bool velocity, tiles, look;
            frames[1].match(nullptr, queue, frames[0], nullptr, velocity, tiles, look);
            const auto &map = frames[1].frameMap.workloads.at(1);
            require(!velocity && !tiles && !look && map.mapped && map.prevWorkloadIndex == 0, "workload mapping");
            for (unsigned v = 0; v < 4; v++) {
                for (unsigned j = 0; j < 10; j++) {
                    const auto &camera = map.viewProjections.at(proj[1][v][j]);
                    require(camera.mapped == (v != 2 && j != 3) &&
                            (!camera.mapped || camera.prevTransformIndex == proj[0][v][0]),
                            "wrong matched projection index");
                    const auto &m = map.transforms.at(world[1][v][j]);
                    require(m.mapped == (v != 2 && (j < 3 || j == 4)) &&
                            (!m.mapped || m.prevTransformIndex == world[0][v][j]),
                            "wrong matched model index");
                }
            }
            uint32_t extra[] = {0, 0}, cur = 1;
            frames[0].set(queue, extra, 2);
            frames[1].set(queue, &cur, 1);
            // Start the middle picture of 2, 1, 1 with a fresh workload map.
            queue.workloads[cur].transformIdMap.clear();
            queue.workloads[cur].transformIgnoredIds.clear();
            frames[1].match(nullptr, queue, frames[0], nullptr, velocity, tiles, look);
            require(!frames[1].frameMap.workloads.at(cur).mapped, "mismatched task sequence");
            frames[0].set(queue, extra, 1);
            frames[0].match(nullptr, queue, frames[1], nullptr, velocity, tiles, look);
            const auto &recovered = frames[0].frameMap.workloads.at(0);
            const auto &model = recovered.transforms.at(world[0][0][0]);
            require(recovered.mapped && recovered.prevWorkloadIndex == cur && model.mapped &&
                    model.prevTransformIndex == world[1][0][0], "model recovery after task mismatch");
            printf("build %u groups passed (wide %d)\n", codes[code].build, wide);
        }
    }
}

#include "sample_cases.h"
#include "echo_cases.h"
#include "sprite_cases.h"
#include "point_cases.h"
#include "slide_cases.h"
#include "depth_cases.h"
#include "pace_cases.h"
#include "wait_cases.h"
#include "refresh_cases.h"
#include "fps_cases.h"
#include "late_cases.h"

namespace {
    // A wrong call must not look like a pass.
    int wrongCall(const std::string &reason) {
        fprintf(stderr, "conker-gbi-probe: %s. Call: conker-gbi-probe --groups baserom.us.z64\n", reason.c_str());
        return 2;
    }

    // The reason why the cases cannot use this file, or nothing for the US ROM (the file of conker.us.sha1).
    std::string romProblem(const char *path) {
        std::ifstream rom(path, std::ios::binary);
        std::vector<char> bytes(1 << 20);
        size_t size = 0;
        XXH3_state_t hash;
        XXH3_64bits_reset(&hash);
        while (rom.read(bytes.data(), bytes.size()), rom.gcount() > 0) {
            XXH3_64bits_update(&hash, bytes.data(), size_t(rom.gcount()));
            size += size_t(rom.gcount());
        }
        if (!size) return std::string("cannot read ") + path;
        if (XXH3_64bits_digest(&hash) != 0x23fbba2dbcf2fd8eull) return std::string(path) + " is not the US ROM";
        return {};
    }
}

int main(int argc, char **argv) try {
    using namespace RT64;
#ifdef _WIN32
    if (argc == 3 && !strcmp(argv[1], "--end")) return Conker::runEnd(argv[2]);
    _setmode(_fileno(stdin), _O_BINARY); // The RAM bytes of the input are not text.
#endif
    // RDRAM as an emulator holds it: each 32-bit word in host order.
    std::vector<uint8_t> ram(0x800000);
    uint32_t mi = 0;

    const bool groups = argc > 1 && !strcmp(argv[1], "--groups");
    const bool samples = argc > 1 && !strcmp(argv[1], "--samples");
    if (argc > 1 && !groups && !samples) return wrongCall(std::string("unknown option ") + argv[1]);
    if ((groups || samples) && argc != 3) return wrongCall(std::string(argv[1]) + " needs the US ROM and no other argument");
    if (groups || samples) {
        const std::string problem = romProblem(argv[2]);
        if (!problem.empty()) return wrongCall(problem);
    }
    else if (isatty(STDIN_FILENO)) {
        fputs("conker-gbi-probe: waiting for tasks on standard input. "
              "For the cases, call: conker-gbi-probe --groups baserom.us.z64\n", stderr);
    }

    // The test lists never submit a workload. Only the interpreter and its CPU buffers are needed.
    Interpreter interpreter;
    EmulatorConfiguration config{};
    EnhancementConfiguration enhancements{};
    auto queue = std::make_unique<WorkloadQueue>();
    State state(ram.data(), &mi, interrupt);
    state.ext = {};
    state.ext.interpreter = &interpreter;
    state.ext.emulatorConfig = &config;
    state.ext.enhancementConfig = &enhancements;
    state.ext.workloadQueue = queue.get();
    interpreter.setup(&state);
    state.rdp->setGBI();

    // A colour image, so that the vertices have a framebuffer pair to go to.
    state.rdp->setColorImage(G_IM_FMT_RGBA, G_IM_SIZ_16b, 320, 0x700000);
    state.rdp->setDepthImage(0x740000);
    state.rdp->checkFramebufferPair();

    if (samples) {
        probeClock();
        Conker::probePace();
        Conker::probeWait();
        Conker::probeRefreshes();
        probeSamples(argv[2], *queue, ram);
        puts("sample cases passed");
        return 0;
    }
    if (groups) {
        probeClock();
        Conker::probePace();
        Conker::probeWait();
        Conker::probeFps();
        Conker::probeLate();
        probeSideCopy();
        probeSampleAges();
        probeStencilByte();
#ifndef _WIN32
        probeStall();
#endif
        Conker::probeSession();
        Conker::probeErrors();
        Conker::probeEchoMemory();
#ifdef _WIN32
        Conker::probeEnds();
#else
        Conker::probeWindow();
        Conker::probeMenu();
#endif
        Conker::probeRescale();
#ifndef _WIN32
        Conker::probeLive();
#endif
        Conker::probePresentation();
        Conker::probeCardMemory();
        Conker::probeScreenEffects();
        Conker::probeTileReuse();
        Conker::probeTileScale();
        Conker::probeTileWithoutLine(state);
        Conker::probeOneFilePack(argv[2]);
        Conker::probePackReader();
        Conker::probePictureMemory();
        Conker::probePackCache(1);
        Conker::probePackCache(4);
        Conker::probeLetters(argv[2]);
        probeGroups(argv[2], interpreter, state, *queue, ram);
        probeSamples(argv[2], *queue, ram);
        probeSprites(argv[2], *queue, ram);
        probePoints(argv[2], *queue, ram);
        probeSlides(argv[2], *queue, ram);
        probeDepthLimit(argv[2], *queue, ram);
        probePanes(argv[2], *queue, ram);
        probeTileMatch(argv[2], *queue, ram);
        probeShadowSoftening(argv[2], *queue, ram);
        probeTintStrips(argv[2], *queue, ram);
        probeEcho(argv[2], *queue, ram);
        puts("all groups cases passed");
        return 0;
    }

    const auto &drawData = [&]() -> const DrawData & {
        return state.ext.workloadQueue->workloads[state.ext.workloadQueue->writeCursor].drawData;
    };

    char line[256];
    while (fgets(line, sizeof(line), stdin)) {
        uint32_t address, size, text, data, list, commands;
        if (sscanf(line, "ram %x %u", &address, &size) == 2) {
            if (size > ram.size() || address > ram.size() - size) {
                throw std::runtime_error("ram range");
            }

            std::vector<uint8_t> bytes(size);
            if (fread(bytes.data(), 1, size, stdin) != size) {
                throw std::runtime_error("truncated ram");
            }

            for (uint32_t i = 0; i < size; i++) {
                ram[(address + i) ^ 3] = bytes[i];
            }
        }
        else if (sscanf(line, "task %x %x %x %u", &text, &data, &list, &commands) == 4) {
            const uint32_t first = drawData().vertexCount();
            const size_t faces = drawData().faceIndices.size();
            interpreter.loadUCodeGBI(text, data, true);
            printf("build %d\n", buildOf(interpreter.hleGBI));
            if (interpreter.hleGBI == nullptr) {
                printf("end\n");
                continue;
            }

            interpreter.processDisplayLists(list, reinterpret_cast<DisplayList *>(&ram[list]));

            // Each G_VTX appends its slots to the vertex streams in order.
            const DrawData &d = drawData();
            uint32_t vertex = first;
            for (uint32_t c = 0; c < commands; c++) {
                const uint32_t w0 = wordAt(ram, list + 8 * c);
                if ((w0 >> 24) != 0x01) {
                    continue;
                }

                const uint32_t count = (w0 >> 12) & 255, end = (w0 >> 1) & 127;
                for (uint32_t slot = end - count; slot < end; slot++, vertex++) {
                    if (vertex >= d.vertexCount()) {
                        throw std::runtime_error("a G_VTX reached no vertex stream");
                    }

                    const uint8_t *rgba = &d.normColBytes[4 * vertex];
                    const int s = int(std::lround(d.tcFloats[2 * vertex] * 32.0f));
                    const int t = int(std::lround(d.tcFloats[2 * vertex + 1] * 32.0f));
                    printf("vertex %u %02x%02x%02x%02x %04x %04x\n", slot, rgba[0], rgba[1], rgba[2], rgba[3],
                        uint16_t(s), uint16_t(t));
                }
            }

            if (vertex != d.vertexCount()) {
                throw std::runtime_error("the vertex streams hold more vertices than the list loaded");
            }

            if (d.faceIndices.size() > faces) {
                const auto &draw = state.drawCall;
                printf("texture %u %u %u\n", draw.textureTile, draw.textureLevels, draw.textureOn);
            }
            printf("triangles %zu\n", (d.faceIndices.size() - faces) / 3);
            printf("end\n");
            fflush(stdout);
        }
        else {
            throw std::runtime_error("unknown input line");
        }
    }

    return 0;
}
catch (const std::exception &e) {
    fprintf(stderr, "conker-gbi-probe: %s\n", e.what());
    return 1;
}
