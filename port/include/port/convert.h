/*
 * The byte-order converters (port/src/data/convert.c; ADR 0005). Each follows a format of docs/formats and turns
 * big-endian ROM data into host byte order, with the game's structs unchanged. Scalar types only.
 */
#ifndef PORT_CONVERT_H
#define PORT_CONVERT_H

/* rom.c: the word bitmap of the ROM image. */
int port_romIsConverted(unsigned off);
void port_romConvertWord(unsigned off);
/* Marks the word at off as host form without changing it (a converter that swapped its fields itself). */
void port_romMarkConverted(unsigned off);
unsigned port_romHostWord(unsigned off);
/* convert.c: the rzip at ROM offset off, unpacked into a new buffer (free it), with its size; NULL if it does not
   unpack to the size in its size word. The bytes are the file's, not converted. */
unsigned char *port_romUnpack(unsigned off, unsigned *size);
/* convert_audio.c: 1 if a blob of the audio bank's data (bank 0x17 file 1) starts at ROM offset off, and the rule
   converted it at load. */
int port_bankBlobConverted(unsigned off);
/* convert.c: the ROM offset of the rzip of the tree whose first 16 bytes are those at packed, or 0xFFFFFFFF. */
unsigned port_romFindRzip(const void *packed);

/* Converts the ROM image at load: the boot code, the asset table tree and the size word of each rzip that it
   lists. */
void port_convertRom(void);
/* The boot code (IPL3, ROM 0x40 up to 0x1000) as 32-bit words. It is MIPS code, which the CPU reads only as
   words. Four cartridge checks read one word each: collision_allocQuadTree with IO_READ (0xD24), and three with
   osPiReadIo or osPiRawReadIo (0x340, 0x454, 0xA5C). save_updatePauseMenu copies 16 bytes from 0xF80 into RAM by
   DMA (ADR 0012, "The mapped ROM holds each part in the form of its type"). */
void port_convertBootCode(void);
/* The ROM offset and size of file `index` of a bank whose files are one level below the root (depth 1). */
unsigned port_romFile(unsigned bank, unsigned index, unsigned *size);
/* port/src/data/convert_audio.c: the sequence table (in the ROM image), and the bank file once it is unpacked
   (returns 0 if src is not the bank file). */
void port_convertAudio(void);
/* port/src/data/convert_level.c: a level's model file (bank 0x04), unpacked. */
int port_convertLevelModels(unsigned char *data, unsigned size);
/* A level's path graph (bank 0x19), unpacked. Returns 0 on a size or count error. */
int port_convertPathGraph(unsigned char *data, unsigned size);
/* A level's cylinder sets (bank 0x0C, index 9). Returns 0 on a size or offset error. */
int port_convertCylinderSets(unsigned char *data, unsigned size);
/* A level's aim points (bank 0x0C, index 3). Returns 0 on a size error. */
int port_convertAimPoints(unsigned char *data, unsigned size);
int port_convertBankFile(unsigned src, void *data, unsigned size);
void port_convertBankHeader(void *data, unsigned size);
/* port/src/data/convert_model.c: a file that is a ROM table of parts. Converts its entries: `count` of them, or up to
   the entry with bit 31 of its info set when count is 0. Returns the entry count. */
unsigned port_convertTableFile(unsigned char *data, unsigned size, unsigned count, const char *what);
/* Part i of a converted table file and its size, or NULL when the entry is missing. */
unsigned char *port_tablePart(unsigned char *data, unsigned size, unsigned i, unsigned *partSize, const char *what);
/* port/src/data/convert_anim.c: a model's animation table (bank 0x0F), unpacked. */
int port_convertAnimTable(unsigned char *data, unsigned size);
/* A character model (bank 0x01), a file of bank 0x09 (by its format), a model asset (also inside bank 0x04). */
int port_convertCharacterModel(unsigned char *data, unsigned size);
int port_convertBank9(unsigned index, unsigned char *data, unsigned size);
void port_convertModelAsset(unsigned char *a, unsigned size);
/* A model definition (bank 0x11), unpacked. */
int port_convertModelDef(unsigned char *data, unsigned size);
/* The counts of the last port_convertRom: tables, table entries, rzip size words. */
void port_convertCounts(unsigned *tables, unsigned *entries, unsigned *rzips);
/* After boot_decompress: converts the unpacked bytes of the file that starts at ROM offset src, if its
   format is known. Returns 1 if it converted them, 0 if the format is not known yet. */
int port_convertUnpacked(unsigned src, void *data, unsigned size);
/* Set while a caller unpacks data that it converts itself (port/src/data/romdata.c: the game data segment). With
   PORT_STRICT_FILES set, any other unpacked file with no rule stops the program; PORT_TRACE_FILES logs it. */
extern int port_rawUnpack;

#endif
