/* The port's own interface. Game code does not include it. */
#ifndef PORT_BUILDINFO_H
#define PORT_BUILDINFO_H

/* The compiler and the pointer size of this build, as one line of text. */
const char *port_buildinfo(void);

#endif
