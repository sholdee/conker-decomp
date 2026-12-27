// The play role: port/tools/play in package mode, function by function. Each part names the Python it follows.
//
// Python's finally blocks are written as "try, keep the error, clean up, throw it again" (finally_run), so that an
// error of the cleanup replaces the first one as in Python, and PlayerSave::close() runs outside a catch block.
#include "launcher_impl.h"

namespace launcher::play {

namespace {

// --- The ROM (run's SHA-1 check) ---

std::string rom_sha1(const fs::path &rom) {
    // Path.open("rb"): an error names the file.
#ifdef _WIN32
    HANDLE file = CreateFileW(rom.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        movie::os_error(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? ENOENT
                        : error == ERROR_ACCESS_DENIED                                  ? EACCES
                                                                                        : EIO,
                        &rom);
    }
    Sha1 sha;
    std::vector<char> buffer(1 << 20);
    for (;;) {
        // hashlib.file_digest reads in a Python loop: a Ctrl+C raises between two reads.
        try {
            proc::Interrupts::check();
        } catch (...) {
            CloseHandle(file);
            throw;
        }
        DWORD count = 0;
        if (!ReadFile(file, buffer.data(), DWORD(buffer.size()), &count, nullptr)) {
            CloseHandle(file);
            movie::os_error(EIO);
        }
        if (!count) break;
        sha.update(buffer.data(), count);
    }
    CloseHandle(file);
    return sha.hexdigest();
#else
    // Python retries a call that a signal interrupts, after its handlers ran (PEP 475): Ctrl+C raises there.
    int fd;
    while ((fd = ::open(rom.c_str(), O_RDONLY | O_CLOEXEC)) < 0 && errno == EINTR) proc::Interrupts::check();
    if (fd < 0) movie::os_error(errno, &rom);
    struct stat info {};
    if (fstat(fd, &info) == 0 && S_ISDIR(info.st_mode)) {
        ::close(fd);
        movie::os_error(EISDIR, &rom);
    }
    Sha1 sha;
    std::vector<char> buffer(1 << 20);
    for (;;) {
        // hashlib.file_digest reads in a Python loop: a Ctrl+C raises between two reads.
        try {
            proc::Interrupts::check();
        } catch (...) {
            ::close(fd);
            throw;
        }
        const ssize_t count = ::read(fd, buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) {
            const int error = errno;
            ::close(fd);
            movie::os_error(error);
        }
        if (!count) break;
        sha.update(buffer.data(), std::size_t(count));
    }
    ::close(fd);
    return sha.hexdigest();
#endif
}

}  // namespace

// --- run ---

int Launcher::run() {
    std::optional<std::vector<std::string>> render = select_renderer();
    if (!args_.rom) throw ValueError("Supply your retail US ROM with --rom FILE or CONKER_ROM");
    proc::prepareEnvironment();
    std::optional<Value> replay;
    const std::optional<fs::path> recovery_source = args_.recover;
    std::optional<fs::path> directory = args_.record;
    movie::Parent parent_digest;
    std::string seed;
    if (args_.replay) {
        const bool folder = is_dir(*args_.replay);
        directory = folder ? *args_.replay : args_.replay->parent_path();
        if (directory->empty()) directory = ".";
        if (!folder && args_.replay->filename() != "native-movie.json")
            throw ValueError("select the native-movie.json from the recorded session");
        replay = movie::load_session(*directory);
        seed = movie::verified_image(*directory / "start.eep", replay->find("seed_sha256")->as_string());
    } else if (recovery_source) {
        directory = args_.out;
        const fs::path out = save::resolve(*directory), source = save::resolve(*recovery_source);
        // Path.is_relative_to: out is source or lies below it.
        auto o = out.begin(), s = source.begin();
        for (; s != source.end() && o != out.end() && *o == *s; ++o, ++s) {
        }
        if (s == source.end()) throw ValueError("choose a new output directory outside the partial session");
        replay = movie::load_prefix(*recovery_source);
        seed = movie::verified_image(*recovery_source / "start.eep", replay->find("seed_sha256")->as_string());
        const fs::path journal_path = *recovery_source / movie::JOURNAL_NAME;
        say("Replaying " + std::to_string(replay->find("samples")->as_array().size()) + " confirmed pads from " +
            text(journal_path) + " (ignored " + std::to_string(replay->find("discarded_tail_bytes")->as_int()) +
            " trailing bytes)");
    }
    // require_view
    if (stored_view(replay ? &*replay : nullptr) && render)
        throw ValueError("This recording uses " + view_name(stored_view(&*replay)) + ", which " + NEEDS_RT64 + ".");
    if (replay && replay->contains("look") && render)
        throw ValueError(std::string("This recording uses the modern controls, which ") + NEED_RT64 + ".");
    if (rom_sha1(*args_.rom) != movie::US_SHA1) throw ValueError("expected the retail US big-endian ROM");
    proc::Interrupts::check();  // a Ctrl+C at the end of the check: Python raises before the save and the session
    if (args_.record) {
        seed.assign(movie::EEPROM_SIZE, char(0xFF));  // native_movie.verified_seed(None)
        parent_digest.reset();
    }
    // The save lives as long as the launcher: report() reads its loss after run (play keeps it in args.ending).
    std::unique_ptr<save::PlayerSave> &save = save_;
    // The one owner of SIGTERM and SIGHUP for the session (launcher/session_signals.h): before the save, the journal
    // and the controllers (SDL takes SIGTERM only from the default), and it goes when run() returns, after the save
    // closed. At a signal it writes the journal's rows that wait, then the save's last write, then the signal ends the
    // launcher.
    signals::Session session;
    session_ = &session;
    struct Forget {
        signals::Session *&session;
        ~Forget() { session = nullptr; }
    } forget{session_};
    signals::test_step("start");
    if (args_.save) {
        save::Options options;
        // The tests of the steps (signal-at): the save writes only after a pause of 1 s, longer than a step's wait, or
        // at its end, so that its last write comes in the steps of the end. The step "save-rename" is in the first
        // rename of that write. save-stall: each rename waits.
        if (signals::test_step_chosen()) options.quiet = 1;
        if (signals::test_step_chosen() || signals::test_save_stall()) {
            options.fault = [](const char *call) {
                if (std::strcmp(call, "rename") == 0) {
                    signals::test_step("save-rename");
                    std::this_thread::sleep_for(std::chrono::milliseconds(signals::test_save_stall()));
                }
                return 0;
            };
        }
        options.catchSignals = false;  // the session has the signals
        save = std::make_unique<save::PlayerSave>(*args_.save, args_.ownSave, options);
        ending_.save = save.get();
        signals::test_step("save-opened");
        say("Save: " + text(save->path()));
        if (!save->notice().empty()) message_window(plain(save->notice()));
        const save::Image image = save->image();
        seed.assign(reinterpret_cast<const char *>(image.data()), image.size());
        if (seed != std::string(movie::EEPROM_SIZE, char(0xFF))) parent_digest = movie::PLAYER_SAVE;
    }
    proc::Interrupts::check();
    // Ordinary play whose recording cannot even start plays as with --no-record. No file or folder of it exists then.
    const auto no_recording = [&](const FileError &error) {
        say(std::string("No recording: ") + error.what() + ". Play goes on without a recording.");
        unrecorded("This session has no recording", error, true);
        args_.defaultRecord = false;
        args_.record.reset();
        directory.reset();
    };
    if (args_.defaultRecord) {
        try {
            // Before the first file: each one can take the block that the save needs.
            fs::path there = *args_.record;
            while (!is_dir(there) && there.has_relative_path()) there = there.parent_path();
            if (there.empty()) there = ".";
            if (const auto left = plays_on() ? movie::free_space(there) : std::nullopt; left && *left < movie::SAVE_RESERVE)
                movie::os_error(ENOSPC);
            directory = args_.record = movie::new_session(*args_.record, std::time(nullptr));
        } catch (const FileError &error) {
            if (!plays_on()) throw;
            no_recording(error);
        }
    } else if (args_.record || recovery_source) {
        movie::make_private_folder(*directory);
    }
    if (args_.record) note_session(*directory);
    if (args_.recordingOff && facts_) {  // for the window after a crash of this launcher
        known_.recordingOff = true;
        crash::write(*facts_, known_);
    }
    const Identity made = recovery_source ? folder_identity(*directory) : std::nullopt;
    std::shared_ptr<movie::RecordJournal> journal;  // shared with the signal's step, which can last longer than run()
    // The journal leaves the session's signal thread before it goes, also when an error ends run().
    struct Leave {
        signals::Session &session;
        ~Leave() { session.set_journal(nullptr); }
    } leave{session};
    std::optional<Xbox> xbox;

    std::exception_ptr error;
    int status = 1;
    try {
        // Makes a file of the recording. In ordinary play an error removes the folder, and play has no recording.
        const auto make = [&](const std::function<void()> &file) {
            try {
                file();
            } catch (const FileError &error) {
                if (!plays_on()) throw;
                journal.reset();
                std::error_code none;
                for (const char *name : {"start.eep", movie::JOURNAL_NAME}) fs::remove(*directory / name, none);
                remove_folder(*directory);
                no_recording(error);
                note_recording("none");
            }
        };
        if (args_.record || recovery_source) make([&] { write_bytes(*directory / "start.eep", seed); });
        std::optional<proc::Interrupts> recording;
        if (args_.record) {
            recording.emplace(true);  // recording_interrupts: the first Ctrl+C asks for a stop
            // A Ctrl+C during the session's folder or start.eep: Python raises it there, before the game starts.
            proc::Interrupts::check();
            make([&] {
                journal = std::make_shared<movie::RecordJournal>(*directory, parent_digest, seed);
                journal->open();
            });
            if (!journal) recording.reset();
        }
        if (journal) {
            if (plays_on()) journal->reserve = movie::SAVE_RESERVE;
            // The log gives its space back at once. A player's quota does not show in the free space: there the first
            // row that the disk refuses tells it, one that waits at the signal or the row of the game's last answer.
            // The disk can also fill up meanwhile, so the journal's step asks again after the rows. The space step does
            // not: on a slow drive the save would wait for both of its questions.
            std::function<void(double)> space;
            if (plays_on())
                space = [journal](double seconds) {
                    bool needed = space_needed(*journal);
                    if (!needed) {
                        journal->drain(seconds);
                        needed = bool(journal->error());
                    }
                    if (needed) stall_end(true);
                };
            session.set_journal(
                [journal, ordinary = plays_on()](double seconds) {
                    journal->drain(seconds);
                    if (ordinary && space_needed(*journal)) stall_end(true);
                },
                space);
            if (session.failed()) journal->write_through();
            signals::test_step("journal-opened");
        }
        std::exception_ptr inner;
        try {
            platform_.startControllers();
            signals::test_step("controllers");
            xbox.emplace(platform_.pads());
            status = launch(directory ? &*directory : nullptr, parent_digest, replay ? &*replay : nullptr, seed, *xbox,
                            journal.get(), render, recovery_source.has_value(), save.get());
        } catch (...) {
            inner = std::current_exception();
        }
        signals::answered();  // the game ended: it sends nothing more
        signals::test_step("game-ended");
        // The ExitStack of the recording: the journal closes, then the Ctrl+C handler is given back, between the
        // session's steps: the save's last write at a signal keeps its own Ctrl+C handler while it waits.
        if (journal) recording_over(*journal);
        if (journal && plays_on() && ending_.unrecorded.empty() && journal->error() &&
            !is_file(*directory / "native-movie.json")) {
            // The error came out after the last step of play, for example because the game stopped.
            try {
                std::rethrow_exception(journal->error());
            } catch (const FileError &error) {
                recording_failed(*journal, error, false);
            } catch (const std::exception &) {
            }
        }
        stall_close(released_ ? std::nullopt : directory);
        if (released_) args_.record.reset();  // as a recording that could not start
        signals::test_step("journal-closed");
        session.between_steps([&recording] { recording.reset(); });
        if (inner) std::rethrow_exception(inner);
    } catch (...) {
        error = std::current_exception();
    }
    // finally
    std::exception_ptr cleanup_error;
    try {
        std::exception_ptr first;
        try {
            ending_.recording = "This session has no recording.";
            if (args_.recordingOff) ending_.recording += std::string(" ") + crash::RECORD_NEXT;
            if (args_.record && is_file(*directory / "native-movie.json")) {
                ending_.recording = "Your recording is saved.";
                note_recording("saved");
            } else if (args_.record) {
                const long long confirmed = journal ? journal->pad_count() : 0;
                note_recording(journal && confirmed ? "incomplete" : "none");
                if (args_.defaultRecord && !confirmed) {
                    // A default session that ends before its first confirmed read, such as a start without a
                    // controller, has no input. Remove its folder.
                    if (ending_.unrecorded.empty())
                        discard_empty_session(*directory);
                    else
                        drop_session(*directory);  // what stayed at the failure
                } else if (journal && confirmed) {
                    ending_.lost = true;
                    // The reason of ordinary play says already that the recording is not complete.
                    ending_.recording = std::string(ending_.unrecorded.empty()
                                                        ? "Your recording is not complete. To get it back"
                                                        : "To get back what was recorded") +
                                        ", start the game again with these options:\n--recover " +
                                        quoted(text(save::resolve(*directory))) + " --out NEW_FOLDER";
                    say("Incomplete native movie: " + text(journal->path()) + " (" + std::to_string(confirmed) +
                        " confirmed pads). Replay the confirmed pads with --recover " + text(*directory) +
                        " --out NEW_DIRECTORY");
                }
            }
            // The reason that play keeps says already that there is no recording.
            if (!ending_.unrecorded.empty() && !ending_.lost) ending_.recording.clear();
            if (recovery_source) discard_failed_recovery(*directory, made);
            if (xbox) xbox->close();
        } catch (...) {
            first = std::current_exception();
        }
        // An error above, or Ctrl+C, must not skip the last save.
        save_end_.reset();
        if (save) {
            // directory / "final.eep" if args.record else None: without a recording there is no directory.
            std::optional<fs::path> final_eep;
            if (args_.record) final_eep = *directory / "final.eep";
            try {
                save->close(final_eep ? &*final_eep : nullptr);
                signals::test_step("save-closed");
            } catch (const SaveError &lost) {
                // player_save close(): with another error on its way out (sys.exc_info()), it only prints the text.
                // Here that error waits in an exception_ptr, so nothing unwinds, and close() throws.
                if (!error && !first) throw;
                say(lost.what());
            }
        }
        if (first) std::rethrow_exception(first);
    } catch (...) {
        cleanup_error = std::current_exception();
    }
    if (cleanup_error) std::rethrow_exception(cleanup_error);
    if (error) std::rethrow_exception(error);
    return status;
}

namespace {

// fail(): print the error, show it in the window (report) and end with status 1.
int fail(Launcher &launcher, const std::exception &error) {
    const bool known = is_os_error(error) || is_value_error(error) || dynamic_cast<const proc::TimeoutExpired *>(&error);
    if (known) {
        say(str(error));
        launcher.report(std::current_exception(), str(error), is_os_error(error));
    } else {
        // Python prints the traceback, whose last line names the class and the text.
        say(std::string("Traceback (most recent call last):\nError: ") + error.what());
        // A new ValueError: never the error that ended play.
        launcher.report(std::make_exception_ptr(ValueError("")),
                        "The launcher stopped because of an unexpected error (Error)");
    }
    return 1;
}

// The start role's SLOPRANO64_STOP_FACTS (launcher/crash.h), taken out of the environment so that no child sees it.
std::optional<fs::path> take_facts_variable() {
    std::optional<fs::path> path;
#ifdef _WIN32
    const std::wstring name(crash::FACTS_VARIABLE, crash::FACTS_VARIABLE + std::strlen(crash::FACTS_VARIABLE));
    if (const wchar_t *value = _wgetenv(name.c_str())) {
        if (*value) path = fs::path(paths::pure(value));
        _wputenv_s(name.c_str(), L"");
        SetEnvironmentVariableW(name.c_str(), nullptr);
    }
#else
    if (const char *value = std::getenv(crash::FACTS_VARIABLE)) {
        if (*value) path = fs::path(paths::pure(value));
        ::unsetenv(crash::FACTS_VARIABLE);
    }
#endif
    return path;
}

}  // namespace

int main(const std::vector<std::string> &arguments, const std::string &program, const Programs &p,
         Platform &platform) {
    // Only Ctrl+C of the terminal ends play (KeyboardInterrupt, status 130). Before SDL starts, so that SDL leaves
    // SIGINT to the launcher, as it leaves it to Python.
    proc::Interrupts interrupts(false);
    Parsed parsed = parseOptions(arguments, program);
    if (parsed.exitStatus) {
        std::fputs(parsed.output.c_str(), *parsed.exitStatus ? stderr : stdout);
        return *parsed.exitStatus;
    }
    Args &args = parsed.args;
    const std::optional<fs::path> facts = take_facts_variable();
    // render_options on Windows: a package without the RT64 game plays in N64 mode, with no message about RT64.
    if (WINDOWS && !args.renderer && !is_file(p.play)) args.renderer = "software";
    Launcher launcher(args, p, platform);
    // The crash report, only in a run with a player (message_window's test).
    const bool automatic = args.fast || args.frames || args.recover || args.replay || args.stopAfterPads;
    if (facts && args.messageWindow && !automatic) launcher.facts(*facts);
    const bool frames = args.frames && *args.frames != 0;  // Python's truth of args.frames: 0 is no --frames there
    try {
        // The row counts only in play without --record, --replay, --recover and --stop-after-pads, which always records.
        // N64 mode does not show it and ignores it without a word.
        if (!(args.record || args.replay || args.recover) &&
            (args.bestModel || (!args.stopAfterPads && args.renderer != std::optional<std::string>("software") &&
                                launcher.best_model()))) {
            // The best model changes the game, and no movie version carries it. So this play
            // has no recording. The saved Renderer counts as in play without a recording, and N64 mode, the Original
            // preset, never has the option.
            launcher.preferences();
            if (args.renderer == std::optional<std::string>("rt64")) args.bestModel = args.noRecord = true;
            else launcher.no_best_model();
        }
        // choose_default_recording: ordinary play records if Record sessions is on, so a stop or a crash keeps its
        // input. An option is stronger than the row: --stop-after-pads ends a recording, so its run has one.
        const bool ordinary = !(args.record || args.replay || args.recover || args.noRecord || frames);
        args.recordingOff = ordinary && !args.stopAfterPads && !launcher.records();
        args.defaultRecord = ordinary && !args.recordingOff;
        if (args.defaultRecord) args.record = paths::sessions(p.here);
        // choose_save: ordinary play continues the player's save.
        args.ownSave = !(args.save || args.noSave || args.replay || args.recover || frames || args.fast ||
                         (args.record && !args.defaultRecord));
        if (args.ownSave) args.save = paths::playerSave();
        if (!args.renderer && (args.record || args.replay || args.recover)) args.renderer = "rt64";
        if (args.renderer != std::optional<std::string>("rt64") && is_file(p.presenter) && executable(p.presenter))
            launcher.volume(launcher.preferences());
    } catch (const proc::Interrupted &) {
        return 130;
    } catch (const std::exception &error) {
        return fail(launcher, error);
    }
    if (!args.renderer) args.renderer = "rt64";
    auto usage = [&](const std::string &message) {
        std::fputs(("usage: " + program + " [options]\n" + program + ": error: " + message + "\n").c_str(), stderr);
        return 2;
    };
    if (args.bestModel && (args.record || args.replay || args.recover))
        return usage("--best-model plays without a recording: not allowed with --record, --replay or --recover");
    if (args.stopAfterPads && (!args.record || *args.stopAfterPads < 1))
        return usage("--stop-after-pads requires a recording and a positive count");
    if (bool(args.recover) != bool(args.out)) return usage("--recover and --out require each other");
    if ((args.record || args.replay || args.recover) && frames)
        return usage("movie sessions stop on game pad boundaries");
    if (args.frames && *args.frames < 1) return usage("--frames must be positive");
    int status;
    try {
        status = launcher.run();
    } catch (const proc::Interrupted &) {
        return 130;
    } catch (const std::exception &error) {
        return fail(launcher, error);
    }
    launcher.report();
    return status;
}

}  // namespace launcher::play
