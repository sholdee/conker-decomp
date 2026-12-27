// The exit status of the presenter if SDL has no screen for the window of N64 mode. The launcher then names the reason to
// the player (launcher/play/session_report.cpp). All other errors have status 1.
#pragma once

constexpr int NO_SCREEN_STATUS = 4;
