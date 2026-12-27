#ifndef PORT_AUDIOMP3_H
#define PORT_AUDIOMP3_H

/* Decode one granule in place. The CPU writes the four gain halfwords and 576
 * subband samples in host order. PCM, saved history and DMEM are RSP bytes.
 * The final eight bytes of the CPU block are outside the PCM write. */
void port_audioMp3Block(unsigned char dmem[4096], const unsigned char ucodeData[0xb50],
                        unsigned char state[0x440], unsigned char block[0x488],
                        unsigned rotation);

#endif
