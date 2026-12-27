#ifndef PORT_BESTMODEL_H
#define PORT_BESTMODEL_H

/* Turns the option "best model" on for this run. Only the argument --best-model of the RT64 play program calls it
   (play_graphics.c), so no replay of an oracle recording and no strict program has the option. */
void port_bestModelStart(void);

#endif
