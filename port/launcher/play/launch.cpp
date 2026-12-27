// The start and the end of the game and its helpers.
#include "launcher_impl.h"

#include "presenter_status.h"  // port/front

namespace launcher::play {

// --- launch ---

int Launcher::launch(const fs::path *directory, const movie::Parent &parent_digest, const Value *replay,
                     const std::string &seed, Xbox &xbox, movie::RecordJournal *journal,
                     std::optional<std::vector<std::string>> render, bool recovering, save::PlayerSave *save) {
    std::optional<proc::Child> game, renderer_child, audio;
    std::optional<proc::PlayWindow> window;
    movie::View view;
    Render renderer;
    std::vector<proc::Channel> title_channels;    // closed at the end, before the game is stopped
    std::vector<proc::ChannelPair> title_pairs;
    proc::Channel menu_view, menu_audio;           // the menu channels of the window and the sound helper, closed last
    std::optional<SavedSettings> saved_settings;
    std::optional<proc::ChannelPair> mix_pair;  // the volume channel: ordinary play only
    std::optional<MixChannel> mix;
    std::optional<packs::Converter> converter;  // of .htc texture packs, while the game runs
    std::optional<MenuControl> menu;
    std::optional<proc::ChannelPair> ready;
    proc::Channel quit_pipe;
    std::vector<proc::Native> quit_handles;
    std::optional<proc::StartingImage> windows_image;  // the lock of start.eep (Windows)
#ifndef _WIN32
    fs::path stalls;  // stalls.log: Linux recordings only
#endif
    std::optional<proc::Channel> writer_title;
    proc::Channel view_parent;
    const bool default_record = args_.defaultRecord;

    // Ports 2 to 4. A replay reads no controller.
    std::optional<PadPorts> ports;
    if (!replay) ports.emplace(xbox, [](const std::string &line) { say(line); });
    // The version whose behavior the game gets, and the game's boot mask with it (version 7).
    int version = replay ? int(replay->find("version")->as_int()) : movie::CURRENT_VERSION;
    // The modern controls (launcher/look.h): only in the RT64 game, in play that takes the player's controls, or as the
    // replayed movie has them.
    std::optional<look::Start> looking;
    if (replay && version >= movie::LOOK_VERSION) looking = look::start_of(*replay->find("look"));
    const bool ordinary = !replay && (!args_.record || default_record);
    // The saved controls of ordinary play and of play without a recording. --record, --replay and
    // --recover keep the fixed map (launcher/controls.h).
    const auto saved_controls = [&] {
        Options options;
        for (const auto &[key, value] : settings().values) options.set(key + "=" + value);
        return options;
    };
    std::int64_t boot_ports = 1;
    // The game's pak mask (version 7): in ordinary play, the ports whose controller can rumble at the start, if the
    // rumble setting is on. A replay or a recovery takes the movie's.
    std::int64_t paks = 0;
    std::optional<Motors> motors;

    auto body = [&]() -> int {
        if (ordinary && !render) {
            const Options options = saved_controls();
            const int features = (options.freeCamera ? look::CAMERA : 0) | (options.modernAiming ? look::AIM : 0);
            if (features) {
                looking = look::Start{features, lookPercent(options)};
                version = movie::LOOK_VERSION;
            }
        }
        if (!replay) {
            const bool required = args_.record && !default_record;
            if (required || !xbox.controllers().empty()) {
                try {
                    const std::string name = xbox.open(-1);
                    say("Controller 1: " + name);
                } catch (const std::invalid_argument &) {
                    if (required) throw;
                    // The last device can disappear between enumeration and open.
                    xbox.api().update();
                    if (!xbox.controllers().empty()) throw;
                }
            }
            if (!xbox.handle())
                say(default_record && looking
                        ? "No controller at startup. Play with the keyboard and the mouse, or connect a controller to join."
                        : "No controller at startup. Connect a controller to join unrecorded play.");
            // The other controllers, in the order of connection. Port 1 answers at boot in any case.
            if (xbox.handle()) ports->open_others();
            boot_ports = 1 | ports->mask();
            if (journal) journal->boot_ports = boot_ports;
        } else if (version >= movie::PORTS_VERSION) {
            boot_ports = replay->find("boot_ports")->as_int();
            paks = movie::movie_paks(*replay);
        }
        // With a modern control, the keyboard and the mouse are enough to play, so ordinary play then also records
        // without a controller.
        const bool recording = args_.record && (xbox.handle() || (default_record && looking));
        const auto say_recording = [&] {
            say("Recording this session to " + text(*directory) + ". Use --no-record to play without a recording.");
        };
        // Without a controller, only RT64 play records. So say it after the start of RT64, which can fail.
        const bool recording_with_rt64 = default_record && recording && !xbox.handle();
        if (default_record && recording && !recording_with_rt64) say_recording();
        if (args_.recordingOff) say("This session is not recorded. " + std::string(crash::RECORD_NEXT));
        std::string mode = replay ? "Replay" : "";
        if (recording) mode = "Recording";
        const proc::Environment base_env = proc::baseEnvironment(proc::Environment::current());
        const SavedValues &values = settings();
        saved_settings.emplace(values.values);  // SavedSettings(PRESENTER, args)
        // sound_muted and sound_on: ordinary play uses the saved Sound choice, also while it records by
        // default, as a mute in the helper. The game's audio path and the helper run unless an option turns them off.
        Options controls_options;
        if (ordinary) {
            controls_options = saved_controls();
            controls_ = Controls::from(controls_options);
            xbox.map = &controls_.pads[0];
            for (int port = 1; port < PadPorts::PORTS; port++) ports->maps[std::size_t(port)] = &controls_.pads[std::size_t(port)];
            // Rumble Paks. --record keeps none, as Python play has none.
            if (version >= movie::PAKS_VERSION && controls_options.rumble) paks = boot_ports & ports->rumble_mask();
            if (journal) journal->paks = paks;
        }
        if (paks) {
            // A replay reads the motors and rumbles nothing.
            motors.emplace(xbox.api(), replay ? nullptr : &*ports, xbox, replay ? 0u : unsigned(paks));
            if (!replay) say("Rumble Paks on ports mask " + std::to_string(paks) + ".");
        }
        const bool muted = !args_.audio && !args_.fast && ordinary &&
                           values.get("audio.enabled") == std::optional<std::string>("false");
        if (!args_.audio) args_.audio = !args_.fast;
        // The game's audio path (the mixer and the AI length) changes the game. A version 6 or 7 movie records it, and its
        // replay has it as recorded: with the mixer and without sound for --fast, and without sound for a recording
        // without it. Older movies replay with the path of the sound choice, as before. A muted session keeps the
        // path, so its movie records it on.
        const bool audio_path =
            replay && version >= movie::AUDIO_VERSION ? replay->find("audio")->as_bool() : *args_.audio;
        args_.audio = *args_.audio && audio_path;
        const bool device = directory && version >= movie::AUDIO_VERSION;
        if (journal) journal->audio = audio_path;
        const bool windowed = args_.window || values.get("video.fullscreen") == std::optional<std::string>("false");
        proc::Environment render_env = base_env;
        render_env.set("CONKER_PLAY_MODE", mode);
        render_env.set("CONKER_FULLSCREEN", windowed ? "0" : "1");
        // The monitor of the last play: both windows read and write this file. An automatic run, a replay
        // and --record open as before and change nothing.
        if (ordinary && !automatic() && platform_.keepsMonitor()) {
            try {
                render_env.set("CONKER_MONITOR_FILE", paths::text(paths::monitor()));
            } catch (const PathError &error) {
                say(error.what());
            }
        }
        if (args_.trace) render_env.set("CONKER_LIVE_TRACE", "1");
        // Without the helper, Sound waits for the next start.
        if (!*args_.audio) render_env.set("CONKER_NEXT_START", "audio.enabled");
        // The Music, Effects and Speech volumes (the shadow mix, ADR 0022): ordinary play only. A replay, a recovery,
        // --record and a run with --frames never get their channel, so the game plays its own mix there.
        const bool mixes = *args_.audio && ordinary && !(args_.frames && *args_.frames);
        // N64 mode shows the values that run, and its file keeps its own. RT64 play gets them over the menu channel.
        const std::string running = runningText(
            running_values(*args_.audio ? std::optional<bool>(!muted) : std::nullopt, mixes));
        if (!running.empty()) render_env.set("CONKER_RUNNING_VALUES", running);
        // The recording parent handles terminal Ctrl+C. Each child must survive to export the next game boundary.
        const bool group = bool(args_.record);
        std::vector<proc::Native> title_fds;
        std::function<void()> recording_ended;
        if (directory && default_record && recording) {
            // EOF tells the presenter that play continues without the automatic recording.
            title_pairs.push_back(proc::socketPair());
            proc::ChannelPair &title = title_pairs.back();
            title_fds.push_back(title.a.native());
            render_env.set("CONKER_RECORDING_FD", title.a.number());
            recording_ended = [&title] { title.b.close(); };
        }

        proc::ChannelPair pad = proc::socketPair();
        std::vector<proc::Channel> audio_channels;  // closed after the game started
        std::optional<proc::ChannelPair> pcm;
        std::optional<proc::StartingImage> memfd_image;
        proc::Environment env = base_env;
        env.set("PORT_LIVE_PAD_FD", pad.b.number());
        env.set("PORT_REALTIME", args_.fast ? "0" : "1");
        // The behavior of the replayed movie's version, or of a new one (native_movie.check_version).
        env.set("PORT_LIVE_MOVIE_VERSION", std::to_string(version));
        // Version 7: the boot mask, and four words in each read. An older movie replays with port 1's word alone, as
        // it was recorded (port/src/platform/cont.c).
        if (version >= movie::PORTS_VERSION) env.set("PORT_LIVE_PADS", std::to_string(boot_ports));
        // Version 7: the pak mask, only with a pak (port/src/platform/cont.c refuses 0).
        if (paks) env.set("PORT_LIVE_PAKS", std::to_string(paks));
        // The game says before each read which cameras turn, for the camera inversion. It does not learn the setting.
        if (camera_play()) env.set("PORT_LIVE_CAMERA_TURNS", "1");
        if (args_.trace) {
            env.set("PORT_LIVE_STATE", "1");
            if (WINDOWS) env.set("PORT_MEMMAP", "1");  // the addresses that the graphics driver took
        }
        if (args_.frames && *args_.frames) env.set("PORT_ORACLE_FRAMES", std::to_string(*args_.frames));
        std::vector<proc::Native> fds = {pad.b.native()};
        if (audio_path) env.set("PORT_AUDIO_MIXER", "1");
        if (*args_.audio) {
            pcm = proc::socketPair(proc::ChannelKind::Audio);
            env.set("PORT_LIVE_AUDIO_FD", pcm->b.number());
            fds.push_back(pcm->b.native());
            if (mixes) {
                mix_pair = proc::socketPair(proc::ChannelKind::Messages);
                env.set("PORT_LIVE_MIX_FD", mix_pair->b.number());
                fds.push_back(mix_pair->b.native());
                mix.emplace(mix_pair->a);
            }
        }
        if (directory) {
            proc::StartingImage image = proc::startingImage(text(*directory), seed, fds);
            env.set("PORT_LIVE_MOVIE", "1");
            env.set("PORT_LIVE_EEPROM", image.path);
            if (WINDOWS)
                windows_image = std::move(image);
            else
                memfd_image = std::move(image);
#ifndef _WIN32
            if (args_.record) {
                // The launcher, the game and the renderer write each wait of 50 ms or more into one file of the
                // recorded session. A replay or a recovery writes none.
                stalls = *directory / STALL_NAME;
                const int fd = ::open(stalls.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0666);
                if (fd < 0) {
                    try {
                        movie::os_error(errno, &stalls);
                    } catch (const FileError &error) {
                        say(std::string("No ") + STALL_NAME + ": " + error.what());
                    }
                } else {
                    gStallFd = fd;
                    {
                        std::lock_guard<std::mutex> hold(gStallHold);
                        gStallFile = fd;
                    }
                    gStallFaults = major_faults();
                    env.set("PORT_STALL_FD", std::to_string(fd));
                    fds.push_back(fd);
                }
            }
#endif
        } else {
            std::vector<proc::Channel> keep;
            quit_pipe = proc::quitChannel(env, fds, keep);
            for (auto &channel : keep) title_channels.push_back(std::move(channel));
        }
        if (save) {
            std::map<std::string, std::string> added;
            signals::test_step("connect");
            save_end_.emplace(save->connect(added));
            // The session's signal thread waits for the save's last write from now on: never for a save that is
            // half connected.
            if (session_) session_->set_save([save] { save->finishForSignal(); });
            signals::test_step("connected");
            for (const auto &[key, value] : added)
                if (key != "PORT_LIVE_EEPROM" || !env.contains(key)) env.set(key, value);
            #ifdef _WIN32
            fds.push_back(reinterpret_cast<proc::Native>(save_end_->number()));
#else
            fds.push_back(static_cast<proc::Native>(save_end_->number()));
#endif
        }
        if (!render) {
            ready = proc::socketPair();
            proc::Environment play_env = env;
            for (const auto &[key, value] : render_env.entries()) play_env.set(key, value);
            if (looking) play_env.set("PORT_LIVE_LOOK", look::environment(looking->features));
            // The aiming dot changes only the picture. It belongs to the modern aiming, in ordinary play, also while
            // it records.
            if (ordinary && looking && looking->features & look::AIM && !args_.stopAfterPads && saved_controls().aimingDot)
                play_env.set("PORT_LIVE_DOT", "1");
            // SDL reads this before initialization. Otherwise it turns the launcher's SIGTERM into another window
            // close in the same game.
            play_env.set("SDL_NO_SIGNAL_HANDLERS", "1");
            // menu_channel: the game's own window gets the menu (ADR 0022). With --record there is none, and Escape
            // ends the recording.
            const bool menu_channel = !(args_.record && !default_record);
            // The texture pack changes only the picture too. The window lists the packs of the folder.
            try {
                play_env.set("CONKER_TEXTURE_PACKS", paths::text(paths::texturePacks()));
                // A conversion takes time from the game, so an automatic run has none: its times and its result must not
                // depend on it. Without the menu, nothing would start one.
                if (menu_channel && !automatic()) {
                    converter.emplace(paths::texturePacks());
                    play_env.set("CONKER_TEXTURE_PACK_CONVERT", "1");
                }
                if (const std::string pack = chosen_texture_pack(); !pack.empty()) {
                    play_env.set("CONKER_TEXTURE_PACK", pack);
                    if (settings().get("video", "texture_pack_text_only") == "true")
                        play_env.set("CONKER_TEXTURE_PACK_TEXT_ONLY", "1");
                }
            } catch (const PathError &error) {
                say(std::string("No texture packs: ") + error.what());
            }
            // Sharper text also changes only the picture. The window makes the letters from the font of the ROM,
            // now or when the player turns the row on.
            play_env.set("CONKER_SHARP_TEXT_ROM", text(*args_.rom));
            if (settings().get("menu", "sharp_text") == "true") play_env.set("CONKER_SHARP_TEXT", "1");
            // With a modern control, the view must follow the hand as fast as it can, so play shows every refresh of the
            // display. The saved rate stays in the file. --frame-rate is a choice for this one start, so it
            // still counts, and its rows then change as always, as they do without interpolation.
            const auto chosen = chosen_graphics();
            const bool interpolates = std::find(chosen.begin(), chosen.end(), "interpolation") != chosen.end();
            const bool every_refresh = looking && interpolates && !replay && !args_.frameRate;
            if (every_refresh) play_env.set("CONKER_EVERY_REFRESH", "1");
            // Fast camera response changes only the in-between pictures, and its row is on by default. So only this
            // variable allows it: in play that a person starts, with interpolation and a modern control. A replay, --record, an
            // automatic run and N64 mode never get it. The window reads the row itself.
            if (ordinary && looking && interpolates && !automatic()) play_env.set("CONKER_FAST_CAMERA", "1");
            // Anti-aliasing and the resolution change only the picture, so a replay uses the
            // player's choice too.
            auto graphics = graphics_arguments(chosen, replay, every_refresh ? "display" : chosen_frame_rate());
            for (auto &option : chosen_antialiasing()) graphics.push_back(std::move(option));
            for (auto &option : chosen_resolution()) graphics.push_back(std::move(option));
            // Only the RT64 game gets the option. If it cannot start, N64 mode keeps the original models (fallback).
            if (args_.bestModel) {
                say("Best model: on. This session is NOT recorded, because a recording cannot carry this option yet.");
                graphics.push_back("--best-model");
            }
            std::optional<proc::ChannelPair> view_pair;
            if (menu_channel) {
                view_pair = proc::socketPair(proc::ChannelKind::Messages);
                play_env.set("CONKER_FRONT_FD", view_pair->b.number());
            }
            proc::StartOptions start;
            start.command = {text(p_.play), text(*args_.rom)};
            start.command.insert(start.command.end(), graphics.begin(), graphics.end());
            start.env = play_env;
            start.inherit = fds;
            start.inherit.insert(start.inherit.end(), title_fds.begin(), title_fds.end());
            if (view_pair) start.inherit.push_back(view_pair->b.native());
            proc::applyGroup(start, group);
            std::optional<std::string> failure;
            bool failure_os = true;
            try {
                game.emplace(proc::startVulkan(start, *ready, graces_));
                bool wide = false;
                for (std::size_t i = 2; i < start.command.size(); i++)
                    wide = wide || start.command[i].rfind("--widescreen", 0) == 0;
                if (wide) {
                    const auto [w, h] = proc::readView(ready->a, *game, graces_);
                    view = movie::wide_view(w, h);
                }
            } catch (const proc::StartError &error) {
                failure = error.what();
            } catch (const proc::OsError &error) {
                failure = path_named(error);
            } catch (const std::system_error &error) {
                failure = str(error);
            }
            if (view_pair) view_pair->b.close();
            if (failure) {
                game.reset();
                if (stored_view(replay))
                    throw ValueError("RT64 cannot start (" + *failure + "). This recording uses " +
                                     view_name(stored_view(replay)) + ", which " + NEEDS_RT64 + "." + VULKAN_HINT);
                if (looking && replay)
                    throw ValueError("RT64 cannot start (" + *failure + "). This recording uses the modern controls, "
                                     "which " + NEED_RT64 + "." + VULKAN_HINT);
                render = fallback(*failure, failure_os);
                // N64 mode has no modern controls, so its recording is one without them.
                if (looking) {
                    say(std::string("The modern controls are off in N64 mode.") +
                        (recording && !xbox.handle() ? " Without a controller, this session has no recording." : ""));
                    looking.reset();
                    version = movie::CURRENT_VERSION;
                    env.set("PORT_LIVE_MOVIE_VERSION", std::to_string(version));
                }
            } else {
                window.emplace(*game, ready->a, graces_);
                renderer.window = &*window;
                if (view_pair) view_parent = std::move(view_pair->a);
                if (replay && view != stored_view(replay))
                    throw ValueError("the game started in " + view_shape(view) + ", but this recording uses " +
                                     view_shape(stored_view(replay)));
                if (journal) journal->view = view;
                if (journal && looking) {
                    journal->version = version;
                    journal->look = *looking;
                }
                if (recording_with_rt64) say_recording();
            }
        }
        proc::Channel *stream = nullptr;
        std::optional<proc::ChannelPair> video;
        if (render) {
            report_ignored();
            video = proc::videoPipe(directory != nullptr);
            // start_renderer -> start_front: the presenter with its own menu channel. Only the child keeps its end.
            proc::ChannelPair front = proc::socketPair(proc::ChannelKind::Messages);
            proc::StartOptions shown;
            shown.command = *render;
            shown.env = render_env;
            shown.env.set("CONKER_FRONT_FD", front.b.number());
            shown.inherit = title_fds;
            shown.inherit.push_back(front.b.native());
            if (video) {
                shown.stdinMode = proc::StartOptions::Stdin::Handle;
                shown.stdinHandle = video->a.native();
            } else {
                shown.stdinMode = proc::StartOptions::Stdin::Pipe;
            }
            proc::applyGroup(shown, group);
            renderer_child.emplace(proc::Child::start(shown));
            front.b.close();
            view_parent = std::move(front.a);
            renderer.child = &*renderer_child;
            if (video) {
                stream = &video->b;
                start_drain(*renderer_child, std::move(video->a));
            } else {
                stream = &renderer_child->stdinWriter();
            }
        }
        // Both RT64 paths can fall back to software. Only the C++ presenter controls sound.
        if (*args_.audio) {
            proc::StartOptions helper;
            helper.command = p_.audioHelper;
            helper.env = base_env;
            if (muted) helper.env.set("CONKER_AUDIO_MUTED", "1");
            helper.stdinMode = proc::StartOptions::Stdin::Handle;
            helper.stdinHandle = pcm->a.native();
            if (view_parent.valid()) {
                proc::ChannelPair helper_menu = proc::socketPair(proc::ChannelKind::Messages);
                helper.env.set("CONKER_FRONT_FD", helper_menu.b.number());
                helper.inherit = {helper_menu.b.native()};
                proc::applyGroup(helper, group);
                audio.emplace(proc::Child::start(helper));
                helper_menu.b.close();
                menu_audio = std::move(helper_menu.a);
            } else {
                proc::applyGroup(helper, group);
                audio.emplace(proc::Child::start(helper));
            }
        }
        if (view_parent.valid()) {
            menu_view = std::move(view_parent);
            std::string volume = volume_ ? std::to_string(*volume_) : "None";
            if (!render) {
                const std::string *saved = saved_settings->get("audio.volume");
                volume = saved ? *saved : "100";
            } else if (menu_audio.valid() && !volume_) {
                // RT64 fell back to the C++ presenter. Only now do we need its volume.
                volume = std::to_string(preferences());
            }
            MenuRenderer view{[&renderer] { return renderer.poll(); },
                              [&renderer](double timeout) { return renderer.wait(timeout); }};
            auto running = running_values(audio ? std::optional<bool>(!muted) : std::nullopt, mixes);
            // The window shows the pack of --texture-pack. The file keeps its own.
            if (args_.texturePack) running.emplace_back("video.texture_pack", *args_.texturePack);
            menu.emplace(menu_view, menu_audio.valid() ? &menu_audio : nullptr, std::move(view), replay != nullptr,
                         volume, render ? nullptr : &*saved_settings, platform_, ports ? &*ports : nullptr,
                         mix ? &*mix : nullptr, running);
            if (ordinary) menu->use_controls(&controls_, controls_options);
            if (motors) menu->opened = [&motors] { motors->stop(); };
            if (converter && !render) {  // N64 mode uses no pack.
                const std::string pack = chosen_texture_pack();
                packs::clearUnfinished(paths::texturePacks(), pack);
                converter->choose(pack);
                menu->packChosen = [&converter](const std::string &name) { converter->choose(name); };
            }
        }
        if (render) {
            env.set("PORT_PICTURE", "1");
            env.set("PORT_LIVE_VIDEO_FD", stream->number());
            proc::StartOptions started;
            started.command = {text(p_.native), text(*args_.rom)};
            started.env = env;
            started.inherit = fds;
            started.inherit.push_back(stream->native());
            proc::applyGroup(started, group);
            try {
                game.emplace(proc::Child::start(started));
            } catch (const proc::OsError &error) {
                throw proc::OsError(error.code().value(), path_named(error));
            }
            stream->close();
        }
        memfd_image.reset();
        pcm.reset();
        pad.b.close();
        if (mix) {
            mix_pair->b.close();  // only the game keeps its end: the game sees the launcher's end close
            mix->send(saved_settings->values);  // the saved volumes, if one is not 100
        }

        long long polls = 0, pressed = 0;
        std::optional<ReconnectingPad> source;
        bool invert = !directory && camera_inverted();
        if (!directory) {
            source.emplace(xbox, [](const std::string &line) { say(line); });
            source->absent = !xbox.handle();
            source->others = [&ports] { return ports && (ports->mask() & ~1u) != 0; };
        }
        Movie movie;
        // N64 mode without its recording has the menu. While it is closed, it takes the pad of the game's own update, so
        // that the game gets the same words as with the recording.
        if (menu && !ending_.unrecorded.empty()) menu->game_updates = !menu->settings();
        if (directory) {
            movie = movie_play(pad.a, renderer, xbox, ports ? &*ports : nullptr, replay, journal, default_record,
                               recording_ended, menu ? &*menu : nullptr, motors ? &*motors : nullptr, device,
                               looking ? &*looking : nullptr);
            polls = static_cast<long long>(movie.samples.size());
            for (const auto &sample : movie.samples) pressed += nonneutral(sample, version);
        }
        pad.a.setTimeout(graces_.poll);
        bool menu_closed = false;
        look::Away away;  // look::finish
        // The cameras that turn, then with paks the game's motor byte, come before its request (port/src/platform/cont.c).
        const std::size_t asked = motors ? 3 : 2;
        std::string message;
        while (!directory && !renderer.poll()) {
            if (audio && audio->poll()) {
                say("Native audio helper exited with status " + std::to_string(*audio->returncode()));
                audio.reset();
            }
            std::string got;
            try {
                got = pad.a.recv(asked - message.size());
            } catch (const proc::ChannelTimeout &) {
                continue;
            } catch (const proc::ConnectionReset &) {
                break;
            }
            if (got.empty()) break;
            message += got;
            const unsigned turns = camera_turns(message[0]);  // an old game program sends too few bytes
            if (message.size() < asked) continue;
            if (motors) motors->apply(static_cast<std::uint8_t>(message[1]));
            const std::string request = message.substr(asked - 1);
            message.clear();
            if (request != "\x01") throw ValueError("unexpected native poll");
            signals::answered();  // the game asks for the next pad: it sent the blocks of its save for the last one
            const auto keep_port1 = [&] {  // while the menu is open
                away = {};
                source->poll();
            };
            if (menu && !menu->wait(&xbox, {}, keep_port1)) {
                menu_closed = true;
                break;
            }
            look::Sticks sticks;
            const std::uint32_t port1 = source->word();
            sticks[0] = source->look;
            std::vector<std::uint32_t> words = port_words(port1, &*ports, version, sticks);
            if (menu && source->absent) menu->game_updates = false;
            if (menu) menu->free_words(words);
            // Camera inversion acts on each port's word, after the keyboard (look_input). The menu changes it
            // at once.
            if (menu && menu->camera()) invert = *menu->camera();
            const look::Look input = look_input(sticks, words, menu ? &*menu : nullptr, turns, invert, looking ? &*looking : nullptr,
                                                looking ? looking->percent : look::Percent{}, away);
            bool any = false;
            for (const std::uint32_t word : words) any = any || (word != 0 && word != ABSENT_WORD);
            pressed += any;
            std::string bytes = pad_message(words).substr(1);
            if (looking) bytes += look::record(input, true);
            bool sent = true;
            signals::pad([&] { sent = pad.a.sendAll(bytes); });
            if (!sent) break;
            polls++;
        }
        if (motors) motors->stop();
        const bool window_closed = !directory && (menu_closed || renderer.poll()) && !game->poll();
        if (window_closed) proc::stop(&*game, quit_pipe.valid() ? &quit_pipe : nullptr, graces_);
        pad.a.close();

        say("Native controller polls=" + std::to_string(polls) + " nonneutral=" + std::to_string(pressed));
        if (directory && movie.endpoint) {
            // The whole final EEPROM is here. Keep the session even if the game fails from here on.
            if (args_.record) {
                try {
                    // The movie of ordinary play leaves the last free space to the save, whose last write can still
                    // come. The journal has all of the recording, in more bytes than the movie needs.
                    if (const auto left = plays_on() ? movie::free_space(*directory) : std::nullopt) {
                        std::error_code none;
                        const auto size = fs::file_size(*directory / movie::JOURNAL_NAME, none);
                        if (!none && *left < size + movie::SAVE_RESERVE) movie::os_error(ENOSPC);
                    }
                    movie::save_session(*directory, parent_digest, movie.samples, movie.states, *movie.endpoint,
                                        movie.final, seed, view, version, audio_path, movie.device, boot_ports, paks,
                                        looking.value_or(look::Start()));
                    say("Recorded " + std::to_string(polls) + " samples to " + text(*directory / "native-movie.json"));
                } catch (const FileError &error) {
                    if (!plays_on()) throw;
                    say(std::string("The recording cannot be finished: ") + error.what() + ".");
                    unrecorded("The recording of this session is not complete", error, false);
                    std::error_code none;
                    fs::remove(*directory / ".native-movie.tmp", none);  // its space is for the save
                }
            } else if (recovering) {
                const Value receipt = movie::recovery_receipt(*replay, polls);
                write_bytes(*directory / "recovery.json", json::canonical(receipt));
                const Value *parent = replay->find("parent_movie_sha256");
                movie::Parent recovered_parent;
                if (parent && !parent->is_null()) recovered_parent = parent->as_string();
                const bool recorded_audio = replay->contains("audio") && replay->find("audio")->as_bool();
                movie::save_session(*directory, recovered_parent, movie.samples, movie.states, *movie.endpoint,
                                    movie.final, seed, view, version, recorded_audio, movie.device, boot_ports,
                                    paks, looking.value_or(look::Start()));
                say("Recovered " + std::to_string(polls) + " pads and exported the replay's EEPROM to " +
                    text(*directory));
            }
        }
        proc::Status game_status;
        try {
            game_status = proc::gameStatus(game->wait(graces_.gameEnd), window_closed);
        } catch (const proc::TimeoutExpired &) {
            throw ValueError(std::string("The game did not end") + (directory ? " after its final save" : "") +
                             ". The launcher stopped it.");
        }
        proc::Status render_status = game_status;
        if (render) {
            try {
                render_status = renderer_child->wait(graces_.presenterEnd);
            } catch (const proc::TimeoutExpired &) {
                throw ValueError("The presenter did not end after the game. The launcher stopped it.");
            }
        }
        if (render_status) {
            // RT64 signaled that it started. The software presenter sends no such signal.
            const std::string hint = *args_.renderer == "rt64" ? "" : " Check SDL video driver availability.";
            say(*args_.renderer + " presenter exited with status " + std::to_string(render_status) + "." + hint);
            game_ended(renderer.window, renderer.child, *game);
            return 1;
        }
        if (directory && game_status)
            throw GameEnded("game exited with status " + std::to_string(game_status) + " at movie close");
        if (directory && !movie.endpoint) return default_record ? 0 : 1;  // only automatic recording goes on
        if (replay && !recovering) {
            movie::verified_image(*directory / "start.eep", replay->find("seed_sha256")->as_string());
            say("Replay matched all " + std::to_string(polls) + " samples, endpoint and final EEPROM");
        }
        if (!proc::successful(game_status)) {
            say("Native game exited with status " + std::to_string(game_status));
            game_ended(renderer.window, renderer.child, *game);
            return 1;
        }
        return 0;
    };

    std::exception_ptr error;
    int status = 1;
    try {
        status = body();
    } catch (const std::exception &failure) {
        error = std::current_exception();
        if (is_os_error(failure) || is_value_error(failure)) {
            ending_.error = str(failure);
            ending_.errorObject = error;
            ending_.errorIsOs = is_os_error(failure);
            ending_.closed = dynamic_cast<const WindowClosed *>(&failure) != nullptr;
            if (window) window->listen();  // a game that hangs at its end can have sent a reason
            if (game && (window || renderer_child) &&
                (is_game_ended(failure) || is_connection_error(failure) || (window && !window->reason().empty()) ||
                 (renderer_child && renderer_child->poll().value_or(0))))
                game_ended(window ? &*window : nullptr, renderer_child ? &*renderer_child : nullptr, *game);
        }
    } catch (...) {
        error = std::current_exception();
    }
    // finally
    std::exception_ptr cleanup_error;
    // The rumble stops on every path, while the controllers are still open (an error skips the stop of play's end,
    // and the lease alone would end it later).
    if (motors) {
        try {
            motors->stop();
        } catch (...) {
        }
    }
    try {
        ending_.closed = ending_.closed || (window && window->closed());
        bool ended = true;
        try {
            title_channels.clear();
            title_pairs.clear();
            quit_pipe.close();
            windows_image.reset();
            ready.reset();
        } catch (...) {
            ended = proc::stop(game ? &*game : nullptr, nullptr, graces_);
            throw;
        }
        ended = proc::stop(game ? &*game : nullptr, nullptr, graces_);
        if (renderer_child) ended = proc::stop(&*renderer_child, nullptr, graces_) && ended;
#ifndef _WIN32
        gStallFd = -1;  // run() closes the file after the journal ended
#endif
        if (!ended) {
            ending_.stuck = true;
            say(std::string(proc::NOT_ENDED) + ".");
        }
        if (audio) {
            try {
                const proc::Status audio_status = audio->wait(graces_.audioEnd);
                if (audio_status) say("Native audio helper exited with status " + std::to_string(audio_status));
            } catch (const proc::TimeoutExpired &) {
                say("Native audio helper did not exit after its stream closed");
                proc::stop(&*audio, nullptr, graces_);
            }
        }
        // front_channels.close(): the menu's finish, then its channels.
        if (menu) menu->finish();
        menu.reset();
        menu_audio.close();
        menu_view.close();
    } catch (...) {
        cleanup_error = std::current_exception();
    }
    if (cleanup_error) std::rethrow_exception(cleanup_error);
    if (error) std::rethrow_exception(error);
    return status;
}

}  // namespace launcher::play
