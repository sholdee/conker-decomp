#include "launcher/paths.h"

#include <cstdlib>
#include <fstream>
#include <utility>
#include <vector>
#ifndef _WIN32
#include <pwd.h>
#include <unistd.h>
#endif

namespace launcher {
namespace paths {

namespace fs = std::filesystem;
using String = fs::path::string_type;
using Char = String::value_type;

namespace {

// ASCII text in the system's own string form.
String S(const char *ascii) {
    String out;
    for (; *ascii; ++ascii) out.push_back(static_cast<Char>(*ascii));
    return out;
}

bool separator(Char c, System system) {
    return c == Char('/') || (system == System::Windows && c == Char('\\'));
}

bool letter(Char c) {
    return (c >= Char('a') && c <= Char('z')) || (c >= Char('A') && c <= Char('Z'));
}

// A path as pathlib keeps it: the anchor (drive and root) and the names after it, without empty names and ".".
struct Pure {
    String drive, root;
    std::vector<String> parts;
    System system;

    Pure(const String &text, System system_) : system(system_) {
        size_t at = 0;
        if (system == System::Windows) {
            if (text.size() >= 2 && letter(text[0]) && text[1] == Char(':')) {
                drive = text.substr(0, 2);
                at = 2;
            } else if (text.size() >= 2 && separator(text[0], system) && separator(text[1], system) &&
                       (text.size() == 2 || !separator(text[2], system))) {
                // UNC: \\server\share is the drive.
                size_t server = text.find_first_of(S("\\/"), 2);
                size_t share = server == String::npos ? String::npos : text.find_first_of(S("\\/"), server + 1);
                if (server != String::npos && server > 2 && share != server + 1) {
                    drive = text.substr(0, share == String::npos ? text.size() : share);
                    for (auto &c : drive)
                        if (c == Char('/')) c = Char('\\');
                    at = drive.size();
                }
            }
            if (at < text.size() && separator(text[at], system)) root = S("\\");
            if (!drive.empty() && drive[0] == Char('\\')) root = S("\\");  // a UNC drive always has its root
        } else if (!text.empty() && text[0] == Char('/')) {
            // POSIX keeps exactly two leading slashes, and makes one of three or more.
            root = text.size() >= 2 && text[1] == Char('/') && (text.size() == 2 || text[2] != Char('/')) ? S("//")
                                                                                                         : S("/");
        }
        String name;
        for (size_t i = at; i <= text.size(); ++i) {
            if (i == text.size() || separator(text[i], system)) {
                if (!name.empty() && name != S(".")) parts.push_back(name);
                name.clear();
            } else {
                name.push_back(text[i]);
            }
        }
    }

    bool isAbsolute() const {
        if (system == System::Windows) return !drive.empty() && !root.empty();
        return !root.empty();
    }

    // The / operator of pathlib for a relative right side.
    Pure join(const String &relative) const {
        Pure right(relative, system);
        if (right.isAbsolute() || !right.drive.empty() || !right.root.empty()) return right;
        Pure out = *this;
        out.parts.insert(out.parts.end(), right.parts.begin(), right.parts.end());
        return out;
    }

    Pure parent() const {
        Pure out = *this;
        if (!out.parts.empty()) out.parts.pop_back();
        return out;
    }

    String str() const {
        String out = drive + root;
        Char sep = system == System::Windows ? Char('\\') : Char('/');
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i) out.push_back(sep);
            out += parts[i];
        }
        return out.empty() ? S(".") : out;
    }
};

String get(const Env &env, const char *name) {
    auto value = env(name);
    return value ? *value : String();
}

// Path.home() on Linux and the Mac: HOME, else the password database. A HOME of "" or "/" is the root.
Pure home(const Env &env, System system) {
    String value;
    if (auto set = env("HOME")) {
        value = *set;
    } else {
#ifndef _WIN32
        if (const passwd *entry = getpwuid(getuid())) value = entry->pw_dir;
#endif
    }
    while (!value.empty() && value.back() == Char('/')) value.pop_back();
    return Pure(value.empty() ? S("/") : value, system);
}

// A folder of the XDG rules. They ignore a relative path.
Pure xdg(const Env &env, const char *name, const char *fallback, System system) {
    Pure base(get(env, name), system);
    return base.isAbsolute() ? base : home(env, system).join(S(fallback));
}

Pure localAppData(const Env &env, const char *purpose) {
    Pure base(get(env, "LOCALAPPDATA"), System::Windows);
    if (!base.isAbsolute()) throw PathError(std::string("Set LOCALAPPDATA to an absolute path to ") + purpose);
    return base;
}

}  // namespace

Env processEnv() {
    return [](const char *name) -> std::optional<String> {
#ifdef _WIN32
        const wchar_t *value = _wgetenv(S(name).c_str());
#else
        const char *value = std::getenv(name);
#endif
        if (!value) return std::nullopt;
        return String(value);
    };
}

Env mapEnv(std::map<std::string, String> values) {
    return [values = std::move(values)](const char *name) -> std::optional<String> {
        auto found = values.find(name);
        if (found == values.end()) return std::nullopt;
        return found->second;
    };
}

String pure(const String &text, System system) { return Pure(text, system).str(); }

bool absolute(const String &text, System system) { return Pure(text, system).isAbsolute(); }

bool packaged(const fs::path &launcher, System system) {
    std::error_code error;
    return system == System::Windows || fs::is_regular_file(launcher / "version.txt", error);
}

bool release(const fs::path &launcher) {
    std::ifstream file(launcher / "version.txt", std::ios::binary);
    std::string line;
    std::getline(file, line);
    return line.rfind("Sloprano 64 ", 0) == 0 && line.find("test package") == std::string::npos;
}

fs::path sessions(const fs::path &launcher, const Env &env, System system) {
    String chosen = get(env, "CONKER_SESSIONS");
    if (!chosen.empty()) return Pure(chosen, system).str();
    if (system == System::Windows) return localAppData(env, "record a session").join(S("Sloprano64/play-sessions")).str();
    if (packaged(launcher, system)) return xdg(env, "XDG_DATA_HOME", ".local/share", system).join(S("sloprano64/play-sessions")).str();
    return Pure(launcher.native(), system).parent().join(S("build/play-sessions")).str();
}

fs::path texturePacks(const Env &env, System system) {
    String chosen = get(env, "CONKER_TEXTURE_PACKS");
    if (!chosen.empty()) return Pure(chosen, system).str();
    if (system == System::Windows) return localAppData(env, "use a texture pack").join(S("Sloprano64/texture-packs")).str();
    return xdg(env, "XDG_DATA_HOME", ".local/share", system).join(S("sloprano64/texture-packs")).str();
}

fs::path logs(const Env &env, System system) {
    if (system == System::Windows) return localAppData(env, "keep a log").join(S("Sloprano64/logs")).str();
    return xdg(env, "XDG_STATE_HOME", ".local/state", system).join(S("sloprano64/logs")).str();
}

fs::path monitor(const Env &env, System system) {
    if (system == System::Windows) return localAppData(env, "remember the monitor").join(S("Sloprano64/monitor")).str();
    return xdg(env, "XDG_STATE_HOME", ".local/state", system).join(S("sloprano64/monitor")).str();
}

fs::path playerSave(const Env &env, System system) {
    Pure base(String(), system);
    if (system == System::Windows) {
        base = Pure(get(env, "APPDATA"), system);
        if (!base.isAbsolute()) throw PathError("Set APPDATA to an absolute path, or choose a save with --save FILE");
    } else if (system == System::Mac) {
        base = home(env, system).join(S("Library/Application Support"));
    } else {
        base = xdg(env, "XDG_DATA_HOME", ".local/share", system);
    }
    return base.join(S("sloprano64/sloprano64-us.eep")).str();
}

std::string sessionHelp(const fs::path &launcher, System system) {
    if (system == System::Windows) return "%LOCALAPPDATA%\\Sloprano64\\play-sessions";
    return packaged(launcher, system) ? "~/.local/share/sloprano64/play-sessions" : "port/build/play-sessions";
}

std::string saveHelp(System system) {
    if (system == System::Windows) return "%APPDATA%\\sloprano64\\sloprano64-us.eep";
    std::string folder = system == System::Mac ? "~/Library/Application Support" : "~/.local/share";
    return folder + "/sloprano64/sloprano64-us.eep";
}

std::string text(const fs::path &path) { return path.u8string(); }

}  // namespace paths
}  // namespace launcher
