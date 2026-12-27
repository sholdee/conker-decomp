// The launcher's side of the menu (ADR 0022), as port/tools/front_control.py has it: SavedSettings and MenuControl.
// Only menu.cpp and the files with launcher_impl.h use this header.
#pragma once

#include "launcher/controls.h"
#include "launcher/keyboard.h"
#include "options.h"
#include "launcher/play.h"
#include "launcher/proc.h"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace launcher::play {

// print(..., file=sys.stderr): one line, flushed. A terminal that is gone does not stop play.
void say(const std::string &line);
// str(error) of Python.
std::string str(const std::exception &e);
// str(BrokenPipeError) of a send to a channel whose other end is gone (Channel::sendAll returned false).
std::string broken_pipe_text();

// The settings file for the menu of RT64 play (front_control.SavedSettings). The menu runs inside the game process,
// which never opens the file. So the launcher gives it the values and saves its changes. Python play saves them with
// `presenter --set`. This launcher does what that command does, with the same code of port/front (settings.cpp): it
// reads the file again, sets each change, and writes it.
class SavedSettings {
public:
    // values: "section.key" and the value, in the order of `presenter --settings`, without [rom].
    explicit SavedSettings(std::vector<std::pair<std::string, std::string>> values) : values(std::move(values)) {}
    std::vector<std::pair<std::string, std::string>> values;
    const std::string *get(const std::string &key) const;
    // "section.key=value" from the menu. Throws ValueError("Unrecognized menu setting").
    void change(const std::string &text);
    // The changes since the last call: nullopt if there are none, or whether the file has them now. With last, also
    // the changes that an earlier call could not save.
    std::optional<bool> save(bool last = false);

private:
    // presenter --set: 0 saved, 2 an unknown setting (nothing saved, "Unknown setting: ..." on stderr), 1 a failure.
    int set(const std::vector<std::pair<std::string, std::string>> &changes);
    std::vector<std::pair<std::string, std::string>> changed_;  // not in the file yet, in the order of the changes
    bool new_ = false;
};

// front_control.MixChannel: the launcher's end of the game's volume channel (PORT_LIVE_MIX_FD, ADR 0022), ordinary
// play only. Each message is "MUSIC EFFECTS SPEECH" in percent, sent only when the volumes differ from the last ones.
// The game reads the channel only when an audio task starts, and it runs none while its menu is open. So a send never
// waits: when the channel is full, the latest volumes wait here, and flush() sends them later (MenuControl calls it at
// each pad boundary). Only the latest volumes count.
class MixChannel {
public:
    explicit MixChannel(proc::Channel &channel) : channel_(&channel) { channel.setTimeout(0); }
    // The values of audio.music, audio.effects and audio.speech: a missing or bad one is 100.
    void send(const std::vector<std::pair<std::string, std::string>> &values);
    void flush();

private:
    proc::Channel *channel_;
    int sent_[3] = {100, 100, 100};
    std::optional<std::array<int, 3>> pending_;
};

// The renderer as the menu sees it: the game's window (RT64) or the presenter process.
struct MenuRenderer {
    std::function<std::optional<proc::Status>()> poll;
    std::function<proc::Status(double)> wait;  // throws proc::TimeoutExpired
};

// front_control.MenuControl. With mix (ordinary play only), a change of the Music, Effects or Speech volume goes to the
// game: "mix MUSIC EFFECTS SPEECH" from the presenter, "set audio.music=N" and the like from the game's window.
// Call wait() at the pad boundary, before sampling a free pad or sending a movie command.
// The presenter (or the game's window) and the sound helper each have a message channel. The launcher sends "back"
// for a Back press on the controller of port 1, "held" after it stopped the game's controller reads for the menu, and
// "pad BITS" (port 1's buttons) while the menu is open. With settings, the menu is in the game's own window (RT64
// play): the launcher then also sends each saved value as "set KEY=VALUE" at the start, and "saved" or "unsaved"
// after a change.
class MenuControl {
public:
    // ports: the controllers of ports 1 to 4 (none in a replay), for the buttons held since the menu. running:
    // runningValues, shown in place of the saved values at the start.
    MenuControl(proc::Channel &presenter, proc::Channel *audio, MenuRenderer renderer, bool replay,
                const std::string &volume, SavedSettings *settings, Platform &platform, PadPorts *ports,
                MixChannel *mix = nullptr,
                const std::vector<std::pair<std::string, std::string>> &running = {});
    // The SDL event watch points at this object: it ends with it, also when the cleanup throws before finish().
    ~MenuControl();
    MenuControl(const MenuControl &) = delete;
    MenuControl &operator=(const MenuControl &) = delete;
    // front_control.MenuControl.camera: the camera inversion that the menu chose, or nothing before a
    // change. Play that inverts uses it from the next pad on; --record and replays keep the fixed map.
    std::optional<bool> camera() const { return camera_; }
    // The speeds of the modern controls (lookPercent), of the saved values until the menu changes one.
    look::Percent look_percent() const { return lookPercent(options_); }
    // False on quit, a window close or a stop request during the pause. A replay passes no xbox. While the menu is
    // open, port1 runs after each SDL update: it keeps port 1's controller (ReconnectingPad::poll), so that a
    // controller that leaves and comes back during the pause has the menu again.
    bool wait(Xbox *xbox, const std::function<bool()> &stop_requested = {}, const std::function<void()> &port1 = {});
    // At each read of a recording whose game does not pause for the menu (N64 mode while it records: its window keeps
    // the menu closed, and Escape ends the recording). It takes the window's key messages that wait, so that the
    // keyboard plays and the window never waits on a full channel. It sends nothing and leaves Back as it is. Any other
    // message is an error of the window, as in wait(). The next read of the game reports the end of the window.
    void drain();
    // At the end of play. Also tries again the changes that an earlier save could not keep.
    void finish();
    // The words of a read (ports 1 to 4): suppress on each port only the buttons that its controller held since the
    // menu closed, also Z and C from the axes, until their release. A port whose controller changed holds nothing.
    void free_words(std::vector<std::uint32_t> &words);
    // The keyboard and mouse buttons of player 1 (launcher/keyboard.h): the window's "key", "mouse" and "keys clear"
    // messages, cleared when the menu opens.
    const KeyboardPad &keyboard() const { return keyboard_; }
    SavedSettings *settings() const { return settings_; }
    // The controls of ordinary play (launcher/controls.h), from the saved values in options. A change of the controls
    // in the menu ("set playerN.KEY=VALUE") updates them at once, and the held buttons and the keyboard use them.
    // Without this call (a replay), such a change is only saved.
    void use_controls(Controls *controls, const Options &options);
    // Called when the menu opens and holds the game (the launcher stops the rumble then).
    std::function<void()> opened;
    // Called when the player chose another texture pack in the menu of RT64 play: its name, or empty for none.
    std::function<void(const std::string &name)> packChosen;
    // The closed menu reads Back from the controller update of the game's last read, and makes none of its own.
    bool game_updates = false;

private:
    bool wait_(Xbox *xbox, const std::function<bool()> &stop_requested, const std::function<void()> &port1);
    bool key(const std::string &message);  // false for a message that is not "key", "mouse" or "keys clear"
    int instance(int port);  // the SDL instance of the open controller of port + 1, else -1
    void sound(const std::string &message);
    bool disconnected();
    void resume(Xbox *xbox);
    void stop_watching();
    void tell(const std::string &message);
    bool hold(double until);
    void save_();
    void buttons(Xbox *xbox);

    proc::Channel &presenter_;
    proc::Channel *audio_;
    MenuRenderer renderer_;
    bool replay_;
    std::optional<bool> camera_;
    SavedSettings *settings_;
    Platform &platform_;
    PadPorts *ports_;
    MixChannel *mix_;
    std::optional<unsigned> pad_;  // the last buttons that the menu got
    std::array<HeldButtons, PadPorts::PORTS> held_;  // of each port
    std::array<int, PadPorts::PORTS> held_by_{};  // the SDL instance of the controller of each port at the close
    KeyboardPad keyboard_;
    Controls *controls_ = nullptr;
    Options options_;
    bool back_ = false;
    bool told_ = false;  // a failed send was reported
};

}  // namespace launcher::play
