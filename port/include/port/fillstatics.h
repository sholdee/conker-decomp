/* The start-up fills of the static initializers that hold addresses (port/src/data/fillstatics.c). */
#ifndef PORT_FILLSTATICS_H
#define PORT_FILLSTATICS_H

/* Writes the addresses of the 26 game files' static initializers. main calls it before boot_entry. */
void port_fillStatics(void);

#endif
