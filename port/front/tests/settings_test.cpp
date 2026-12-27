#include "settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <tuple>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#endif

#define REQUIRE(test) do { if (!(test)) throw std::runtime_error(#test); } while (0)

int main(int argc, char **argv) {
    namespace fs = std::filesystem;
#ifdef _WIN32
    auto name = fs::path(L"settings-test-\u03bb-" + std::to_wstring(GetCurrentProcessId()));
    if (!CreateDirectoryW(name.c_str(), nullptr)) return 1;
#else
    char name[] = "settings-test-XXXXXX";
    if (!mkdtemp(name)) return 1;
#endif
    try {
        REQUIRE(argc == 2);
        auto root = fs::absolute(name);
#ifdef _WIN32
        REQUIRE(_wputenv_s(L"APPDATA", L"") == 0);
        REQUIRE(Settings::path().empty());
        REQUIRE(_wputenv_s(L"APPDATA", L"C:relative") == 0);
        REQUIRE(Settings::path().empty());
        REQUIRE(_wputenv_s(L"APPDATA", root.c_str()) == 0);
#else
        setenv("HOME", root.c_str(), 1);
        unsetenv("XDG_CONFIG_HOME");
        REQUIRE(Settings::path() == root / ".config/sloprano64/settings.ini");
        setenv("XDG_CONFIG_HOME", root.c_str(), 1);
#endif
        auto file = Settings::path();
        REQUIRE(file == root / "sloprano64/settings.ini");
        Settings settings;
        settings.load(file);
        REQUIRE(!fs::exists(file));
        REQUIRE(settings.fullscreen && settings.renderer && settings.enabled);
        REQUIRE(!settings.filter && !settings.scaling && !settings.pauseOnFocusLoss);
        // Interpolation is on by default in RT64 play (ADR 0023, step 7). Widescreen changes the game, so it is off.
        REQUIRE(settings.interpolation && !settings.widescreen);
        // The frame rate of interpolation is 60 by default, also on a display of another refresh.
        REQUIRE(settings.frameRate == 60 && !settings.frameRateMatch);
        // Anti-aliasing is off by default.
        REQUIRE(!settings.msaa && !settings.supersampling);
        // Without a choice the launcher decides if play records, by the kind of its package.
        REQUIRE(settings.recordSessions == 2);
        REQUIRE(settings.ini(false).find("record_sessions = default\n") != std::string::npos);
        REQUIRE(settings.ini(true).find("record_sessions") == std::string::npos);
        // The resolution follows the window by default.
        REQUIRE(settings.resolution == 0);
        // Camera inversion is off by default. The launcher reads it at the start of play.
        REQUIRE(!settings.invertCameraX);
        // The modern controls change the gameplay, so they are off by default. The speeds are neutral.
        REQUIRE(!settings.freeCamera && !settings.modernAiming && !settings.aimingDot);
        // Fast camera response is on by default. The launcher allows it only in a session with a modern control.
        REQUIRE(settings.fastCamera);
        REQUIRE((lookPercent(settings) == std::array<int, 5>{100, 100, 100, 100, 100}));
        REQUIRE(!settings.showFps); // off by default
        for (const auto &entry : settingsTable) {
            const bool feature = entry.value == &Settings::freeCamera || entry.value == &Settings::modernAiming ||
                                 entry.value == &Settings::aimingDot;
            const bool fast = entry.value == &Settings::fastCamera;
            const bool look = feature || fast || entry.value == &Settings::invertCameraY ||
                              entry.value == &Settings::cameraStickSpeed || (!std::strncmp(entry.key, "look_", 5) && entry.control < 0);
            REQUIRE(modernRow(entry) == look);
            // Only RT64 play has the modern controls. The switches and the aiming dot wait for the next start, the speeds do not.
            // The window takes Fast camera response itself, and a replay disables it.
            if (look) REQUIRE(entry.process == (fast ? Process::Presenter : Process::Launcher) && entry.immediate != feature);
            if (fast) REQUIRE(entry.notInReplay);
            bool picture = entry.value == &Settings::interpolation || entry.value == &Settings::widescreen ||
                           entry.value == &Settings::frameRate || entry.value == &Settings::frameRateMatch ||
                           entry.value == &Settings::resolution || entry.value == &Settings::msaa ||
                           entry.value == &Settings::supersampling || entry.value == &Settings::packTextOnly ||
                           entry.value == &Settings::bestModel;
            REQUIRE(entry.sampleCounts == (entry.value == &Settings::msaa));
            // N64 mode leaves out the resolution row, the anti-aliasing rows and the best model,
            // so that its menu fits.
            REQUIRE(entry.rt64Menu == (look || entry.value == &Settings::resolution || entry.value == &Settings::msaa ||
                                       entry.value == &Settings::supersampling ||
                                       entry.value == &Settings::packTextOnly || entry.value == &Settings::sharpText ||
                                       entry.value == &Settings::bestModel));
            // Show FPS belongs to RT64 too, but it is no setting of the picture: only the text changes, at once.
            const bool fps = entry.value == &Settings::showFps;
            if (fps) REQUIRE(entry.immediate && entry.process == Process::Presenter && !strcmp(entry.section, "menu"));
            // Sharper text changes only the letters, and RT64 takes it when the menu closes.
            const bool sharp = entry.value == &Settings::sharpText;
            if (sharp) REQUIRE(entry.immediate && entry.process == Process::Renderer && !strcmp(entry.section, "menu"));
            REQUIRE(entry.needsRt64 == (picture || look || fps || sharp) && !(entry.needsRt64 && entry.needsN64));
            // The frame rate rows and anti-aliasing change at once: RT64 takes them when the menu
            // closes. Interpolation, widescreen and resolution still change at the next start.
            const bool rate = entry.value == &Settings::frameRate || entry.value == &Settings::frameRateMatch ||
                              entry.value == &Settings::supersampling || entry.value == &Settings::msaa ||
                              entry.value == &Settings::packTextOnly;
            if (rate) REQUIRE(entry.immediate && entry.process == Process::Renderer);
            else if (picture) REQUIRE(!entry.immediate && entry.process == Process::Launcher);
            // Sound changes at once: the sound helper mutes, as it changes the volume.
            if (entry.value == &Settings::enabled) REQUIRE(entry.immediate && entry.process == Process::Audio);
            // What the menu of N64 mode sends to the launcher for a change. Only the sound helper's rows send here.
            if (entry.value == &Settings::enabled) {
                REQUIRE(audioMessage(entry, 0) == "set audio.enabled=false");
                REQUIRE(audioMessage(entry, 1) == "set audio.enabled=true");
            } else if (entry.value == &Settings::volume) {
                REQUIRE(audioMessage(entry, 35) == "volume 35");
            } else {
                REQUIRE(audioMessage(entry, 1).empty());
            }
            // Camera inversion changes at once: the launcher swaps the words from the next pad on.
            if (entry.value == &Settings::invertCameraX)
                REQUIRE(entry.immediate && entry.process == Process::Launcher && !strcmp(entry.section, "input"));
            // The menu of N64 mode sends the launcher the same line as the RT64 window.
            if (entry.value == &Settings::invertCameraX) {
                REQUIRE(cameraMessage(1) == std::string("set ") + entry.section + "." + entry.key + "=" + entry.text(1));
                REQUIRE(cameraMessage(0) == "set input.invert_camera_x=false");
            }
        }
        REQUIRE(settings.volume == 100);
        REQUIRE(settings.save(file));

        settings.load(argv[1]);
        REQUIRE(!settings.interpolation && settings.widescreen);
        for (const auto &entry : settingsTable) REQUIRE(settings.at(entry) != entry.initial);
        REQUIRE(settings.volume == 35 && settings.frameRate == 120 && settings.frameRateMatch && settings.invertCameraX);
        REQUIRE(settings.msaa == 2 && settings.supersampling == 1); // 4x and 2x
        REQUIRE(settings.resolution == 5); // 5x
        // Camera inversion turns the right stick round too. Each up/down row turns only its own part round: the free camera
        // with the stick, an aim with the stick, or the mouse. The camera and an aim have their own speed.
        REQUIRE((lookPercent(settings) == std::array<int, 5>{-180, -150, 40, -40, -180}));
        for (int row = 0; row < 8; ++row) {
            Options one;
            one.invertCameraY = row & 1;
            one.lookStickInvertY = row >> 1 & 1;
            one.lookMouseInvertY = row >> 2 & 1;
            REQUIRE((lookPercent(one) == std::array<int, 5>{100, row & 2 ? -100 : 100, 100, row & 4 ? -100 : 100,
                                                            row & 1 ? -100 : 100}));
        }
        REQUIRE(settings.save(file));
        auto saved = settings.ini(true);
        settings.load(file);
        REQUIRE(settings.ini(true) == saved);
        REQUIRE(saved.find("map.A = b") != saved.npos);
        REQUIRE(settings.ini(false).find("map.A") == saved.npos);

        // The modern controls are in the menu for each player: presenter --settings gives every row of the table,
        // and the file keeps a choice.
        {
            Settings look;
            look.freeCamera = 1;
            look.lookMouseSpeed = 250;
            const auto shown = look.ini(false), kept = look.ini(true);
            for (const auto &entry : settingsTable)
                REQUIRE(shown.find(std::string("\n") + entry.key + " = ") != shown.npos);
            REQUIRE(kept.find("free_camera = true\n") != kept.npos && kept.find("look_mouse_speed = 250\n") != kept.npos);
        }

        // The button "Modern layout": seven inputs of each player's controller and two keys of player 1.
        const auto layout = modernLayout(Options());
        REQUIRE(layout.size() == 7 * PLAYERS + 2);
        for (const auto &[entry, value] : layout) {
            REQUIRE(entry->control >= 0 && value > 0);
        }
        // Each player gets the same places, also after the older button (C left on X, C right on RB). With them, no button and
        // no way of a stick sends two inputs. The right stick gives C left and C right, but no C up and C down.
        for (int player = 0; player < PLAYERS; ++player) {
            Options options;
            const std::string section = "player" + std::to_string(player + 1) + ".";
            for (const char *old : {"l=none", "c_left=x", "c_right=rightshoulder"}) REQUIRE(options.set(section + old));
            for (const auto &[entry, value] : layout) options.at(*entry) = value;
            std::string text;
            for (int input = 0; input < N64_INPUTS; ++input) {
                const int source = options.controls[padRow(player, input)];
                REQUIRE(source > 0);
                text += std::string(padSources[source].name) + " ";
                for (int other = 0; other < input; ++other) REQUIRE(options.controls[padRow(player, other)] != source);
            }
            REQUIRE(text == "a b righttrigger start leftshoulder lefttrigger y rightstick -rightx +rightx dpup dpdown dpleft "
                            "dpright -lefty +lefty -leftx +leftx ");
        }
        // An input that the player moved to a button of the layout gets its default back, also in a row of moved inputs, and in
        // no other device. No button sends two inputs then, and none is without a button.
        {
            Options options;
            for (const char *text : {"player2.a=y", "player2.b=a", "player2.d_up=b", "player2.start=lefttrigger",
                                     "player1.key_a=mouse_left", "player1.key_b=space", "player3.a=none"})
                REQUIRE(options.set(text));
            const auto changes = modernLayout(options);
            REQUIRE(changes.size() == layout.size() + 6);
            for (const auto &[entry, value] : changes) options.at(*entry) = value;
            for (int device = 0; device <= PLAYERS; ++device)
                for (int input = 0; input < N64_INPUTS; ++input) {
                    const int source = options.controls[padRow(device, input)]; // the device after the last player: the keys
                    REQUIRE(source > 0 || (device == 2 && input == 0));
                    for (int other = 0; other < input; ++other) REQUIRE(options.controls[padRow(device, other)] != source);
                }
            const auto name = [&](const char *key) {
                for (const auto &entry : settingsTable)
                    if (entry.control >= 0 && std::string(entry.section) + "." + entry.key == key) return entry.text(options.at(entry));
                return std::string("no row");
            };
            REQUIRE(name("player2.a") == "a" && name("player2.b") == "b" && name("player2.d_up") == "dpup" &&
                    name("player2.start") == "start" && name("player2.c_up") == "y");
            REQUIRE(name("player1.key_a") == "space" && name("player1.key_b") == "f" && name("player1.key_z") == "mouse_left");
            // Two inputs on one button that the layout does not use are the player's choice.
            Options shared;
            REQUIRE(shared.set("player1.d_down=x") && shared.set("player1.d_up=x"));
            REQUIRE(modernLayout(shared).size() == layout.size());
        }
        // The button "Classic layout": the same rows with their defaults.
        {
            const auto classic = classicLayout(Options());
            REQUIRE(classic.size() == layout.size());
            for (std::size_t i = 0; i < layout.size(); ++i)
                REQUIRE(classic[i].first == layout[i].first && classic[i].second == classic[i].first->initial);
        }
        // Press a button of the page, and return the number of changed rows.
        const auto press = [](Options &options, const std::vector<std::pair<const Setting *, int>> &changes) {
            int changed = 0;
            for (const auto &[entry, value] : changes) changed += std::exchange(options.at(*entry), value) != value;
            return changed;
        };
        // Classic changes nothing in the defaults, and it takes back all of Modern. The player's own choices stay: a moved
        // input, also one without a button, the dead zone, and the rows of the other pages. The dead zones 15 and 30 have the
        // numbers of Y and the press on the right stick in their lists.
        for (const bool own : {false, true}) {
            Options options;
            if (own)
                for (const char *text : {"player1.d_down=x", "player1.dead_zone=15", "player2.dead_zone=30", "player3.a=none",
                                         "player1.key_b=g", "input.free_camera=true", "input.camera_stick_speed=250",
                                         "input.invert_camera_x=true", "video.widescreen=true"})
                    REQUIRE(options.set(text));
            const Options before = options;
            REQUIRE(press(options, classicLayout(options)) == 0);
            REQUIRE(press(options, modernLayout(options)) == 4 * PLAYERS + 2);
            REQUIRE(press(options, classicLayout(options)) == 4 * PLAYERS + 2);
            for (const auto &entry : settingsTable)
                REQUIRE(options.at(entry) == before.at(entry) && (own || options.at(entry) == entry.initial));
        }
        // With Modern, RB and the left Shift key are free. An input that the player put there goes back to its default with
        // Classic, and so does the one that stands on that default. The other players keep theirs.
        {
            Options options;
            press(options, modernLayout(options));
            for (const char *text : {"player2.a=rightshoulder", "player2.b=a", "player1.key_a=lshift", "player1.key_b=space",
                                     "player4.d_up=x"})
                REQUIRE(options.set(text));
            Options want;
            REQUIRE(want.set("player4.d_up=x"));
            press(options, classicLayout(options));
            for (const auto &entry : settingsTable) REQUIRE(options.at(entry) == want.at(entry));
        }
        // One moved input at each button and key, then each layout: the input keeps its place, or it gets its default if
        // the layout needs the place. The layout is complete, and only the player's own "none" leaves an input without a button.
        for (const bool classic : {false, true})
            for (const auto &moved : settingsTable) {
                if (moved.control < 0 || moved.control % (N64_INPUTS + 1) == N64_INPUTS) continue;
                const auto &places = classic ? classicLayout(Options()) : layout;
                const auto same = [&](const auto &place) { return place.first == &moved; };
                if (std::any_of(places.begin(), places.end(), same)) continue;
                const int device = moved.control / (N64_INPUTS + 1);
                for (int source = 0; source <= moved.maximum; ++source) {
                    Options options, want;
                    options.at(moved) = source;
                    press(options, classic ? classicLayout(options) : modernLayout(options));
                    press(want, places);
                    const bool needed = std::any_of(places.begin(), places.end(), [&](const auto &place) {
                        return place.first->control / (N64_INPUTS + 1) == device && place.second == source;
                    });
                    want.at(moved) = needed ? moved.initial : source;
                    REQUIRE(options.controls == want.controls);
                }
            }
        REQUIRE(std::string(layout[0].first->key) == "z" && layout[0].first->text(layout[0].second) == "righttrigger");
        REQUIRE(std::string(layout.back().first->key) == "key_r" &&
                layout.back().first->text(layout.back().second) == "mouse_right");

        // The text form of a change, as the menu of RT64 play sends it.
        REQUIRE(settings.set("video.renderer=rt64") && settings.renderer == 1);
        REQUIRE(settings.set("audio.volume=0") && settings.volume == 0);
        for (auto bad : {"", "video.renderer", "video.renderer=auto", "video.=rt64", "audio.volume=101", "volume=5",
                         "video.widescreen=1", "video.widescreen= true"}) REQUIRE(!settings.set(bad));
        REQUIRE(settings.widescreen && settings.volume == 0);
        REQUIRE(settings.set("video.frame_rate=48") && settings.frameRate == 48);
        REQUIRE(settings.set("video.frame_rate_match_display=false") && !settings.frameRateMatch);
        for (auto bad : {"video.frame_rate=30", "video.frame_rate=1001", "video.frame_rate=display",
                         "video.frame_rate=", "video.frame_rate=60fps", "video.frame_rate_match_display=1"})
            REQUIRE(!settings.set(bad));
        REQUIRE(settings.frameRate == 48 && !settings.frameRateMatch);
        // The sample counts of multisampling and the factors of supersampling, by their saved names.
        for (auto [text, value] : {std::pair{"off", 0}, {"2x", 1}, {"4x", 2}, {"8x", 3}})
            REQUIRE(settings.set(std::string("video.msaa=") + text) && settings.msaa == value);
        for (auto [text, value] : {std::pair{"off", 0}, {"2x", 1}, {"3x", 2}, {"4x", 3}})
            REQUIRE(settings.set(std::string("video.supersampling=") + text) && settings.supersampling == value);
        for (auto bad : {"video.msaa=", "video.msaa=4", "video.msaa=3x", "video.msaa=16x", "video.msaa=on",
                         "video.msaa=4X", "video.supersampling=1x", "video.supersampling=8x", "video.supersampling=2"})
            REQUIRE(!settings.set(bad));
        REQUIRE(settings.msaa == 3 && settings.supersampling == 3);
        // The resolution by its saved name: auto, then 1x to 7x. 7x is the largest.
        for (int value = 0; value <= 7; ++value) {
            const std::string text = value ? std::to_string(value) + "x" : "auto";
            REQUIRE(settings.set("video.resolution=" + text) && settings.resolution == value);
        }
        for (auto bad : {"video.resolution=", "video.resolution=0x", "video.resolution=8x", "video.resolution=3",
                         "video.resolution=Auto", "video.resolution=3X", "video.resolution=1.5x",
                         "video.resolution=-1x"})
            REQUIRE(!settings.set(bad));
        REQUIRE(settings.resolution == 7);
        REQUIRE(settings.set("input.invert_camera_x=false") && !settings.invertCameraX);
        for (auto bad : {"input.invert_camera_x=1", "input.invert_camera_x=yes", "video.invert_camera_x=true"})
            REQUIRE(!settings.set(bad));
        REQUIRE(!settings.invertCameraX);
        for (const auto &entry : settingsTable) REQUIRE(entry.read(entry.text(entry.initial)) == entry.initial);

        // Show FPS: off by default, in [menu], and no preset changes it.
        {
            Options fps;
            REQUIRE(fps.set("menu.show_fps=true") && fps.showFps == 1 && fps.set("menu.show_fps=false") && !fps.showFps);
            REQUIRE(!fps.set("menu.show_fps=1") && !fps.set("video.show_fps=true") && !fps.showFps);
            for (auto value : presetValues(Preset::Modern)) REQUIRE(value.value != &Options::showFps && value.value != &Options::fastCamera);
        }
        // Sharper text: the same rules.
        {
            Options sharp;
            REQUIRE(!sharp.sharpText && sharp.set("menu.sharp_text=true") && sharp.sharpText == 1);
            REQUIRE(!sharp.set("menu.sharp_text=8") && !sharp.set("video.sharp_text=true") && sharp.sharpText == 1);
            for (auto value : presetValues(Preset::Modern)) REQUIRE(value.value != &Options::sharpText);
        }

        // The best model: off by default, in [video], and no preset changes it.
        {
            Options model;
            REQUIRE(!model.bestModel && model.set("video.best_model=true") && model.bestModel == 1);
            REQUIRE(model.set("video.best_model=false") && !model.bestModel);
            REQUIRE(!model.set("video.best_model=1") && !model.set("menu.best_model=true") && !model.bestModel);
            for (auto value : presetValues(Preset::Modern)) REQUIRE(value.value != &Options::bestModel);
        }

        // Rumble Paks: on by default, in [input].
        {
            Options rumble;
            REQUIRE(rumble.rumble == 1);
            REQUIRE(rumble.set("input.rumble=false") && rumble.rumble == 0);
            REQUIRE(!rumble.set("input.rumble=0") && !rumble.set("input.rumble=on") && rumble.rumble == 0);
        }

        // The controls: 19 rows for each of the 4 players, and the 18 keys of player 1. The defaults are
        // the fixed map of the launcher and the keyboard layout of launcher/keyboard.h.
        {
            Options controls;
            std::string text;
            int rows = 0;
            for (const auto &entry : settingsTable) {
                if (entry.control < 0) continue;
                REQUIRE(entry.control == rows++ && !entry.value && entry.process == Process::Launcher &&
                        entry.immediate && entry.type == Type::Choice && entry.labels.size() == entry.choices.size());
                if (std::string(entry.section) == "player1" || std::string(entry.section) == "player3")
                    text += std::string(entry.section) + "." + entry.key + "=" + entry.text(controls.at(entry)) + " ";
            }
            REQUIRE(rows == CONTROL_ROWS && rows == 94);
            REQUIRE(text ==
                    "player1.a=a player1.b=b player1.z=lefttrigger player1.start=start player1.l=leftshoulder "
                    "player1.r=rightshoulder player1.c_up=-righty player1.c_down=+righty player1.c_left=-rightx "
                    "player1.c_right=+rightx player1.d_up=dpup player1.d_down=dpdown player1.d_left=dpleft "
                    "player1.d_right=dpright player1.stick_up=-lefty player1.stick_down=+lefty player1.stick_left=-leftx "
                    "player1.stick_right=+leftx player1.dead_zone=12.5 "
                    "player3.a=a player3.b=b player3.z=lefttrigger player3.start=start player3.l=leftshoulder "
                    "player3.r=rightshoulder player3.c_up=-righty player3.c_down=+righty player3.c_left=-rightx "
                    "player3.c_right=+rightx player3.d_up=dpup player3.d_down=dpdown player3.d_left=dpleft "
                    "player3.d_right=dpright player3.stick_up=-lefty player3.stick_down=+lefty player3.stick_left=-leftx "
                    "player3.stick_right=+leftx player3.dead_zone=12.5 "
                    "player1.key_a=space player1.key_b=f player1.key_z=lshift player1.key_start=return player1.key_l=q "
                    "player1.key_r=e player1.key_c_up=up player1.key_c_down=down player1.key_c_left=left "
                    "player1.key_c_right=right player1.key_d_up=i player1.key_d_down=k player1.key_d_left=j "
                    "player1.key_d_right=l player1.key_stick_up=w player1.key_stick_down=s player1.key_stick_left=a "
                    "player1.key_stick_right=d ");
            REQUIRE(deadZoneUnits(controls.controls[padRow(1, N64_INPUTS)]) == 4096);
            REQUIRE(controls.set("player2.a=x") && padSources[size_t(controls.controls[padRow(1, 0)])].button == 2);
            REQUIRE(controls.set("player1.key_b=mouse_right") &&
                    keySources[size_t(controls.controls[keyRow(1)])].code == MOUSE_CODE + 3);
            REQUIRE(controls.set("player4.dead_zone=0") && !deadZoneUnits(controls.controls[padRow(3, N64_INPUTS)]));
            for (auto bad : {"player2.key_a=space", "player5.a=b", "player1.a=escape", "player1.key_a=escape",
                             "player1.key_a=f11", "player1.dead_zone=12", "player1.a=A", "player1.a=back",
                             "player1.a=guide"})
                REQUIRE(!controls.set(bad));
        }
        settings.load(file);

        // The old hidden key has no effect in any order, and the next save removes it. Its usual value was false, which
        // must not turn off the default.
        const std::pair<const char *, bool> oldKey[] = {
            {"[video]\ninterpolation = false\nfilter = linear\n", true},
            {"[video]\nframe_interpolation = true\ninterpolation = false\nfilter = linear\n", true},
            {"[video]\ninterpolation = false\nframe_interpolation = true\nfilter = linear\n", true},
            {"[video]\ninterpolation = true\nfilter = linear\n", true},
            {"[video]\nframe_interpolation = false\ninterpolation = true\nfilter = linear\n", false},
            {"[video]\ninterpolation = true\nframe_interpolation = false\nfilter = linear\n", false}};
        for (auto [text, on] : oldKey) {
            std::ofstream(file) << text;
            settings.load(file);
            REQUIRE(settings.interpolation == on);
            REQUIRE(settings.filter);
        }
        std::ofstream(file) << "[video]\ninterpolation = true\nframe_interpolation = false\nwidescreen = true\n";
        settings.load(file);
        REQUIRE(!settings.interpolation && settings.widescreen);
        REQUIRE(settings.ini(true).find("\ninterpolation") == saved.npos);
        REQUIRE(settings.save(file));
        settings.load(file);
        REQUIRE(!settings.interpolation && settings.widescreen);
        settings.load(argv[1]);
        REQUIRE(settings.save(file));

        // A rename replaces the directory entry. The old inode stays intact.
        fs::create_hard_link(file, root / "old");
        settings.volume = 0;
        REQUIRE(settings.save(file));
        settings.load(file);
        REQUIRE(settings.volume == 0);
        settings.load(root / "old");
        REQUIRE(settings.volume == 35);
        REQUIRE(!settings.save(file.parent_path()));
        REQUIRE(std::distance(fs::directory_iterator(root), fs::directory_iterator{}) == 2);
        REQUIRE(std::distance(fs::directory_iterator(file.parent_path()), fs::directory_iterator{}) == 1);

        std::ofstream(file) << "# header\n [video] \r\nfullscreen = maybe\nfilter = grey\n"
                            << "scaling =\nrenderer = auto\n[audio]\n; comment\nenabled = 0\n"
                            << "volume = 50\nvolume = 101\n[menu]\npause_on_focus_loss = 1\nrecord_sessions = on\n"
                            << "missing equals\n[extra]\nvalue = x=y\n";
        settings.load(file);
        REQUIRE(settings.ini(false) == Settings{}.ini(false));
        REQUIRE(settings.ini(true).find("[extra]\nvalue = x=y") != saved.npos);
        for (auto invalid : {"", "-1", "3.5", "10%", "11111111111111111"}) {
            std::ofstream(file) << "[audio]\nvolume = " << invalid;
            settings.load(file);
            REQUIRE(settings.volume == 100);
        }
        // A rate of 30 or less leaves no in-between picture. An invalid rate gives the default, and the next save
        // writes the default.
        for (auto invalid : {"", "0", "30", "-60", "1001", "60.5", "display", "11111111111111111"}) {
            std::ofstream(file) << "[video]\nframe_rate = " << invalid << "\nframe_rate_match_display = " << invalid;
            settings.load(file);
            REQUIRE(settings.frameRate == 60 && !settings.frameRateMatch);
            REQUIRE(settings.ini(true).find("frame_rate = 60\nframe_rate_match_display = false\n") != saved.npos);
        }
        for (auto [text, rate, match] : {std::tuple{"31", 31, "true"}, {"1000", 1000, "false"}, {"144", 144, "true"}}) {
            std::ofstream(file) << "[video]\nframe_rate = " << text << "\nframe_rate_match_display = " << match;
            settings.load(file);
            REQUIRE(settings.frameRate == rate && settings.frameRateMatch == (match[0] == 't'));
            REQUIRE(settings.save(file));
            settings = Settings{};
            settings.load(file);
            REQUIRE(settings.frameRate == rate && settings.frameRateMatch == (match[0] == 't'));
        }
        // An unknown anti-aliasing value in the file is off, and the next save writes off.
        for (auto invalid : {"", "on", "true", "4", "16x", "2x2", "11111111111111111"}) {
            std::ofstream(file) << "[video]\nmsaa = " << invalid << "\nsupersampling = " << invalid;
            settings.load(file);
            REQUIRE(!settings.msaa && !settings.supersampling);
            REQUIRE(settings.ini(true).find("msaa = off\nsupersampling = off\n") != saved.npos);
        }
        // Fast camera response: on for a player who comes from a version without the row, and for an unknown value.
        // Off stays off.
        for (auto [text, on] : {std::pair{"free_camera = true\n", 1}, {"fast_camera_response = 0\n", 1},
                                {"fast_camera_response = true\n", 1}, {"fast_camera_response = false\n", 0}}) {
            std::ofstream(file) << "[input]\n" << text;
            settings.load(file);
            REQUIRE(settings.fastCamera == on);
            REQUIRE(settings.save(file));
            settings.load(file);
            REQUIRE(settings.fastCamera == on);
        }
        // An unknown resolution in the file is Auto, and the next save writes auto.
        for (auto invalid : {"", "0x", "8x", "32x", "3", "native", "11111111111111111"}) {
            std::ofstream(file) << "[video]\nresolution = " << invalid;
            settings.load(file);
            REQUIRE(settings.resolution == 0);
            REQUIRE(settings.ini(true).find("resolution = auto\n") != saved.npos);
        }
        // A file of today has neither key: the defaults, 60 with Match refresh rate off.
        std::ofstream(file) << "[video]\nframe_interpolation = true\nwidescreen = false\n";
        settings.load(file);
        REQUIRE(settings.frameRate == 60 && !settings.frameRateMatch && settings.interpolation);
        REQUIRE(!settings.msaa && !settings.supersampling);
        REQUIRE(settings.resolution == 0);

        // The path of the player's ROM, chosen in the file dialog of the first start. It is UTF-8 text, absolute, on
        // one line. A file without it prints no [rom] section, as before.
#ifdef _WIN32
        const std::string rom = "C:\\J\xc3\xb6rg \xe6\x97\xa5\xe6\x9c\xac\\my ROM=1.z64", other = "D:\\rom.z64";
        const char *relative = "rom.path=C:rom.z64";
#else
        const std::string rom = "/home/J\xc3\xb6rg \xe6\x97\xa5\xe6\x9c\xac/my ROM=1.z64", other = "/rom.z64";
        const char *relative = "rom.path=rom.z64";
#endif
        settings = Settings{};
        // The texture pack: a name, kept as it is. None writes no key, so an older file does not change.
        {
            Settings packs;
            REQUIRE(packs.texturePack.empty() && packs.ini(false).find("texture_pack = ") == saved.npos);
            for (const char *bad : {"../x", "a/b", "a\\b", "..", ".hidden", "C:x", " x", "x ", "x.", "a\nb", "\xff", "a*b"})
                REQUIRE(!packs.set(std::string("video.texture_pack=") + bad) && packs.texturePack.empty());
            REQUIRE(!packs.set("video.texture_pack=" + std::string(129, 'x')));
            for (const char *good : {"Colors", "My pack 2.rtz", "J\xC3\xB6rg = \xE6\x97\xA5"}) {
                REQUIRE(packs.set(std::string("video.texture_pack=") + good) && packs.texturePack == good);
                const auto line = std::string("texture_pack = ") + good + "\n";
                REQUIRE(packs.ini(false).find(line) != saved.npos && packs.ini(true).find(line) != saved.npos);
                REQUIRE(packs.save(file));
                Settings again;
                again.load(file);
                REQUIRE(again.texturePack == good && again.ini(true) == packs.ini(true));
            }
            REQUIRE(packs.set("video.texture_pack=") && packs.ini(true).find("texture_pack") == saved.npos);
            // Only its pictures for text and menus: off by default, and a row of its own.
            REQUIRE(!packs.packTextOnly && packs.set("video.texture_pack_text_only=true") && packs.packTextOnly == 1);
            REQUIRE(packs.texturePack.empty() && packs.ini(true).find("texture_pack_text_only = true\n") != saved.npos);
        }
        REQUIRE(settings.romPath.empty() && settings.ini(false).find("[rom]") == saved.npos);
        REQUIRE(settings.set("rom.path=" + rom) && settings.romPath == rom);
        REQUIRE(settings.ini(false).find("[rom]\npath = " + rom + "\n") != saved.npos);
        REQUIRE(settings.save(file));
        settings = Settings{};
        settings.load(file);
        REQUIRE(settings.romPath == rom);
        for (const std::string &bad : {std::string(relative), "rom.path= " + other, "rom.path=" + other + " ",
                                      "rom.path=" + other + "\nx", "rom.path=" + other + "\r", "rom.name=" + other,
                                      // the launcher reads the file as UTF-8: no other bytes, no overlong forms
                                      "rom.path=" + other + "\xff", "rom.path=" + other + "\xc3",
                                      "rom.path=" + other + "\xc0\xaf", "rom.path=" + other + "\xed\xa0\x80"})
            REQUIRE(!settings.set(bad));
        REQUIRE(settings.romPath == rom);
        REQUIRE(settings.set("rom.path=") && settings.romPath.empty());
        REQUIRE(settings.ini(false).find("[rom]") == saved.npos);
        std::ofstream(file) << "[rom]\npath = " << (relative + 9) << "\nfuture = keep\n";
        settings.load(file);
        REQUIRE(settings.romPath.empty() && settings.ini(true).find("[rom]\nfuture = keep\n") != saved.npos);
        std::ofstream(file) << "[rom]\npath = " << other << "\xff\n";
        settings.load(file);
        REQUIRE(settings.romPath.empty() && settings.ini(true).find("\xff") == saved.npos);
        std::ofstream(file) << "[rom]\nfuture = keep\npath = " << other << "\n";
        settings.load(file);
        REQUIRE(settings.romPath == other);
        REQUIRE(settings.ini(true).find("[rom]\nfuture = keep\npath = " + other) != saved.npos);

        // The file keeps only the keys of the file and the keys that the launcher sets, so a later release can
        // change a default. The first ROM of a new player gives a file with only [rom].
        auto text = [&] {
            std::ifstream input(file, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(input), {});
        };
        fs::remove(file);
        settings.load(file);
        REQUIRE(settings.set("rom.path=" + rom) && settings.save(file));
        REQUIRE(text() == "[rom]\npath = " + rom + "\n");
        settings.load(file);
        Settings expected;
        expected.romPath = rom;
        REQUIRE(settings.ini(false) == expected.ini(false));
        REQUIRE(settings.set("audio.volume=100") && settings.set("video.widescreen=true") && settings.save(file));
        REQUIRE(text() == "[audio]\nvolume = 100\n[rom]\npath = " + rom + "\n[video]\nwidescreen = true\n");
        std::ofstream(file) << "[menu]\npause_on_focus_loss = false\n";
        settings.load(file);
        REQUIRE(settings.set("rom.path=" + other) && settings.save(file));
        REQUIRE(text() == "[menu]\npause_on_focus_loss = false\n[rom]\npath = " + other + "\n");
        // Record sessions keeps the player's choice, on or off.
        for (const auto &[value, name] : {std::pair{0, "false"}, {1, "true"}}) {
            Settings chosen;
            chosen.change(&Settings::recordSessions, value);
            REQUIRE(chosen.ini(true) == std::string("[menu]\nrecord_sessions = ") + name + "\n");
        }
        // A choice in the menu is kept, also when it is the default of today.
        settings.change(&Settings::volume, 100);
        REQUIRE(settings.save(file));
        REQUIRE(text() == "[audio]\nvolume = 100\n[menu]\npause_on_focus_loss = false\n[rom]\npath = " + other + "\n");

        // An unrelated menu edit must not replace a file we could not read.
        fs::remove(file);
#ifdef _WIN32
        auto isReparsePoint = [&] {
            DWORD attrs = GetFileAttributesW(file.c_str());
            return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT);
        };
        REQUIRE(!isReparsePoint()); // A failed lookup sets every bit.
        // Wine does not implement symlink creation on every filesystem.
        if (CreateSymbolicLinkW(file.c_str(), (root / "old").c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE) &&
            GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) {
            REQUIRE(!Settings{}.save(file));
            settings.load(file);
            REQUIRE(settings.volume == 100);
            REQUIRE(!settings.save(file));
            REQUIRE(isReparsePoint());
            fs::remove(file);
        } else {
            std::fprintf(stderr, "Skipping the link test because Windows could not create a link.\n");
        }
#else
        for (auto target : {"settings.ini", "missing.ini"}) {
            fs::create_symlink(target, file);
            settings.load(file);
            settings.filter = 1;
            REQUIRE(!settings.save(file));
            REQUIRE(fs::read_symlink(file) == target);
            fs::remove(file);
        }
#endif
        std::string original = "[audio]\nvolume = 30\nfuture = keep";
        std::ofstream(file) << original;
#ifdef _WIN32
        HANDLE held = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        REQUIRE(held != INVALID_HANDLE_VALUE);
        REQUIRE(!Settings{}.save(file));
        settings.load(file);
        REQUIRE(CloseHandle(held));
        REQUIRE(settings.volume == 100);
        REQUIRE(!settings.save(file));
        REQUIRE(std::distance(fs::directory_iterator(file.parent_path()), fs::directory_iterator{}) == 1);
#else
        fs::permissions(file, fs::perms::none);
        if (!std::ifstream(file)) { // Root can read mode 000 in some containers.
            settings.load(file);
            REQUIRE(settings.volume == 100);
            settings.filter = 1;
            REQUIRE(!settings.save(file));
        }
        fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
#endif
        std::ifstream restored(file);
        REQUIRE(std::string(std::istreambuf_iterator<char>(restored), {}) == original);
        restored.close();
        settings.load(file);
        REQUIRE(settings.volume == 30);
        REQUIRE(settings.save(file));

        // The file fits until the presenter adds the missing defaults.
        original.resize(65536, 'x');
        std::ofstream(file, std::ios::binary) << original;
        settings.load(file);
        REQUIRE(settings.volume == 30);
        REQUIRE(!settings.save(file));
        REQUIRE(fs::file_size(file) == 65536);
        std::ofstream(file, std::ios::app) << 'x';
        settings.load(file);
        REQUIRE(settings.volume == 100);
        REQUIRE(!settings.save(file));
        REQUIRE(fs::file_size(file) == 65537);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        fs::remove_all(name);
        return 1;
    }
    fs::remove_all(name);
    return 0;
}
