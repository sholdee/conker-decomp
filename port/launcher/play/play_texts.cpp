// Texts for the player and the classes of errors.
#include "launcher_impl.h"

namespace launcher::play {

void say(const std::string &line) {
    std::lock_guard<std::recursive_mutex> hold(save::stderrLock());
    std::string out = line + "\n";
    std::fwrite(out.data(), 1, out.size(), stderr);
    std::fflush(stderr);
}

std::string str(const std::exception &e) {
    if (dynamic_cast<const proc::OsError *>(&e)) return e.what();
    if (auto *system = dynamic_cast<const std::system_error *>(&e))
        return proc::osErrorText(system->code().value(), "");
    return e.what();
}

std::string broken_pipe_text() {
#ifdef _WIN32
    // oschannel._Pipe.sendall raises ctypes.WinError(232), whose text keeps the full stop (FormatError().strip()).
    return "[WinError 232] The pipe is being closed.";
#else
    return proc::osErrorText(EPIPE, "");
#endif
}

std::string text(const fs::path &path) { return paths::text(path); }

// --- The classes of Python's exceptions (fail, launch's except clause, fallback's hint) ---

bool is_os_error(const std::exception &e) {
    return dynamic_cast<const FileError *>(&e) || dynamic_cast<const OsError *>(&e) ||
           dynamic_cast<const std::system_error *>(&e) || dynamic_cast<const proc::StartError *>(&e) ||
           dynamic_cast<const proc::ChannelTimeout *>(&e) || dynamic_cast<const ConnectionError *>(&e);
}
bool is_value_error(const std::exception &e) {
    return dynamic_cast<const ValueError *>(&e) || dynamic_cast<const FormatError *>(&e) ||
           dynamic_cast<const SaveError *>(&e) || dynamic_cast<const PathError *>(&e) ||
           dynamic_cast<const proc::GameEnded *>(&e) || dynamic_cast<const std::invalid_argument *>(&e) ||
           dynamic_cast<const ControllerDisconnected *>(&e);
}
bool is_game_ended(const std::exception &e) {
    return dynamic_cast<const GameEnded *>(&e) || dynamic_cast<const proc::GameEnded *>(&e);
}
bool is_connection_error(const std::exception &e) {
    return dynamic_cast<const ConnectionError *>(&e) || dynamic_cast<const proc::ConnectionReset *>(&e);
}

// Python's OSError for BrokenPipeError of a send that play does not catch (a ConnectionError).
[[noreturn]] void broken_pipe() { throw ConnectionError(broken_pipe_text()); }

// Python's repr() of the values in play's texts: a dict in insertion order, ints, floats and lists.
std::string repr(const Value &value) {
    switch (value.type()) {
    case Value::Type::Null:
        return "None";
    case Value::Type::Bool:
        return value.as_bool() ? "True" : "False";
    case Value::Type::Int:
        return std::to_string(value.as_int());
    case Value::Type::Float:
        return json::float_repr(value.as_float());
    case Value::Type::String:
        return "'" + value.as_string() + "'";
    case Value::Type::Array: {
        std::string out = "[";
        for (const auto &item : value.as_array()) out += (out.size() > 1 ? ", " : "") + repr(item);
        return out + "]";
    }
    case Value::Type::Object: {
        std::string out = "{";
        for (const auto &[key, item] : value.as_object())
            out += (out.size() > 1 ? ", " : "") + std::string("'") + key + "': " + repr(item);
        return out + "}";
    }
    }
    return "";
}

namespace {

// These end a text of the launcher. A player without a terminal has no use for options (play TERMINAL_ONLY).
std::string terminal_only(std::string text) {
    for (const char *start : {" another file with --save FILE", ", or choose a save with --save FILE"}) {
        const std::size_t at = text.find(start);
        if (at == std::string::npos) continue;
        std::size_t cut = at;
        if (start[0] == ' ') {
            // ",? \w+ another file with": the word before, its blank, and a comma before them.
            std::size_t word = at;
            while (word > 0 && (std::isalnum(static_cast<unsigned char>(text[word - 1])) || text[word - 1] == '_'))
                word--;
            if (word == at || word == 0 || text[word - 1] != ' ') continue;
            cut = word - 1;
            if (cut > 0 && text[cut - 1] == ',') cut--;
        }
        return text.substr(0, cut);
    }
    return text;
}

}  // namespace

bool space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

namespace {

// play rename: replace a path in a text, but not the start of a longer name, as in /home/ann and /home/anna.
std::string rename(const std::string &text, const std::string &path, const std::string &name) {
    if (path.empty()) return text;
    std::string out;
    std::size_t from = 0, at;
    std::size_t search = 0;
    while ((at = text.find(path, search)) != std::string::npos) {
        const std::size_t end = at + path.size();
        const bool before = at == 0 || space(text[at - 1]) || std::strchr("'\"(=:", text[at - 1]);
        bool after = end == text.size() || space(text[end]) || std::strchr("/\\'\":;,)", text[end]);
        if (!after && text[end] == '.') after = end + 1 == text.size() || space(text[end + 1]);
        if (before && after && text[at - (at ? 1 : 0)] != '\0') {
            out += text.substr(from, at - from) + name;
            from = search = end;
        } else {
            search = at + 1;
        }
    }
    return out + text.substr(from);
}

// The name of the last part of a path (Path(...).name).
std::string path_name(const std::string &path) {
    const std::size_t slash = path.find_last_of(WINDOWS ? "/\\" : "/");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

}  // namespace

// Python's repr of a str at the start of a text, read back: 'text' or "text", with backslash escapes. A second
// file name may follow it (" -> 'other'"): str(OSError) names both, and play shows the first.
// Python's repr of a list of device changes, such as [9, 12].
std::string changes_repr(const std::vector<std::uint32_t> &changes) {
    std::string text = "[";
    for (std::size_t i = 0; i < changes.size(); i++) text += (i ? ", " : "") + std::to_string(changes[i]);
    return text + "]";
}

namespace {

std::optional<std::string> unrepr(const std::string &quoted) {
    if (quoted.empty() || (quoted[0] != '\'' && quoted[0] != '"')) return std::nullopt;
    std::string out;
    for (std::size_t i = 1; i < quoted.size(); i++) {
        if (quoted[i] == quoted[0]) {
            const std::string rest = quoted.substr(i + 1);
            if (rest.empty() || rest.rfind(" -> ", 0) == 0) return out;
            return std::nullopt;
        }
        if (quoted[i] == '\\' && i + 1 < quoted.size()) {
            const char next = quoted[++i];
            out += next == 'n' ? '\n' : next == 't' ? '\t' : next == 'r' ? '\r' : next;
        } else {
            out += quoted[i];
        }
    }
    return std::nullopt;
}

}  // namespace

// Python starts PLAY and NATIVE as Path objects, and str() of the OSError of a failed exec shows the name of such a
// program with repr(): PosixPath('...'). proc names it as a str. On Windows the error names no file.
std::string path_named(const std::system_error &error) {
    const std::string text = error.what();
#ifndef _WIN32
    const std::string base = proc::osErrorText(error.code().value(), "") + ": ";
    if (text.rfind(base, 0) == 0 && text.size() > base.size()) return base + "PosixPath(" + text.substr(base.size()) + ")";
#endif
    return text;
}

// play sentence: a capital first letter and a full stop.
std::string sentence(std::string text, bool capital) {
    if (capital && !text.empty()) text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
    if (text.empty() || text.back() != '.') text += '.';
    return text;
}

// shlex.quote, or subprocess.list2cmdline of one word on Windows (oschannel.quoted).
std::string quoted(const std::string &word) {
    if (WINDOWS) return proc::list2cmdline({word});
    if (word.empty()) return "''";
    bool safe = true;
    for (unsigned char c : word)
        safe = safe && (std::isalnum(c) || c == '_' || std::strchr("@%+=:,./-", c));
    if (safe) return word;
    std::string out = "'";
    for (char c : word) out += c == '\'' ? std::string("'\"'\"'") : std::string(1, c);
    return out + "'";
}

std::string Launcher::plain(const std::string &error, bool os_error) const {
    // An OSError with strerror: "[Errno N] STRERROR" with ": 'FILENAME'" (str(OSError)), shown as STRERROR: NAME.
    // Python decides by the type, so a text (a reason, a save's words) never takes this branch.
    for (const char *kind : {"[Errno ", "[WinError "}) {
        if (!os_error || error.rfind(kind, 0) != 0) continue;
        const std::size_t close = error.find("] ");
        if (close == std::string::npos) break;
        std::string strerror = error.substr(close + 2);
        std::string filename;
        // The name is a str, or the Path of a game program (path_named).
        const std::size_t path = strerror.find(": PosixPath(");
        if (path != std::string::npos && strerror.back() == ')') {
            if (auto name = unrepr(strerror.substr(path + 12, strerror.size() - path - 13))) {
                filename = *name;
                strerror.resize(path);
            }
        }
        for (const char *quote : {": '", ": \""}) {
            const std::size_t at = strerror.find(quote);
            if (!filename.empty() || at == std::string::npos) continue;
            if (auto name = unrepr(strerror.substr(at + 2))) {
                filename = *name;
                strerror.resize(at);
                break;
            }
        }
        if (strerror.empty()) break;
        return filename.empty() ? strerror : strerror + ": " + path_name(filename);
    }
    std::string out = terminal_only(error);
    // The player needs the folders of the save and of the recording.
    std::vector<std::string> all = {text(p_.play), text(p_.gpu), text(p_.presenter), text(p_.native),
                                    text(p_.nativeRt64)};
    for (const auto *chosen : {&args_.rom, &args_.replay, &args_.recover, &args_.out})
        if (*chosen) all.push_back(text(**chosen));
    std::stable_sort(all.begin(), all.end(), [](const std::string &a, const std::string &b) { return a.size() > b.size(); });
    for (const auto &path : all) {
        const std::string name = path_name(path);
        if (!name.empty()) out = rename(out, path, name);
    }
    // os.path.expanduser("~")
    const paths::Env env = paths::processEnv();
    std::string home = "~";
#ifdef _WIN32
    if (auto profile = env("USERPROFILE")) home = paths::text(*profile);
    else if (auto path = env("HOMEPATH")) home = paths::text(env("HOMEDRIVE").value_or(L"") + *path);
#else
    if (auto value = env("HOME")) home = paths::text(*value);
#endif
    while (!home.empty() && (home.back() == '/' || home.back() == '\\')) home.pop_back();
    if (!home.empty())
        for (const std::string &path : {home, paths::text(save::resolve(fs::u8path(home)))}) out = rename(out, path, "~");
    return out;
}

}  // namespace launcher::play
