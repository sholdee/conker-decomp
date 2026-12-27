// The local GBI for Conker, ADR 0023: smooth corner points. A rope has no matrix that moves. The CPU places its corner points
// in world space for each picture (port/src/play/play_points.c). An in-between picture draws each point between its place in
// the previous picture and its place in this one. An end on a bone follows the bone of the in-between picture.
#pragma once
#include "../side_list.h"
#include "rt64_conker_ucode.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace RT64::Conker {
    // A matrix with row vectors, as RT64 and the game store it.
    using PointMatrix = float[4][4];

    struct SamplePoints {
        struct Load {
            uint32_t load; // number of the G_VTX in the task
            uint32_t strip, count;
            float from[POINT_CORNERS][3], to[POINT_CORNERS][3], along[POINT_CORNERS];
        };
        std::vector<Load> loads;
        std::vector<ConkerPointStrip> strips;

        size_t corners() const { return loads.size() * POINT_CORNERS; }

        // The packet's words and payload, in console order. A list that does not fit the packet moves nothing.
        void capture(const ConkerSideList &side, const std::vector<uint32_t> &words, const std::vector<uint8_t> &payload,
                     uint32_t base) {
            loads.clear();
            strips.clear();
            if (!side.pointCount || !side.points) return;
            if (side.pointStrips) strips.assign(side.pointStrips, side.pointStrips + side.pointStripCount);
            loads.reserve(side.pointCount);
            uint32_t n = 0, next = 0;
            for (uint32_t i = 0; i < words.size()/2 && next < side.pointCount; i++) {
                if (words[2*i] >> 24 != 1) continue;
                const uint32_t load = n++;
                const ConkerPoints &p = side.points[next];
                if (p.index != i) continue;
                next++;
                const uint32_t at = words[2*i+1] - base;
                if (p.count > POINT_CORNERS || p.count != (words[2*i] >> 12 & 255) ||
                    (p.strip != POINTS_FREE && p.strip >= strips.size()) ||
                    payload.size() < 16*p.count || at > payload.size() - 16*p.count) break;
                Load &l = loads.emplace_back();
                l.load = load;
                l.strip = p.strip;
                l.count = p.count;
                for (uint32_t k = 0; k < p.count; k++) {
                    const Vtx v = readVertex(payload.data() + at + 16*k, Layout::Console);
                    l.along[k] = p.along[k];
                    for (int a = 0; a < 3; a++) {
                        l.from[k][a] = p.from[k][a];
                        l.to[k][a] = v.ob[a];
                    }
                }
            }
            if (next == side.pointCount && loads.size() == next) return;
            loads.clear();
            strips.clear();
        }
    };

    // An end of a strip on a bone, for one pair of pictures.
    struct PointEnd {
        enum { Free, Moving, Held } state = Free;
        uint32_t transform = 0; // of the bone in this picture, when it moves
        float previous[3], current[3]; // the end on the bone in the two pictures

        static void place(float out[3], const float offset[3], const PointMatrix &m) {
            for (int a = 0; a < 3; a++)
                out[a] = offset[0]*m[0][a] + offset[1]*m[1][a] + offset[2]*m[2][a] + m[3][a];
        }

        // How far the end lies from the line between the two pictures. The bone's own path is an arc. A bone that
        // stands still keeps its end.
        void bend(float out[3], const ConkerPointTie &tie, const PointMatrix *bone, float weight) const {
            float at[3];
            if (state == Moving) place(at, tie.offset, *bone);
            for (int a = 0; a < 3; a++) {
                out[a] = state == Moving ? at[a] - (previous[a] + (current[a] - previous[a]) * weight) :
                         state == Held ? tie.step[a] * (1 - weight) : 0;
            }
        }
    };

    // The 16.16 corners of one load at this weight, 3 values a corner.
    inline void samplePoints(int32_t *out, const SamplePoints::Load &l, const float bends[2][3], float weight) {
        for (uint32_t k = 0; k < l.count; k++) {
            for (int a = 0; a < 3; a++) {
                const float bend = bends[0][a] + (bends[1][a] - bends[0][a]) * l.along[k];
                const double x = l.from[k][a] + double(l.to[k][a] - l.from[k][a]) * weight + bend;
                out[3*k + a] = int32_t(std::lround(std::fmin(std::fmax(x, -32768.0), 32767.0) * 65536.0));
            }
        }
    }
}
