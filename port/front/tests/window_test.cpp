#include "window.h"
#include <imgui_impl_sdl2.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <future>
#include <windows.h>

// Only the partial field needs a read of one remaining pixel. At this
// point the worker has passed its stop check and must call ReadFile.
static std::promise<void> readingLastPixel;
static DWORD lastPixelError = ERROR_SUCCESS;

static BOOL readVideo(HANDLE input, void *data, DWORD size, DWORD *n, OVERLAPPED *overlapped) {
    if (size == sizeof(Uint16)) readingLastPixel.set_value();
    BOOL ok = ReadFile(input, data, size, n, overlapped);
    if (!ok && size == sizeof(Uint16)) lastPixelError = GetLastError();
    return ok;
}

#define ReadFile readVideo
#include "field_reader.h"
#undef ReadFile
#else
#include <sys/socket.h>
#include <unistd.h>
#endif

#define REQUIRE(test) do { if (!(test)) throw std::runtime_error(#test); } while (0)

#ifdef _WIN32
static void setenv(const char *name, const char *value, int) {
    REQUIRE(_putenv_s(name, value) == 0);
}

static void unsetenv(const char *name) {
    REQUIRE(_putenv_s(name, "") == 0);
}

static void videoPipe() {
    using namespace std::chrono_literals;
    HANDLE original = GetStdHandle(STD_INPUT_HANDLE);
    for (bool cancel : {false, true}) {
        HANDLE reader, writer;
        REQUIRE(CreatePipe(&reader, &writer, nullptr, 0));
        REQUIRE(SetStdHandle(STD_INPUT_HANDLE, reader));
        Counts counts;
        {
            FieldReader fields(true, counts);
            Uint32 header[] = {0x31574653, 7, 2, 1, 0};
            Uint16 pixels[] = {0x1a0a, 0x0dff};
            DWORD n;
            REQUIRE(WriteFile(writer, header, sizeof(header), &n, nullptr));
            REQUIRE(WriteFile(writer, pixels, sizeof(pixels), &n, nullptr));
            std::optional<Field> field;
            REQUIRE(fields.take(field, std::chrono::steady_clock::now() + 1s));
            REQUIRE(field && field->number == 7 && field->pixels.size() == 2);
            REQUIRE(field->pixels[0] == pixels[0] && field->pixels[1] == pixels[1]);
            if (cancel) {
                // The writer stays open through the join, halfway through a field.
                REQUIRE(WriteFile(writer, header, sizeof(header), &n, nullptr));
                REQUIRE(WriteFile(writer, pixels, 2, &n, nullptr));
                REQUIRE(readingLastPixel.get_future().wait_for(1s) == std::future_status::ready);
            } else {
                REQUIRE(CloseHandle(writer));
                REQUIRE(!fields.take(field, std::chrono::steady_clock::now() + 1s));
            }
        }
        if (cancel) {
            REQUIRE(lastPixelError == ERROR_OPERATION_ABORTED);
            REQUIRE(CloseHandle(writer));
        }
        REQUIRE(SetStdHandle(STD_INPUT_HANDLE, original));
        REQUIRE(CloseHandle(reader));
    }
}
#endif

// A stand-in for SDL that refuses fullscreen. The test compiles its own copy of the window with it.
static bool refuse = false;
static int warnings = 0; // The window reads the error of SDL once for each warning.

static int setWindowFullscreen(SDL_Window *window, Uint32 flags) {
    return refuse ? SDL_SetError("planted") : SDL_SetWindowFullscreen(window, flags);
}

static SDL_Window *createWindow(const char *title, int x, int y, int w, int h, Uint32 flags) {
    if (!refuse || !(flags & SDL_WINDOW_FULLSCREEN)) return SDL_CreateWindow(title, x, y, w, h, flags);
    SDL_SetError("planted");
    return nullptr;
}

static const char *getError() {
    ++warnings;
    return SDL_GetError();
}

// A stand-in for SDL_SetWindowIcon: it keeps each icon in the byte order of the bitmaps of an .ico (B, G, R, A).
struct Icon {
    SDL_Window *window;
    int width, height;
    std::vector<Uint8> bgra; // from the top row
};
static std::vector<Icon> icons;

[[maybe_unused]] static void recordIcon(SDL_Window *window, SDL_Surface *image) { // Windows sets no icon
    Icon icon{window, image->w, image->h, {}};
    if (SDL_Surface *copy = SDL_ConvertSurfaceFormat(image, SDL_PIXELFORMAT_BGRA32, 0)) {
        for (int y = 0; y < copy->h; y++) {
            const Uint8 *row = static_cast<const Uint8 *>(copy->pixels) + y * copy->pitch;
            icon.bgra.insert(icon.bgra.end(), row, row + 4 * copy->w);
        }
        SDL_FreeSurface(copy);
    }
    icons.push_back(std::move(icon));
    SDL_SetWindowIcon(window, image);
}

#define SDL_SetWindowFullscreen setWindowFullscreen
#define SDL_CreateWindow createWindow
#define SDL_GetError getError
#define SDL_SetWindowIcon recordIcon
#include "../window.cpp"
#undef SDL_SetWindowFullscreen
#undef SDL_CreateWindow
#undef SDL_GetError
#undef SDL_SetWindowIcon

// The window has the program icon (port/package/icon/README.md). Linux: the 128 x 128 image of the .ico, whose
// bytes the build compiles in. Windows: SDL takes the icon of the program's resource (window_icon.h), so the window
// does not set one.
static void icon() {
    icons.clear();
    unsetenv("CONKER_PLAY_MODE");
    Window view(Settings{}, true);
#ifdef _WIN32
    REQUIRE(icons.empty());
#else
    REQUIRE(icons.size() == 1 && icons[0].window == view.handle());
    REQUIRE(icons[0].width == 128 && icons[0].height == 128 && icons[0].bgra.size() == 128 * 128 * 4);
    // The image of 128 pixels in the list of the .ico. Its bitmap starts at the bottom row.
    const auto *ico = sloprano64Ico;
    std::size_t at = 0;
    for (unsigned i = 0; i < unsigned(ico[4] | ico[5] << 8); i++) {
        const unsigned char *entry = ico + 6 + 16 * i;
        if (entry[0] == 128) at = entry[12] | entry[13] << 8 | entry[14] << 16 | std::size_t(entry[15]) << 24;
    }
    REQUIRE(at != 0 && at + 40 + 128 * 128 * 4 <= sloprano64IcoSize);
    for (int y = 0; y < 128; y++)
        REQUIRE(!std::memcmp(icons[0].bgra.data() + 512 * y, ico + at + 40 + 512 * (127 - y), 512));
    bool opaque = false; // the alpha of the image reaches the window: a clear corner and opaque pixels
    for (std::size_t i = 3; i < icons[0].bgra.size(); i += 4) opaque = opaque || icons[0].bgra[i] == 255;
    REQUIRE(icons[0].bgra[3] == 0 && opaque);
#endif
}

static void titles() {
    unsetenv("CONKER_RECORDING_FD");
    for (const char *mode : {"", "Recording", "Replay"}) {
        setenv("CONKER_PLAY_MODE", mode, 1);
        Window view(Settings{}, true);
        std::string title = "Sloprano 64 - N64 mode";
        if (*mode) title += std::string(" - ") + mode;
        REQUIRE(title == SDL_GetWindowTitle(view.handle()));
    }
    setenv("CONKER_PLAY_MODE", "Recording", 1);
#ifdef _WIN32
    HANDLE reader, writer;
    REQUIRE(CreatePipe(&reader, &writer, nullptr, 0));
    setenv("CONKER_RECORDING_FD", std::to_string(reinterpret_cast<uintptr_t>(reader)).c_str(), 1);
#else
    int channel[2];
    REQUIRE(pipe(channel) == 0);
    setenv("CONKER_RECORDING_FD", std::to_string(channel[0]).c_str(), 1);
#endif
    Window view(Settings{}, true);
    REQUIRE(view.events());
    REQUIRE(!std::strcmp(SDL_GetWindowTitle(view.handle()), "Sloprano 64 - N64 mode - Recording"));
    SDL_Event key{};
    key.type = SDL_KEYDOWN;
    key.key.keysym.scancode = SDL_SCANCODE_ESCAPE;
    REQUIRE(SDL_PushEvent(&key) == 1);
    REQUIRE(!view.events());
#ifdef _WIN32
    REQUIRE(CloseHandle(writer));
#else
    close(channel[1]);
#endif
    REQUIRE(view.events());
    REQUIRE(!std::strcmp(SDL_GetWindowTitle(view.handle()), "Sloprano 64 - N64 mode"));
    REQUIRE(SDL_PushEvent(&key) == 1);
    REQUIRE(view.events());
#ifdef _WIN32
    REQUIRE(CloseHandle(reader));
#else
    close(channel[0]);
#endif
    unsetenv("CONKER_RECORDING_FD");
    unsetenv("CONKER_PLAY_MODE");
}

static bool press(Window &view, SDL_Scancode scan, Uint16 mod = 0, bool repeat = false) {
    SDL_Event key{};
    key.type = SDL_KEYDOWN;
    key.key.keysym.scancode = scan;
    key.key.keysym.mod = mod;
    key.key.repeat = repeat;
    REQUIRE(SDL_PushEvent(&key) == 1);
    return view.events();
}

static void keys() {
    SDL_DisplayMode desktop;
    REQUIRE(SDL_GetDesktopDisplayMode(0, &desktop) == 0);
    Window view(Settings{});
    auto full = view.field(292, 216, nullptr);
    REQUIRE(full.width == desktop.w && full.height == desktop.h);
    REQUIRE(press(view, SDL_SCANCODE_F11, 0, true));
    REQUIRE(SDL_GetWindowFlags(view.handle()) & SDL_WINDOW_FULLSCREEN);
    REQUIRE(press(view, SDL_SCANCODE_F11));
    auto small = view.field(292, 216, nullptr);
    REQUIRE(small.width == 876 && small.height == 648);
    REQUIRE(press(view, SDL_SCANCODE_RETURN));
    REQUIRE(!(SDL_GetWindowFlags(view.handle()) & SDL_WINDOW_FULLSCREEN));
    REQUIRE(press(view, SDL_SCANCODE_RETURN, KMOD_LALT));
    REQUIRE(SDL_GetWindowFlags(view.handle()) & SDL_WINDOW_FULLSCREEN);
    REQUIRE(press(view, SDL_SCANCODE_KP_ENTER, KMOD_RALT));
    REQUIRE(!(SDL_GetWindowFlags(view.handle()) & SDL_WINDOW_FULLSCREEN));
    REQUIRE(press(view, SDL_SCANCODE_ESCAPE));
    REQUIRE(press(view, SDL_SCANCODE_ESCAPE));
}

static void refusedFullscreen() {
    auto full = [](Window &view) { return bool(SDL_GetWindowFlags(view.handle()) & SDL_WINDOW_FULLSCREEN); };
    refuse = true;
    warnings = 0;
    Window view(Settings{}); // the default is fullscreen
    REQUIRE(!full(view) && warnings == 1);
    REQUIRE(press(view, SDL_SCANCODE_F11));
    REQUIRE(!full(view) && warnings == 2);
    refuse = false;
    REQUIRE(press(view, SDL_SCANCODE_F11) && full(view) && warnings == 2);
    refuse = true;
    REQUIRE(press(view, SDL_SCANCODE_RETURN, KMOD_LALT) && full(view) && warnings == 3);
    refuse = false;
}

// The launcher's end of the menu channel (CONKER_FRONT_FD), as play gives it to the presenter.
struct LauncherEnd {
#ifdef _WIN32
    HANDLE parent, child;
    LauncherEnd() {
        auto name = L"\\\\.\\pipe\\window-test-" + std::to_wstring(GetCurrentProcessId());
        DWORD mode = PIPE_READMODE_MESSAGE;
        parent = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                  PIPE_TYPE_MESSAGE | mode, 1, 65536, 65536, 0, nullptr);
        REQUIRE(parent != INVALID_HANDLE_VALUE);
        child = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        REQUIRE(child != INVALID_HANDLE_VALUE);
        REQUIRE(SetNamedPipeHandleState(child, &mode, nullptr, nullptr));
        setenv("CONKER_FRONT_FD", std::to_string(reinterpret_cast<uintptr_t>(child)).c_str(), 1);
    }
    ~LauncherEnd() {
        CloseHandle(child);
        CloseHandle(parent);
        unsetenv("CONKER_FRONT_FD");
    }
    void send(const char *message) {
        DWORD n;
        REQUIRE(WriteFile(parent, message, DWORD(strlen(message)), &n, nullptr) && n == strlen(message));
    }
    void expect(const char *message) {
        char buf[32]{};
        DWORD n;
        REQUIRE(ReadFile(parent, buf, sizeof(buf), &n, nullptr));
        REQUIRE(std::string(buf, n) == message);
    }
    bool quiet() {
        DWORD available = 0;
        REQUIRE(PeekNamedPipe(parent, nullptr, 0, nullptr, &available, nullptr));
        return available == 0;
    }
#else
    int pair[2];
    LauncherEnd() {
        REQUIRE(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair) == 0);
        setenv("CONKER_FRONT_FD", std::to_string(pair[0]).c_str(), 1);
    }
    ~LauncherEnd() {
        close(pair[0]);
        close(pair[1]);
        unsetenv("CONKER_FRONT_FD");
    }
    void send(const char *message) { REQUIRE(::send(pair[1], message, strlen(message), 0) == ssize_t(strlen(message))); }
    void expect(const char *message) {
        char buf[32]{};
        REQUIRE(recv(pair[1], buf, sizeof(buf), MSG_DONTWAIT) == ssize_t(strlen(message)));
        REQUIRE(!strcmp(buf, message));
    }
    bool quiet() {
        char buf[32];
        return recv(pair[1], buf, sizeof(buf), MSG_DONTWAIT | MSG_PEEK) < 0;
    }
#endif
};

static void menu() {
    LauncherEnd launcher;
    auto sendBack = [&] { launcher.send("back"); };
    auto expect = [&](const char *message) { launcher.expect(message); };
    Settings settings;
    settings.pauseOnFocusLoss = 1;
    settings.scaling = 1;
    // Sound is saved off, but the launcher runs it on (--audio) and names that value.
    settings.enabled = 0;
    // The same for Music: saved at 40, and a run without the volume channel plays it at 100.
    settings.music = 40;
    setenv("CONKER_RUNNING_VALUES", "audio.enabled=true,audio.music=100", 1);
    Window view(settings, true);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT); // The earlier windows left focus events, which open this menu.
    Uint16 pixels[200]{};
    auto fit = view.field(200, 1, pixels).fit;
    REQUIRE(fit.w == 800 && fit.h == 4 && fit.x == 38);
    REQUIRE(press(view, SDL_SCANCODE_ESCAPE));
    expect("open");
    auto due = view.deadline();
    SDL_Delay(25);
    REQUIRE(view.events());
    REQUIRE(view.deadline() > due);
    sendBack();
    sendBack(); // One message per event pass.
    REQUIRE(view.events());
    expect("close");
    REQUIRE(view.events());
    expect("open");
    auto key = [&](SDL_Scancode scan) {
        for (Uint32 type : {SDL_KEYDOWN, SDL_KEYUP}) {
            SDL_Event event{};
            event.type = type;
            event.key.windowID = SDL_GetWindowID(view.handle());
            event.key.keysym.scancode = scan;
            event.key.keysym.sym = SDL_GetKeyFromScancode(scan);
            REQUIRE(SDL_PushEvent(&event) == 1);
            SDL_Delay(20);
            REQUIRE(view.events());
        }
    };
    // E goes to the Audio page with the focus on the tab row. Volume is its second row.
    key(SDL_SCANCODE_E);
    key(SDL_SCANCODE_DOWN);
    key(SDL_SCANCODE_DOWN);
    key(SDL_SCANCODE_SPACE);
    key(SDL_SCANCODE_LEFT);
    expect("volume 99"); // The sound changes at once.
    auto saved = [] {
        Settings file;
        file.load(Settings::path());
        return file;
    };
    REQUIRE(!saved().enabled); // The file keeps its own Sound, not the running value.
    REQUIRE(press(view, SDL_SCANCODE_ESCAPE));
    expect("close");
    SDL_Event lost{};
    lost.type = SDL_WINDOWEVENT;
    lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    REQUIRE(SDL_PushEvent(&lost) == 1);
    REQUIRE(view.events());
    expect("open");
    // Sound shows the running value, on, so one press turns it off. The file keeps the player's choice. The menu
    // opens with the focus on Resume, above the tab row and Sound.
    key(SDL_SCANCODE_DOWN);
    key(SDL_SCANCODE_DOWN);
    key(SDL_SCANCODE_SPACE);
    expect("set audio.enabled=false");
    REQUIRE(!saved().enabled);
    // Music is two rows below and shows the running 100, so one step gives 99. Until then the file keeps its 40.
    REQUIRE(saved().music == 40);
    key(SDL_SCANCODE_DOWN);
    key(SDL_SCANCODE_DOWN);
    key(SDL_SCANCODE_SPACE);
    key(SDL_SCANCODE_LEFT);
    expect("mix 99 100 100");
    REQUIRE(saved().music == 99);
    key(SDL_SCANCODE_SPACE); // E does not change the page while a slider is selected.
    // Camera inversion changes at once: the menu saves the file and tells the launcher. The menu opens on
    // its last page, Audio. E twice goes to Camera with the focus on the tab row, and Down to the row.
    for (int i = 0; i < 2; ++i) key(SDL_SCANCODE_E);
    for (const auto &entry : settingsTable) {
        if (!entry.needsRt64 && menuPage(entry) == MenuPage::Camera) key(SDL_SCANCODE_DOWN);
        if (entry.value == &Settings::invertCameraX) break;
    }
    key(SDL_SCANCODE_SPACE);
    expect("set input.invert_camera_x=true");
    // The controls of each player, behind a button on the Controls page: the menu saves a change of the
    // controls and tells the launcher, which maps. Q to the first page, E twice to Controls (the focus is then on the
    // tab row), Down past the rows of the page that N64 mode can choose, to the button.
    for (int i = 0; i < 3; ++i) key(SDL_SCANCODE_Q);
    for (int i = 0; i < 2; ++i) key(SDL_SCANCODE_E);
    for (const auto &entry : settingsTable)
        if (menuPage(entry) == MenuPage::Controls && entry.control < 0 && !entry.rt64Menu && !entry.needsRt64)
            key(SDL_SCANCODE_DOWN);
    key(SDL_SCANCODE_DOWN);
    for (auto scan : {SDL_SCANCODE_SPACE, SDL_SCANCODE_DOWN, SDL_SCANCODE_DOWN, SDL_SCANCODE_DOWN,
                      SDL_SCANCODE_SPACE, SDL_SCANCODE_DOWN, SDL_SCANCODE_SPACE})
        key(scan);
    expect("set player1.a=b");
    REQUIRE(saved().controls[padRow(0, 0)] == 2 && saved().controls[padRow(1, 0)] == 1);
}

// Player 1's keyboard and mouse buttons (front/keys.h): the window sends each press and release on the menu channel
// while the menu is closed, never Escape, F11 or Alt+Enter, and "keys clear" when it loses the focus. A replay sends
// none.
static void keyboard() {
#ifdef _WIN32
    auto name = L"\\\\.\\pipe\\window-keys-" + std::to_wstring(GetCurrentProcessId());
    DWORD mode = PIPE_READMODE_MESSAGE;
    HANDLE parent = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                     PIPE_TYPE_MESSAGE | mode, 1, 65536, 65536, 0, nullptr);
    REQUIRE(parent != INVALID_HANDLE_VALUE);
    HANDLE child = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    REQUIRE(child != INVALID_HANDLE_VALUE);
    REQUIRE(SetNamedPipeHandleState(child, &mode, nullptr, nullptr));
    setenv("CONKER_FRONT_FD", std::to_string(reinterpret_cast<uintptr_t>(child)).c_str(), 1);
    auto expect = [&](const char *message) {
        char buf[32]{};
        DWORD n;
        REQUIRE(ReadFile(parent, buf, sizeof(buf), &n, nullptr));
        REQUIRE(std::string(buf, n) == message);
    };
    auto nothing = [&] {
        DWORD waiting = 0;
        REQUIRE(PeekNamedPipe(parent, nullptr, 0, nullptr, &waiting, nullptr) && waiting == 0);
    };
#else
    int pair[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair) == 0);
    setenv("CONKER_FRONT_FD", std::to_string(pair[0]).c_str(), 1);
    auto expect = [&](const char *message) {
        char buf[32]{};
        REQUIRE(recv(pair[1], buf, sizeof(buf), MSG_DONTWAIT) == ssize_t(strlen(message)));
        REQUIRE(!strcmp(buf, message));
    };
    auto nothing = [&] {
        char buf[32];
        REQUIRE(recv(pair[1], buf, sizeof(buf), MSG_DONTWAIT) < 0);
    };
#endif
    auto event = [](Uint32 type, SDL_Scancode scan, Uint16 mod = 0, bool repeat = false) {
        SDL_Event key{};
        key.type = type;
        key.key.keysym.scancode = scan;
        key.key.keysym.mod = mod;
        key.key.repeat = repeat;
        REQUIRE(SDL_PushEvent(&key) == 1);
    };
    auto mouse = [](Uint32 type, Uint8 button) {
        SDL_Event click{};
        click.type = type;
        click.button.button = button;
        REQUIRE(SDL_PushEvent(&click) == 1);
    };
    for (bool replay : {false, true}) {
        if (replay) setenv("CONKER_PLAY_MODE", "Replay", 1);
        Settings settings;
        settings.pauseOnFocusLoss = 0;
        Window view(settings, true);
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
        event(SDL_KEYDOWN, SDL_SCANCODE_SPACE);
        event(SDL_KEYDOWN, SDL_SCANCODE_SPACE, 0, true);  // a repeat
        event(SDL_KEYUP, SDL_SCANCODE_SPACE);
        mouse(SDL_MOUSEBUTTONDOWN, SDL_BUTTON_RIGHT);
        mouse(SDL_MOUSEBUTTONUP, SDL_BUTTON_RIGHT);
        event(SDL_KEYDOWN, SDL_SCANCODE_RETURN, KMOD_LALT);  // fullscreen, not Start
        event(SDL_KEYDOWN, SDL_SCANCODE_F11);
        REQUIRE(view.events());
        if (!replay) {
            expect("key 44 1");
            expect("key 44 0");
            expect("mouse 3 1");
            expect("mouse 3 0");
        }
        nothing();
        // The menu: keys go to it, not to the game.
        event(SDL_KEYDOWN, SDL_SCANCODE_ESCAPE);
        REQUIRE(view.events());
        expect("open");
        event(SDL_KEYUP, SDL_SCANCODE_ESCAPE);
        event(SDL_KEYDOWN, SDL_SCANCODE_W);
        REQUIRE(view.events());
        nothing();
        event(SDL_KEYDOWN, SDL_SCANCODE_ESCAPE);
        REQUIRE(view.events());
        expect("close");
        SDL_Event lost{};
        lost.type = SDL_WINDOWEVENT;
        lost.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
        REQUIRE(SDL_PushEvent(&lost) == 1);
        REQUIRE(view.events());
        if (!replay) expect("keys clear");
        nothing();
    }
    unsetenv("CONKER_PLAY_MODE");
#ifdef _WIN32
    REQUIRE(CloseHandle(child));
    REQUIRE(CloseHandle(parent));
#else
    close(pair[0]);
    close(pair[1]);
#endif
    unsetenv("CONKER_FRONT_FD");
    unsetenv("CONKER_RUNNING_VALUES");
}

static void pixels() {
    Window view(Settings{}, true);
    auto color = [&](int x, int y) {
        SDL_Rect rect{x, y, 1, 1};
        Uint32 pixel;
        REQUIRE(SDL_RenderReadPixels(SDL_GetRenderer(view.handle()), &rect,
                                     SDL_PIXELFORMAT_ARGB8888, &pixel, 4) == 0);
        return pixel & 0xffffff;
    };
    Uint16 pair[] = {0xf800, 0x003f};
    auto fit = view.field(2, 1, pair).fit;
    REQUIRE(fit.x == 0 && fit.y == 105 && fit.w == 876 && fit.h == 438);
    REQUIRE(color(100, 0) == 0);
    REQUIRE(color(100, 300) == 0xff0000);
    REQUIRE(color(800, 300) == 0x0000ff);
    REQUIRE(press(view, SDL_SCANCODE_ESCAPE));
    auto dimmed = color(100, 300); // Outside the menu panel
    REQUIRE(dimmed > 0 && dimmed < 0xff0000 && !(dimmed & 0xffff));
    REQUIRE(press(view, SDL_SCANCODE_ESCAPE));
    REQUIRE(color(100, 300) == 0xff0000);
    pair[0] = 0x07c0;
    view.field(2, 1, pair);
    REQUIRE(color(100, 300) == 0x00ff00);
    view.field(1, 2, pair);
    REQUIRE(color(100, 300) == 0);
    REQUIRE(color(400, 300) == 0x00ff00);
    view.field(1, 2, nullptr);
    REQUIRE(color(400, 300) == 0);
}

// The static SDL build lacks virtual joysticks. Only this test intercepts
// the two calls that the ImGui SDL backend uses to sample its manual pad.
static SDL_GameControllerButton held = SDL_CONTROLLER_BUTTON_INVALID;

extern "C" Uint8 __wrap_SDL_GameControllerGetButton(SDL_GameController *, SDL_GameControllerButton button) {
    return held == button;
}

extern "C" Sint16 __wrap_SDL_GameControllerGetAxis(SDL_GameController *, SDL_GameControllerAxis) {
    return 0;
}

// The game controllers that SDL shows this process: none, or with devices = 1 one stand-in controller, whose buttons
// are the held button above. The window and the ImGui SDL backend find controllers with these calls.
static int devices = 0;
static int standIn;

extern "C" int __wrap_SDL_NumJoysticks() {
    return devices;
}

extern "C" SDL_bool __wrap_SDL_IsGameController(int index) {
    return index >= 0 && index < devices ? SDL_TRUE : SDL_FALSE;
}

extern "C" SDL_GameController *__wrap_SDL_GameControllerOpen(int index) {
    return index >= 0 && index < devices ? reinterpret_cast<SDL_GameController *>(&standIn) : nullptr;
}

extern "C" void __wrap_SDL_GameControllerClose(SDL_GameController *) {}

// Use only the controller. No new fields arrive while the menu is open.
static void gamepad() {
    Window view(Settings{}, true);
    SDL_SetWindowSize(view.handle(), 1280, 800);
    view.field(292, 216, nullptr);
    REQUIRE(view.events());
    auto tick = [&]() {
        SDL_Delay(20);
        return view.events();
    };
    auto back = [&] {
        SDL_Event event{};
        event.type = SDL_CONTROLLERBUTTONDOWN;
        event.cbutton.button = SDL_CONTROLLER_BUTTON_BACK;
        REQUIRE(SDL_PushEvent(&event) == 1);
        REQUIRE(tick());
    };
    auto open = [&] {
        back();
        SDL_GameController *pad = nullptr;
        ImGui_ImplSDL2_SetGamepadMode(ImGui_ImplSDL2_GamepadMode_Manual, &pad, 1);
        REQUIRE(tick());
        REQUIRE(tick());
    };
    auto tap = [&](SDL_GameControllerButton button) {
        held = button;
        bool running = tick();
        held = SDL_CONTROLLER_BUTTON_INVALID;
        return running && tick() && tick();
    };
    open();
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN)); // Resume to the tab row
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN)); // and to Fullscreen
    auto change = [&](bool refused) {
        refuse = refused;
        REQUIRE(tap(SDL_CONTROLLER_BUTTON_A));
        refuse = false;
        Settings saved;
        saved.load(Settings::path());
        return std::pair(bool(SDL_GetWindowFlags(view.handle()) & SDL_WINDOW_FULLSCREEN), bool(saved.fullscreen));
    };
    // The window and the saved setting. A refused change leaves both. menu() above saved its own changes.
    std::filesystem::remove(Settings::path());
    REQUIRE(change(true) == std::pair(false, true));
    REQUIRE(!std::filesystem::exists(Settings::path()));
    REQUIRE(change(false) == std::pair(true, true));
    REQUIRE(std::filesystem::exists(Settings::path()));
    REQUIRE(change(true) == std::pair(true, true));
    REQUIRE(change(false) == std::pair(false, false));
    REQUIRE(change(true) == std::pair(false, false));
    REQUIRE(change(false) == std::pair(true, true));
    REQUIRE(change(true) == std::pair(true, true)); // The change of the sound below must not save it.
    back();
    open();
    // RB goes to the Audio page with the focus on the tab row, so A on its first row changes the sound
    // only.
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER));
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN));
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_A));
    Settings saved;
    saved.load(Settings::path());
    REQUIRE(!saved.enabled && saved.interpolation && !saved.widescreen && saved.fullscreen); // the defaults of both
    back();
    // The menu opens again on Audio. RB twice goes to Game, LB twice back to Audio.
    open();
    for (auto button : {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
                        SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
                        SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
                        SDL_CONTROLLER_BUTTON_A})
        REQUIRE(tap(button));
    saved.load(Settings::path());
    REQUIRE(saved.enabled);
    back();
    // An RB that is down when the menu opens (the player holds R and presses Back) does not turn the page. The menu
    // opens on Audio again, so Down twice and A change the sound. Once RB is up, RB and LB turn the page again.
    held = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
    open();
    REQUIRE(tick());
    held = SDL_CONTROLLER_BUTTON_INVALID;
    for (auto button : {SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_A})
        REQUIRE(tap(button));
    saved.load(Settings::path());
    if (saved.enabled) std::fprintf(stderr, "RB held at the open turned the page\n");
    REQUIRE(!saved.enabled);
    for (auto button : {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
                        SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_A})
        REQUIRE(tap(button));
    saved.load(Settings::path());
    REQUIRE(saved.enabled && saved.fullscreen);
    back();
    open();
    // Quit is on the last page, below Pause on focus loss. RB on the last page does nothing, so go up to Resume first.
    auto moveToQuit = [&] {
        for (int i = 0; i < MENU_PAGES; ++i) REQUIRE(tap(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER));
        for (int i = 0; i < 2; ++i) REQUIRE(tap(SDL_CONTROLLER_BUTTON_DPAD_UP));
        for (int i = 0; i < 3; ++i) REQUIRE(tap(SDL_CONTROLLER_BUTTON_DPAD_DOWN));
    };
    moveToQuit();
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_A)); // Quit
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_A)); // No
    moveToQuit();
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_A));
    REQUIRE(tap(SDL_CONTROLLER_BUTTON_DPAD_RIGHT));
    REQUIRE(!tap(SDL_CONTROLLER_BUTTON_A)); // Yes
}

// N64 mode with the launcher. Two controllers play, player 1 disconnects and connects
// again: the launcher gives port 1 back to player 1, but SDL now lists player 2's controller first. The menu must
// follow the launcher's port 1 ("pad BITS" after "held"), never the first controller of this process.
static void launcherPad() {
    LauncherEnd launcher;
    devices = 1; // player 2's controller, the first that SDL lists here
    Settings settings;
    settings.pauseOnFocusLoss = 0;
    Window view(settings, true);
    SDL_SetWindowSize(view.handle(), 1280, 800);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT); // The earlier windows left events of their own.
    view.field(292, 216, nullptr);
    auto ticks = [&](int n) {
        for (int i = 0; i < n; i++) {
            SDL_Delay(20);
            REQUIRE(view.events());
        }
    };
    ticks(1);
    launcher.send("back"); // player 1's Back
    ticks(1);
    launcher.expect("open");
    ticks(3);
    held = SDL_CONTROLLER_BUTTON_A; // player 2 presses A on Resume
    ticks(4);
    held = SDL_CONTROLLER_BUTTON_INVALID;
    ticks(4);
    const bool player2DidNothing = launcher.quiet(); // the menu is still open, no "close"
    REQUIRE(player2DidNothing);
    launcher.send("pad 1"); // player 1 holds A since the open: the start, no press
    launcher.send("held");
    ticks(4);
    const bool heldAtOpenDidNothing = launcher.quiet();
    REQUIRE(heldAtOpenDidNothing);
    launcher.send("pad 0");
    ticks(2);
    launcher.send("pad 1"); // player 1 presses A on Resume
    ticks(2);
    launcher.send("pad 0");
    ticks(4);
    launcher.expect("close");
    // The shoulder buttons of port 1 turn the page in N64 mode too (ADR 0022, "pad BITS"):
    // the menu opens again on Video, RB twice and LB once go to Audio, RB twice to Camera, Down to its first row (Invert
    // camera), and A changes it.
    launcher.send("back");
    ticks(1);
    launcher.expect("open");
    launcher.send("pad 0");
    launcher.send("held");
    ticks(4);
    for (int button : {10, 10, 9, 10, 10, 12, 0}) {
        char message[16];
        std::snprintf(message, sizeof(message), "pad %x", 1u << button);
        launcher.send(message);
        ticks(2);
        launcher.send("pad 0");
        ticks(3);
    }
    launcher.expect("set input.invert_camera_x=true");
    devices = 0;
}

int main() {
#ifdef _WIN32
    auto config = std::filesystem::path(L"window-test-" + std::to_wstring(GetCurrentProcessId()));
    if (!std::filesystem::create_directory(config)) return 1;
    if (_wputenv_s(L"APPDATA", std::filesystem::absolute(config).c_str())) return 1;
    SDL_SetMainReady();
#else
    char config[] = "window-test-XXXXXX";
    if (!mkdtemp(config)) return 1;
    setenv("XDG_CONFIG_HOME", std::filesystem::absolute(config).c_str(), 1);
#endif
    try {
        REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) == 0);
#ifdef _WIN32
        videoPipe();
#endif
        titles();
        icon();
        keys();
        refusedFullscreen();
        menu();
        keyboard();
        pixels();
        gamepad();
        launcherPad();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s (%s)\n", error.what(), SDL_GetError());
        SDL_Quit();
        std::filesystem::remove_all(config);
        return 1;
    }
    SDL_Quit();
    std::filesystem::remove_all(config);
    return 0;
}
