// World sprites of an in-between picture (ADR 0023). The CPU projected them, so no matrix moves them. Pair the
// sprites of two tasks and calculate their commands again with the camera and the position of the sample.
// MIT license, see port/rt64/LICENSE.rt64.
#pragma once
#include "../sprite_rule.h"

#include "hle/rt64_workload.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <unordered_map>
#include <vector>

namespace RT64::Conker {
    // The changes of one walk. The walk applies them to its own copy of the task.
    struct SpriteEdits {
        struct Word { uint32_t at, value; };
        struct Place { uint32_t index; float origin; int16_t cut; };
        std::vector<Word> words;
        std::vector<Place> places;
        float weight = 1; // of the picture, for the sliding textures

        void clear() {
            words.clear();
            places.clear();
        }

        template<class Command>
        void apply(Command *list) const {
            for (const auto &w : words) (w.at & 1 ? list[w.at / 2].w1 : list[w.at / 2].w0) = w.value;
        }

        // The anchors of the task with the new centres, or the task's own array.
        const std::vector<ConkerAnchor> &anchors(const std::vector<ConkerAnchor> &task,
                                                 std::vector<ConkerAnchor> &storage) const {
            if (places.empty()) return task;
            storage = task;
            auto a = storage.begin();
            for (const auto &p : places) {
                a = std::lower_bound(a, storage.end(), p.index, [](const ConkerAnchor &x, uint32_t i) { return x.index < i; });
                if (a == storage.end()) break;
                if (a->index != p.index) continue;
                a->place.origin = p.origin;
                a->place.cut = p.cut;
            }
            return storage;
        }
    };

    class SpritePair {
    public:
        // Counts of the last pair, for the trace and the tests.
        struct Counts {
            unsigned shown = 0;  // sprites with a rectangle in the current picture
            unsigned moved = 0;  // paired with the previous picture
            unsigned fresh = 0;  // no partner: at their place in the world
            unsigned jumped = 0; // the partner is too far away: the same
            unsigned held = 0;   // unchanged on the screen
        } counts;

        void clear() {
            links.clear();
            counts = {};
        }

        // Task gives sprites, spriteViews, groups, matrices and words. Data is the DrawData of its walk.
        // After RT64's match and the seeds, so a camera without a valid pair has mapped == false.
        template<class Task, class Data, class Map>
        void prepare(const Task &previous, const Task &current, const Data &a, const Data &b, const Map &map) {
            clear();
            static const bool off = getenv("CONKER_SPRITES_HELD") != nullptr; // the control of a comparison
            if (off || current.sprites.empty()) return;
            bool live[4];
            for (int v = 0; v < 4; v++) {
                views[1][v] = current.spriteViews[v];
                // Without a sprite in the previous picture its lens is not known. Only new sprites need one then.
                views[0][v] = previous.spriteViews[v].ticks ? previous.spriteViews[v] : views[1][v];
                live[v] = camera(cameras[v], v, current, a, b, map);
            }
            old.clear();
            for (const auto &s : previous.sprites) {
                if (!s.lifetime) continue;
                auto [it, added] = old.try_emplace(key(s), &s);
                if (!added) it->second = nullptr;
            }
            seen.clear();
            for (const auto &s : current.sprites) if (s.lifetime) seen[key(s)]++;
            for (const auto &s : current.sprites) {
                if (s.index == SPRITE_CLIPPED) continue;
                counts.shown++;
                if (!s.exact || s.view >= 4 || !live[s.view] || 2 * size_t(s.index) + 6 > current.words.size() ||
                    !agrees(s, views[1][s.view], cameras[s.view].current, current.words)) {
                    counts.held++;
                    continue;
                }
                Link link{s, {s.position[0], s.position[1], s.position[2]}, {s.size[0], s.size[1]}};
                const auto it = s.lifetime && seen[key(s)] == 1 ? old.find(key(s)) : old.end();
                const ConkerSprite *p = it == old.end() ? nullptr : it->second;
                if (p && (p->moved != s.moved || p->type != s.type)) p = nullptr;
                if (!p) counts.fresh++;
                else {
                    // The bound of a model without a parent (play_groups.c).
                    const double limit = 64.0 * views[1][s.view].ticks;
                    double travel = 0;
                    for (int i = 0; i < 3; i++) {
                        const double d = double(s.position[i]) - p->position[i];
                        travel += d * d;
                    }
                    if (!(travel <= limit * limit)) counts.jumped++;
                    else {
                        counts.moved++;
                        std::copy(p->position, p->position + 3, link.position);
                        std::copy(p->size, p->size + 2, link.size);
                    }
                }
                links.push_back(link);
            }
        }

        // After the poses of this weight: the moving cameras of d hold it. Weight one keeps the task's commands.
        template<class Data>
        void sample(float weight, const Data &d, SpriteEdits &edits, bool late = false) const {
            edits.clear();
            if (weight == 1) return;
            ConkerSpriteView at[4];
            float matrix[4][4][4];
            bool ready[4] = {};
            for (const auto &link : links) {
                const unsigned v = link.sprite.view;
                if (!ready[v]) {
                    ready[v] = true;
                    at[v] = views[1][v];
                    for (int i = 0; i < 2; i++) at[v].project[i] = mix(views[0][v].project[i], views[1][v].project[i], weight);
                    if (cameras[v].moves || late) read(d.modViewProjTransforms[cameras[v].index], matrix[v]);
                    else std::copy(&cameras[v].current[0][0], &cameras[v].current[0][0] + 16, &matrix[v][0][0]);
                }
                ConkerSprite s = link.sprite;
                for (int i = 0; i < 3; i++) s.position[i] = mix(link.position[i], s.position[i], weight);
                for (int i = 0; i < 2; i++) s.size[i] = mix(link.size[i], s.size[i], weight);
                ConkerSpriteDraw draw;
                const uint32_t w = 2 * s.index;
                // Outside the view at this time, or too large for the command.
                if (!sprite_place_world(&s, &at[v], matrix[v], &draw) || draw.wraps) {
                    for (uint32_t i = 0; i < 6; i++) edits.words.push_back({w + i, i & 1 ? 0 : 0xe7000000}); // G_RDPPIPESYNC
                    continue;
                }
                edits.words.push_back({2 * s.depthIndex + 1, draw.depth});
                for (uint32_t i = 0; i < 6; i++) edits.words.push_back({w + i, draw.words[i]});
                edits.places.push_back({s.index, draw.origin, int16_t(draw.cut)});
            }
        }

    private:
        struct Key {
            uint64_t lifetime;
            uint8_t view, rule;
            bool operator==(const Key &) const = default;
        };
        struct Hash {
            size_t operator()(const Key &k) const { return size_t(k.lifetime * 8 + k.view * 2 + k.rule); }
        };
        struct Link {
            ConkerSprite sprite;
            float position[3], size[2]; // of the previous picture
        };
        struct Camera {
            unsigned index;
            bool moves;
            float current[4][4];
        };
        std::vector<Link> links;
        std::unordered_map<Key, const ConkerSprite *, Hash> old;
        std::unordered_map<Key, unsigned, Hash> seen;
        ConkerSpriteView views[2][4]{};
        Camera cameras[4]{};

        static Key key(const ConkerSprite &s) { return {s.lifetime, s.view, s.rule}; }
        static float mix(float a, float b, float w) { return a + (b - a) * w; }

        template<class Matrix>
        static void read(const Matrix &m, float out[4][4]) {
            const hlslpp::float4x4 matrix = m;
            for (int i = 0; i < 4; i++)
                for (int j = 0; j < 4; j++) out[i][j] = float(matrix[i][j]);
        }

        // The camera of a player continues only if the game thread matched its projection. RT64 marks a still
        // camera and a refused one in the same way, so compare the two pictures.
        template<class Task, class Data, class Map>
        static bool camera(Camera &out, int view, const Task &task, const Data &a, const Data &b, const Map &map) {
            uint32_t id = 0;
            for (size_t i = 0; i < task.groups.size() && !id; i++) {
                const auto &m = task.matrices[i];
                if (m.source == SIDE_PROJECTION && m.command.view == view && task.groups[i].previous != UINT32_MAX)
                    id = task.groups[i].id;
            }
            if (!id) return false;
            auto find = [id](const Data &d) {
                unsigned i = 1;
                while (i < d.viewProjTransformGroups.size() &&
                       d.transformGroups[d.viewProjTransformGroups[i]].matrixId != id) i++;
                return i;
            };
            const unsigned i = find(b), j = find(a);
            if (i >= b.viewProjTransformGroups.size() || j >= a.viewProjTransformGroups.size() ||
                i >= map.viewProjections.size()) return false;
            out.index = i;
            out.moves = map.viewProjections[i].mapped;
            read(b.viewProjTransforms[i], out.current);
            if (out.moves) return true;
            float before[4][4];
            read(a.viewProjTransforms[j], before);
            return std::equal(&before[0][0], &before[0][0] + 16, &out.current[0][0]);
        }

        // RT64's camera gives the place that the game drew, up to one N64 pixel of rounding.
        static bool agrees(const ConkerSprite &s, const ConkerSpriteView &view, const float matrix[4][4],
                           const std::vector<uint32_t> &words) {
            ConkerSpriteDraw draw;
            if (!sprite_place_world(&s, &view, matrix, &draw) || draw.wraps) return false;
            for (int word = 0; word < 2; word++) {
                const uint32_t x = draw.words[word], y = words[2 * size_t(s.index) + word];
                if (x >> 24 != y >> 24 || std::abs(int(x >> 12 & 4095) - int(y >> 12 & 4095)) > 4 ||
                    std::abs(int(x & 4095) - int(y & 4095)) > 4) return false;
            }
            return true;
        }
    };
}
