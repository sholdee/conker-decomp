// The folders of the player's files, with the names that Python play uses (port/tools/oschannel.py: packaged,
// sessions, logs, player_save, session_help, save_help). Windows keeps the save beside the settings in %APPDATA%, so it
// can follow the profile to another computer, and the sessions and logs in %LOCALAPPDATA%. Linux follows the XDG
// rules, and the Mac keeps the save in ~/Library/Application Support.
//
// Each function reads the environment through an Env, so a test can give its own. The paths are lexically
// normalized as Python's pathlib does (a//b and a/./b become a/b; Windows uses backslashes), so that the text of a
// path equals str() of Python's path.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

namespace launcher {

// The ValueError of oschannel.py: a folder that the environment does not name. The text is for the player.
class PathError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace paths {

// One variable of the environment, or nothing if it is not set. The value is in the system's own form (UTF-16 on
// Windows).
using Env = std::function<std::optional<std::filesystem::path::string_type>(const char *name)>;

// The environment of this process. On Linux and the Mac a missing HOME falls back to the password database, as
// Python's Path.home() does.
Env processEnv();
// A fixed environment, for tests. HOME is read from the map like any other variable.
Env mapEnv(std::map<std::string, std::filesystem::path::string_type> values);

// Which rules apply. Native is the system that this program was built for.
enum class System { Linux, Mac, Windows };
constexpr System nativeSystem() {
#if defined(_WIN32)
    return System::Windows;
#elif defined(__APPLE__)
    return System::Mac;
#else
    return System::Linux;
#endif
}

// pathlib's lexical form of a path of the given system (PurePosixPath or PureWindowsPath), and its absolute test.
std::filesystem::path::string_type pure(const std::filesystem::path::string_type &text, System system = nativeSystem());
bool absolute(const std::filesystem::path::string_type &text, System system = nativeSystem());

// True if the launcher runs from a package: on Windows always, elsewhere with version.txt beside the launcher.
bool packaged(const std::filesystem::path &launcher, System system = nativeSystem());

// True if the launcher runs from a release: version.txt beside it is that of a package ("Sloprano 64 ..."), without the
// words "test package" (version_text and is_release of port/package/windows.py). Without the file, or with another
// text, it is no release. Ordinary play does not record by default in a release.
bool release(const std::filesystem::path &launcher);

// The folder of recorded sessions. CONKER_SESSIONS (if not empty) chooses another one. A checkout keeps its own in
// LAUNCHER/../build/play-sessions, where LAUNCHER is the folder that holds play (port/tools), so that runs from a
// checkout never write into the player's data folder. Throws PathError on Windows without an absolute LOCALAPPDATA.
std::filesystem::path sessions(const std::filesystem::path &launcher, const Env &env = processEnv(),
                               System system = nativeSystem());
// The folder of the texture packs of RT64 play. CONKER_TEXTURE_PACKS (if not empty) chooses another one.
// Throws PathError on Windows without an absolute LOCALAPPDATA.
std::filesystem::path texturePacks(const Env &env = processEnv(), System system = nativeSystem());
// The folder of the start logs. Throws PathError on Windows without an absolute LOCALAPPDATA.
std::filesystem::path logs(const Env &env = processEnv(), System system = nativeSystem());
// The state file with the monitor of the last play (port/front/monitor.h). Throws PathError on Windows
// without an absolute LOCALAPPDATA.
std::filesystem::path monitor(const Env &env = processEnv(), System system = nativeSystem());
// The player's save, sloprano64-us.eep. Throws PathError on Windows without an absolute APPDATA.
std::filesystem::path playerSave(const Env &env = processEnv(), System system = nativeSystem());

// The help texts of --record and --save as the player reads them (argparse's %% already turned into %).
std::string sessionHelp(const std::filesystem::path &launcher, System system = nativeSystem());
std::string saveHelp(System system = nativeSystem());

// UTF-8 text of a path, for messages (std::filesystem::path::u8string of C++17).
std::string text(const std::filesystem::path &path);

}  // namespace paths
}  // namespace launcher
