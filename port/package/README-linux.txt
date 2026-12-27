Sloprano 64 for Linux
=====================

Sloprano 64 plays the US version of the game on a computer. The Sloprano 64 authors made it from a
decompilation of the game. It is one AppImage file, a program in one file that holds all its parts.
In this text, Sloprano64.AppImage means that file, but the real name also holds the version.

You need
--------
- A 64-bit x86 Linux with glibc 2.35 or newer, for example Ubuntu 22.04, Debian 12 or newer.
- A desktop with X11 or Wayland. The window that asks for your ROM needs GTK 3.
- FUSE 3 with the command fusermount3. The file uses it to open itself. See "If the game does not
  start" for a start without FUSE.
- Your own ROM of the US version of the game. A ROM is a file with the data of a game cartridge. It
  must be in the big-endian format, usually a .z64 file. The program does not contain a ROM.
- A controller that works as an Xbox controller, or the keyboard. Connect the controller before you
  start the game.
- For RT64, a graphics driver with Vulkan. RT64 is the part that draws the game on the graphics
  card, in a higher resolution. Without Vulkan, the game starts in N64 mode, which draws the
  original picture on the processor.

Start
-----
1. Put the file into a folder of your own, for example ~/Games.
2. Make the file executable. Open a terminal in that folder and type:
     chmod +x Sloprano64.AppImage
3. Double-click the file, or start it in the terminal:
     ./Sloprano64.AppImage
4. At the first start, a window asks for your ROM. Choose the file. The program makes sure that it
   is the US ROM, and the next starts remember where it is.

You can also type the path of the ROM after the name of the program, or copy the ROM into the folder
of the AppImage. The ROM can have any name that ends in .z64, .n64, .v64, .rom or .bin, but its data
must be big-endian. If you move or delete the ROM later, the program asks again.

Options
-------
An option is a word that starts with two dashes (--) and changes one start of the game. Type it in a
terminal after the name of the program, for example:
  ./Sloprano64.AppImage --original
In a terminal you also see the messages of the game.

- --original: play in N64 mode. See "Presets".
- --renderer software: the same as --original. --renderer rt64 selects RT64.
- --window: start in a window, also if Fullscreen is on in the menu.
- --frame-rate N: show N pictures each second, for example --frame-rate 120. --frame-rate display
  shows a picture at each refresh of the display.
- --interpolation or --no-interpolation: turn the extra pictures on or off.
- --texture-pack NAME: use this texture pack for one run. The name none turns the pack off.
- --widescreen or --no-widescreen: turn Widescreen on or off.
- --best-model: Conker keeps his most detailed model, also when the camera is far away. It needs
  RT64 and changes nothing in multiplayer. The game does not record the session.
- --no-record: play without a recording of the session, also if Record sessions is on in the menu.
- --no-save: start with an empty save and do not change your save. If Record sessions is on in the
  menu, the game still records the session. Add --no-record to keep no recording.
- --replay-last: play your last finished session again and compare it with its recording.
- --replay FOLDER: the same for the session in FOLDER.
- --recover FOLDER --out NEW_FOLDER: get back a recording that is not complete. See "Recordings".
- --help: show all options with a short text. The program must know your ROM first.

An option does not change the settings of the menu.

Keys
----
- F11 or Alt+Enter: turn full screen on or off for this session. The Fullscreen row of the menu
  keeps your choice for the next start.
- Esc in RT64 play: open or close the menu. The Back button of player 1's controller does the same.
- Esc in N64 mode: end the session, if the game records it. If the game does not record, Esc opens
  the menu.
- Esc in a replay: open the menu. In RT64 play, only the keyboard and the mouse work in the menu of
  a replay.

The game does not record your sessions at first. To record them, turn on Record sessions on the Game
page of the menu. See "Recordings".

The menu
--------
The game pauses while the menu is open. Use the D-pad and A of the controller, the arrow keys and
Enter, or the mouse. LB and RB, or Q and E, change the page. The five pages are Video, Audio,
Controls, Camera and Game. Close the menu with Resume, Esc or the Back button.

The menu saves each change. A row with "(next start)" in its name changes when you start the game
again. The other rows change at once, or when you close the menu.

The menu of N64 mode has three more rows on its Video page: Scaling, Filter and Renderer. It has no
Resolution, Multisampling, Supersampling or Best Conker model row, and it shows the other rows for
RT64 disabled. Its Camera page has only Invert camera left/right. The Renderer row has no effect
while the game records, because a recording uses RT64. To play in N64 mode, use the option
--original. N64 mode has no menu while the game records. To open it then, start the game without a
controller or add --no-record.

Video page
----------
- Preset (next start): choose Modern to change several rows together. See "Presets".
- Fullscreen: full screen or a window. On at first. The game opens on the monitor where you last
  had it. If that monitor is not connected, it opens on the main one.
- Frame interpolation (next start): draw extra pictures for smoother motion. On at first.
- Frame rate: how many pictures you see each second.
- Match refresh rate: show a new picture at each refresh of the display. Off at first.
- Widescreen (next start): a wider view, up to 16:9. Off at first.
- Resolution (next start): how sharp the picture is. Auto at first.
- Multisampling (MSAA): smoother edges. Off at first.
- Supersampling: smoother edges and textures. It uses the most power and memory of the graphics
  card. Off at first.
- Best Conker model (next start): Conker keeps his most detailed model, also when the camera is far
  away. It changes nothing in multiplayer. The game does not record such a session, also if Record
  sessions is on. Off at first. N64 mode does not have it.

Audio page
----------
- Sound: turn all sound off or on. On at first.
- Volume: the volume of all sound, from 0 to 100.
- Music: the volume of the music.
- Effects: the volume of the sounds of the game, with its short voice clips.
- Speech: the volume of the long spoken lines.

A change of Music, Effects or Speech is a short fade, so that you hear no click. When all three are
back at 100, the fade takes about 0.2 seconds. A replay plays the original mix of the game, so these
three rows are disabled there.

Controls page
-------------
- Rumble (next start): give a Rumble Pak to each controller that can rumble. On at first. Connect
  the controller before you start the game, because the game looks for the Rumble Pak at the start.
  A replay does not rumble.
- Classic layout: put the buttons that Modern layout changes back to their first places.
- Modern layout: change several buttons together. See "Free camera and modern aiming".
- Controls of each player: change the buttons and keys. See "Change the buttons".

Camera page
-----------
- Invert camera left/right: turn the camera the other way. Off at first. See "Camera".
- Invert camera up/down: turn the free camera the other way up and down, with the right stick. Off
  at first.
- Camera stick speed: how fast the right stick turns the free camera, from 10 to 400 percent.
- Free camera (changes gameplay) (next start): turn the camera in every direction. Off at first. See
  "Free camera and modern aiming".
- Modern aiming (changes gameplay) (next start): aim with the right stick or the mouse. Off at
  first. See "Free camera and modern aiming".
- Aim stick speed: how fast the right stick turns an aim, from 10 to 400 percent.
- Invert aim up/down: turn an aim the other way up and down, with the right stick. Off at first.
- Mouse speed: how fast the mouse turns the free camera and an aim, from 10 to 400 percent.
- Invert mouse up/down: turn the view the other way up and down, with the mouse. Off at first.
- Fast camera response: the camera answers the mouse and the right stick sooner, because each extra
  picture shows the newest movement of your hand. On at first. It works only with Frame
  interpolation, and with Free camera or Modern aiming. In a very fast turn, a strip at the side of
  the picture can show an old part for a moment. It changes only the picture. If play is slow, turn
  this row off.
- Aiming dot (next start): a small dot at the point that you aim at, for two of the weapons that
  have no sight of their own. A projectile that falls or flies slowly can hit another place. The
  dot works only with Modern aiming, and it changes only the picture. Off at first.

Game page
---------
- Pause on focus loss: open the menu when you change to another window. Off at first. It does
  nothing in N64 mode while the game records.
- Show FPS: two numbers in the top right corner, for example "80 fps, game 30". The first is how
  many pictures your display got each second. The second is how many pictures the game made, which
  is normally 30. If it drops, the game itself runs slower. Off at first. N64 mode does not have it.
- Sharper text: draw the letters, the speech bubbles, and the words, numbers and icons of the menus
  with smooth edges at a high resolution. The program makes them from your own ROM. Some pictures
  stay as they are, because a smooth edge makes them worse. Off at first. If a texture pack has
  these pictures too, you see the pictures of the pack.
- Record sessions (next start): record your input for a report of a fault. Off at first. See
  "Recordings".
- Texture pack: use pictures of a texture pack in place of the textures of the game. At
  first, no pack is in use. See "Texture packs".
- Text and menus only: use only the pictures of the pack for text, menus and other pictures
  on the screen. The characters and the world keep their original look. Off at first. A pack that
  was made for an older version of RT64 does not work with this choice, and the menu then says so.
- Quit: end the session. The menu asks you to confirm. In a replay, this button is Stop replay.

Controllers and the keyboard
----------------------------
Up to four controllers play, one for each player. Player 1 has the controller that you connected
first. The others follow in the order in which you connected them. On Linux, a fifth controller
waits until a place is free. Windows shows only four Xbox controllers to the program.

If a controller disconnects, the game goes on, and the other players keep their controllers. When
you connect a controller, the game finds its player in this order:
1. A player without a controller whose last controller was the same model.
2. Player 1, if no player has a controller.
3. A player who had no controller in this session.
4. The first player without a controller.

The keyboard plays player 1. It joins when you press one of the keys below. If player 1 also has a
controller, both work. The keys of the stick win while you hold one. The game does not record a
session that you play with the keyboard alone, unless Free camera or Modern aiming is on.

These are the buttons and keys at first:

    N64 button    Controller          Keyboard
    A             A button            Space
    B             B button            F
    Z             Left trigger        Left Shift
    Start         Start               Enter
    L             Left shoulder       Q
    R             Right shoulder      E
    C up          Right stick up      Up arrow
    C down        Right stick down    Down arrow
    C left        Right stick left    Left arrow
    C right       Right stick right   Right arrow
    D-pad up      D-pad up            I
    D-pad down    D-pad down          K
    D-pad left    D-pad left          J
    D-pad right   D-pad right         L
    Stick up      Left stick up       W
    Stick down    Left stick down     S
    Stick left    Left stick left     A
    Stick right   Left stick right    D

Change the buttons
------------------
1. Open the menu, go to the Controls page and choose Controls of each player.
2. Choose the player. For player 1, also choose the controller or the keyboard and mouse.
3. For each N64 button, choose a button, a key or a mouse button from the list.

Each player has separate controls. Stick dead zone sets how far you must push the stick before it
moves. It starts at 12.5%. Reset to defaults brings back the controls of the table for that player
and device. You cannot choose Esc, F11 or the Back button, because the program uses them. The menu
itself always uses the same buttons.

A replay plays the input as the game got it, so a change of the controls does not change a replay.

Camera
------
C left and C right turn the camera. Invert camera left/right turns it the other way, for every
controller and for the keyboard. You cannot set it for one player only.

The game uses the same two buttons for other things, and the row does not change these:
- Side steps with C left and C right, in multiplayer and in a few places of the story.
- The turn of the gun of the tank.
- The move of players between the two teams on the team page of multiplayer.

In the few places of the story where Conker carries a gun and makes side steps with these buttons,
the same buttons can also turn the camera. There the camera turns as without the row.

Free camera and modern aiming
-----------------------------
These two rows are on the Camera page of RT64 play. They change how the game plays, so they are off
at first. N64 mode and the replay of an older recording do not have them. A change of one of the two
starts with the next start of the game. The speeds and the directions change at once.

With Free camera, the right stick and the mouse turn the camera to the left and right, and up and
down. The view goes the way that you push. C left and C right still turn the camera as in the
original game, so C right turns the view to the left. After two seconds without a turn, the camera
of the game comes back slowly while Conker walks. C down brings it back at once. In multiplayer
levels where C left and C right make side steps, there is no free camera. It is also off in places
where the game holds the camera. If the camera can turn to the left and right in such a place, the
right stick turns it the way that you push there too, but not where C left and C right make side
steps.

With Modern aiming, the right stick and the mouse turn an aim at once and without a delay. Hold the
R button of the game to aim, as always. In places where Conker makes side steps with a gun, they
also turn him while you do not aim. The mouse belongs to player 1.

Modern layout, on the Controls page, changes the buttons of all four controllers and two keys: the
left trigger aims (R), the right trigger fires (Z), Y is C up, and a press on the right stick is C
down. The right mouse button aims, and the left mouse button fires. If you moved another button of
the game to one of these places, it goes back to its first place. If a third button is there, that
one goes back too.

Classic layout, beside it, puts the same buttons and keys back to their first places: the left
trigger is Z, the right shoulder button is R, and the right stick is the four C buttons. Your other
buttons, the dead zone and the camera settings stay. If you moved another button of the game to one
of these places, the same rule applies.

While Free camera or Modern aiming is on together with Frame interpolation, the game shows a picture
at each refresh of the display. The rows Frame rate and Match refresh rate are then disabled and
keep your choice. A replay does not do this.

Presets
-------
Modern is a choice of the Preset row. It turns on Widescreen, Frame interpolation and Match refresh
rate, and it sets Resolution to Auto. Match refresh rate changes when you close the menu. The other
three change at the next start. When you change one of these four rows, the Preset row shows Custom.

Original is N64 mode: the original 4:3 picture and the original speed of about 30 pictures each
second, without extra pictures. You cannot choose it in the menu. Start the game with the option
--original. The menu describes Original with these words: "Checked frame by frame against the
original game running on a reference emulator."

Extra pictures and the frame rate
---------------------------------
The game makes about 30 pictures each second. In RT64 play, Frame interpolation draws extra pictures
between them. This makes motion smoother. The game itself does not change.

The Frame rate row sets how many pictures you see each second. The default is 60. To keep the motion
even, RT64 shows a new picture at each refresh of the display, or at each 2nd, 3rd or later refresh.
For this reason the row offers only some rates:

    Display    Rates
    60 Hz      60
    120 Hz     40, 60, 120
    144 Hz     36, 48, 72, 144
    165 Hz     33, 41, 55, 83, 165
    240 Hz     34, 40, 48, 60, 80, 120, 240

The menu rounds each rate to a whole number. If the display does not have your rate, the game uses
the nearest one: a rate of 60 becomes 72 at 144 Hz and 55 at 165 Hz. The Frame rate row is disabled
if Match refresh rate is on, if the display has only one rate, or if Free camera or Modern aiming is
on.

A higher rate uses more of the graphics card and the processor.

The option --frame-rate takes a number from 31 to 1000. The menu then shows the nearest rate of your
display, but the saved rate stays the same until you change the row.

The log names the rate in a line with the words "RT64 frame rate:". If Frame interpolation is on,
the program writes this line at the first picture. It writes the line again after each change of the
refresh rate of the display, and after you change the rate in the menu.

Widescreen
----------
Without Widescreen, the picture has the original shape of 4:3, with black bars at the sides of a
wide display. With Widescreen, the view is wider and fills a display of 16:9 or 16:10. A display
that is wider than 16:9 still shows black bars.

The wider view also changes which characters and objects the game moves, so a scene can go a little
differently. For this reason Widescreen is off at first. A replay always uses the view of its
recording.

Texture packs
-------------
A texture pack gives the game new pictures for its textures. This package has no pack. A pack for
RT64 is a folder with the file rt64.json in it, or one .rtz file. To use a pack:
1. Put the folder or the .rtz file into this folder. Make the folder if it is not there:
     ~/.local/share/sloprano64/texture-packs
2. Open the menu and choose the pack in the row Texture pack on the Game page.

The program can also use a pack for N64 emulators, a file with the ending .htc. Put it into the
same folder. The row then shows its name with "(convert)". If you choose it, the program makes a
pack for RT64 from it while you play. This can take some minutes. The line below the row shows
"Converting: 40%", and the new pictures come by themselves at the end. If you quit or choose another
pack, the conversion stops. It goes on when you choose the pack again. If you start the game with
another pack, the unfinished work is deleted. The new pack is a folder next to the .htc file, and
the program does not change the .htc file.

The pack applies when you close the menu. The game loads each picture when it needs it, so for a
short time you can see the original texture. If a picture is damaged, its original texture stays.
If the game cannot use a pack, all original textures stay, and the menu says why. To try the same
pack again, choose it once more in the row. A pack changes only the picture. N64 mode does not use
packs.

While the game opens a pack, the picture can stand still for up to 20 seconds. To stop the opening,
press Esc. The original textures then stay. If the game starts in N64 mode since you chose a pack,
start it with the option --texture-pack none, and choose None in the row.

A pack needs memory of the graphics card. If the memory is too small, the program lowers
Supersampling for this session. The line below that row then says for example "Runs at 2x: the
texture pack needs card memory." or "Runs off: the texture pack needs card memory." If it says "Too
little card memory with this texture pack.", also lower Multisampling or Resolution. Textures whose
new pictures do not fit into the memory stay original.

Sharper pictures and the memory of the graphics card
----------------------------------------------------
Resolution sets the size at which RT64 draws. Auto uses the smallest whole multiple of the original
picture that fills the window, and it follows the size of the window. For example, a window of
1280x960 gets 5x, which is 1460x1080. The choices 1x to 7x use that multiple in each window. 1x is
the original resolution. The menu shows the lines of the picture beside each choice, for example
"5x (1080 lines)" or "Auto (7x, 1512 lines)".

Multisampling (MSAA) makes the edges of shapes smoother. The menu shows each choice, but you can
choose only those that your graphics card can draw. Supersampling draws the whole picture 2, 3 or 4
times larger in each direction, then makes it smaller. At 4x, the card draws 16 times as many
points.

These three rows also set how much memory of the graphics card the game needs. Resolution 7x with
Supersampling 4x and Multisampling 4x can need more than 6 GB. If your card has little memory:
- Keep Resolution at Auto.
- Keep Supersampling at Off or 2x. Lower this row first, because it needs the most memory.
- Then lower Multisampling.

If the three rows together need too much memory, the program lowers Supersampling for this session,
down to Off if necessary. On a card with more than 2 GB, it keeps a part of the memory free for the
desktop and other programs. The row keeps your choice, and a line below it says what runs, for
example "Runs at 2x: the card has too little memory." or "Runs off: the card has too little memory."
The other rows do not change. If the program does not know the memory of your card, it lowers
nothing.

If the line says "Too little card memory, even when off.", the other two rows need too much memory
also with Supersampling off. The program does not change them. Lower Multisampling or Resolution
yourself.

If the picture freezes, or the game stops or does not start after a change of these rows:
1. Close the game.
2. Open the file settings.ini in a text editor. "Files and folders" says where it is. Do not delete
   it, because it also holds the path of your ROM.
3. Below the line [video], change these lines and save the file:
     msaa = off
     resolution = auto
     supersampling = off
4. Start the game again.

Your save
---------
The game keeps your progress in this file:
  ~/.local/share/sloprano64/sloprano64-us.eep
The file sloprano64-us.eep.bak beside it is older. It is the save from before the last session that
changed it. If your save is damaged or missing, the game starts with the older file and tells you in
a message window. If neither file is good, the game starts with an empty save. The program keeps a
damaged file in the same folder, with another name.

Close the game before you copy or replace the save.

Recordings
----------
At first, the game records nothing. If you want to report a fault, a recording helps to find the
cause, because it plays the session again:
1. Turn on Record sessions on the Game page of the menu, and end the game. If Best Conker model on
   the Video page is on, turn it off first, because the game does not record with it.
2. Connect a controller, and start the game again.
3. Play until the fault occurs, and end the game with Quit.
The game records each session until you turn the row off. One hour takes about 35 MB. A test version
of the game records from the first start, until you turn the row off.

A recording holds the input of the controllers. Each session has its own folder in this folder:
  ~/.local/share/sloprano64/play-sessions
A session folder also holds copies of your save. If the keyboard also plays player 1, the recording
holds its input too. It holds the N64 buttons, not the keys.

A session is finished when you end it with Quit, with Esc in N64 mode, or by closing the window.

If player 1's controller disconnected during the session, the recording ended at that moment and it
is not finished. This is also true if you then end the session with Quit. No message window tells
you this, and --replay-last plays an older session. You can get the recording back with the options
below.

If the game stops by itself while it records, the recording is not complete, and a message window
names the session folder. To get the recording back, start the program with these options:
  --recover FOLDER --out NEW_FOLDER
FOLDER is the session folder. NEW_FOLDER is the path of a new folder outside it. If a path contains
a space, put it in quotation marks. The game plays the input again and writes a complete recording
into the new folder.

If the game freezes, the program waits for it and opens no message window. Close the window. If that
does not end the program, end it by force.

If you end the program by force, the recording can lose up to about its last second. A message
window does not always open then. If the computer loses power, the recording can lose more, for
example its last minute, and it can be damaged. The session folder is the newest one in the folder
of the sessions.

The program does not delete old sessions. You can delete the folders that you do not need. Before
you delete one, make sure that you do not want to get its recording back.

Files and folders
-----------------
- ~/.config/sloprano64/settings.ini: the settings of the menu and the path of your ROM.
- ~/.local/share/sloprano64: your save.
- ~/.local/share/sloprano64/play-sessions: the recordings, if Record sessions was on.
- ~/.local/state/sloprano64/monitor: the name, place and size of the monitor where you last had the
  game. The file exists after you move the game to another monitor. The name is usually the
  connector, for example DP-1. If you move the cable, move the game to your monitor again. On
  Wayland without Xwayland, only full screen opens on that monitor.
- ~/.local/state/sloprano64/logs: one log for each start, a text file with the messages of the game.

If you set XDG_CONFIG_HOME, XDG_DATA_HOME or XDG_STATE_HOME, the program uses that folder in place
of ~/.config, ~/.local/share or ~/.local/state.

The program sends nothing to anybody, and it does not use the network. To remove everything, delete
the AppImage and the three folders ~/.config/sloprano64, ~/.local/share/sloprano64 and
~/.local/state/sloprano64. This also deletes your save and your recordings. If the game ever stopped
by itself, also delete sloprano64-crash.txt and sloprano64-crash-old.txt beside the AppImage.

If the game does not start
--------------------------
- If a message says that FUSE is missing, install FUSE 3 with the package manager of your
  distribution. Or start the program with this option before the others:
    ./Sloprano64.AppImage --appimage-extract-and-run
  The program then unpacks itself into a temporary folder at each start, and it needs no FUSE.
- If a message window opens, read it. It gives the reason. Close it with the mouse or the keyboard,
  because the controller does not work there.
- If a message says that RT64 cannot start, install the newest Vulkan driver of your graphics card.
  The game starts in N64 mode after you close the message.
- If no window asks for the ROM, copy the ROM into the folder of the AppImage.
- Start the program in a terminal and read the last lines, or read the newest log.
- If you changed the resolution or the smooth edges before, see "Sharper pictures and the memory of
  the graphics card".

If the game stops by itself
---------------------------
The program writes a crash report, sloprano64-crash.txt, and a message window names its folder. This
is the folder of the AppImage. If the program cannot write there, it is the folder of the logs. The
report before it stays as sloprano64-crash-old.txt. The program deletes older reports. A replay or a
recovery writes no report.

The report is a text file. It holds:
- The version of the program, the time of the start and the version of Linux.
- Why the game stopped: the reason, the exit code, the last message of the game and, if known, the
  place in the program.
- If the game recorded the session: the folder of the recording, and the options that play its input
  again or get it back.
- The path of the log, and the last 200 lines of the messages. They can name your controllers and
  the folders of your save and your recording.

The report does not hold your ROM, your save or your recording. But the folder names can show the
name of your account on this computer. Read the report before you give it to somebody, and replace
what you do not want to show. The same is true for a log, which also shows the path of your ROM.

Licenses
--------
The AppImage holds the license of each part. To read them, type this in a terminal:
  ./Sloprano64.AppImage --appimage-extract
This unpacks the parts into the folder squashfs-root. The licenses are in its folder
usr/share/licenses/sloprano64. Start with NOTICE.txt.

The archive Sloprano64-...-runtime-source.tar beside the AppImage holds the source of libfuse, a
library in the AppImage, and the steps to use a changed libfuse.
