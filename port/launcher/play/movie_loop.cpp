// The loop of play: one message of the game for each controller read.
#include "launcher_impl.h"

namespace launcher::play {

namespace {

constexpr double STATE_STALL_SECONDS = .1;  // ordinary pictures of three fields take 50.05 ms

// --- The movie loop (play receive, close_movie, movie_play) ---

// A game program from before version 6 sends only the state and then waits for a command (play OLD_GAME).
const char *const OLD_GAME = "The game program does not send the device changes of movie version 6. "
                             "Rebuild conker-play, or choose a current one with CONKER_PLAY.";

}  // namespace

// The game's byte before each read of ordinary play (port/src/platform/cameraturn.h): the ports whose camera C left and C
// right turn now. A game program from before it sends something else first.
unsigned camera_turns(char byte) {
    const unsigned value = static_cast<unsigned char>(byte);
    if ((value & 0xF0) != 0xC0)
        throw ValueError("The game program does not say which cameras turn. "
                         "Rebuild conker and conker-play, or choose current ones with CONKER_NATIVE and CONKER_PLAY.");
    return value & 0xF;
}

// With late, the bytes must come within the movie close grace, or the error is late (play receive).
std::string Launcher::receive(proc::Channel &channel, std::size_t size, Render &renderer, bool finishing,
                              const char *late) {
    std::optional<double> deadline;
    if (finishing || late) deadline = proc::monotonic() + graces_.movieClose;
    std::string data;
    while (data.size() < size) {
        // Read first. Data that a failed game sent before its end still counts.
        std::string part;
        try {
            part = channel.recv(size - data.size());
        } catch (const proc::ChannelTimeout &) {
            const auto status = renderer.poll();
            if (status && *status) throw GameEnded("presenter failed with status " + std::to_string(*status));
            if (!deadline && status && *status == 0) deadline = proc::monotonic() + graces_.movieClose;
            if (deadline && proc::monotonic() >= *deadline)
                throw ValueError(late ? late : "game timed out closing the native movie");
            continue;
        } catch (const proc::ConnectionReset &) {
            part.clear();
        }
        if (part.empty()) throw GameEnded("game exited before the movie boundary");
        data += part;
    }
    return data;
}

std::string Launcher::close_movie(proc::Channel &channel, Render &renderer) {
    signals::pad([&] {
        if (!channel.sendAll(std::string(1, '\0'))) broken_pipe();
    });
    std::string final = receive(channel, movie::EEPROM_SIZE, renderer, true);
    signals::answered();
    return final;
}

// The game's command 1 and the live words of one read, little-endian: port 1's alone for a movie before version 7,
// else one for each port (port/src/platform/cont.c, PORT_LIVE_PADS).
std::string pad_message(const std::vector<std::uint32_t> &words) {
    std::string message(1 + 4 * words.size(), '\1');
    for (std::size_t w = 0; w < words.size(); w++)
        for (int i = 0; i < 4; i++) message[1 + 4 * w + std::size_t(i)] = char(words[w] >> (8 * i));
    return message;
}

// Command 3 (version 6 and later): the words of the read (pad_words), after the recorded device changes until the
// game's next read (play pad_command).
std::string pad_message(const std::vector<std::uint32_t> &words, const std::vector<std::uint32_t> &changes) {
    std::string message(1, '\3');
    const auto add = [&message](std::uint32_t value, int bytes) {
        for (int i = 0; i < bytes; i++) message += char(value >> (8 * i));
    };
    add(std::uint32_t(changes.size()), 2);
    for (std::uint32_t ordinal : changes) add(ordinal, 4);
    for (std::uint32_t word : words) add(word, 4);
    return message;
}

namespace {

std::uint32_t pad_word(const N64Pad &pad) {
    return std::uint32_t(pad.buttons) << 16 | std::uint32_t(pad.x & 255) << 8 | std::uint32_t(pad.y & 255);
}

}  // namespace

// The words of a read with port 1's word and the pads of ports 2 to 4 (none in a movie before version 7). sticks gets the
// look sticks of ports 2 to 4 (launcher/look.h).
std::vector<std::uint32_t> port_words(std::uint32_t port1, PadPorts *ports, int version, look::Sticks &sticks) {
    std::vector<std::uint32_t> words{port1};
    if (version < movie::PORTS_VERSION) return words;
    std::array<std::optional<N64Pad>, PadPorts::PORTS - 1> more;
    if (ports) more = ports->read();
    for (std::size_t i = 0; i < more.size(); i++) {
        words.push_back(more[i] ? pad_word(*more[i]) : ABSENT_WORD);
        sticks[i + 1] = more[i] ? more[i]->look : look::Stick();
    }
    return words;
}

// play nonneutral: a sample with a button or a stick away from the center on any port.
bool nonneutral(const Value &sample, int version) {
    for (const auto &pad : movie::sample_ports(sample, version))
        if (pad && (pad->buttons || pad->x || pad->y)) return true;
    return false;
}

namespace {

// The movie's sample of a read's words (play unpack_reads and word_pad).
Value sample_of_words(const std::vector<std::uint32_t> &words, int version, const Value &looked = Value(nullptr)) {
    movie::Ports ports;
    for (std::size_t i = 0; i < words.size() && i < ports.size(); i++) {
        if (words[i] == ABSENT_WORD) continue;
        ports[i] = movie::Pad{std::int64_t(words[i] >> 16), std::int64_t(std::int8_t(words[i] >> 8 & 255)),
                              std::int64_t(std::int8_t(words[i] & 255))};
    }
    return movie::sample_value(ports, version, looked);
}

}  // namespace

// The last steps of the words of a read, after the menu's held buttons (free_words): the keyboard adds to port 1
// (launcher/keyboard.h), and C left and C right get their side where they turn a camera (look::finish). Returns the look
// input of these words. looking: the modern controls of the session, or null. percent: the speeds of the menu, or of the
// start.
look::Look look_input(look::Sticks sticks, std::vector<std::uint32_t> &words, MenuControl *menu, unsigned turns, bool invert,
                      const look::Start *looking, const look::Percent &percent, look::Away &away) {
    look::Look input;
    sticks[0].c &= words[0] >> 16;  // here still without the keyboard
    std::uint16_t keys = 0;
    if (menu) {
        words[0] = menu->keyboard().combine(words[0]);
        if (menu->keyboard().joined()) keys = menu->keyboard().pad().buttons;
    }
    look::finish(sticks, words, keys, turns, invert, looking && looking->features & look::CAMERA, away);
    input.sticks = sticks;
    input.percent = menu && menu->settings() ? menu->look_percent() : percent;
    return input;
}

Launcher::Movie Launcher::movie_play(proc::Channel &channel, Render &renderer, Xbox &xbox, PadPorts *ports,
                                     const Value *replay, movie::RecordJournal *journal,
                                     bool play_on_after_disconnect, const std::function<void()> &recording_ended,
                                     MenuControl *menu, Motors *motors, bool device, const look::Start *looking) {
    // With `device` (version 6 and later), the game also reports its device changes, which go to the journal and to
    // the movie as [read, ordinal] pairs. A replay gives the game the recorded changes and compares the reported ones.
    channel.setTimeout(graces_.poll);
    // With `looking` (version 8), the game takes the look input of each read after its words, and it reports before each
    // state the mouse movement that it used and its camera.
    const int version = replay ? int(replay->find("version")->as_int()) : looking ? movie::LOOK_VERSION
                                                                                  : movie::CURRENT_VERSION;
    std::map<std::int64_t, std::vector<std::uint32_t>> recorded;
    const bool replay_device = replay && device;
    if (replay_device)
        for (const Value &pair : replay->find("device")->as_array())
            recorded[pair.as_array()[0].as_int()].push_back(std::uint32_t(pair.as_array()[1].as_int()));
    const auto recorded_at = [&recorded](std::int64_t read) {
        const auto found = recorded.find(read);
        return found == recorded.end() ? std::vector<std::uint32_t>() : found->second;
    };
    Array device_pairs;
    struct Read {
        Value state;
        std::vector<std::uint32_t> words;  // the live words of the read, as the game got them
        Value look;                        // the look input in the movie's form (look::entry)
    };
    std::vector<Read> confirmed;
    // The look input of the last read, and the speeds that the game has. settings: this read changed them.
    look::Look looked;
    look::Percent percent = looking ? looking->percent : look::Percent{};
    bool settings_changed = false;
    // Every read ends here: the message with the words, and the look input after it.
    const auto send = [&](std::string message, const look::Look &input) {
        if (looking) message += look::record(input, !replay);
        signals::pad([&] {
            if (!channel.sendAll(message)) broken_pipe();
        });
    };
    long long n = 0;  // confirmed reads
    std::optional<Value> pad;  // the last confirmed sample
    std::optional<ReconnectingPad> free;  // the controller of unrecorded play after a disconnection
    const auto report = [](const std::string &line) { say(line); };
    // Camera inversion acts on the word that the game gets, so the movie stores it as the game read it.
    bool invert = !replay && camera_inverted();
    // The menu changes it at once, in the play of camera_play only.
    const bool live_camera = !replay && menu && camera_play();
    // It acts on the word of each port that answers and whose camera turns now (look_input).
    const bool asks_turns = !replay && camera_play();
    unsigned turns = 0;
    look::Away away;  // look::finish
    const auto last_step = [&](const look::Sticks &sticks, std::vector<std::uint32_t> &words) {
        if (live_camera && menu->camera()) invert = *menu->camera();
        return look_input(sticks, words, menu, turns, invert, looking, percent, away);
    };
    // The menu in the game's own window also opens during an automatic recording. The movie has no sample for the
    // pause, so a replay goes on without it. With --record, Escape ends the recording.
    const bool pausable = menu && menu->settings() && play_on_after_disconnect;
    // stop_requested: only a recording has one (recording_interrupts).
    std::function<bool()> stop_requested;
    if (journal) stop_requested = [] { return proc::Interrupts::stopRequested(); };
    // A controller in port 2, 3 or 4: the message of a disconnection of port 1 names its port.
    const std::function<bool()> other_ports = [ports] { return ports && (ports->mask() & ~1u) != 0; };
    // The controller of port 1 in a recording that starts without one: with the modern controls, the keyboard and the
    // mouse play, a controller can join and leave, and the recording goes on.
    std::optional<ReconnectingPad> joining;
    const auto port1_pad = [&](std::optional<ReconnectingPad> &source) {
        source.emplace(xbox, report);
        source->others = other_ports;
        source->absent = !xbox.handle();
    };
    // The recording ends, and free play goes on with the controllers as they are.
    const auto play_free = [&] {
        if (recording_ended) recording_ended();
        port1_pad(free);
    };
    if (play_on_after_disconnect && !xbox.handle()) {
        if (looking && !replay)
            port1_pad(joining);
        else
            play_free();
    }
    // A step of the journal. In ordinary play its write error (a full disk) ends only the recording: the journal
    // closes and gets no step after that, because each one throws the error again. Its rows stay for --recover.
    bool journal_failed = false;
    const auto journal_step = [&](const std::function<void()> &step) {
        if (!journal || journal_failed) return;
        try {
            step();
        } catch (const FileError &error) {
            if (!plays_on()) throw;
            journal_failed = true;
            recording_over(*journal);
            recording_failed(*journal, error, true);
            if (menu) menu->game_updates = !menu->settings();
            if (!free) play_free();
        }
    };
    // Every confirmed pad is in the journal when the recording ends, also from the open menu.
    const auto flush = [&] { journal_step([&] { journal->flush(); }); };
    // Controller 1 left during an automatic recording: the recording ends at the confirmed reads, and free play goes on.
    const auto end_recording = [&] {
        flush();
        if (journal) recording_over(*journal);
        const bool others = ports && (ports->mask() & ~1u);
        say("Controller 1 disconnected. " +
            (journal_failed ? "" : "The recording ends at " + std::to_string(n) + " confirmed reads. ") +
            "Play goes on without a recording, and the game reads no controller " + (others ? "in port 1 " : "") +
            "until one attaches again.");
        if (!free) play_free();
        xbox.close();
        free->absent = true;
        if (menu) menu->game_updates = false;  // also if the flush above failed
    };
    // The open menu keeps port 1 (MenuControl::wait). A recording ends as at a read, and free play's pad then takes
    // the controller that comes back, so that the menu has its buttons again.
    const std::function<void()> keep_port1 = [&] {
        away = {};
        if (free)
            free->poll();
        else if (joining)
            joining->poll();
        else if (play_on_after_disconnect && xbox.handle() && !xbox.api().attached(xbox.handle()))
            end_recording();
    };
    const auto finish = [&](std::optional<Value> endpoint, std::string final) {
        Movie result;
        for (const auto &read : confirmed) {
            result.states.push_back(read.state);
            result.samples.push_back(sample_of_words(read.words, version, read.look));
        }
        result.endpoint = std::move(endpoint);
        result.final = std::move(final);
        result.device = device_pairs;
        return result;
    };
    const Array *replay_samples = replay ? &replay->find("samples")->as_array() : nullptr;
    const Array *replay_states = replay ? &replay->find("states")->as_array() : nullptr;
    long long reads = 0;
    for (;;) {
        double start = proc::monotonic();
        std::optional<look::Report> report_of_look;
        if (looking) {
            report_of_look = look::report(receive(channel, look::REPORT_SIZE, renderer));
            // The game took the mouse movement at the read itself, so the sample gets it now.
            if (!replay && !free && !confirmed.empty()) {
                looked.mouse = report_of_look->mouse;
                confirmed.back().look = look::entry(looked, settings_changed);
                pad = sample_of_words(confirmed.back().words, version, confirmed.back().look);
            }
        }
        // The cameras that turn come first, then the motors with paks (port/src/platform/cont.c). A replay's Motors rumbles
        // nothing.
        if (asks_turns) turns = camera_turns(receive(channel, 1, renderer)[0]);
        if (motors) motors->apply(static_cast<std::uint8_t>(receive(channel, 1, renderer)[0]));
        const std::string raw = receive(channel, movie::GAME_STATE_SIZE, renderer);
        if (reads) stall(start, "game-state-wait", STATE_STALL_SECONDS);  // the first state comes after the boot
        stall_field();
        Value state = movie::state_from_game(reinterpret_cast<const unsigned char *>(raw.data()));
        if (report_of_look) state.set("view", report_of_look->view);
        std::vector<std::uint32_t> changes;  // receive_changes in play
        if (device) {
            // The game writes the changes with the state in one write, so at the first read they come at once, or
            // the game program is older than version 6 (play OLD_GAME).
            const std::string head = receive(channel, 2, renderer, false, reads ? nullptr : OLD_GAME);
            const std::size_t count = std::size_t(std::uint8_t(head[0])) | std::size_t(std::uint8_t(head[1])) << 8;
            if (count > movie::DEVICE_CHANGES_MAX) throw ValueError("the game sent too many device changes");
            const std::string body = count ? receive(channel, 4 * count, renderer) : std::string();
            for (std::size_t i = 0; i < count; i++) {
                std::uint32_t ordinal = 0;
                for (int b = 0; b < 4; b++) ordinal |= std::uint32_t(std::uint8_t(body[4 * i + b])) << (8 * b);
                changes.push_back(ordinal);
            }
            if (!free)
                for (std::uint32_t ordinal : changes) device_pairs.push_back(Value(Array{n, ordinal}));
        }
        if (journal && !free) {
            start = proc::monotonic();
            journal_step([&] { journal->boundary(state, pad, changes); });
            stall(start, "journal-write");
            if (n == 0) signals::test_step("first-boundary");
        }
        // The game's answer to the last pad: it sent the blocks of its save for that pad before this state, and the
        // boundary's row is queued. The signal thread may stop play from here on.
        signals::answered();
        if (n == 20 && !free) signals::test_step("answer");  // after the settings blocks 0 to 3 of the fake game
        std::optional<proc::Status> closed = renderer.poll();
        if (closed && *closed) throw GameEnded("presenter failed with status " + std::to_string(*closed));
        // The game waits for a command here. Escape ends an active recording through the window, or opens the menu.
        if (!closed && menu && (replay || free || pausable)) {
            start = proc::monotonic();
            if (!(replay ? menu->wait(nullptr, stop_requested) : menu->wait(&xbox, stop_requested, keep_port1)))
                closed = 0;
            // The open menu pauses the game, which then waits for its pad (the game's pad-exchange line).
            stall(start, "menu");
        } else if (!closed && menu) {
            menu->drain();  // N64 mode records without a pause: its window still sends the keys
        }
        if (replay && closed && n < static_cast<long long>(replay_samples->size()))
            throw ValueError("replay interrupted after " + std::to_string(n) + " samples");
        const bool stop = n > 0 || free ? proc::Interrupts::stopRequested() && journal : false;
        if (closed || (replay && n == static_cast<long long>(replay_samples->size())) ||
            (args_.stopAfterPads && n == *args_.stopAfterPads) || stop) {
            if (!n && !free) throw WindowClosed("movie closed before the first game input");
            // The recording ends: every confirmed pad is in the journal before the game closes.
            flush();
            if (journal && !free) recording_over(*journal);
            std::string final = close_movie(channel, renderer);
            if (free) return finish(std::nullopt, std::move(final));
            Value endpoint(Object{{"pad_count", n}, {"state", state}});
            if (replay) {
                if (!json::equal(endpoint, *replay->find("endpoint")))
                    throw ValueError("native replay differs at endpoint " + repr(endpoint));
                if (report_of_look && report_of_look->mouse != looked.mouse)
                    throw ValueError("native replay differs at the endpoint's mouse movement");
                if (replay_device && changes != recorded_at(n))
                    throw ValueError("native replay differs at the endpoint's device changes " + changes_repr(changes));
                if (const Value *digest = replay->find("final_sha256"))
                    if (sha256_hex(final) != digest->as_string())
                        throw ValueError("native replay differs at the final EEPROM");
            }
            return finish(std::move(endpoint), std::move(final));
        }
        if (free) {
            start = proc::monotonic();
            look::Sticks sticks;
            const std::uint32_t port1 = free->word();
            sticks[0] = free->look;
            std::vector<std::uint32_t> words = port_words(port1, ports, version, sticks);
            if (menu && free->absent) menu->game_updates = false;  // as after a recording that controller 1 ended
            stall(start, "controller-sample");
            if (menu) menu->free_words(words);
            const look::Look input = last_step(sticks, words);
            start = proc::monotonic();
            send(pad_message(words), input);
            stall(start, "pad-send");
            reads++;
            continue;
        }
        std::vector<std::uint32_t> words;
        look::Sticks sticks;
        if (replay) {
            std::optional<std::string> mismatch;
            if (!json::equal(state, (*replay_states)[std::size_t(n)]))
                mismatch = "native state differs before pad " + std::to_string(n + 1) + ": " + repr(state);
            else if (replay_device && changes != recorded_at(n))
                mismatch = "native device changes differ before pad " + std::to_string(n + 1) + ": " +
                           changes_repr(changes);
            // What the game took at the read before, also where it does not turn the view with it.
            else if (report_of_look && report_of_look->mouse != looked.mouse)
                mismatch = "native mouse movement differs before pad " + std::to_string(n + 1) + ": [" +
                           std::to_string(report_of_look->mouse[0]) + ", " +
                           std::to_string(report_of_look->mouse[1]) + "]";
            if (platform_.controllerRemoved()) {
                if (mismatch) say(*mismatch);
                say("Controller disconnected. The native replay ends after " + std::to_string(n) + " confirmed reads.");
                return finish(std::nullopt, close_movie(channel, renderer));
            }
            if (mismatch) throw ValueError(*mismatch);
            const Value &sample = (*replay_samples)[std::size_t(n)];
            words = movie::pad_words(sample, version);
            if (looking) {
                const Value &recorded_look = sample.as_array().back();
                looked = look::look_of(recorded_look, percent);
                settings_changed = !recorded_look.is_null() && looked.percent != percent;
                percent = looked.percent;
            }
        } else {
            try {
                start = proc::monotonic();
                std::uint32_t port1;
                if (joining) {
                    port1 = joining->word();
                    sticks[0] = joining->look;
                } else {
                    const N64Pad sampled = xbox.sample();
                    port1 = pad_word(sampled);
                    sticks[0] = sampled.look;
                }
                // Ports 2 to 4 read the state of the same update.
                words = port_words(port1, ports, version, sticks);
                // The movie gets the pads that the game gets, without a button still held since the menu.
                if (pausable) menu->free_words(words);
                const look::Look input = last_step(sticks, words);
                stall(start, "controller-sample");
                if (looking) {
                    looked = input;
                    settings_changed = looked.percent != percent;
                    percent = looked.percent;
                }
            } catch (const ControllerDisconnected &) {
                // A native movie has no field for an unplugged controller. End at the confirmed reads.
                flush();
                if (!play_on_after_disconnect) {
                    say("Controller 1 disconnected. Recording interrupted after " + std::to_string(n) +
                        " confirmed reads.");
                    return finish(std::nullopt, close_movie(channel, renderer));
                }
                end_recording();
                sticks = {};
                std::vector<std::uint32_t> absent = port_words(ABSENT_WORD, ports, version, sticks);
                if (menu) menu->free_words(absent);  // ports 2 to 4 as at any read
                const look::Look input = last_step(sticks, absent);  // a joined keyboard plays on
                send(pad_message(absent), input);
                reads++;
                continue;
            }
        }
        reads++;
        start = proc::monotonic();
        send(replay_device ? pad_message(words, recorded_at(n + 1)) : pad_message(words), looked);
        if (n == 20) signals::test_step("pad-sent");  // the game did not answer this pad yet
        stall(start, "pad-send");
        const Value entry = looking ? look::entry(looked, settings_changed) : Value(nullptr);
        pad = sample_of_words(words, version, entry);
        confirmed.push_back({state, std::move(words), entry});
        n++;
    }
}

}  // namespace launcher::play
