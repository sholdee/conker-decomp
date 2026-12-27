// See menu.h. Each function names the Python of port/tools/front_control.py that it follows.
#include "menu.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "launcher/player_save.h"  // stderrLock
#include "settings.h"  // port/front

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <mutex>

namespace launcher::play {

namespace {

constexpr int PANEL_BUTTONS[] = {0, 1, 9, 10, 11, 12, 13, 14};  // SDL's A and B, the shoulders, the directional pad
constexpr int BACK_BUTTON = 4;                         // SDL_CONTROLLER_BUTTON_BACK
constexpr double HOLD_TIME = 5;                        // seconds that "held" waits for room in a full channel

bool starts_with(const std::string &text, const std::string &start) { return text.rfind(start, 0) == 0; }

// Python's OSError text of a failed send: the other end is gone (false), or another error.
template <typename Send>
std::optional<std::string> send_error(Send send) {
    try {
        if (!send()) return broken_pipe_text();
    } catch (const proc::Interrupted &) {
        throw;
    } catch (const std::system_error &error) {
        return str(error);
    }
    return std::nullopt;
}

// A send to a full channel that does not wait: EAGAIN on Linux, "short pipe write" (ERROR_NO_DATA) on Windows.
bool blocked(const proc::OsError &error) {
#ifdef _WIN32
    return error.code().value() == 232;  // ERROR_NO_DATA, as proc's win32.cpp throws it
#else
    return error.code().value() == EAGAIN;
#endif
}

}  // namespace

// --- SavedSettings ---

const std::string *SavedSettings::get(const std::string &key) const {
    for (const auto &[name, value] : values)
        if (name == key) return &value;
    return nullptr;
}

// change: self.values[key] = self.changed[key] = value. A dict keeps the place of a key that it has.
void SavedSettings::change(const std::string &text) {
    const std::size_t equals = text.find('=');
    if (equals == std::string::npos || equals == 0) throw ValueError("Unrecognized menu setting");
    const std::string key = text.substr(0, equals), value = text.substr(equals + 1);
    for (auto *list : {&values, &changed_}) {
        bool found = false;
        for (auto &[name, old] : *list)
            if (name == key) old = value, found = true;
        if (!found) list->emplace_back(key, value);
    }
    new_ = true;
}

namespace {

// On Windows Python starts `presenter --set` with CREATE_NO_WINDOW and no handles (front_control._quiet), so all that
// the presenter prints goes to a console that nobody sees: "Unknown setting", and the lines of Settings' load and save
// ("Keeping unknown setting", "Ignoring malformed line", "Invalid value", "Settings exceed 64 KiB"). This process does
// that work itself, so on Windows its stderr goes to NUL for that time. Linux shows the lines, as Python does.
class PresenterStderr {
public:
    PresenterStderr() {
#ifdef _WIN32
        hold_ = std::unique_lock<std::recursive_mutex>(save::stderrLock());  // the save's reports wait until the end
        std::fflush(stderr);
        saved_ = _dup(2);
        const int nul = _open("NUL", _O_WRONLY);
        if (saved_ >= 0 && nul >= 0) _dup2(nul, 2);
        if (nul >= 0) _close(nul);
#endif
    }
    ~PresenterStderr() {
#ifdef _WIN32
        std::fflush(stderr);
        if (saved_ >= 0) {
            _dup2(saved_, 2);
            _close(saved_);
        }
#endif
    }
    PresenterStderr(const PresenterStderr &) = delete;
    PresenterStderr &operator=(const PresenterStderr &) = delete;

#ifdef _WIN32
private:
    std::unique_lock<std::recursive_mutex> hold_;
    int saved_ = -1;
#endif
};

}  // namespace

// _set: what `presenter --set KEY=VALUE...` does (port/front/presenter.cpp), in this process.
int SavedSettings::set(const std::vector<std::pair<std::string, std::string>> &changes) {
    PresenterStderr quiet;
    Settings settings;
    settings.load(Settings::path());
    for (const auto &[key, value] : changes) {
        const std::string text = key + "=" + value;
        if (settings.set(text)) continue;
        std::fprintf(stderr, "Unknown setting: %s\n", text.c_str());
        std::fflush(stderr);
        return 2;
    }
    return settings.save(Settings::path()) ? 0 : 1;
}

std::optional<bool> SavedSettings::save(bool last) {
    if (!(new_ || (last && !changed_.empty()))) return std::nullopt;
    new_ = false;
    const int status = set(changed_);
    if (status == 2) {
        // An unknown setting refuses all changes. Save the others alone, and drop the unknown one, so that it cannot
        // stop the later saves.
        bool unknown = false;
        const auto all = changed_;
        for (const auto &change : all) {
            const int alone = set({change});
            if (alone == 2) {
                say("The presenter does not know the setting " + change.first + ". It is not saved.");
                unknown = true;
            }
            if (alone == 0 || alone == 2)
                for (auto it = changed_.begin(); it != changed_.end(); ++it)
                    if (it->first == change.first) {
                        changed_.erase(it);
                        break;
                    }
        }
        return !(unknown || !changed_.empty());
    }
    if (status == 0) changed_.clear();  // After a failure, the next change and the end of play try all again.
    return status == 0;
}

// --- MixChannel ---

namespace {

const char *const MIX_KEYS[] = {"audio.music", "audio.effects", "audio.speech"};

// mix_volume: a saved or sent volume from 0 to 100 in its plain form, or 100.
int mix_volume(const std::string *text) {
    if (!text || text->empty() || text->size() > 3 || ((*text)[0] == '0' && text->size() > 1)) return 100;
    int value = 0;
    for (char c : *text) {
        if (c < '0' || c > '9') return 100;
        value = value * 10 + (c - '0');
    }
    return value <= 100 ? value : 100;
}

}  // namespace

void MixChannel::send(const std::vector<std::pair<std::string, std::string>> &values) {
    int volumes[3];
    for (int k = 0; k < 3; k++) {
        const std::string *found = nullptr;
        for (const auto &[key, value] : values)
            if (key == MIX_KEYS[k]) found = &value;
        volumes[k] = mix_volume(found);
    }
    if (std::equal(volumes, volumes + 3, sent_)) pending_.reset();
    else pending_ = std::array<int, 3>{volumes[0], volumes[1], volumes[2]};
    flush();
}

void MixChannel::flush() {
    if (!channel_ || !pending_) return;
    const auto &volumes = *pending_;
    const std::string text =
        std::to_string(volumes[0]) + " " + std::to_string(volumes[1]) + " " + std::to_string(volumes[2]);
    std::optional<std::string> error;
    try {
        if (!channel_->sendAll(text)) error = broken_pipe_text();
    } catch (const proc::Interrupted &) {
        throw;
    } catch (const proc::OsError &failure) {
        // Python's BlockingIOError: the channel is full, and the game reads it after its menu closes.
        if (blocked(failure)) return;
        error = str(failure);
    } catch (const std::system_error &failure) {
        error = str(failure);
    }
    if (error) {
        say("Cannot send the volumes to the game: " + *error);
        channel_ = nullptr;
        return;
    }
    std::copy(volumes.begin(), volumes.end(), sent_);
    pending_.reset();
}

// --- MenuControl ---

// front_control.running_values.
std::vector<std::pair<std::string, std::string>> runningValues(const std::optional<std::string> &frameRate,
                                                               std::optional<bool> sound, bool mix) {
    std::vector<std::pair<std::string, std::string>> values;
    if (frameRate == std::optional<std::string>("display"))
        values = {{"video.frame_rate_match_display", "true"}};
    else if (frameRate)
        values = {{"video.frame_rate", *frameRate}, {"video.frame_rate_match_display", "false"}};
    if (sound) values.emplace_back("audio.enabled", *sound ? "true" : "false");
    if (sound && !mix)
        for (const char *key : MIX_KEYS) values.emplace_back(key, "100");
    return values;
}

std::string runningText(const std::vector<std::pair<std::string, std::string>> &values) {
    std::string text;
    for (const auto &[key, value] : values) text += (text.empty() ? "" : ",") + key + "=" + value;
    return text;
}

std::vector<std::pair<std::string, std::string>> startValues(
    const std::vector<std::pair<std::string, std::string>> &saved,
    const std::vector<std::pair<std::string, std::string>> &running) {
    std::vector<std::pair<std::string, std::string>> out = saved;
    for (const auto &[key, value] : running) {
        bool found = false;
        for (auto &item : out)
            if (item.first == key) {
                item.second = value;
                found = true;
            }
        if (!found) out.emplace_back(key, value);
    }
    return out;
}

MenuControl::MenuControl(proc::Channel &presenter, proc::Channel *audio, MenuRenderer renderer, bool replay,
                         const std::string &volume, SavedSettings *settings, Platform &platform, PadPorts *ports,
                         MixChannel *mix,
                         const std::vector<std::pair<std::string, std::string>> &running)
    : presenter_(presenter), audio_(audio), renderer_(std::move(renderer)), replay_(replay), settings_(settings),
      platform_(platform), ports_(ports), mix_(mix) {
    presenter_.setTimeout(0);  // setblocking(False)
    if (audio_) audio_->setTimeout(0);
    sound("volume " + volume);
    if (settings_)
        // Before the first pause, because a lost focus can open the menu. A row that changes at once shows the
        // value that runs (runningValues).
        for (const auto &[key, value] : startValues(settings_->values, running)) tell("set " + key + "=" + value);
}

void MenuControl::use_controls(Controls *controls, const Options &options) {
    controls_ = controls;
    options_ = options;
    for (std::size_t port = 0; port < held_.size(); port++) held_[port].map = &controls_->pads[port];
    keyboard_.bindings(controls_->keys);
}

void MenuControl::sound(const std::string &message) {
    if (!audio_) return;
    if (auto error = send_error([&] { return audio_->sendAll(message); })) {
        say("Native audio control failed: " + *error);
        audio_->close();  // EOF resumes a paused helper if it starts reading again.
        audio_ = nullptr;
    }
}

bool MenuControl::disconnected() {
    // A window close can release the socket just before the process exits.
    try {
        if (renderer_.wait(.25) == 0) return false;
    } catch (const proc::TimeoutExpired &) {
    }
    if (settings_) throw ConnectionError("The connection to the menu broke");
    throw ValueError("The presenter closed the menu connection unexpectedly");
}

int MenuControl::instance(int port) {
    void *handle = ports_ ? ports_->handle(port) : nullptr;
    return handle ? platform_.pads().handle_instance(handle) : -1;
}

// Port 1 as front_control._resume. Python play has one controller. Ports 2 to 4 keep their buttons the same way, from
// the state of port 1's update.
void MenuControl::resume(Xbox *xbox) {
    stop_watching();
    for (HeldButtons &held : held_) held.clear();
    if (replay_ || !xbox) return;
    // The buttons of each port in one SDL update: port 1's sample makes it, or an update of its own without port 1.
    std::array<std::optional<std::uint16_t>, PadPorts::PORTS> down;
    if (xbox->handle()) {
        try {
            down[0] = xbox->sample().buttons;
        } catch (const ControllerDisconnected &) {
            // ReconnectingPad handles the disconnect on the next read.
        }
    } else {
        xbox->api().update();
    }
    // Ports 2 to 4 place their controllers first, as at a read: a controller that came back while the menu was open
    // takes its port now, so that a button that it holds counts as held.
    if (ports_) {
        const auto pads = ports_->read();
        for (int port = 1; port < PadPorts::PORTS; port++)
            if (pads[std::size_t(port - 1)]) down[std::size_t(port)] = pads[std::size_t(port - 1)]->buttons;
    }
    std::vector<std::pair<int, HeldButtons *>> watch;
    for (int port = 0; port < PadPorts::PORTS; port++) {
        void *handle = port ? (ports_ ? ports_->handle(port) : nullptr) : xbox->handle();
        held_by_[std::size_t(port)] = -1;
        if (!handle || !down[std::size_t(port)]) continue;
        const std::uint16_t buttons = *down[std::size_t(port)];
        HeldButtons &held = held_[std::size_t(port)];
        held.resume(buttons);
        held_by_[std::size_t(port)] = platform_.pads().handle_instance(handle);
        if (held.watching()) watch.emplace_back(held_by_[std::size_t(port)], &held);
    }
    if (!watch.empty()) platform_.watchReleases(std::move(watch));
}

void MenuControl::finish() {
    stop_watching();
    if (settings_ && settings_->save(true) == std::optional<bool>(false)) say("The last setting changes are not saved.");
}

void MenuControl::stop_watching() { platform_.stopWatching(); }

MenuControl::~MenuControl() { platform_.stopWatching(); }

void MenuControl::tell(const std::string &message) {
    // Send to the menu in the game's window. If it is gone, the next read reports that.
    if (auto error = send_error([&] { return presenter_.sendAll(message); })) {
        if (!told_) say("Cannot send to the menu: " + *error);
        told_ = true;
    }
}

// The window opens its menu only after "held", and the game waits until that menu closes. So a lost "held" would stop
// the game forever. False if the channel is full: try again, but not after the time until.
bool MenuControl::hold(double until) {
    try {
        presenter_.sendAll("held");  // false: the next read reports that the window is gone
    } catch (const proc::OsError &error) {
        if (!blocked(error)) throw ValueError("Cannot open the menu: " + str(error));
        if (proc::monotonic() < until) return false;
        throw ValueError("Cannot open the menu: the window of the game does not answer");
    } catch (const std::system_error &error) {
        throw ValueError("Cannot open the menu: " + str(error));
    }
    return true;
}

void MenuControl::save_() {
    const std::optional<bool> saved = settings_ ? settings_->save() : std::nullopt;
    if (saved) tell(*saved ? "saved" : "unsaved");
}

void MenuControl::buttons(Xbox *xbox) {
    unsigned pressed = 0;
    if (xbox && xbox->handle() && !replay_)
        for (int i : PANEL_BUTTONS)
            if (xbox->api().button(xbox->handle(), i)) pressed += 1u << i;
    if (pad_ != std::optional<unsigned>(pressed)) {
        pad_ = pressed;
        char text[32];
        std::snprintf(text, sizeof text, "pad %x", pressed);
        tell(text);
    }
}

bool MenuControl::wait(Xbox *xbox, const std::function<bool()> &stop_requested, const std::function<void()> &port1) {
    bool result;
    try {
        result = wait_(xbox, stop_requested ? stop_requested : [] { return false; }, port1);
    } catch (...) {
        save_();
        throw;
    }
    save_();
    return result;
}

bool MenuControl::wait_(Xbox *xbox, const std::function<bool()> &stop_requested,
                        const std::function<void()> &port1) {
    bool paused = false, pending = false, reset = false, held = false;
    double hold_until = 0;
    for (;;) {
        if (mix_) mix_->flush();  // volumes that waited for room on the game's channel
        // A stop request or the game's end ends the pause only after the messages that already wait, so that a change
        // that the window sent just before it still reaches the file.
        if ((paused || pending) && stop_requested() && !presenter_.readable(0)) return false;
        // Free play samples state directly. Drain both copies of stick motion on every poll, also with the menu open.
        if (xbox && !replay_) platform_.flushMotion();
        if (xbox && xbox->handle()) {
            if (!game_updates || paused || pending) xbox->api().update();
            const bool down = xbox->api().button(xbox->handle(), BACK_BUTTON);
            if (down && !back_ && (paused || !pending)) {
                try {
                    presenter_.sendAll("back");  // false: the read below gets the last messages and then the end
                } catch (const proc::Interrupted &) {
                    throw;
                } catch (const std::system_error &error) {
                    throw ValueError("Cannot send Back to the menu: " + str(error));
                }
                // With the menu open, the window answers with "close". While it still opens or already closes, it
                // ignores the press, and the next press must work again.
                pending = !paused;
            }
            back_ = down;
        }
        if (paused && port1 && !replay_) port1();  // after the update above, or its own when port 1 is absent
        if (paused && !held) pad_.reset();  // the full channel can have lost "pad" too, and it goes before "held"
        if (paused) buttons(xbox);
        if (paused && !held) held = hold(hold_until);
        if (!presenter_.readable(paused || pending ? 1.0 / 60 : 0)) {
            if (paused || pending) {
                // The game's window reports its close on another channel, because it has the menu channel open.
                if (settings_) {
                    const std::optional<proc::Status> status = renderer_.poll();
                    if (status && !presenter_.readable(0)) {
                        if (*status)
                            throw ConnectionError("The game ended with status " + std::to_string(*status) +
                                                  " while its menu was open");
                        return false;
                    }
                }
                save_();  // Not between the steps of a moving slider.
                continue;
            }
            return true;
        }
        std::string message;
        try {
            message = presenter_.recv(256);  // as Control::receive (port/front/control.cpp)
        } catch (const proc::ConnectionReset &) {
            // The other end closed with unread messages. Linux reports this once, before the messages to us that
            // still wait, and these can be changed settings.
            if (reset) return disconnected();
            reset = true;
            continue;
        }
        if (message.empty()) return disconnected();
        if (message == "quit" || message == "stop") return false;
        if (message == "open") {
            pending = false;
            paused = true;
            keyboard_.clear();  // keys go to the menu now, and their releases do not come here
            if (opened) opened();
            sound(replay_ ? "keep" : "drop");
            // Both menus take port 1's buttons from here (the presenter of N64 mode too: its own first SDL
            // controller can be another player's). The menu takes this pad as its start, so a button that is already
            // down does nothing there. The messages keep their order, so "pad" always comes before "held".
            pad_.reset();
            buttons(xbox);
            hold_until = proc::monotonic() + HOLD_TIME;
            held = hold(hold_until);
        } else if (message == "close") {
            paused = pending = false;
            resume(xbox);
            sound("resume");
        } else if (starts_with(message, "set input.invert_camera_x=")) {
            // At once. The menu of N64 mode saved the file itself.
            if (settings_) settings_->change(message.substr(4));
            options_.set(message.substr(4));
            camera_ = message.size() >= 5 && message.compare(message.size() - 5, 5, "=true") == 0;
        } else if (starts_with(message, "volume ")) {
            sound(message);
        } else if (starts_with(message, "mix ")) {
            // message[4:].split(" ") with three parts
            std::vector<std::string> parts;
            for (std::size_t from = 4;;) {
                const std::size_t space = message.find(' ', from);
                parts.push_back(message.substr(from, space == std::string::npos ? std::string::npos : space - from));
                if (space == std::string::npos) break;
                from = space + 1;
            }
            if (parts.size() != 3) throw ValueError("Unrecognized menu command");
            std::vector<std::pair<std::string, std::string>> values;
            for (int k = 0; k < 3; k++) values.emplace_back(MIX_KEYS[k], parts[k]);
            if (mix_) mix_->send(values);
        } else if (starts_with(message, "set audio.enabled=")) {
            // Sound at once: a mute in the helper. The menu of N64 mode saved the file itself.
            if (settings_) settings_->change(message.substr(4));
            sound(message.size() >= 5 && message.compare(message.size() - 5, 5, "=true") == 0 ? "unmute" : "mute");
        } else if (key(message)) {
            // The keyboard took it.
        } else if (starts_with(message, "set player")) {
            // The controls. The menu of N64 mode saved the file itself; RT64 play saves here.
            const std::string text = message.substr(4);
            if (!options_.set(text)) throw ValueError("Unrecognized menu setting");
            if (settings_) settings_->change(text);
            if (controls_) {
                *controls_ = Controls::from(options_);
                keyboard_.bindings(controls_->keys);
            }
        } else if (settings_ && starts_with(message, "set ")) {
            const std::string text = message.substr(4);
            settings_->change(text);
            // The speeds of the look input change at once, in the next read (look_percent). All rows of this section go
            // there, so a new one cannot be forgotten. The switches of the next start change nothing there.
            if (starts_with(text, "input.")) options_.set(text);
            if (starts_with(text, "video.texture_pack=") && packChosen) packChosen(text.substr(text.find('=') + 1));
            if (starts_with(text, "audio.volume=")) {
                sound("volume " + message.substr(message.find('=') + 1));
            } else if (mix_) {
                const std::string key = text.substr(0, text.find('='));
                for (const char *name : MIX_KEYS)
                    if (key == name) mix_->send(settings_->values);
            }
        } else {
            throw ValueError("Unrecognized menu command");
        }
    }
}

bool MenuControl::key(const std::string &message) {
    if (!starts_with(message, "key ") && !starts_with(message, "mouse ") && message != "keys clear") return false;
    // A replay reads no keyboard: it sends the recorded words.
    try {
        if (!replay_) keyboard_.message(message);
    } catch (const std::invalid_argument &error) {
        throw ValueError(std::string("Unrecognized menu command: ") + error.what());
    }
    return true;
}

void MenuControl::drain() {
    // At most the messages that wait now: a window that sends without pause cannot hold the game here.
    for (int i = 0; i < 256 && presenter_.readable(0); i++) {
        std::string message;
        try {
            message = presenter_.recv(256);
        } catch (const proc::ConnectionReset &) {
            return;
        }
        if (message.empty()) return;
        if (!key(message)) throw ValueError("Unrecognized menu command");
    }
}

void MenuControl::free_words(std::vector<std::uint32_t> &words) {
    bool watching = false;
    for (std::size_t port = 0; port < words.size() && port < held_.size(); port++) {
        HeldButtons &held = held_[port];
        // Another controller took the port (PadPorts places it in the read that drops the old one).
        if (held.watching() && instance(int(port)) != held_by_[port]) held.clear();
        words[port] = held.free_word(words[port]);
        watching = watching || held.watching();
    }
    if (!watching) stop_watching();
}

}  // namespace launcher::play
