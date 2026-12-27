#pragma once

#include <string>
#include <vector>

// The system's open-file dialog for the player's ROM (presenter --choose-rom, port/package/start.py).
// 0: path holds the chosen file, as UTF-8 on Windows and as the file system's bytes on Linux.
// 1: the player cancelled. 3: no dialog here, and reason says why. path changes only with 0.
int chooseRom(std::string &path, std::string &reason);

// The program's arguments as UTF-8. On Windows they come from the wide command line, because the presenter has no
// UTF-8 code page and argv loses the letters outside the system's code page.
std::vector<std::string> utf8Arguments(int argc, char **argv);
