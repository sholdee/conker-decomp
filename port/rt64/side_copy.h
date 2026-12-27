// Paced play draws a task after conker_gpu_task returns, so it needs its own
// copy of the side list (side_list.h). Copy every field that the renderer reads:
// the submission fields, matrices, groups, wide anchors, world sprites, corner points and sliding textures.
// Ranges and draws are only for the matrix log, which reads the original list.
#pragma once
#include "side_list.h"
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>
#include <vector>

// A new field at the end of the side list must be added here too.
static_assert(sizeof(ConkerSideList) == offsetof(ConkerSideList, slides) + sizeof(const ConkerSlide *),
              "update SideCopy for the new ConkerSideList field");

struct SideCopy {
    SideCopy() = default;
    SideCopy(const SideCopy &) = delete; // metadata points into the vectors
    SideCopy &operator=(const SideCopy &) = delete;

    std::vector<ConkerMatrix> matrices;
    std::vector<ConkerGroup> groups;
    std::vector<ConkerAnchor> anchors;
    std::vector<ConkerSprite> sprites;
    std::vector<ConkerPoints> points;
    std::vector<ConkerPointStrip> strips;
    std::vector<ConkerSlide> slides;
    ConkerSideList metadata{};

    void assign(const ConkerSideList &side) {
        metadata = {};
        metadata.submission.number = side.submission.number;
        metadata.submission.layout = side.submission.layout;
        metadata.submission.swap = side.submission.swap;
        metadata.submission.paused = side.submission.paused;
        metadata.submission.look = side.submission.look; // The late look
        metadata.restartIds = side.restartIds;
        anchors.assign(side.anchors, side.anchors + (side.anchors ? side.anchorCount : 0));
        metadata.anchorCount = uint32_t(anchors.size());
        metadata.anchors = anchors.empty() ? nullptr : anchors.data();
        sprites.assign(side.sprites, side.sprites + (side.sprites ? side.spriteCount : 0));
        metadata.spriteCount = uint32_t(sprites.size());
        metadata.sprites = sprites.empty() ? nullptr : sprites.data();
        std::copy(std::begin(side.spriteViews), std::end(side.spriteViews), metadata.spriteViews);
        points.assign(side.points, side.points + (side.points ? side.pointCount : 0));
        metadata.pointCount = uint32_t(points.size());
        metadata.points = points.empty() ? nullptr : points.data();
        strips.assign(side.pointStrips, side.pointStrips + (side.pointStrips ? side.pointStripCount : 0));
        metadata.pointStripCount = uint32_t(strips.size());
        metadata.pointStrips = strips.empty() ? nullptr : strips.data();
        slides.assign(side.slides, side.slides + (side.slides ? side.slideCount : 0));
        metadata.slideCount = uint32_t(slides.size());
        metadata.slides = slides.empty() ? nullptr : slides.data();
        matrices.assign(side.matrices, side.matrices + (side.matrices ? side.matrixCount : 0));
        metadata.matrixCount = uint32_t(matrices.size());
        metadata.matrices = matrices.empty() ? nullptr : matrices.data();
        groups.clear();
        if (side.groups && !matrices.empty()) groups.assign(side.groups, side.groups + matrices.size());
        metadata.groups = groups.empty() ? nullptr : groups.data();
    }

    // Whether any group moves in the in-between pictures: one with a previous
    // command, or one posed after a change of the detail level. Otherwise hold
    // names the reason, the reason of a view first. The reasons point into the
    // game's memory, so this clears them.
    bool summarize(std::string &hold) {
        bool matched = false;
        for (unsigned i = 0; i < groups.size(); ++i) {
            auto &g = groups[i];
            if (g.id && (g.previous != UINT32_MAX || g.posed)) matched = true;
            else if (g.reason && (hold.empty() || matrices[i].source == SIDE_VIEW)) hold = g.reason;
            g.reason = nullptr;
        }
        return matched;
    }
};
