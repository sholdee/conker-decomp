#ifndef PORT_AUDIOMIXER_H
#define PORT_AUDIOMIXER_H

/* Byte order at this boundary: command words and CPU filter coefficients
   are native, DMEM and RSP-owned RDRAM (including PCM) are big-endian. */
enum AudioResult { AUDIO_OK, AUDIO_OPCODE, AUDIO_RANGE, AUDIO_MIX_ALIGNMENT, AUDIO_FILTER_MODE };

struct PortAudioMixer {
    unsigned char dmem[4096];
    /* Vector retained between MIXER and POLEF, and across audio commands. */
    unsigned char filterHistory[16];
};

enum AudioResult port_audioCommand(struct PortAudioMixer *mixer, unsigned char *ram, unsigned ramSize,
                                   unsigned w0, unsigned w1, unsigned nextOpcode);

#endif
