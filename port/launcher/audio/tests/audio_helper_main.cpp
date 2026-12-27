// The sound helper as a program of its own, for the tests: what tools/play starts as live_audio.py. The native
// launcher runs the same helper_main as a role of its own program.
#include "launcher/sdl_audio.h"

int main() { return launcher::audio::helper_main(); }
