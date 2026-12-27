// The RT64 names of the pictures that "Sharper text" leaves original beside its rules: painted pictures and drawings
// from single texels that a new outline makes worse. Each name is also in screen_names.h (port/tests/test_screen_names.py).
#pragma once

#include <algorithm>
#include <cstdint>

constexpr uint64_t originalNames[] = { // 62, sorted
    0x026288d3c04d0bca, 0x03dda23260941087, 0x062dc1189da3747a, 0x0872f600e846a637, 0x0a29db388f06b1e1, 0x1220c1a1d8f23869,
    0x14fa174115f56cac, 0x1546b7b60c597c54, 0x189e3925482d7357, 0x1bb5cf9e1fd246e1, 0x24d073ead8252cd5, 0x2817eb07a2be39a4,
    0x2ad959a0cbefd262, 0x4edf232c71024e2f, 0x54b123645a071225, 0x54e06d85babde282, 0x56e6da244bf403db, 0x5d6d4c7866d3f2e9,
    0x5d7e1a191dfda0a3, 0x61ec57a686f7c536, 0x69e8db79a6685a09, 0x6d94e408a83df973, 0x711a0a3db26250e1, 0x714265468c41d80a,
    0x78d05426a26ead14, 0x7c95732a6aff8d6b, 0x811e25bc3e814f3c, 0x866d6592004d29c8, 0x8bb3c2d7e774b895, 0x8bc5694307592cb3,
    0x8bc980215b34596c, 0x8c90f1a2ee2e33cf, 0x8d571b36e318fb88, 0x90cbd22f52bfd5be, 0x9496767620f0d6a8, 0x9646a1baa5626fe3,
    0x98a26068806b1341, 0xa1365167fa620cc5, 0xa6303a2c5c32e8be, 0xa720ccf9deb8acae, 0xa935a5bb9e2decf9, 0xa970807c71815591,
    0xadaf6510aa02b0ee, 0xae06dbde979bdffe, 0xb10bf7e3441beb5a, 0xb306ce08727b744e, 0xb45eaaeb39bb8777, 0xb65b3cb6dd29e564,
    0xc1563414a0371acc, 0xc2e9bf3fc1cffecd, 0xc50b642aeffadeb5, 0xcd9239d02e6c62e6, 0xce93ca20d940e806, 0xd206db6d03f4445f,
    0xdd4bbf5e92ce95dc, 0xde720330da4ce1bf, 0xe34bb66c3549f098, 0xe842bc9cd6303a5a, 0xe9e5ab821f70f470, 0xea44138a94638897,
    0xeb199524013cb59c, 0xf0065e43451f4429};

inline bool originalName(uint64_t name) {
    return std::binary_search(std::begin(originalNames), std::end(originalNames), name);
}
