#pragma once
#include <stdint.h>

/* Once per successful in-process launch, before the game allocates views. */
void wide_start(int enabled, int width, int height);
int wide_enabled(void);
float wide_horizontalScale(void);
void wide_reserveSky(void); /* the free camera: a sky buffer for each angle, also at 4:3 */
int wide_towerShot(void);
int wide_listSpan(const void *base, unsigned bytes);
void *wide_guarded(unsigned bytes, unsigned count, unsigned *stride);

/* The picture walker resolves uncached RAM before it looks up sky vertices.
   Keep the whole mapping out of KSEG1, including its padding and guards. */
static inline int wide_overlapsKseg1(uint32_t address, unsigned size) {
    return size && address < 0xc0000000u && (uint64_t)address + size > 0xa0000000u;
}

#ifdef PORT_WIDE_CAPACITY_TEST
void wide_measureSend(unsigned buffer, const void *end);
void wide_measureSky(const void *start, const void *end);
void wide_measureCommand(uint32_t pc, unsigned index, unsigned payload);
unsigned wide_uploaded(void);
#endif
