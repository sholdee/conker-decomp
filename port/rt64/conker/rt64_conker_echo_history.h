// The local GBI for Conker, ADR 0023. The parts of the frame echo's in-between pictures that need no RT64 types.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <vector>

#include "../feedback.h"

namespace RT64::Conker {
    // True for a failed allocation, the only error after which play can go on without the in-between pictures. After a lost
    // device nothing works. The text is the one of throwIfFatal in plume-stencil.patch, and test/echo_memory.h pins it.
    inline bool outOfMemory(const std::exception &e) { return strstr(e.what(), " has no free memory (") != nullptr; }

    // The game writes each finished picture into the copy for its next picture. Only game pictures feed the copy, so an
    // in-between picture leaves these strips out: the color image, the texture loads and the rectangles. The modes stay,
    // because the draws after the echo start from them.
    inline void dropEchoSave(std::vector<uint32_t> &words) {
        bool save = false;
        for (size_t i = 0; i + 1 < words.size(); i += 2) {
            const uint32_t op = words[i] >> 24;
            if (op == 0xff) save = words[i + 1] == FEEDBACK_COPY;
            if (!save) continue;
            if (op == 0xff || op == 0xfd || op == 0xf3 || op == 0xf4 || op == 0xe4 || op == 0xe1 || op == 0xf1) {
                words[i] = 0xe7000000;
                words[i + 1] = 0;
            }
        }
    }

    // The rule of port_groupsTask for the first count words of a task, and the list for its in-between pictures. echo: the
    // task draws the last picture over this one. False: the task holds. A read below the screen copy has no source at all.
    inline bool takeFeedback(std::vector<uint32_t> &words, size_t count, bool &echo) {
        FeedbackScan scan{};
        echo = false;
        for (size_t i = 0; i < count; i += 2) {
            const uint32_t op = words[i] >> 24;
            const FeedbackKind kind = port_feedbackRead(&scan, words[i], words[i + 1]);
            if (op == 0xe9 || kind == FEEDBACK_HOLD || (op == 0xfd && words[i + 1] < FEEDBACK_COPY)) return false;
            echo |= kind == FEEDBACK_ECHO;
        }
        dropEchoSave(words);
        return true;
    }

    // The last two copies. Game picture n is (1-a) W(n) + a C(n-1), with C(n-1) the finished picture before it. An
    // in-between picture at weight t uses (1-t) C(n-2) + t C(n-1) as its copy. That is the copy of game picture n-1 at
    // t = 0 and the one of game picture n at t = 1, so the trail is as strong as in the game pictures at each frame
    // rate. With C(n-1) alone, the trail gets weaker after each game picture and jumps back at the next one.
    // The first game picture of the effect only writes the copy. At the second one, C(n-1) alone is exact: at t = 0 the
    // echo of a picture over itself changes nothing.
    struct EchoHistory {
        unsigned newest = 0, count = 0;

        struct Mix { unsigned older, newer; float weight; };

        // The place for the next copy.
        unsigned next() const { return count ? newest ^ 1 : newest; }
        void saved() {
            newest = next();
            if (count < 2) count++;
        }
        void clear() { count = 0; }
        Mix mix(float weight) const {
            return count > 1 ? Mix{newest ^ 1, newest, weight} : Mix{newest, newest, 1.0f};
        }
    };
}
