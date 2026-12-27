// Native side of test_ucode.ts. Reads a command stream from stdin and prints, after each G_VTX, the
// shade colour and texture coordinates of every slot that the command loaded, and after each G_MOVEMEM
// index 8 the viewport.
//
// Usage: ucode_probe unit|core port|console
//   unit: the Conker GBI's vertex rules (rt64_conker_ucode.cpp).
//   core: the port's software core (port/src/picture/geometry.c), for comparison.
// Input: a line "build size" (decimal) with the starting build, followed by size bytes of its data image.
// Then for each command a line "w0 w1 size" (hex, hex, decimal) followed by size payload bytes. For 0xDD
// (G_LOAD_UCODE) w1 is the new build and the payload is the data that the command loads.

#include "../rt64_conker_ucode.h"

extern "C" {
#include "../../../src/picture/geometry.h"
}

#include <cstdio>
#include <cstring>
#include <vector>

using namespace RT64::Conker;

namespace {
    struct Core {
        PortGeometry g;
    };

    const char *ignoreTriangle(void *, const uint32_t *, unsigned) {
        return nullptr;
    }

    void print(unsigned slot, const uint8_t rgba[4], int16_t s, int16_t t) {
        printf("vertex %u %02x%02x%02x%02x %04x %04x\n", slot, rgba[0], rgba[1], rgba[2], rgba[3], uint16_t(s), uint16_t(t));
    }

    // The 16 bytes of a Vp_t in console byte order, as the microcode keeps them at DMEM 0x0E0.
    void printViewport(const int16_t scale[4], const int16_t translate[4]) {
        printf("viewport ");
        for (unsigned k = 0; k < 4; k++) {
            printf("%04x", uint16_t(scale[k]));
        }
        for (unsigned k = 0; k < 4; k++) {
            printf("%04x", uint16_t(translate[k]));
        }
        printf("\n");
    }
}

int main(int argc, char **argv) {
    if (argc != 3) {
        return 2;
    }
    const bool core = !strcmp(argv[1], "core");
    const Layout layout = !strcmp(argv[2], "port") ? Layout::Port : Layout::Console;
    unsigned build, w0, w1, size;
    std::vector<uint8_t> data(4096);
    if (scanf("%u %u", &build, &size) != 2 || size > data.size() || getchar() != '\n' ||
        fread(data.data(), 1, size, stdin) != size) {
        return 2;
    }

    VertexUnit unit;
    unit.reset(build, data.data(), size);
    static Core reference;
    port_geometryInit(&reference.g, build);
    while (scanf("%x %x %u", &w0, &w1, &size) == 3) {
        if (size > data.size() || getchar() != '\n' || fread(data.data(), 1, size, stdin) != size) {
            return 2;
        }
        const unsigned op = w0 >> 24;
        const char *error = nullptr;
        if (core) {
            if (op == 0xdd) {
                port_geometryLoadUcode(&reference.g, w1, size ? data.data() : nullptr, size);
                continue;
            }
            if (op >= 0x10 && op < 0x20) {
                continue;
            }
            error = port_geometryCommand(&reference.g, w0, w1, size ? data.data() : nullptr, layout == Layout::Console,
                ignoreTriangle, nullptr);
            if (!error && op == 1) {
                const unsigned end = (w0 >> 1) & 127, count = (w0 >> 12) & 255;
                for (unsigned i = end - count; i < end; i++) {
                    const PortGeomVertex &v = reference.g.vertex[i];
                    const uint8_t rgba[4] = { uint8_t(v.rgba >> 24), uint8_t(v.rgba >> 16), uint8_t(v.rgba >> 8), uint8_t(v.rgba) };
                    print(i, rgba, v.st[0], v.st[1]);
                }
            }
            if (!error && op == 0xdc && (w0 & 255) == 8) {
                printViewport(reference.g.viewport, reference.g.viewport + 4);
            }
        }
        else {
            switch (op) {
            case 0x01: {
                Shade out[32];
                error = unit.vertices(w0, data.data(), layout, out);
                if (!error) {
                    const unsigned end = (w0 >> 1) & 127, count = (w0 >> 12) & 255;
                    for (unsigned i = end - count; i < end; i++) {
                        const Shade &s = out[i - (end - count)];
                        print(i, s.rgba, s.st[0], s.st[1]);
                    }
                }
                break;
            }
            case 0xd7:
                unit.texture(w0, w1);
                break;
            case 0xd8:
                error = unit.popMatrix(w1);
                break;
            case 0xd9:
                unit.geometryMode(w0, w1);
                break;
            case 0xda: {
                int32_t m[16];
                readMatrix(data.data(), layout, m);
                error = unit.matrix(w0, m);
                break;
            }
            case 0xdb:
                error = unit.moveWord(w0, w1);
                break;
            case 0xdc:
                error = unit.moveMem(w0, data.data(), layout);
                if (!error && (w0 & 255) == 8) {
                    const Vp vp = readViewport(data.data(), layout);
                    printViewport(vp.scale, vp.translate);
                }
                break;
            case 0xdd:
                unit.loadUcode(w1, data.data(), size);
                break;
            default:
                break;
            }
        }
        if (error) {
            fprintf(stderr, "%08x %08x: %s\n", w0, w1, error);
            return 1;
        }
    }
    return 0;
}
