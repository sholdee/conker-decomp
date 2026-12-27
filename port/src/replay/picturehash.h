/* The picture check: a hash of both framebuffers after each graphics task.

   PORT_PICTURE_HASH=FILE writes one record per graphics task of the software picture (PORT_PICTURE=1). A replay
   of the same recording at 32 and at 64 bits then gives two files that port/tools/piccompare.py compares. The
   option reads the framebuffers, and it sets the listed uncleared heap bytes to fixed values at both widths
   (picturefixed.c). So while it is on, the game can draw other pictures than the N64 there.
   Without the variable it writes nothing and changes nothing.

   The file is little-endian. Header (PICHASH_HEADER bytes): "NPH1", the record size, the pointer size in bits,
   0. Record (PICHASH_RECORD bytes): the task number (the log's "picture task N"), the STATE count, the screen
   width << 16 | height, 0, then the hash of framebuffer 0 and of framebuffer 1 (8 bytes each). A framebuffer that
   does not exist yet has hash 0.

   The z-buffer is not hashed: the game clears it only from column 2 to gScreenWidth - 2, so its edges hold old
   heap bytes, which differ between the widths. */
#ifndef PORT_PICTUREHASH_H
#define PORT_PICTUREHASH_H
#include <stdint.h>

enum { PICHASH_HEADER = 16, PICHASH_RECORD = 32 };

/* FNV-1a, 64 bits, over count 16-bit pixels. NULL gives 0. */
uint64_t port_pictureHash(const uint16_t *pixels, unsigned count);
/* The header and one record, little-endian. */
void port_pictureHashHeader(uint8_t out[PICHASH_HEADER], unsigned pointerBits);
void port_pictureHashRecord(uint8_t out[PICHASH_RECORD], uint32_t task, uint32_t state, uint32_t width,
                            uint32_t height, uint64_t hash0, uint64_t hash1);
/* The values of PORT_PICTURE_HASH and PORT_PICTURE. Returns 0 when the option is off (path NULL or empty) and 1
   when it is on. *error is set when the option is set without the software picture. */
int port_pictureHashParse(const char *path, const char *picture, const char **error);
/* 1 when the option is on (port_pictureHashParse of the two variables, read once). The fixed heap bytes need it
   before the first graphics task, so it does not wait for port_pictureHashTask. */
int port_pictureHashOn(void);
/* Sets the listed byte of a new object (effect_newObject) when on is not 0: the player marker's bobPhase to 0
   (group 2). Any other type, a NULL object or on 0 change nothing. In picturefixed.c, which the game program links
   through its wrap of effect_newObject. */
void port_pictureFixObject(int on, int32_t type, void *object);

/* The game program (main.c) names the game's framebuffer table and screen size before the game starts. The
   platform library does not link the game: its tests (test_audiomixer, test_aifrequency) link without it. */
void port_pictureHashGame(uint16_t *const *framebuffers, const int32_t *width, const int32_t *height);
/* Opens FILE and writes the header. Returns 0 on success, else a reason. */
const char *port_pictureHashOpen(const char *path);
/* Closes the file and stops the writing. The game never calls it: the file stays open until the program ends. */
void port_pictureHashClose(void);
/* The program's instance. sp.c calls it after each graphics task. The first call reads the variables and opens the
   file (port_pictureHashOpen). Each call with the file open writes one record. It stops the program with a
   reason on an error, also when the option is on and no game named its framebuffers. */
void port_pictureHashTask(void);

#endif
