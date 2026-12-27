#ifndef PORT_GPU_WIN32_H
#define PORT_GPU_WIN32_H

/* Loads conker-gpu.dll from the program's folder. Returns 0 and logs the reason if it cannot. Call it after every
   host_mapFixed and before the first conker_gpu function. */
int port_gpuLoad(void);

#endif
