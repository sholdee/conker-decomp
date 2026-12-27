/* The picture check: the hash, the header and record bytes, and the switch. */
#include "../src/replay/picturehash.h"
#include <stdio.h>
#include <string.h>

static int failures;

static void expect(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int main(void) {
    uint16_t a[4] = {0x0001, 0x8000, 0xffff, 0x1234}, b[4];
    memcpy(b, a, sizeof a);

    /* FNV-1a 64 over 16-bit values: the offset basis for no pixels, and a value worked by hand for one pixel. */
    expect(port_pictureHash(a, 0) == 0xcbf29ce484222325ull, "no pixels give the offset basis");
    expect(port_pictureHash(a, 1) == (0xcbf29ce484222325ull ^ 1) * 0x100000001b3ull, "one pixel");
    expect(port_pictureHash(NULL, 4) == 0, "a missing framebuffer gives 0");
    expect(port_pictureHash(a, 4) == port_pictureHash(b, 4), "equal pictures give equal hashes");
    b[3] ^= 1;
    expect(port_pictureHash(a, 4) != port_pictureHash(b, 4), "one bit of one pixel changes the hash");
    uint16_t swapped[4] = {a[1], a[0], a[2], a[3]};
    expect(port_pictureHash(a, 4) != port_pictureHash(swapped, 4), "the order of the pixels counts");

    uint8_t header[PICHASH_HEADER];
    port_pictureHashHeader(header, 64);
    expect(!memcmp(header, "NPH1", 4) && get32(header + 4) == PICHASH_RECORD && get32(header + 8) == 64 &&
           get32(header + 12) == 0, "header bytes");

    uint8_t record[PICHASH_RECORD];
    port_pictureHashRecord(record, 1156, 1160, 320, 240, 0x0123456789abcdefull, 0xfedcba9876543210ull);
    expect(get32(record) == 1156 && get32(record + 4) == 1160 && get32(record + 8) == (320u << 16 | 240) &&
           get32(record + 12) == 0, "record words");
    expect(record[16] == 0xef && record[23] == 0x01 && record[24] == 0x10 && record[31] == 0xfe,
           "record hashes, little-endian");

    const char *error;
    expect(port_pictureHashParse(NULL, NULL, &error) == 0 && error == NULL, "unset is off");
    expect(port_pictureHashParse("", "1", &error) == 0 && error == NULL, "empty is off");
    expect(port_pictureHashParse("x.bin", "1", &error) == 1 && error == NULL, "a file with the software picture is on");
    expect(port_pictureHashParse("x.bin", NULL, &error) == 0 && error != NULL, "a file without the picture is refused");
    expect(port_pictureHashParse("x.bin", "0", &error) == 0 && error != NULL, "PORT_PICTURE=0 is refused");

    /* The writer: a game of 4 x 2 pixels with two framebuffers, two tasks, the file read back. */
    static uint16_t fb0[8], fb1[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    static uint16_t *framebuffers[2] = {fb0, fb1};
    static int32_t width = 4, height = 2;
    const char *file = "test_picturehash.bin";
    expect(port_pictureHashOpen(file) != NULL, "open without a game is refused");
    port_pictureHashGame(framebuffers, &width, &height);
    expect(port_pictureHashOpen(file) == NULL, "open");
    port_pictureHashTask();
    uint64_t first0 = port_pictureHash(fb0, 8), first1 = port_pictureHash(fb1, 8);
    fb0[5] = 0x8001;
    port_pictureHashTask();
    port_pictureHashClose(); /* Windows does not remove an open file */
    port_pictureHashTask();  /* writes nothing after the close */
    FILE *f = fopen(file, "rb");
    uint8_t bytes[PICHASH_HEADER + 3 * PICHASH_RECORD];
    size_t got = f ? fread(bytes, 1, sizeof bytes, f) : 0;
    if (f) fclose(f);
    expect(remove(file) == 0, "the file can be removed");
    expect(got == PICHASH_HEADER + 2 * PICHASH_RECORD, "the file holds the header and two records");
    if (got == PICHASH_HEADER + 2 * PICHASH_RECORD) {
        uint8_t want[PICHASH_RECORD];
        expect(!memcmp(bytes, "NPH1", 4) && get32(bytes + 8) == sizeof(void *) * 8, "header of the file");
        port_pictureHashRecord(want, 1, 0, 4, 2, first0, first1);
        expect(!memcmp(bytes + PICHASH_HEADER, want, sizeof want), "record of task 1");
        port_pictureHashRecord(want, 2, 0, 4, 2, port_pictureHash(fb0, 8), first1);
        expect(!memcmp(bytes + PICHASH_HEADER + PICHASH_RECORD, want, sizeof want), "record of task 2");
        expect(port_pictureHash(fb0, 8) != first0, "the changed pixel changes the hash of framebuffer 0");
    }

    if (failures) return 1;
    printf("picturehash: all checks passed\n");
    return 0;
}
