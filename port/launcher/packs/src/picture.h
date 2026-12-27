// Pictures of a pack: size to a multiple of 4, colour of clear pixels, smaller levels, DDS bytes with BC7.
#pragma once
#include <atomic>
#include <cstdint>
#include <vector>

namespace launcher {
namespace packs {
// Ends long work soon after the caller sets the flag: each row of a picture asks for it.
struct Stopped {};
class Stop {
public:
    Stop(const std::atomic<bool> &flag) : flag(flag) {}
    void check() const { if (flag) throw Stopped(); }
private:
    const std::atomic<bool> &flag;
};

struct Picture { uint32_t width = 0, height = 0; std::vector<uint8_t> rgba; };
Picture resized(Picture from, uint32_t width, uint32_t height, Stop stop);
void fillClear(Picture &picture, Stop stop); // A clear pixel takes the color of the visible ones near it, so a filter makes no border.
Picture half(const Picture &from, bool weighted, Stop stop); // weighted: alpha is a cover, so clear pixels do not colour the result.
std::vector<uint8_t> dds(Picture picture, bool levels, bool weighted, Stop stop);
uint64_t ddsBytes(uint32_t width, uint32_t height, bool levels, bool packed);
// The most bytes that the calls above need at one time for a picture of this size, with the picture itself.
uint64_t workBytes(uint32_t width, uint32_t height, bool levels);
constexpr double LeastQuality = 40; // dB. Below this, a picture is stored without BC7.
inline uint32_t fours(uint32_t side) { return side < 6 ? 4 : (side + 2) / 4 * 4; }

}  // namespace packs
}  // namespace launcher
