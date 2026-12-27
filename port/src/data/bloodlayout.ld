/* The N64 layout of the nine blood profile tables (port/include/port/bloodlayout.h): one read-only block, in the
   order of blood.c, with no gap, so gBloodProfiles[kind] reads the next tables as on the N64. The tables are
   const, so the block goes after .rodata, in the read-only segment. The link passes this file with -T, and
   INSERT adds it to the default script, which it does not replace. src/data/layout.ld only assigns symbols, so a group
   of sections goes in a script of its own, as in banklayout.ld. The first ASSERT stops the link if a table gets a
   gap or a size other than the 20 entries of 0x10 bytes, for example from a new alignment. The second ASSERT stops
   it if port_gBloodProfileBlock is not the start of the block. */
SECTIONS
{
  .port_blood : {
    KEEP(*(port_blood0))
    KEEP(*(port_blood1))
    KEEP(*(port_blood2))
    KEEP(*(port_blood3))
    KEEP(*(port_blood4))
    KEEP(*(port_blood5))
    KEEP(*(port_blood6))
    KEEP(*(port_blood7))
    KEEP(*(port_blood8))
  }
  /* port_gBloodProfileBlock: the whole block of 20 entries, from gBloodProfiles on. The port edits of blood.c
     read gBloodProfiles[kind] through it: the symbol has no initializer in C, so Clang Release cannot fold the
     reads to the two entries of gBloodProfiles' own initializer (a replay showed that fault). It is an alias of
     gBloodProfiles, the first table of the block, so it moves with the program (ADDR of the section gave an
     absolute value). It stands outside the output section, whose body holds only the input patterns
     (port/tools/porteditcheck.py). */
  port_gBloodProfileBlock = gBloodProfiles;
  ASSERT(SIZEOF(.port_blood) == 0x140, "the nine blood profile tables must be one block of 20 entries")
  ASSERT(port_gBloodProfileBlock == ADDR(.port_blood), "port_gBloodProfileBlock must be the start of the block")
}
INSERT AFTER .rodata;
