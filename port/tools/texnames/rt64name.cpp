// rt64name TMEM < READINGS: the RT64 name (hash version 5) of each reading, made by RT64's own function.
// One line of input is "fmt siz line width height tlut", and TMEM holds 4,096 bytes of texture memory for each line.
// Build: c++ -std=c++20 -O2 -I RT64/src -I RT64/src/contrib rt64name.cpp -o rt64name
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define XXH_INLINE_ALL
#include "xxHash/xxh3.h"
#define G_IM_SIZ_4b 0
#define G_IM_SIZ_8b 1
#define G_IM_SIZ_16b 2
#define G_IM_SIZ_32b 3
#define G_IM_FMT_RGBA 0
namespace RT64 { struct LoadTile { uint8_t fmt, siz; uint16_t line, tmem; uint8_t palette; }; }
#include "common/rt64_tmem_hasher.h"

int main(int argc, char **argv) {
    FILE *in = argc == 2 ? fopen(argv[1], "rb") : nullptr;
    if (!in) return fprintf(stderr, "rt64name TMEM < READINGS\n"), 1;
    std::vector<uint8_t> tmem(8192);
    for (unsigned fmt, siz, line, w, h, tlut; scanf("%u %u %u %u %u %u", &fmt, &siz, &line, &w, &h, &tlut) == 6;) {
        if (fread(tmem.data(), 1, 4096, in) != 4096) return fprintf(stderr, "rt64name: the TMEM file is too short\n"), 1;
        RT64::LoadTile tile{uint8_t(fmt), uint8_t(siz), uint16_t(line), 0, 0};
        printf("%016llx\n", (unsigned long long)RT64::TMEMHasher::hash(tmem.data(), tile, uint16_t(w), uint16_t(h), tlut, 5));
    }
}
