// Blocks of BC7 (DXGI_FORMAT_BC7_UNORM), own encoder, written from the format's description (Khronos Data Format).
// One color line: mode 6 (RGBA) and mode 5 (one channel apart). Two color lines in two parts of the block: modes 1 and
// 3 (no alpha) and 7 (alpha). Modes 0, 2 and 4 are not used.
#pragma once
#include <cstdint>

namespace launcher {
namespace packs {
// Returns the squared error of the 64 values. rgba: 16 pixels of 4 bytes, row by row. out: 16 bytes. effort: the two-part shapes that are tried in full (0 to 16).
int bc7Block(const uint8_t rgba[64], uint8_t out[16], int effort = 4);

}  // namespace packs
}  // namespace launcher
