//
// RT64: local changes for Conker. MIT license: see port/rt64/LICENSE.rt64.
// In these comments, "the N64" and "the console" mean the original game on the reference emulator (port/GLOSSARY.md) or
// the picture of the port's software renderer. No result comes from a physical console.

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <vector>
#include "hle/rt64_interpreter.h"
#include "wide_present.h"
#include "rt64_conker_decal.h"

namespace RT64::GBI_CONKER {
    using namespace Conker;

    // RT64 owns the indexed faces and draw state. Both the endpoint and a
    // scratch walk replace GPU projection in the position edit pass (RSPModifyCS.hlsl).
    // Write the final position once, after any G_MODIFYVTX. A later edit makes
    // a fresh global index because the old vertex is marked used.
    // With fine, the corner keeps the projection's part of a quarter pixel (see subPixel).
    static void screenPosition(DrawData &d, uint32_t id, const Position &v, bool fine) {
        const uint32_t xy = (uint32_t(uint16_t(v.xy[0])) << 16) | uint16_t(v.xy[1]);
        const uint32_t fraction = fine ? (uint32_t(v.fraction[0]) << 16) | v.fraction[1] : 0;
        d.modifyPosUints.insert(d.modifyPosUints.end(), {
            0x80000000u | id, xy, UINT32_MAX, uint32_t(v.z), UINT32_MAX, uint32_t(v.clip[3]), UINT32_MAX, fraction
        });
        d.posScreen[id] = hlslpp::float3((v.xy[0] + (fraction >> 16) / 65536.0f) * 0.25f,
                                         (v.xy[1] + (fraction & 0xffff) / 65536.0f) * 0.25f, v.z / 67108864.0f);
    }

    // The RSP floors each corner to a quarter pixel. A model corner that lies on another face's long edge
    // (a T-junction, as at the mouths of the barn's talking crates) then leaves that edge by up to a quarter
    // pixel. At 1x such a crack rarely covers a pixel centre, but at a higher resolution it shows as a dotted
    // line of the background. Above 1x, place the corners at the projection's own value, which the unit
    // computes in 16.16 quarter pixels before it drops the fraction. A corner moves by less than a quarter pixel
    // (up to float rounding: far from the origin a fraction near 1 can round to the next quarter pixel).
    // At 1x keep the console's corners.
    static bool subPixel(const State &state) {
        // Play and the comparison set a manual multiplier. Other settings (tests, scratch walks) keep the console's.
        // Only for the game's screen images. An offscreen image that a later draw reads as a texture keeps the
        // console's corners: the draw magnifies that image on screen, so a shift by part of one of its pixels moves
        // the result by several screen pixels (the 64 x 64 shadow map under a character).
        const UserConfiguration *config = state.ext.userConfig;
        const auto &image = state.rdp->colorImage;
        return config && config->resolution == UserConfiguration::Resolution::Manual && config->resolutionMultiplier > 1.0 &&
               RT64::Conker::screen(image.address, image.width);
    }

    // Above 1x, a corner's depth can leave the corner's own projected depth by at most this part (1/100) of what is left
    // from that depth to 1. The RSP computes the depth plane of a face from its quarter-pixel corners. On a face that is
    // narrower than about one console pixel, that plane is steep, so at the moved corner, less than a quarter pixel
    // away, its depth can be far from the surface. A piece of ground behind the sign post at the Windy entrance showed as
    // a green line through the post, and a cliff behind the spiral path as a dark line on the path.
    // Measured: 1/100 closes both lines and keeps the order of the N64 for decals and see-through layers. With a
    // smaller part, more pixels of the layers on the rock walls of Windy show where the N64 hides them (a fifth more
    // at 1/200, three times as many at 3/1000). At 1/1000, a slat shows in a dark gap of the crate in task 3618 of the
    // recording b1.
    constexpr int32_t DepthLimitPart = 100;

    // z is the plane's depth at the moved corner, and own is the corner's projected depth. Depth 1 is 67108864. With the
    // game's projection, this is about 1 percent of the distance to the camera, and less near the far end (measured in
    // measured in one picture of a recording: 0.95 percent at 300 units, 0.70 at 2,000 and 0.24 at 5,000).
    static int32_t limitDepth(int32_t z, int32_t own) {
        const int64_t limit = std::max<int64_t>(67108864 - int64_t(own), 0) / DepthLimitPart;
        return int32_t(std::clamp<int64_t>(z, own - limit, std::min<int64_t>(own + limit, INT32_MAX)));
    }

    // The RSP's winding in quarter pixels (geometry.c, winding): zero skips the face, and the sign selects the
    // culled side.
    static int32_t winding(const Position &a, const Position &b, const Position &c) {
        const auto d = [](int v) { return int64_t(std::clamp(v, -32768, 32767)); };
        const int64_t cross = d(b.xy[0] - a.xy[0]) * d(c.xy[1] - a.xy[1]) - d(c.xy[0] - a.xy[0]) * d(b.xy[1] - a.xy[1]);
        return int32_t(std::clamp<int64_t>(cross, INT32_MIN, INT32_MAX));
    }

    // The same winding at the corners with their fractions.
    static double fineWinding(const Position &a, const Position &b, const Position &c) {
        const auto x = [](const Position &p, int k) { return p.xy[k] + p.fraction[k] / 65536.0; };
        return (x(b, 0) - x(a, 0)) * (x(c, 1) - x(a, 1)) - (x(c, 0) - x(a, 0)) * (x(b, 1) - x(a, 1));
    }

    struct Corner {
        Position pos;
        Shade shade;
        uint32_t slot;
    };

    // Clipping and per-face depth rounding can both create a new corner.
    // Keep it outside the game's 32 slots. Preserve the original transform for a depth edit.
    static uint32_t addCorner(DrawData &d, const Corner &v, uint32_t source, bool fine) {
        const uint32_t id = d.vertexCount();
        const bool cut = v.slot == UINT32_MAX;
        for (unsigned k = 0; k < 3; k++) d.posFloats.push_back(cut ? 0.0f : d.posFloats[source * 3 + k]);
        d.velFloats.insert(d.velFloats.end(), 3, 0.0f);
        d.tcFloats.push_back(v.shade.st[0] / 32.0f);
        d.tcFloats.push_back(v.shade.st[1] / 32.0f);
        d.tcVelFloats.insert(d.tcVelFloats.end(), 2, 0.0f);
        d.normColBytes.insert(d.normColBytes.end(), v.shade.rgba, v.shade.rgba + 4);
        d.viewProjIndices.push_back(d.viewProjIndices[source]);
        d.worldIndices.push_back(d.worldIndices[source]);
        d.fogIndices.push_back(cut ? 0 : d.fogIndices[source]);
        d.lightIndices.push_back(0);
        d.lightCounts.push_back(0);
        d.lookAtIndices.push_back(0);
        const auto &p = v.pos.clip;
        d.posTransformed.emplace_back(p[0] / 65536.0f, p[1] / 65536.0f, p[2] / 65536.0f, p[3] / 65536.0f);
        d.posScreen.emplace_back();
        screenPosition(d, id, v.pos, fine);
        return id;
    }

    static bool outside(int32_t d, int p) {
        return p >= 2 && p <= 4 ? d >= 0 : d <= 0;
    }

    // Whether the face covers a pixel centre of the console's picture, with the console's quarter-pixel corners.
    // edgeOn uses this as its test for a face that the console leaves out. It is not the RDP's own test: with
    // antialiasing the RDP also draws partial coverage at the edges of a face (docs/rt64.md).
    static bool coversCentre(const Position &a, const Position &b, const Position &c) {
        const double x[] = { double(a.xy[0]), double(b.xy[0]), double(c.xy[0]) };
        const double y[] = { double(a.xy[1]), double(b.xy[1]), double(c.xy[1]) };
        const double area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (area == 0) return false;
        // Centres lie at 4n + 2 in quarter pixels. On each row of centres, the face spans one interval of x.
        const double top = std::min({y[0], y[1], y[2]}), bottom = std::max({y[0], y[1], y[2]});
        for (double cy = std::ceil((top - 2) / 4) * 4 + 2; cy <= bottom; cy += 4) {
            double left = INFINITY, right = -INFINITY;
            for (int k = 0; k < 3; k++) {
                const int j = (k + 1) % 3;
                if ((y[k] - cy) * (y[j] - cy) > 0 || y[k] == y[j]) {
                    if (y[k] == cy && y[j] == cy) { left = std::min({left, x[k], x[j]}); right = std::max({right, x[k], x[j]}); }
                    continue;
                }
                const double at = x[k] + (x[j] - x[k]) * (cy - y[k]) / (y[j] - y[k]);
                left = std::min(left, at);
                right = std::max(right, at);
            }
            if (left <= right && std::floor((right - 2) / 4) * 4 + 2 >= left) return true;
        }
        return false;
    }

    // Above 1x, a face that covers no pixel centre of the console's picture and is thinner than a
    // quarter pixel with its fractions is an edge-on face: the console draws nothing for it, but with its fractions
    // it shows as a line (an object exactly at camera height, as at Uga Buga's sacrifice area). The faces around a
    // crack keep their fractions, so where edge-on faces lie between drawn faces, leaving them out opens a gap (the
    // wall top of b1 frame 5780, a sliver of a clipped face between the other pieces of that face; a strip of two
    // thin faces between two faces of a character in b1 frame 5210).
    // During the picture edgeOn only collects faces; edgeOnDecide decides each group once at the end of the picture
    // (endFaces, before RT64 uploads the faces), so that the cost grows with the number of faces and the result
    // depends only on the faces of the picture, not on their order (deciding again at each face cost the
    // square of the group size). A face that RT64 culls is not collected (a culled edge-on face connected
    // two surfaces). Edge-on faces that share an edge form a group. A thin drawn face (less than a
    // quarter pixel wide, but over a pixel centre) that shares an edge with a face of the group is a
    // member of it: it is part of the same edge-on surface, it is never left out, and it gives no side
    // itself (such a face between two edge-on faces cut the group in two, and a crack opened). Every
    // other drawn face that shares an edge with the group is a contact. A group is left out only when all
    // its contacts lie clearly on one side of it, or when it has none and is clearly a line or a single
    // face. Every other case keeps it: a line that stays is the port's picture without this rule, a crack
    // is not, and a small dense far object without drawn faces beside it is not a line (such an object of
    // 450 faces in 2 x 2 pixels lost most of its area). Directions and sides use the corners with their
    // fractions (in sixteenths of a quarter pixel, whole numbers): the axis of a group is the long axis
    // of the corners of all its faces, and the side of a contact is the side of its corner off the shared
    // edge, seen from that edge, directed along the axis. A contact on an edge more than 45 degrees off
    // the axis is at an end of the group, on neither side, and does not count, but only when it is
    // clearly an end: more than 45 degrees off with its fractions, on the console's quarter pixels, and
    // with any corners in between (on the quarter pixels an edge turned to 46.6 degrees, and a crack
    // opened). The side cannot be told, and the group stays, when an edge is not clearly an end and not
    // clearly along the axis, when a contact's corner lies on the line of its edge, or when the group is
    // not long and thin (its corners spread less than 3 times as far along the axis as across it).
    struct EdgeOnBook {
        using Point = std::array<int32_t, 2>; // quarter pixels: the corners that faces with a shared corner agree on
        using Edge = std::array<Point, 2>;
        using Fine = std::array<int64_t, 2>; // sixteenths of a quarter pixel
        struct EdgeHash {
            size_t operator()(const Edge &e) const {
                uint64_t h = 1469598103934665603ull;
                for (const Point &p : e) for (int32_t v : p) h = (h ^ uint32_t(v)) * 1099511628211ull;
                return size_t(h);
            }
        };
        struct Face {
            uint32_t face; // the face in the picture
            uint32_t parent; // union-find over the faces of the book
            std::array<uint32_t, 3> ids;
            std::array<Fine, 3> corners;
            bool member; // a thin drawn face: never left out
            // The culled winding of a face drawn in both windings, left out with the face.
            uint32_t culled = UINT32_MAX;
            std::array<uint32_t, 3> culledIds{};
        };
        struct Contact {
            Fine from, to, corner; // the shared edge and the corner of the wide face off it
            uint32_t next; // the next contact on the same edge, or UINT32_MAX
        };
        struct EdgeEntry {
            Edge edge;
            uint32_t face = UINT32_MAX; // one face of the groups on this edge (all of them join one group)
            uint32_t contacts = UINT32_MAX; // the first wide face on this edge
        };
        const DrawData *data = nullptr;
        uint64_t picture = 0; // the serial number of the picture (DrawData::conkerPicture)
        size_t faces = 0;
        std::vector<Face> groupFaces;
        std::vector<Contact> contacts;
        std::vector<EdgeEntry> entries;
        std::vector<uint32_t> table; // the place of each edge in entries, plus one (0 is free), open addressing

        uint32_t find(uint32_t f) {
            while (groupFaces[f].parent != f) f = groupFaces[f].parent = groupFaces[groupFaces[f].parent].parent;
            return f;
        }

        EdgeEntry &entry(const Edge &e) {
            if (2 * (entries.size() + 1) > table.size()) {
                table.assign(std::max<size_t>(1024, 2 * table.size()), 0);
                for (uint32_t i = 0; i < entries.size(); i++) table[place(entries[i].edge)] = i + 1;
            }
            const size_t at = place(e);
            if (!table[at]) {
                entries.push_back({ e });
                table[at] = uint32_t(entries.size());
            }
            return entries[table[at] - 1];
        }

        // The place of this edge in the table, or the free place where it goes. The table is at most half full.
        size_t place(const Edge &e) const {
            const uint64_t h = EdgeHash()(e);
            const size_t mask = table.size() - 1;
            size_t at = size_t(h ^ (h >> 32)) & mask;
            while (table[at] && entries[table[at] - 1].edge != e) at = (at + 1) & mask;
            return at;
        }

        // Empty, but with the memory of the last picture, so that a picture does not allocate it again.
        void clear() {
            data = nullptr;
            picture = 0;
            faces = 0;
            groupFaces.clear();
            contacts.clear();
            entries.clear();
            std::fill(table.begin(), table.end(), 0);
        }
    };

    static thread_local EdgeOnBook edgeOnBook;

    // The serial numbers of the pictures of all threads. A book belongs to a picture only if its DrawData has the
    // book's number: a sample worker walks a picture in its own workload, and swapWalk moves its DrawData, with the
    // number, into a live slot. The video thread's book of the earlier picture in that slot has the same address and
    // can have the same face count, but not the number.
    inline std::atomic<uint64_t> facePictures{0};

    static EdgeOnBook::Edge bookEdge(const EdgeOnBook::Point points[3], unsigned k, bool &swapped) {
        EdgeOnBook::Edge e{{ points[k], points[(k + 1) % 3] }};
        swapped = e[1] < e[0];
        if (swapped) std::swap(e[0], e[1]);
        return e;
    }

    // The width of a face in quarter pixels, its smallest extent on screen: twice the area with the fractions over the
    // longest edge with the fractions (over the edge of the quarter-pixel corners a face just
    // under a quarter pixel wide came out wider).
    static double fineWidth(const Corner corners[3]) {
        double length = 0;
        const auto at = [&](unsigned k, int axis) { return corners[k].pos.xy[axis] + corners[k].pos.fraction[axis] / 65536.0; };
        for (unsigned k = 0; k < 3; k++) {
            const unsigned j = (k + 1) % 3;
            length = std::max(length, std::hypot(at(j, 0) - at(k, 0), at(j, 1) - at(k, 1)));
        }
        return length > 0 ? std::fabs(fineWinding(corners[0].pos, corners[1].pos, corners[2].pos)) / length : 0;
    }

    // Called for every new face, at every scale, so that the first face of a new picture clears the book.
    static void edgeOn(State &state, DrawData &d, uint32_t face, bool fine, const Corner corners[3]) {
        EdgeOnBook &book = edgeOnBook;
        if (book.data != &d || book.picture != d.conkerPicture || face < book.faces) {
            book.clear();
            book.data = &d;
            book.picture = d.conkerPicture = ++facePictures;
            d.conkerDecided = 0;
        }
        book.faces = face + 1;
        if (!fine) return;
        const uint32_t ids[3] = { d.faceIndices[face * 3], d.faceIndices[face * 3 + 1], d.faceIndices[face * 3 + 2] };
        // A face that RT64 culls is not drawn. RT64 keeps a face of a culling call when cross(V, U) >= 0 at its
        // stored corners (the corners after its swap for a front cull).
        const RSP &rsp = *state.rsp;
        const uint32_t cull = rsp.geometryModeStack[rsp.geometryModeStackSize - 1] & rsp.cullBothMask;
        const auto &p0 = d.posScreen[ids[0]], &p1 = d.posScreen[ids[1]], &p2 = d.posScreen[ids[2]];
        const double ux = double(p1.x) - p0.x, uy = double(p1.y) - p0.y;
        const double vx = double(p2.x) - p0.x, vy = double(p2.y) - p0.y;
        if (cull && !(vx * uy - vy * ux >= 0)) return;
        EdgeOnBook::Point points[3];
        EdgeOnBook::Fine fineCorners[3];
        for (unsigned k = 0; k < 3; k++) {
            points[k] = {{ corners[k].pos.xy[0], corners[k].pos.xy[1] }};
            for (int axis = 0; axis < 2; axis++) {
                fineCorners[k][axis] = int64_t(corners[k].pos.xy[axis]) * 16 + (corners[k].pos.fraction[axis] >> 12);
            }
        }
        if (fineWidth(corners) < 1) {
            // An edge-on face, or a thin drawn face (a member). Its group joins the groups on its edges.
            const bool member = coversCentre(corners[0].pos, corners[1].pos, corners[2].pos);
            const uint32_t mine = uint32_t(book.groupFaces.size());
            book.groupFaces.push_back({ face, mine, {{ ids[0], ids[1], ids[2] }}, {{ fineCorners[0], fineCorners[1], fineCorners[2] }}, member });
            for (unsigned k = 0; k < 3; k++) {
                bool swapped;
                EdgeOnBook::EdgeEntry &e = book.entry(bookEdge(points, k, swapped));
                if (e.face == UINT32_MAX) e.face = mine;
                else book.groupFaces[book.find(mine)].parent = book.find(e.face);
            }
            return;
        }
        // A wide drawn face: a contact of the groups on its edges, now or later in the picture.
        for (unsigned k = 0; k < 3; k++) {
            bool swapped;
            EdgeOnBook::EdgeEntry &e = book.entry(bookEdge(points, k, swapped));
            const EdgeOnBook::Fine &from = fineCorners[swapped ? (k + 1) % 3 : k], &to = fineCorners[swapped ? k : (k + 1) % 3];
            book.contacts.push_back({ from, to, fineCorners[(k + 2) % 3], e.contacts });
            e.contacts = uint32_t(book.contacts.size() - 1);
        }
    }

    // The edge-on rule at the end of a picture: decides each group of the book of d from all its faces and
    // contacts, and collapses the edge-on faces of a group that is left out onto their first corner (the others
    // get their corners). It can run more than once for a picture (at the end of each display list, and at the
    // full sync): each run decides from all faces so far, and a run with no new face does nothing. Returns
    // whether the book belongs to d. A group without contacts is small when its corners lie within 4 console
    // pixels across in x and in y (4 pixels of 4 quarter pixels of 16 sixteenths). Measured with this limit: the
    // far objects lose nothing, and the longest pair of thin faces kept falls from 100 to 5.5 console pixels.
    static bool compact(const EdgeOnBook::Fine &low, const EdgeOnBook::Fine &high) {
        constexpr int64_t limit = 4 * 4 * 16;
        return high[0] - low[0] <= limit && high[1] - low[1] <= limit;
    }

    // A group is filled when the sum of twice its faces' areas, times 2, reaches the area of its box (so the faces
    // cover at least a quarter of the box, counting both sides of a closed body). Faces in sixteenths of a quarter
    // pixel.
    template <class G>
    static bool filled(const G &g) {
        return g.area * 2 >= (g.top[0] - g.origin[0]) * (g.top[1] - g.origin[1]);
    }

    static bool edgeOnDecide(DrawData &d) {
        EdgeOnBook &book = edgeOnBook;
        if (book.data != &d || book.picture != d.conkerPicture || book.faces != d.faceIndices.size() / 3) return false;
        if (d.conkerDecided == book.faces) return true;
        d.conkerDecided = book.faces;
        const size_t n = book.groupFaces.size();
        if (n == 0) return true;
        // The groups: corner sums relative to the smallest corner coordinates of the group (whole numbers, so no order
        // enters).
        struct Group {
            int64_t count = 0, area = 0, sx = 0, sy = 0, sxx = 0, sxy = 0, syy = 0;
            EdgeOnBook::Fine origin{}, top{};
            bool edgeOn = false, contact = false, unknown = false;
            double ax = 0, ay = 0;
            unsigned sides = 0;
        };
        std::vector<uint32_t> root(n);
        std::vector<Group> groups(n);
        for (size_t f = 0; f < n; f++) {
            root[f] = book.find(uint32_t(f));
            Group &g = groups[root[f]];
            for (const auto &c : book.groupFaces[f].corners) {
                for (int axis = 0; axis < 2; axis++) {
                    g.origin[axis] = g.count ? std::min(g.origin[axis], c[axis]) : c[axis];
                    g.top[axis] = g.count ? std::max(g.top[axis], c[axis]) : c[axis];
                }
                g.count = 1;
            }
        }
        for (Group &g : groups) g.count = 0;
        for (size_t f = 0; f < n; f++) {
            Group &g = groups[root[f]];
            const auto &face = book.groupFaces[f];
            g.edgeOn |= !face.member;
            {
                // Twice the face's area, in whole numbers, so that no order enters.
                const auto &c = face.corners;
                g.area += std::llabs((c[1][0] - c[0][0]) * (c[2][1] - c[0][1]) - (c[2][0] - c[0][0]) * (c[1][1] - c[0][1]));
            }
            for (const auto &c : face.corners) {
                const int64_t x = c[0] - g.origin[0], y = c[1] - g.origin[1];
                g.count++;
                g.sx += x;
                g.sy += y;
                g.sxx += x * x;
                g.sxy += x * y;
                g.syy += y * y;
            }
        }
        for (size_t f = 0; f < n; f++) {
            if (root[f] != f) continue;
            Group &g = groups[f];
            const double cn = double(g.count);
            const double cxx = cn * double(g.sxx) - double(g.sx) * double(g.sx);
            const double cxy = cn * double(g.sxy) - double(g.sx) * double(g.sy);
            const double cyy = cn * double(g.syy) - double(g.sy) * double(g.sy);
            const double mean = (cxx + cyy) / 2, spread = std::hypot((cxx - cyy) / 2, cxy);
            const double major = mean + spread, minor = mean - spread;
            // Not long and thin: 3 times as far along as across is 9 times the variance.
            if (!(major > 0) || minor * 9 > major) g.unknown = true;
            const double angle = std::atan2(2 * cxy, cxx - cyy) / 2;
            g.ax = std::cos(angle);
            g.ay = std::sin(angle);
        }
        // The contacts: the wide faces on the edges of the groups.
        for (const auto &e : book.entries) {
            if (e.face == UINT32_MAX) continue;
            Group &g = groups[root[e.face]];
            if (e.contacts != UINT32_MAX) g.contact = true;
            for (uint32_t c = e.contacts; c != UINT32_MAX && !g.unknown && g.sides != 3; c = book.contacts[c].next) {
                const auto &contact = book.contacts[c];
                const int64_t ex = contact.to[0] - contact.from[0], ey = contact.to[1] - contact.from[1];
                const double along = double(ex) * g.ax + double(ey) * g.ay;
                const double across = double(ex) * g.ay - double(ey) * g.ax;
                // Over 0: more than 45 degrees off the axis. The console's quarter-pixel corners lie less than a quarter
                // pixel (16 sixteenths) from the corners with fractions in x and in y, so the edge differs by less than
                // 16 in each, and along and across by less than 16 * sqrt(2) each.
                const double past = std::fabs(across) - std::fabs(along);
                const double margin = 32 * std::sqrt(2.0);
                if (past > margin) continue; // clearly an end of the group
                const int64_t cross = ex * (contact.corner[1] - contact.from[1]) - ey * (contact.corner[0] - contact.from[0]);
                if (past >= -margin || cross == 0 || along == 0) {
                    g.unknown = true;
                    break;
                }
                g.sides |= (cross > 0) == (along > 0) ? 1 : 2;
            }
        }
        for (size_t f = 0; f < n; f++) {
            const auto &face = book.groupFaces[f];
            if (face.member) continue;
            const Group &g = groups[root[f]];
            // Without contacts, a group stays when it is not clearly a line, has more than one face, and is small or
            // filled: a far object. Two long thin faces at an angle are not clearly a line as a group, but they are
            // lines of the kind that this rule removes; they fill little of their box. A far
            // solid body larger than the limit fills it (twice its faces' area, summed, is at
            // least half of the box).
            const bool keep = g.contact ? g.unknown || g.sides == 3
                                        : g.unknown && g.count > 3 && (compact(g.origin, g.top) || filled(g));
            for (unsigned k = 0; k < 3; k++) d.faceIndices[face.face * 3 + k] = keep ? face.ids[k] : face.ids[0];
            if (face.culled == UINT32_MAX) continue;
            for (unsigned k = 0; k < 3; k++) d.faceIndices[face.culled * 3 + k] = keep ? face.culledIds[k] : face.culledIds[0];
        }
        return true;
    }

    // edgeOn for the faces of one draw: the console's order and the other winding (bothWindings). RT64 culls one
    // of the two windings, and edgeOn does not collect it. It follows the winding that RT64 draws: when edgeOnDecide
    // leaves that one out, it is left out too, so both windings of the draw are drawn or left out together, and they
    // keep one decal twin tag.
    static void edgeOnDraw(State &state, DrawData &d, uint32_t first, uint32_t count, bool fine, const Corner corners[3]) {
        EdgeOnBook &book = edgeOnBook;
        size_t before = book.data == &d ? book.groupFaces.size() : 0;
        for (uint32_t f = first; f < first + count; f++) {
            if (f == first && (book.data != &d || book.picture != d.conkerPicture || f < book.faces)) before = 0; // a new picture
            edgeOn(state, d, f, fine, corners);
        }
        if (count != 2 || book.groupFaces.size() != before + 1) return;
        EdgeOnBook::Face &drawn = book.groupFaces.back();
        drawn.culled = drawn.face == first ? first + 1 : first;
        for (unsigned k = 0; k < 3; k++) drawn.culledIds[k] = d.faceIndices[drawn.culled * 3 + k];
    }

#ifdef RT64_PRIMITIVE_DEPTH_DELTA
    // Above 1x, a decal face draws only where its own base face is the front surface. The base (the
    // twin) is an earlier face of the picture that writes depth from its pixels and comes from the same source face:
    // the same three corners as the RSP gives them before clipping (clip space, screen position and depth), in any
    // order. Every piece that clipping cuts from a face is a base or a decal of its source face. The key is taken
    // before the work on the screen triangle, so rounding, the depth plane, clipping and the other winding
    // cannot change it (a face at another depth over the same corners is another surface; the
    // plane's depths depended on the order of the corners; clipping cut two draws of one base along different
    // diagonals). A base drawn more than once (both windings, or the same corners in two draw calls) is a
    // twin in each of its draws. The console's decal test passes within a depth tolerance. Where a neighbour hides the
    // base by less than that tolerance, the console draws a decal dot, and at a high resolution the dots join into a
    // band. The twins share a tag, 1 to 15, in the high half of the face's delta code byte. Bases that overlap on screen
    // get different tags. The base writes the byte to the stencil with its depth. The decal test (RasterPS.hlsl)
    // masks the tag off the delta code and, for a tagged decal face, draws only the samples whose stored tag is its
    // own. A decal that writes depth keeps the tag in the stencil, with either depth source. Faces without a twin
    // keep tag 0. When all 15 tags are taken by bases under a new one, its decals keep the console's test alone, as
    // without the tags. Conker::twinTagsUsedUp (rt64_conker_decal.h) counts them, and the first one of a picture
    // writes a log line.
    // DecalTag is the bit of the tag in the delta code byte.
    constexpr unsigned DecalTag = 4;
    // A decal without a drawn twin that is less than half a console pixel wide (ThinDecal, in quarter
    // pixels) counts with a depth delta code of ThinDecalCode at most. The depth of a decal seen almost edge-on
    // changes so much in one pixel that the console's test lets it through a surface far in front of it: a floor mark
    // behind the wall of the stone bridge in Windy, 12 percent of the depth that is left behind the wall, drew a line
    // over the wall. The software picture has no line there, but this is not so everywhere: a model of the console's
    // depth test shows about half of the pixels that this rule hides. The price of the rule is that a thin decal can also
    // go away on its own surface, for example a shadow seen exactly from the side. A wide decal keeps its own code:
    // the console also draws a round shadow over the lower edge of the feet that stand on it. An in-between picture is
    // a walk of its own, so it decides by the width that the decal has in it.
    constexpr double ThinDecal = 2.0;
    constexpr uint8_t ThinDecalCode = 4;
    using TwinKey = std::array<std::array<uint32_t, 7>, 3>;

    // The three corners of a source face before clipping (clip space, screen position and depth, as words) in a fixed
    // order, so that a twin with its corners turned matches.
    static TwinKey twinKey(const Position source[3]) {
        TwinKey key;
        for (unsigned k = 0; k < 3; k++) {
            const Position &p = source[k];
            key[k] = {{ uint32_t(p.clip[0]), uint32_t(p.clip[1]), uint32_t(p.clip[2]), uint32_t(p.clip[3]),
                        uint32_t(uint16_t(p.xy[0])), uint32_t(uint16_t(p.xy[1])), uint32_t(p.z) }};
        }
        std::sort(key.begin(), key.end());
        return key;
    }

    using TwinCorners = std::array<float, 6>;

    // The screen corners of a face of the picture (a piece of a source face).
    static TwinCorners twinCorners(const DrawData &d, uint32_t face) {
        TwinCorners c;
        for (unsigned k = 0; k < 3; k++) {
            const auto &p = d.posScreen[d.faceIndices[face * 3 + k]];
            c[k * 2] = float(p.x);
            c[k * 2 + 1] = float(p.y);
        }
        return c;
    }

    // Whether two faces overlap with a positive area on screen (separating axes). Faces that only share an edge or a
    // corner do not: a decal has its base's corners, so it covers no sample of a face that only touches its base.
    static bool twinOverlap(const TwinCorners &a, const TwinCorners &b) {
        for (const TwinCorners *t : {&a, &b}) {
            for (unsigned k = 0; k < 3; k++) {
                const unsigned j = (k + 1) % 3;
                const double nx = double((*t)[j * 2 + 1]) - (*t)[k * 2 + 1], ny = double((*t)[k * 2]) - (*t)[j * 2];
                double minA = INFINITY, maxA = -INFINITY, minB = INFINITY, maxB = -INFINITY;
                for (unsigned v = 0; v < 3; v++) {
                    const double pa = nx * a[v * 2] + ny * a[v * 2 + 1], pb = nx * b[v * 2] + ny * b[v * 2 + 1];
                    minA = std::min(minA, pa);
                    maxA = std::max(maxA, pa);
                    minB = std::min(minB, pb);
                    maxB = std::max(maxB, pb);
                }
                if (maxA <= minB || maxB <= minA) return false;
            }
        }
        return true;
    }

    // The decal twins of a picture, decided at its end from the final state of each face, in draw order.
    struct TwinBook {
        struct Record {
            uint32_t face;
            TwinKey key;
            bool decal; // a decal face, or else a base
            bool culled; // a face that RT64 culls: it draws nothing
            bool counted; // a decal counted in Conker::twinTagsUsedUp
            uint8_t code; // the depth delta code of the face, without a tag
            bool thin; // narrower than ThinDecal
        };
        const DrawData *data = nullptr;
        uint64_t picture = 0; // the serial number of the picture (DrawData::conkerPicture, set by edgeOn)
        size_t faces = 0;
        std::vector<Record> records; // the bases and decals of the picture in draw order
        bool usedUp = false; // a decal of the picture found all 15 tags taken
        std::vector<TwinKey> decals; // the keys of the decals, sorted, for twinsDecide

        void clear() {
            data = nullptr;
            picture = 0;
            faces = 0;
            records.clear();
            usedUp = false;
        }
    };

    static thread_local TwinBook twinBook;

    // Called for every new face, at every scale, so that the first face of a new picture clears the book. During the
    // picture it only collects the bases and decals; twinsDecide gives the tags.
    static void twins(const State &state, DrawData &d, uint32_t face, bool fine, const Position source[3], const Corner corners[3]) {
        TwinBook &book = twinBook;
        if (book.data != &d || book.picture != d.conkerPicture || face < book.faces) {
            book.clear();
            book.data = &d;
            book.picture = d.conkerPicture;
        }
        book.faces = face + 1;
        if (!fine) return;
        const interop::OtherMode mode = state.rdp->otherMode;
        if (mode.cycleType() == G_CYC_COPY) return;
        const bool decal = mode.zMode() == ZMODE_DEC && mode.zCmp();
        const bool base = !decal && mode.zUpd() && mode.zSource() != G_ZS_PRIM; // a base with the primitive depth writes no tag
        if (!decal && !base) return;
        // RT64 keeps a face of a culling call when cross(V, U) >= 0 at its stored corners (as in edgeOn). A base that
        // it culls is no base for a decal: the decal would get a tag that no drawn base holds,
        // and vanish. It still takes the tag of its draw, so both windings keep one tag.
        const RSP &rsp = *state.rsp;
        const uint32_t cull = rsp.geometryModeStack[rsp.geometryModeStackSize - 1] & rsp.cullBothMask;
        const uint32_t *ix = &d.faceIndices[face * 3];
        const auto &p0 = d.posScreen[ix[0]], &p1 = d.posScreen[ix[1]], &p2 = d.posScreen[ix[2]];
        const double ux = double(p1.x) - p0.x, uy = double(p1.y) - p0.y;
        const double vx = double(p2.x) - p0.x, vy = double(p2.y) - p0.y;
        const bool culled = cull && !(vx * uy - vy * ux >= 0);
        book.records.push_back({ face, twinKey(source), decal, culled, false, d.indexedDeltaCodes[face], decal && fineWidth(corners) < ThinDecal });
    }

    // The decal twin tags at the end of a picture, after edgeOnDecide: gives the tags from the final state of each
    // face, in draw order, so a decal matches only bases drawn before it. A face that edgeOn leaves out (collapsed
    // onto one corner) is drawn nowhere: it is neither a base nor a decal twin, and keeps tag 0. A face whose group
    // stays is drawn, and is a base or a decal like any other face (an earlier rule that decided at each face gave a
    // base that edgeOn restored later tag 0, and needed special rules for later draws of its corners). It can run more
    // than once for a picture: each run starts from the faces' own codes and decides again from all faces so far.
    static bool twinsDecide(DrawData &d) {
        TwinBook &book = twinBook;
        if (book.data != &d || book.picture != d.conkerPicture || book.faces != d.faceIndices.size() / 3) return false;
        const size_t codes = d.indexedDeltaCodes.size();
        for (const auto &r : book.records) {
            if (r.face < codes) d.indexedDeltaCodes[r.face] = r.code;
        }
        struct Bases {
            std::vector<uint32_t> faces;
            bool drawn = false; // one of them is not culled
        };
        // Only the bases of a decal can get a tag.
        book.decals.clear();
        for (const auto &r : book.records) if (r.decal) book.decals.push_back(r.key);
        if (book.decals.empty()) return true;
        std::sort(book.decals.begin(), book.decals.end());
        std::map<TwinKey, Bases> keyed;
        std::vector<std::pair<TwinCorners, uint8_t>> tagged; // the screen corners of each tagged base piece and its tag
        for (auto &r : book.records) {
            if (r.face >= codes) continue;
            const uint32_t *ix = &d.faceIndices[r.face * 3];
            if (ix[1] == ix[0] && ix[2] == ix[0]) continue;
            if (!r.decal) {
                if (!std::binary_search(book.decals.begin(), book.decals.end(), r.key)) continue;
                Bases &b = keyed[r.key];
                b.faces.push_back(r.face);
                b.drawn |= !r.culled;
                continue;
            }
            const auto found = keyed.find(r.key);
            if (found == keyed.end() || !found->second.drawn) {
                if (r.thin) d.indexedDeltaCodes[r.face] = std::min(r.code, ThinDecalCode);
                continue;
            }
            const std::vector<uint32_t> &baseFaces = found->second.faces;
            // The tag of the base's earlier draws, or a new one.
            uint8_t tag = 0;
            for (uint32_t base : baseFaces) tag = tag ? tag : uint8_t(d.indexedDeltaCodes[base] >> DecalTag);
            if (!tag) {
                // A tag that no tagged base piece which overlaps a piece of this base carries: a decal never passes
                // over another base with its own tag. If all 15 are taken there, the decal
                // keeps the console's test alone, and it is counted once.
                uint16_t used = 0;
                for (uint32_t base : baseFaces) {
                    const TwinCorners corners = twinCorners(d, base);
                    for (const auto &[other, otherTag] : tagged) {
                        if (twinOverlap(corners, other)) used |= uint16_t(1u << otherTag);
                    }
                }
                for (uint8_t t = 1; t <= 15 && !tag; t++) {
                    if (!(used & (1u << t))) tag = t;
                }
                if (!tag) {
                    if (!r.counted) Conker::twinTagsUsedUp()++;
                    r.counted = true;
                    if (!book.usedUp) fprintf(stderr, "Conker RT64: more than 15 surfaces with decals overlap in a picture. Thin bands can show; play goes on.\n");
                    book.usedUp = true;
                    continue;
                }
                for (uint32_t base : baseFaces) tagged.emplace_back(twinCorners(d, base), tag);
            }
            for (uint32_t base : baseFaces) {
                d.indexedDeltaCodes[base] = uint8_t((d.indexedDeltaCodes[base] & 0xf) | (tag << DecalTag));
            }
            d.indexedDeltaCodes[r.face] = uint8_t((d.indexedDeltaCodes[r.face] & 0xf) | (tag << DecalTag));
        }
        return true;
    }
#endif

    // The end of a picture's faces so far (GBI_CONKER::endFaces): edgeOnDecide decides the edge-on groups, then
    // twins gives the decal twin tags from the faces that stay.
    static void endPicture(DrawData &d) {
        edgeOnDecide(d);
#ifdef RT64_PRIMITIVE_DEPTH_DELTA
        twinsDecide(d);
#endif
    }

    // Empties the books of this thread (after the decision at the full sync, and after a sample walk that fails), so
    // that no later picture finds them.
    static void edgeOnClear() {
        edgeOnBook.clear();
    }

    // Empties both books of this thread (GBI_CONKER::clearFaces).
    static void clearPicture() {
        edgeOnClear();
#ifdef RT64_PRIMITIVE_DEPTH_DELTA
        twinBook.clear();
#endif
    }

    // The six planes in microcode order (docs/formats/gfx-ucode.md, 0x12E4).
    // Interpolate shade in clip space at cuts, then in screen space on each face.
    static void drawTriangle(State &state, uint32_t a, uint32_t b, uint32_t c) {
        RSP &rsp = *state.rsp;
        auto &queue = *state.ext.workloadQueue;
        DrawData &d = queue.workloads[queue.writeCursor].drawData;
        const uint32_t slots[] = { a, b, c };
        Corner polygon[2][12];
        for (unsigned i = 0; i < 3; i++) {
            Corner &v = polygon[0][i];
            v.slot = slots[i];
            v.pos = rsp.conkerUnit.position[v.slot];
            const uint32_t id = rsp.indices[v.slot];
            std::copy_n(&d.normColBytes[id * 4], 4, v.shade.rgba);
            for (unsigned k = 0; k < 2; k++) v.shade.st[k] = int16_t(d.tcFloats[id * 2 + k] * 32);
        }
#ifdef RT64_PRIMITIVE_DEPTH_DELTA
        // For the key of the decal twins: the source face, before clipping cuts it into pieces.
        const Position source[3] = { polygon[0][0].pos, polygon[0][1].pos, polygon[0][2].pos };
#endif

        unsigned n = 3;
        for (int p = 5; p >= 0; p--) {
            Corner *src = polygon[1 - (p & 1)], *dst = polygon[p & 1];
            const int ratio = p < 4 ? rsp.clipRatios[p] : 0;
            const Corner *prev = &src[n - 1];
            int32_t last = distance(prev->pos, p, ratio);
            unsigned next = 0;
            for (unsigned i = 0; i < n; i++) {
                const Corner &cur = src[i];
                const int32_t now = distance(cur.pos, p, ratio);
                const bool out = outside(now, p);
                if (next + 2 > 12) {
                    if (rsp.conkerGroups.poses) rsp.conkerGroups.failure = "clip polygon extent";
                    fprintf(stderr, "Conker GBI: clip polygon extent\n");
                    return;
                }
                if (outside(last, p) != out) {
                    Corner &v = dst[next++];
                    const Corner &in = out ? *prev : cur, &other = out ? cur : *prev;
                    cut(v.pos, v.shade, in.pos, in.shade, other.pos, other.shade, out ? last : now, out ? now : last);
                    rsp.conkerUnit.project(v.pos);
                    v.slot = UINT32_MAX;
                }
                if (!out) dst[next++] = cur;
                prev = &cur;
                last = now;
            }
            if (next < 3) return;
            n = next;
        }

        constexpr uint32_t GeometryZBuffer = 1;
        const bool fine = subPixel(state);
        for (unsigned i = 0; i + 2 < n; i++) {
            Corner face[] = {polygon[0][i], polygon[0][i + 1], polygon[0][n - 1]};
            // RT64 culls by the winding of the corners that it draws. With fractions, a face whose corners wind the
            // other way than on the console's quarter pixels (or not at all) keeps its fractions, so that it still
            // meets its neighbours. In a draw call that culls, it is drawn in both windings, so RT64's cull keeps one
            // of them and the face always fills its place, whether the console draws it or culls it. Moving its
            // corners back to quarter pixels opened a gap of up to a quarter pixel along each shared edge, a line of
            // the background at a high resolution (the lava pit walls, the cabin, the cog characters). Drawing it
            // only in the console's winding closed the gap only where the console draws the face: where the console
            // culls it, this thin face is what covers the crack between its neighbours' fractions. Without a cull it
            // is drawn once, so a blended face is not blended twice. A face without quarter-pixel area keeps its
            // fractions too: it can fill the gap between neighbours that keep theirs (the top edge of a wall in b1
            // frame 5780). The depth plane of both kinds of face is degenerate or folded at the fractions, so their
            // corners take the depths of the 1x picture: the plane that the RSP would compute, evaluated at the
            // quarter-pixel corners, not at the moved ones.
            bool planeFine = fine, bothWindings = false;
            if (fine) {
                const int32_t cross = winding(face[0].pos, face[1].pos, face[2].pos);
                const double moved = fineWinding(face[0].pos, face[1].pos, face[2].pos);
                if (!cross) planeFine = false;
                else if (moved == 0.0 || (moved > 0.0) != (cross > 0)) {
                    planeFine = false;
                    bothWindings = true;
                }
            }
            auto depth = triangleDepth(face[0].pos, face[1].pos, face[2].pos, planeFine);
            // A face without quarter-pixel area and a face that winds the other way have the depths of the 1x picture and
            // get no limit (a known limit, see README.md). In the other faces the limit holds each corner, also one
            // without a fraction: on a steep plane the console's depth there can already be more than the limit away from
            // the projected depth. The limit comes before the step of a translucent face below, so such a face stays
            // behind an opaque one with the same corners.
            if (planeFine) for (unsigned j = 0; j < 3; j++) depth.z[j] = limitDepth(depth.z[j], face[j].pos.z);
            // The console draws a translucent pixel only in front of the stored depth, never at the same depth
            // (depthFails in raster.c). RT64 interpolates the depth of each face with rounding, so parts of a
            // translucent face in the plane of the surface behind it passed the test: the dark pane over the white sky
            // of windy frame 8917. Put such a face behind that plane by 1/16 of the console's depth step. A step is 256
            // here, and a float near depth 1 has steps of 4. A face one console step nearer still passes.
            const auto &mode = state.rdp->otherMode;
            if (mode.zCmp() && !mode.zUpd() && mode.zMode() == ZMODE_XLU) {
                constexpr int32_t Farthest = 1022 * 65536; // RasterPS drops a pixel behind this depth.
                // A depth there or behind stays as it is. triangleDepth can give INT32_MAX, which has no room for 16.
                for (int32_t &z : depth.z) if (z < Farthest) z = std::min(z + 16, Farthest);
            }
            uint32_t ids[3];
            for (unsigned j = 0; j < 3; j++) {
                Corner &v = face[j];
                if (rsp.conkerUnit.geometryMode() & GeometryZBuffer) v.pos.z = depth.z[j];
                const uint32_t id = rsp.indices[v.slot == UINT32_MAX ? a : v.slot];
                if (bothWindings) {
                    // Its own copies: the shared slots keep their positions and depths for the other faces.
                    ids[j] = addCorner(d, v, id, true);
                } else if (v.slot == UINT32_MAX || (rsp.used[v.slot] && float(d.posScreen[id].z) != v.pos.z / 67108864.0f)) {
                    ids[j] = addCorner(d, v, id, fine);
                } else {
                    ids[j] = id;
                    if (!rsp.used[v.slot]) screenPosition(d, id, v.pos, fine);
                    rsp.used[v.slot] = true;
                }
            }
            const auto added = d.faceIndices.size();
#ifdef RT64_PRIMITIVE_DEPTH_DELTA
            const auto first = d.faceIndices.size();
#endif
            rsp.drawIndexedTri(ids[0], ids[1], ids[2], true);
            // The other winding. RT64 reverses a face of a front-culling call (it swaps its first and last corner), so
            // the order differs by cull: the submission that RT64 keeps then starts with the same corner as RT64's
            // own submission of the console's order (the first corner of a back-culled face, the last of a
            // front-culled one), and a flat-shaded face keeps the colour of that corner.
            const uint32_t cull = rsp.geometryModeStack[rsp.geometryModeStackSize - 1] & rsp.cullBothMask;
            if (bothWindings && cull == rsp.cullFrontMask) rsp.drawIndexedTri(ids[1], ids[0], ids[2], true);
            else if (bothWindings && cull) rsp.drawIndexedTri(ids[0], ids[2], ids[1], true);
            // The edge-on rule for every face that the block adds: the console's order and the other winding.
            edgeOnDraw(state, d, uint32_t(added / 3), uint32_t((d.faceIndices.size() - added) / 3), fine, face);
#ifdef RT64_PRIMITIVE_DEPTH_DELTA
            if (d.faceIndices.size() != first) {
                d.indexedDeltaCodes.resize(first / 3);
                d.indexedDeltaCodes.resize(d.faceIndices.size() / 3, depth.deltaCode); // one or two faces
                // The twin tag for every face that the block adds (the other winding is a draw of the same base).
                for (size_t f = first / 3; f < d.faceIndices.size() / 3; f++) twins(state, d, uint32_t(f), fine, source, face);
            }
#endif
        }
    }
}
