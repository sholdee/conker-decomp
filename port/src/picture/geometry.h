#ifndef PORT_GEOMETRY_H
#define PORT_GEOMETRY_H
#include <stdint.h>

/* Clip coordinates, inverse W and screen Z are signed 16.16. Screen X,Y
   are quarter pixels. Texture S,T are signed 10.5. */
typedef struct {
    int32_t clip[4], invW, z;
    int16_t xy[2], st[2];
    uint32_t rgba, flags;
} PortGeomVertex;

typedef struct {
    PortGeomVertex vertex[32];
    uint32_t valid, mode, texture;
    uint16_t texScale[2], persp;
    int16_t viewport[8], ratio[4];
    int32_t model[11][16], proj[16], combined[16];
    unsigned depth, ucode, lights;
    uint8_t light[16][48];
    /* Bit b of lightUnknown[r] marks byte b of light record r as unknown: a light move whose source ends early
       (port_geometryLightPart) left it. A lit vertex load that reads a marked byte stops by name. */
    uint64_t lightUnknown[16];
    int8_t normals[64];
    uint16_t lightScale[3][8]; /* Integer, fraction and view-space translation lanes. */
} PortGeometry;

typedef const char *(*PortTriangleEmit)(void *ctx, const uint32_t *words, unsigned wordCount);
/* The data bytes that port_geometryLoadUcode reads at most. */
#define PORT_GEOMETRY_UCODE_DATA 0x550u
/* G_LOAD_UCODE to build ucode. data is the new build's data (the G_RDPHALF_1
   address), in the ROM's byte order, and size is the command's length,
   (w0 & 0xfff) + 1. The fields that the load writes take the data's values.
   It reads at most min(size, PORT_GEOMETRY_UCODE_DATA) bytes of data. */
void port_geometryLoadUcode(PortGeometry *g, unsigned ucode, const uint8_t *data, unsigned size);
void port_geometryInit(PortGeometry *g, unsigned ucode);
/* Bytes required at the resolved address for DMA commands. */
unsigned port_geometryPayloadSize(uint32_t w0);
/* bigEndian selects a captured N64 buffer. Native Mtx contains pairs of
   halfwords packed in host words. Native Vtx and Vp contain host halfwords.
   The output words have the same numeric values on either host byte order. */
const char *port_geometryCommand(PortGeometry *g, uint32_t w0, uint32_t w1,
                                const void *payload, int bigEndian, PortTriangleEmit emit, void *ctx);
/* G_MOVEMEM of light records (index 10) whose source has only `readable` of the command's bytes, 0 < readable
   < port_geometryPayloadSize(w0). The readable bytes load as in port_geometryCommand. The others keep their
   old values and are marked unknown. A later move or microcode load of a byte clears its mark, and a lit vertex
   load that reads a marked byte stops with "light byte past the source". Another command stops with
   "light move part". */
const char *port_geometryLightPart(PortGeometry *g, uint32_t w0, const void *payload, int bigEndian,
                                   unsigned readable);
#endif
