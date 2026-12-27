// What the player and the crash report learn about the end of a session.
#include "launcher_impl.h"

#include "presenter_status.h"  // port/front

namespace launcher::play {

void Launcher::message_window(const std::string &text) {
    if (args_.messageWindow && !automatic()) platform_.showMessage(text);
}

// The closed journal of ordinary play has a write error. went_on: the game plays on without a recording.
void Launcher::recording_failed(const movie::RecordJournal &journal, const FileError &error, bool went_on) {
    const std::int64_t kept = journal.pad_count();
    say("The recording stops at " + std::to_string(kept) + " confirmed reads: " + error.what() + "." +
        (went_on ? " Play goes on without a recording." : ""));
    unrecorded(kept ? "The recording of this session stopped early" : "This session has no recording", error, went_on);
    // Without a confirmed pad there is nothing to get back: the folder goes now, also for a signal that ends play from
    // here on. Windows keeps start.eep until the game ended, so there the folder goes at the end.
    if (!kept) released_ = drop_session(journal.path().parent_path());
    if (released_) note_recording("none");
}

void Launcher::recording_over(movie::RecordJournal &journal) const {
    journal.close();
    if (!plays_on() || released_) return;
    const bool give = space_needed(journal);
    stall_end(give);
    std::error_code none;
    if (give) fs::remove(journal.path().parent_path() / STALL_NAME, none);
}

void Launcher::unrecorded(const std::string &what, const FileError &error, bool went_on) {
    const std::string why = error.what();
    std::vector<std::string> full = {"[Errno " + std::to_string(ENOSPC) + "] ", "[WinError 112] ", "[WinError 39] "};
#ifdef EDQUOT
    full.push_back("[Errno " + std::to_string(EDQUOT) + "] ");
#endif
    for (const auto &start : full) ending_.unrecordedFull = ending_.unrecordedFull || why.rfind(start, 0) == 0;
    ending_.unrecorded = what + ": " + sentence(ending_.unrecordedFull ? "the disk is full" : plain(why, true), false);
    if (went_on) ending_.unrecorded += " The game went on without it.";
}

void Launcher::report(const std::exception_ptr &error, const std::string &error_text, bool error_is_os) {
    std::vector<std::string> lines;
    // An error of the game after the player closed its window is no news if nothing is lost.
    if (ending_.lost || !ending_.closed)
        lines.push_back(!ending_.why.empty() ? ending_.why : ending_.error ? plain(*ending_.error, ending_.errorIsOs) : "");
    if (error && error != ending_.errorObject) lines.push_back(plain(error_text, error_is_os));
    const std::string loss = ending_.save ? ending_.save->loss() : "";
    if (!loss.empty() && loss != error_text) lines.push_back(plain(loss));  // another error ended the session first
    std::vector<std::string> shown;
    for (const auto &line : lines)
        if (!line.empty()) shown.push_back(sentence(line));
    if (ending_.stuck) {
        for (auto &line : shown) {
            const std::string stopped = " The launcher stopped it.";
            for (std::size_t at; (at = line.find(stopped)) != std::string::npos;) line.erase(at, stopped.size());
        }
        shown.push_back(sentence(proc::NOT_ENDED));
    }
    if (!ending_.unrecorded.empty()) {
        // After the save, which matters more. The words about a lost save say already to free some space.
        if (!loss.empty()) shown.push_back("At the next start, the game uses the last save that was written.");
        shown.push_back(ending_.unrecorded + (ending_.unrecordedFull && loss.empty() ? " Free some space." : ""));
    }
    if (shown.empty()) return;
    const std::string reason = shown.front();
    std::string body;
    for (const auto &line : shown) body += (body.empty() ? "" : "\n\n") + line;
    if (!ending_.recording.empty()) shown.push_back(ending_.recording);
    std::string text;
    for (const auto &line : shown) text += (text.empty() ? "" : "\n\n") + line;
    // A stop of the game in a run with a player: the start role writes the crash report and shows this text with
    // the report's place in its one window (launcher/crash.h). If the facts cannot be written, the window is here.
    const bool stop = (!ending_.why.empty() && (ending_.lost || !ending_.closed)) || ending_.stuck;
    if (stop && facts_) {
        known_.stopped = true;
        known_.reason = reason;
        known_.window = text;
        known_.body = body;
        known_.recorded = !ending_.recording.empty();
        known_.status = ending_.status;
        if (crash::write(*facts_, known_)) return;
    }
    message_window(text);
}

void Launcher::note_session(const fs::path &directory) {
    if (!facts_) return;
    const fs::path folder = save::resolve(directory);
    known_.session = text(folder);
    known_.recording = "open";
    known_.recover = "--recover " + quoted(text(folder)) + " --out NEW_FOLDER";
    known_.replay = "--replay " + quoted(text(folder / "native-movie.json"));
    crash::write(*facts_, known_);
}

void Launcher::note_recording(const char *state) {
    if (!facts_ || known_.session.empty()) return;
    known_.recording = state;
    crash::write(*facts_, known_);
}

// game_ended: the game or its window ended by itself. Keep the reason for the report.
void Launcher::game_ended(proc::PlayWindow *window, proc::Child *renderer, proc::Child &game) {
    std::optional<proc::Status> status;
    if (!window && renderer) status = renderer->poll();
    if (!status || !*status) status = game.poll();
    if (!status || !*status) {
        try {
            status = game.wait(1);  // it closed its connection first
        } catch (const proc::TimeoutExpired &) {
        }
    }
    if (status) ending_.status = *status;
    std::string reason;
    if (window) {
        window->listen();
        reason = window->reason();
    }
    if (!reason.empty()) {
        ending_.why = "The game stopped: " + reason;
    } else if (renderer && status == proc::Status(NO_SCREEN_STATUS) && renderer->poll() == status) {
        ending_.why = "The game stopped: N64 mode cannot show its window. There is no desktop, or SDL cannot use it";
    } else {
        std::string detail;
        if (status && *status)
            detail = *status < 0 ? " (signal " + std::to_string(-*status) + ")" : " (status " + std::to_string(*status) + ")";
        ending_.why = "The game stopped unexpectedly" + detail;
    }
}

}  // namespace launcher::play
