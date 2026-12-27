// The programs of the package and the choice of the renderer.
#include "launcher_impl.h"

namespace launcher::play {

// --- The drain of a video pipe after the presenter closed (play drain_after_close) ---

// Keep a reader alive across Escape so a pending graphics write can finish. The game then reaches its next pad
// boundary and exports its actual EEPROM. The thread waits for the presenter's end without collecting it (the main
// thread polls it), then reads until the game closes its end.
void start_drain(proc::Child &renderer, proc::Channel reader) {
#ifdef _WIN32
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, DWORD(renderer.pid()));
    std::thread([process, reader = std::move(reader)]() mutable {
        if (process) {
            WaitForSingleObject(process, INFINITE);
            CloseHandle(process);
        }
#else
    const pid_t pid = pid_t(renderer.pid());
    std::thread([pid, reader = std::move(reader)]() mutable {
        siginfo_t info{};
        while (waitid(P_PID, id_t(pid), &info, WEXITED | WNOWAIT) < 0 && errno == EINTR) {
        }
#endif
        try {
            while (!reader.recv(65536).empty()) {
            }
        } catch (...) {
        }
    }).detach();
}

// --- The programs (play HERE, PLAY, PRESENTER, NATIVE; oschannel.program) ---

Programs programs(const fs::path &self) {
    Programs p;
    p.here = self.parent_path();
    auto program = [&](const char *relative) {
        const fs::path rel(relative);
        if (WINDOWS) {
            fs::path name = p.here / rel.filename();
            return name.has_extension() ? name : fs::path(name).replace_extension(".exe");
        }
        if (paths::packaged(p.here)) return p.here / rel.filename();
        return p.here.parent_path() / rel;
    };
    auto from_env = [&](const char *name, const char *relative) {
#ifdef _WIN32
        if (const wchar_t *value = _wgetenv(std::wstring(name, name + std::strlen(name)).c_str()))
            return fs::path(paths::pure(value));
#else
        if (const char *value = std::getenv(name)) return fs::path(paths::pure(value));
#endif
        return program(relative);
    };
    p.play = from_env("CONKER_PLAY", "build/rt64/conker-play");
    p.presenter = program("build/front/presenter");
    p.native = from_env("CONKER_NATIVE", "build/dev/conker");
    p.gpu = from_env("CONKER_RT64", "build/rt64/conker-live");
    p.nativeRt64 = from_env("CONKER_NATIVE_RT64", "build/dev/conker-rt64");
    p.audioHelper = {text(self), "--audio-helper"};
    return p;
}

namespace {

// --- The renderer (play select_renderer, fallback, presenter_command, require_game; oschannel missing_*) ---

std::string missing(const char *what, const fs::path &program, const char *build) {
    const std::string message = std::string(what) + " missing at " + text(program);
    return paths::packaged(program.parent_path()) ? message : message + build;
}

}  // namespace

std::vector<std::string> Launcher::presenter_command() {
    // presenter_command("software", "auto"): the C++ presenter, which every package has.
    if (is_file(p_.presenter) && executable(p_.presenter)) return {text(p_.presenter)};
    if (paths::packaged(p_.here)) throw ValueError("C++ presenter missing at " + text(p_.presenter));
    throw ValueError("C++ presenter missing at " + text(p_.presenter) + ". Build it with port/front/build.sh");
}

void Launcher::require_game() {
    if (!executable(p_.native))
        throw ValueError(missing("Native game", p_.native, ". Build the conker target in port/build/dev"));
}

std::vector<std::string> Launcher::fallback(const std::string &reason, bool os_error) {
    say("RT64 cannot start (" + reason + ")." + (os_error ? VULKAN_HINT : "") + " Starting in N64 mode.");
    args_.renderer = "software";
    if (args_.bestModel) {
        no_best_model();
        say("This session is NOT recorded.");
    }
    require_game();
    std::vector<std::string> command = presenter_command();
    message_window(sentence("RT64 cannot start: " + plain(reason, os_error)) +
                   "\n\nThe game starts in N64 mode after you close this message.");
    return command;
}

std::optional<std::vector<std::string>> Launcher::select_renderer() {
    try {
        if (*args_.renderer == "rt64") {
            if (!executable(p_.play)) throw ValueError(missing("RT64 game", p_.play, ". Build it with port/rt64/build.sh"));
            return std::nullopt;  // The game owns its window.
        }
        auto render = presenter_command();
        require_game();
        return render;
    } catch (const ValueError &error) {
        if (*args_.renderer != "rt64") throw;
        return fallback(error.what(), false);
    }
}

}  // namespace launcher::play
