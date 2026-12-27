/* The generic byte-order converter and the type table that port/tools/gentypes.py writes (ADR 0013). */
#ifndef PORT_TYPECONV_H
#define PORT_TYPECONV_H

enum { PORT_OP_SWAP = 1, PORT_OP_STRUCT = 2, PORT_OP_POINTER = 0x100 };
enum { PORT_TYPE_NEEDS_RULE = 1, PORT_TYPE_BITFIELD = 2, PORT_TYPE_FLEXIBLE = 4, PORT_TYPE_INCOMPLETE = 8 };

typedef struct {
    unsigned offset;
    unsigned short kind;  /* PORT_OP_SWAP or PORT_OP_STRUCT, and PORT_OP_POINTER */
    unsigned short width; /* SWAP: 2, 4 or 8 */
    unsigned count;
    unsigned stride;
    int type;             /* STRUCT: the index in port_typeDescs */
} PortTypeOp;

typedef struct {
    unsigned firstOp, opCount, size, flags;
} PortTypeDesc;

typedef struct {
    const char *name;
    unsigned type;
} PortTypeName;

extern const PortTypeOp port_typeOps[];
extern const PortTypeDesc port_typeDescs[];
extern const unsigned port_typeDescCount;
extern const PortTypeName port_typeNames[];
extern const unsigned port_typeNameCount;

/* The index of the named struct type (its typedef or tag name), or -1. */
int port_typeFind(const char *name);
/* Converts `count` big-endian objects of the named type at data to host order, in place. Stops the program if
   the type is unknown, or if its types cannot describe it (a union of different layouts, a bit-field). A
   flexible array member at the end is left to the caller. Returns the type's size. */
unsigned port_convertType(const char *name, void *data, unsigned count);
/* The same for one scalar type: count values of width 2, 4 or 8. */
void port_convertScalars(void *data, unsigned width, unsigned count);
/* Open and close the conversion map of a file (see typeconv.c): while it is open, each byte of
   data..data+size is turned around at most once. Calls nest; an inner range must lie within the outer one. */
void port_convertBegin(void *data, unsigned size);
void port_convertEnd(void);
/* 1 if the open map marks the byte at data as converted. */
int port_convertDone(const void *data);

#endif
