/* The user's ROM, in host form (port/src/data/rom.c). Scalar types only: both sides of the platform include it. */
#ifndef PORT_ROM_H
#define PORT_ROM_H

/* Maps the ROM at PORT_ROM_BASE and converts the parts that the converters know (port/src/data/convert.c). */
void port_romLoad(const char *path);
/* Takes the bytes already mapped at PORT_ROM_BASE as a ROM of size bytes, with no word converted: for tests,
   which map the ROM range and write an image of their own. port_romLoad calls it. */
void port_romAttach(unsigned size);
/* Copies size bytes of the ROM at offset devAddr (an address of the PI's cartridge domain is masked to its
   offset), and remembers the copy for port_romSourceOf. */
void port_romCopy(void *dst, unsigned devAddr, unsigned size);
/* The 32-bit word at devAddr, as the N64's CPU reads it: the value of the big-endian word. */
unsigned port_romWord(unsigned devAddr);
/* The ROM offset that the most recent copy to dst came from, or 0xFFFFFFFF. */
unsigned port_romSourceOf(const void *dst);
/* The ROM's size in bytes. */
unsigned port_romSize(void);

#endif
