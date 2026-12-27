// The local GBI for Conker. The machine's stack and group stack have the same
// depth. Only replace RT64's active group, even on a push.
#pragma once
#include "../side_list.h"
#include "hle/rt64_projection.h"
#include "rt64_conker_ucode.h"
#include <cstdio>
#include <vector>

namespace RT64::Conker {
    // Transform indices are assigned at G_VTX, before a face or an
    // explicit vertex edit can change the number of global vertices.
    struct VertexLoad {
        uint16_t world, projection, firstWorld;
        Projection::Type type;
    };

    struct Groups {
        const ConkerSideList *side = nullptr;
        const void *list = nullptr;
        unsigned cursor = 0, depth = 0;
        uint32_t model[11]{}, owner[11]{}, camera = 0;
        uint16_t firstWorld[11]{};
        bool sky = false, matching = false;
        // Under the light of a shadow. The light stands still, and the bones of the silhouette move.
        static constexpr uint32_t Light = UINT32_MAX;
        bool light = false;
        bool wide = false, expanded = false;
        unsigned anchor = 0;
        ConkerPlacement rect{}, screenModel{};

        void align(const void *command, uint32_t w0) {
            rect = {};
            if (!wide || !side) return;
            const unsigned op = w0 >> 24;
            if (op == 0xff || (op == 0xda && (w0 & 4))) screenModel = {};
            if (anchor >= side->anchorCount) return;
            const auto &a = side->anchors[anchor];
            if (uintptr_t(command) != uintptr_t(list) + 8 * a.index) return;
            ++anchor;
            if (op == 0xda) screenModel = a.place;
            else if (op == 0xe4 || op == 0xf6) rect = a.place;
        }
        // Sliding textures of an in-between picture (ConkerSlide). Slid is how far each tile lies from its place in the
        // packet, in quarter texels.
        const std::vector<ConkerSlide> *slides = nullptr;
        float slideWeight = 1, slid[8][2]{};
        size_t slideNext = 0;

        // For each command that sets the place of a tile. Only a G_SETTILESIZE of the list slides.
        void slide(const void *command, uint32_t tile, bool size) {
            float (&s)[2] = slid[tile & 7];
            s[0] = s[1] = 0;
            if (!size || !slides || !list) return;
            const uintptr_t index = (uintptr_t(command) - uintptr_t(list)) / 8;
            while (slideNext < slides->size() && (*slides)[slideNext].index < index) slideNext++;
            if (slideNext == slides->size() || (*slides)[slideNext].index != index) return;
            for (int a = 0; a < 2; a++) s[a] = (*slides)[slideNext].step[a] * (slideWeight - 1);
        }

        const char *failure = nullptr;
        std::vector<VertexLoad> *record = nullptr;
        const std::vector<VertexPose> *poses = nullptr;
        size_t load = 0;
        // The shades of each vertex load, 32 places a load: see VertexPose.
        std::vector<Shade> *keep = nullptr;
        const std::vector<Shade> *known = nullptr;

        VertexPose pose() const {
            VertexPose p = poses && load < poses->size() ? (*poses)[load] : VertexPose{};
            if (keep && 32 * (load + 1) <= keep->size()) p.keep = keep->data() + 32 * load;
            if (known && 32 * (load + 1) <= known->size()) p.known = known->data() + 32 * load;
            return p;
        }

        template<class Unit>
        void vertices(Unit &rsp) {
            if (!record || failure) return;
            if (load == record->size()) return hold(rsp, "extra vertex load");
            // A pop gives the restored matrix a new RT64 transform index.
            // Keep its first use on the stack, but never reuse it in a
            // screen pass or under another camera. Index zero is identity.
            const uint16_t world = rsp.curTransformIndex;
            const bool moving = modelId() != G_EX_ID_IGNORE;
            if (moving && !firstWorld[depth]) firstWorld[depth] = world;
            (*record)[load++] = {world, rsp.curViewProjIndex, moving ? firstWorld[depth] : world,
                                 rsp.getCurrentProjectionType()};
        }

        template<class Unit>
        void apply(Unit &rsp, uint32_t id, bool projection) {
            const bool move = id != G_EX_ID_IGNORE;
            const bool rotationOnly = projection && sky;
            rsp.matrixId(id, false, projection, move, move && !rotationOnly, move, move && !projection,
                         false, move && projection && !rotationOnly, false, false, false, false,
                         G_EX_ORDER_LINEAR, projection && expanded ? G_EX_ASPECT_STRETCH : G_EX_ASPECT_AUTO,
                         G_EX_EDIT_NONE, false, false);
        }

        uint32_t modelId() const {
            // A screen load masks the model even if no model load follows it.
            // Only its original world projection can restore it.
            return pass() && !sky && owner[depth] == pass() ? model[depth] : G_EX_ID_IGNORE;
        }

        uint32_t pass() const {
            return light ? Light : camera;
        }

        template<class Unit>
        void applyModel(Unit &rsp) {
            // Only the first use of this stack entry consumes a linear
            // match. Leave the live groups and the sample draws intact.
            apply(rsp, matching && firstWorld[depth] ? G_EX_ID_IGNORE : modelId(), false);
        }

        template<class Unit>
        void restore(Unit &rsp) {
            if (!side) return;
            apply(rsp, camera, true);
            applyModel(rsp);
        }

        template<class Unit>
        void reset(Unit &rsp) {
            depth = cursor = camera = model[0] = 0;
            firstWorld[0] = 0;
            sky = expanded = light = false;
            anchor = 0;
            screenModel = rect = {};
            failure = nullptr;
            load = 0;
            slideNext = 0;
            for (auto &s : slid) s[0] = s[1] = 0;
            restore(rsp);
        }

        // The software walker can continue after a draw error. A bad tag
        // must never terminate play or pair the rest of this task by guess.
        template<class Unit>
        void hold(Unit &rsp, const char *reason) {
            failure = reason;
            fprintf(stderr, "Conker: holding task at matrix %u (%s)\n", cursor, reason);
            camera = 0;
            expanded = light = false;
            restore(rsp);
        }

        template<class Unit>
        void matrix(Unit &rsp, const void *command, uint32_t w0) {
            if (!side || failure) return;
            if (cursor >= side->matrixCount ||
                uintptr_t(command) != uintptr_t(list) + 8 * side->matrices[cursor].command.index)
                return hold(rsp, "command index");
            const uint32_t id = side->groups ? side->groups[cursor].id : G_EX_ID_IGNORE;
            if (w0 & 4) {
                const auto &m = side->matrices[cursor];
                sky = m.source == SIDE_SKY;
                light = m.source == SIDE_SHADOW;
                expanded = wide && m.command.view >= 0 && m.command.view <= side->submission.layout &&
                    (sky || m.source == SIDE_PROJECTION || m.source == SIDE_VIEW);
                camera = id;
                apply(rsp, id, true);
            }
            else {
                if (!(w0 & 1)) {
                    if (depth == 10) return hold(rsp, "stack overflow");
                    depth++;
                }
                model[depth] = id;
                owner[depth] = pass();
                firstWorld[depth] = 0;
            }
            cursor++;
            applyModel(rsp);
        }

        template<class Unit>
        void pop(Unit &rsp, unsigned count) {
            if (!side || failure) return;
            if (count > depth) return hold(rsp, "stack underflow");
            depth -= count;
            applyModel(rsp);
        }
    };
}
