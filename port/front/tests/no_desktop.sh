# The presenter ($1) without a desktop. The caller unset the variables that name one. The pipe stays open and empty,
# so a presenter that takes a driver without a screen runs until the time limit (status 124).
rm -f no_desktop.pipe && mkfifo no_desktop.pipe && exec 3<>no_desktop.pipe || exit 1
run() { limit=$1 && shift && timeout "$limit" env "$@" --window <&3 2>&1; echo "status $?"; }

# Without a desktop, and with a desktop that SDL cannot use: nothing answers at this display, as if a library of X11 is
# missing. Status 4 tells the launcher the reason (presenter_status.h).
none="No desktop found: the game has no screen to show its window on."
broken="SDL cannot use the desktop to show the window of the game. The desktop does not answer, or a library of X11 or Wayland is missing."
expect() {
    wish=$1 want=$2 && shift 2
    text=$(run 20 $wish "$@")
    case $text in # a library of Wayland can print a line of its own first
    *"$want
status 4") ;;
    *) echo "$wish: $text"; exit 1 ;;
    esac
}
expect "-u SDL_VIDEODRIVER" "$none" "$1"
expect "SDL_VIDEODRIVER=" "$none" "$1"
expect "-u SDL_VIDEODRIVER DISPLAY=:7654" "$broken" "$1"
expect "-u SDL_VIDEODRIVER WAYLAND_DISPLAY=no-such-socket" "$broken" "$1"
# A named driver that does not work: the reason is SDL's own text.
expect "SDL_VIDEODRIVER=x11 DISPLAY=:7654" "x11 not available" "$1"
expect "SDL_VIDEODRIVER=wayland WAYLAND_DISPLAY=no-such-socket" "wayland not available" "$1"
expect "SDL_VIDEODRIVER=no-such-driver" "no-such-driver not available" "$1"
# The tests and the final check name such a driver themselves. Then the presenter must run.
for driver in offscreen dummy; do
    text=$(run 2 SDL_VIDEODRIVER=$driver "$1")
    [ "$text" = "status 124" ] || { echo "SDL_VIDEODRIVER=$driver: $text"; exit 1; }
done
