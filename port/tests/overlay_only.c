/* Only the overlay. CMake compiles it with -m64 and expects the pointer-size assert to stop it. */
#include "PR/ultratypes.h"

u32 overlay_only;
