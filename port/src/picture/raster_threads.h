/* Host threads that draw the rows of one triangle (raster.c).

   The pool starts its threads on the first call that asks for more than one, and keeps them until the program
   ends. Rows are handed out four at a time from a shared counter, so a thread that the system does not run takes
   no rows, and nobody waits for it. Which thread draws a row changes nothing in the pixels: raster.c gives each
   thread its own state and puts the threads' results together in row order after the last row. */
#ifndef PORT_RASTER_THREADS_H
#define PORT_RASTER_THREADS_H

/* The most threads that port_rasterRows uses, the calling thread included. */
enum { PORT_RASTER_MAX_THREADS = 16 };

/* Draws rows first to end - 1 (of 0 to rows - 1). worker is 0 for the calling thread and 1 to threads - 1 for
   the others. */
typedef void (*PortRowJob)(void *context, unsigned worker, unsigned first, unsigned end);

/* Calls job for runs of rows that together hold each row from 0 to rows - 1 once, on the calling thread and up to
   threads - 1 pool threads, and returns after the last call has returned. threads is at most
   PORT_RASTER_MAX_THREADS. The first call fixes the pool's size. If no thread can start, every call runs on the
   calling thread. */
void port_rasterRows(PortRowJob job, void *context, unsigned rows, unsigned threads);

/* The number of pool threads that run (0 until the first call with threads above 1). */
unsigned port_rasterPoolThreads(void);
/* The number of calls whose rows went to the pool threads. */
unsigned long port_rasterPoolJobs(void);

#endif
