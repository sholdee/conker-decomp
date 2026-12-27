// Native pad movies and their journal (launcher/movie.h), after port/oracle/native_movie.py and port/tools/play.
#include "launcher/movie.h"

#include "launcher/session_signals.h"
#include "launcher/sha.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <cwchar>
#include <deque>
#include <exception>
#include <iterator>
#include <mutex>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace launcher {
namespace movie {

const char *const US_SHA1 = "4cbadd3c4e0729dec46af64ad018050eada4f47a";
const char *const BLANK_SHA256 = "d0ff1b294b5288d1ae1421eadf5b2d38a8752b76d472ff30bed9028e25b1c5b8";
const char *const PLAYER_SAVE = "player-save";
const char *const JOURNAL_NAME = "native-partial.jsonl";
const char *const JOURNAL_FORMAT = "native-pad-boundaries";

using json::Array;
using json::Object;
using json::Value;

namespace {

const char *const STATE_KEYS[] = {"level", "checkpoint_spawn", "frontend", "cutscene"};
const std::int64_t STATE_LIMITS[][2] = {{0, 68}, {0, 255}, {0, 11}, {0, 2}};
// The largest f32, as native_movie.py writes the bound.
const double F32_MAX = 3.4028234663852886e38;

[[noreturn]] void fail(const std::string &text) { throw FormatError(text); }

// str(path) of Python: on Windows the separators are backslashes.
std::string name_of(const fs::path &path) {
#ifdef _WIN32
    return fs::path(path).make_preferred().u8string();
#else
    return path.u8string();
#endif
}

// Python's d[key]. A missing key raises KeyError in Python; here it is a FormatError, a refusal like the others.
// The session code checks the set of keys first, so only a direct caller of a check can reach it.
const Value &member(const Value &object, const char *key) {
    const Value *value = object.find(key);  // FormatError if `object` is not an object
    if (!value) fail(std::string("missing key ") + key);
    return *value;
}

// set(d) == keys, for an object whose keys are unique.
bool has_exactly(const Value &object, std::initializer_list<const char *> keys) {
    if (!object.is_object() || object.as_object().size() != keys.size()) return false;
    for (const char *key : keys) {
        if (!object.contains(key)) return false;
    }
    return true;
}

bool is_sha256(const Value &v) {
    if (!v.is_string() || v.as_string().size() != 64) return false;
    for (char c : v.as_string()) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

bool is_text(const Value &v, const char *text) { return v.is_string() && v.as_string() == text; }

Value parent_value(const Parent &parent) { return parent ? Value(*parent) : Value(); }

// Python's OSError texts (the cases that play meets: a file or folder exists, a parent is missing, access is
// denied, the disk is full). A call of the C library, open, read and write included, gives "[Errno N] TEXT"; on
// Windows the C runtime maps the system error to errno first. os.mkdir and os.rename on Windows give
// "[WinError N] TEXT", with the system text less its end of line and full stop. Then ": 'FILE'" and " -> 'FILE'"
// for the names that the call takes, each as Python's repr() of the path text.

// str.isprintable() of Python for the characters outside ASCII that a file name is likely to hold. Python also
// escapes unassigned code points; this table does not know them.
bool printable(std::uint32_t c) {
    if (c < 0xa0 || c == 0xad || c == 0x1680 || (c >= 0x2000 && c <= 0x200f) || (c >= 0x2028 && c <= 0x202f) ||
        (c >= 0x205f && c <= 0x2064) || (c >= 0x2066 && c <= 0x206f) || c == 0x3000 || c == 0xfeff ||
        (c >= 0xfff9 && c <= 0xfffb) || c == 0x61c || c == 0x180e) {
        return false;
    }
    return !((c >= 0xd800 && c <= 0xdfff) || (c >= 0xe000 && c <= 0xf8ff) || c >= 0xf0000 || c == 0xfffe ||
             c == 0xffff);
}

// repr(str(path)).
std::string python_repr(const fs::path &path) {
    std::string text = name_of(path);
    std::vector<std::uint32_t> points;
    for (std::size_t i = 0; i < text.size();) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        unsigned length = c < 0x80 ? 1 : c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : 2;
        if (c >= 0x80 && (c < 0xc2 || c > 0xf4 || i + length > text.size())) {
            points.push_back(0xdc00 + c);  // a byte that is not UTF-8: Python's surrogateescape
            i++;
            continue;
        }
        std::uint32_t cp = length == 1 ? c : c & (0x3f >> (length - 1));
        for (unsigned j = 1; j < length; j++) cp = cp << 6 | (static_cast<unsigned char>(text[i + j]) & 0x3f);
        points.push_back(cp);
        i += length;
    }
    bool single = false, dbl = false;
    for (auto c : points) {
        single = single || c == '\'';
        dbl = dbl || c == '"';
    }
    char quote = single && !dbl ? '"' : '\'';
    static const char digits[] = "0123456789abcdef";
    std::string out(1, quote);
    for (auto c : points) {
        if (c == std::uint32_t(quote) || c == '\\') {
            out += '\\';
            out += char(c);
        } else if (c == '\t') {
            out += "\\t";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c < 0x20 || c == 0x7f) {
            out += "\\x";
            out += digits[c >> 4];
            out += digits[c & 15];
        } else if (c < 0x7f || printable(c)) {
            if (c < 0x80) {
                out += char(c);
            } else if (c < 0x800) {
                out += char(0xc0 | c >> 6);
                out += char(0x80 | (c & 0x3f));
            } else if (c < 0x10000) {
                out += char(0xe0 | c >> 12);
                out += char(0x80 | (c >> 6 & 0x3f));
                out += char(0x80 | (c & 0x3f));
            } else {
                out += char(0xf0 | c >> 18);
                out += char(0x80 | (c >> 12 & 0x3f));
                out += char(0x80 | (c >> 6 & 0x3f));
                out += char(0x80 | (c & 0x3f));
            }
        } else {
            int width = c <= 0xff ? 2 : c <= 0xffff ? 4 : 8;
            out += width == 2 ? "\\x" : width == 4 ? "\\u" : "\\U";
            for (int shift = (width - 1) * 4; shift >= 0; shift -= 4) out += digits[c >> shift & 15];
        }
    }
    return out + quote;
}

[[noreturn]] void raise_text(std::string text, const fs::path *a, const fs::path *b) {
    if (a) text += ": " + python_repr(*a);
    if (b) text += " -> " + python_repr(*b);
    throw FileError(text);
}

[[noreturn]] void raise_errno(int code, const fs::path *a = nullptr, const fs::path *b = nullptr) {
    os_error(code, a, b);
}

#ifdef _WIN32
// The C runtime's errno for a system error (_dosmaperr), for the errors that the session files meet.
int errno_of(DWORD error) {
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE:
    case ERROR_BAD_NETPATH:
    case ERROR_BAD_NET_NAME:
    case ERROR_BAD_PATHNAME:
    case ERROR_FILENAME_EXCED_RANGE:
        return ENOENT;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case ERROR_CURRENT_DIRECTORY:
        return EACCES;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:
        return EEXIST;
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL:
        return ENOSPC;
    case ERROR_WRITE_PROTECT:
        return EACCES;
    default:
        return EINVAL;
    }
}

[[noreturn]] void raise_crt(DWORD error, const fs::path *a = nullptr) { raise_errno(errno_of(error), a); }

// PyErr_SetExcFromWindowsErrWithFilenameObject: the system text, less trailing white space and full stops.
[[noreturn]] void raise_windows(DWORD error, const fs::path *a, const fs::path *b = nullptr) {
    wchar_t *buffer = nullptr;
    DWORD size = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                    FORMAT_MESSAGE_IGNORE_INSERTS,
                                nullptr, error, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
    std::wstring text;
    if (size && buffer) {
        text.assign(buffer, size);
        while (!text.empty() && (text.back() <= L' ' || text.back() == L'.')) text.pop_back();
    } else {
        wchar_t number[24];
        std::swprintf(number, 24, L"%lx", error);
        text = std::wstring(L"Windows Error 0x") + number;
    }
    if (buffer) LocalFree(buffer);
    raise_text("[WinError " + std::to_string(error) + "] " + fs::path(text).u8string(), a, b);
}
#endif

// The image's bytes, checked against a digest that may be any JSON value, as Python's != allows.
Bytes verified(const fs::path &path, const Value &digest) {
    Bytes data = read_file(path);
    if (data.size() != EEPROM_SIZE || !digest.is_string() || sha256_hex(data) != digest.as_string()) {
        fail(name_of(path.filename()) + " differs from the native movie");
    }
    return data;
}

}  // namespace

void os_error(int errnum, const fs::path *a, const fs::path *b) {
    raise_text("[Errno " + std::to_string(errnum) + "] " + std::strerror(errnum), a, b);
}

std::string sha256_hex(const Bytes &data) { return launcher::sha256_hex(data); }

Value state_value(std::int64_t level, std::int64_t checkpoint_spawn, std::int64_t frontend, std::int64_t cutscene,
                  double x, double y, double z) {
    return Value(Object{{"level", level},
                        {"checkpoint_spawn", checkpoint_spawn},
                        {"frontend", frontend},
                        {"cutscene", cutscene},
                        {"player", Array{x, y, z}}});
}

Value state_from_game(const unsigned char raw[GAME_STATE_SIZE]) {
    std::int64_t word[4];
    double player[3];
    for (int i = 0; i < 4; i++) {
        std::uint32_t u = std::uint32_t(raw[4 * i]) | std::uint32_t(raw[4 * i + 1]) << 8 |
                          std::uint32_t(raw[4 * i + 2]) << 16 | std::uint32_t(raw[4 * i + 3]) << 24;
        word[i] = std::int32_t(u);
    }
    for (int i = 0; i < 3; i++) {
        float f;
        unsigned char b[4] = {raw[16 + 4 * i], raw[17 + 4 * i], raw[18 + 4 * i], raw[19 + 4 * i]};
        static_assert(sizeof f == 4, "f32");
        // The host is little-endian on every target of the port (x86-64, arm64).
        std::memcpy(&f, b, 4);
        player[i] = f;
    }
    return state_value(word[0], word[1], word[2], word[3], player[0], player[1], player[2]);
}

Value pad_value(const Pad &pad) { return Value(Array{pad.buttons, pad.x, pad.y}); }

Value sample_value(const Ports &ports, int version, const Value &look) {
    if (version < PORTS_VERSION) {
        if (!ports[0]) fail("a native movie before version 7 has no field for a port that does not answer");
        return pad_value(*ports[0]);
    }
    Array sample;
    for (const auto &pad : ports) sample.push_back(pad ? pad_value(*pad) : Value(nullptr));
    if (version >= LOOK_VERSION) sample.push_back(look);
    return Value(std::move(sample));
}

Ports sample_ports(const Value &sample, int version) {
    const auto pad = [](const Value &value) -> std::optional<Pad> {
        if (value.is_null()) return std::nullopt;
        const Array &p = value.as_array();
        return Pad{p.at(0).as_int(), p.at(1).as_int(), p.at(2).as_int()};
    };
    Ports ports;
    if (version < PORTS_VERSION) {
        ports[0] = pad(sample);
        return ports;
    }
    for (int i = 0; i < PORTS; i++) ports[i] = pad(sample.as_array().at(std::size_t(i)));
    return ports;
}

std::vector<std::uint32_t> pad_words(const Value &sample, int version) {
    std::vector<std::uint32_t> words;
    for (const auto &pad : sample_ports(sample, version)) {
        words.push_back(pad ? std::uint32_t(pad->buttons) << 16 | std::uint32_t(pad->x & 255) << 8 |
                                  std::uint32_t(pad->y & 255)
                            : ABSENT_PAD_WORD);
        if (version < PORTS_VERSION) break;
    }
    return words;
}

static bool f32_values(const Value &value, std::size_t count) {
    if (!value.is_array() || value.as_array().size() != count) return false;
    for (const Value &v : value.as_array())
        // An integer fits in 64 bits here, so it is always inside the f32 range. NaN fails both tests.
        if (!(v.is_int() || (v.is_float() && v.as_float() >= -F32_MAX && v.as_float() <= F32_MAX))) return false;
    return true;
}

void check_state(const Value &state, int version) {
    if (version >= LOOK_VERSION
            ? !has_exactly(state, {"level", "checkpoint_spawn", "frontend", "cutscene", "player", "view"})
            : !has_exactly(state, {"level", "checkpoint_spawn", "frontend", "cutscene", "player"})) {
        fail("invalid native movie state fields");
    }
    for (int i = 0; i < 4; i++) {
        const Value &v = member(state, STATE_KEYS[i]);
        if (!v.is_int() || v.as_int() < STATE_LIMITS[i][0] || v.as_int() > STATE_LIMITS[i][1]) {
            fail(std::string("invalid native state ") + STATE_KEYS[i]);
        }
    }
    if (!f32_values(member(state, "player"), 3)) fail("invalid native player coordinates");
    if (version >= LOOK_VERSION && !f32_values(member(state, "view"), 6)) fail("invalid native view coordinates");
}

void check_pad(const Value &pad) {
    // live_movie.check_sample([0, *pad]) with the port mask of one controller: port 0 answers.
    const Array &p = pad.as_array();
    if (p.size() != 3 || !p[0].is_int() || !p[1].is_int() || !p[2].is_int()) {
        fail("each poll requires a physical port, buttons and two signed axes");
    }
    std::int64_t buttons = p[0].as_int(), x = p[1].as_int(), y = p[2].as_int();
    if ((buttons & ~std::int64_t(0xff3f)) || !(-80 <= x && x <= 80 && -80 <= y && y <= 80)) {
        fail("noncanonical N64 buttons or stick value");
    }
}

void check_sample(const Value &sample, int version) {
    if (version < PORTS_VERSION) {
        if (!sample.is_array()) fail("native movie sample must be a list");
        check_pad(sample);
        return;
    }
    const bool looks = version >= LOOK_VERSION;
    if (!sample.is_array() || sample.as_array().size() != PORTS + std::size_t(looks))
        fail(looks ? "native movie sample must list four ports and the look input"
                   : "native movie sample must list four ports");
    std::array<std::optional<std::int64_t>, PORTS> buttons;
    for (std::size_t port = 0; port < PORTS; port++) {
        const Value &pad = sample.as_array()[port];
        if (pad.is_null()) continue;
        if (!pad.is_array()) fail("native movie sample must be a list");
        check_pad(pad);
        buttons[port] = pad.as_array()[0].as_int();
    }
    if (looks) look::check_entry(sample.as_array()[PORTS], buttons);
}

void check_seed_identity(const Value &identity) {
    const Value &parent = member(identity, "parent_movie_sha256");
    const Value &seed = member(identity, "seed_sha256");
    if (parent.is_null()) {
        if (!is_text(seed, BLANK_SHA256)) fail("a native movie without a parent requires the blank EEPROM");
    } else if (!is_text(parent, PLAYER_SAVE) && !is_sha256(parent)) {
        fail("invalid parent_movie_sha256");
    }
    if (!is_sha256(seed)) fail("invalid seed_sha256");
}

// The view_aspect of a wide movie.
static void check_view(const Value &view) {
    bool good = view.is_array() && view.as_array().size() == 2;
    if (good) {
        for (const Value &v : view.as_array()) {
            if (!v.is_int() || v.as_int() <= 0 || v.as_int() > 65535) good = false;
        }
    }
    if (!good) fail("invalid native movie view_aspect");
    // The shapes of wide_stored in src/play/widescreen_math.c that are wider than 292:216. 146:81 is the widest.
    // Recordings before version 1.1.0 have 16:9 at most.
    std::int64_t width = view.as_array()[0].as_int(), height = view.as_array()[1].as_int();
    if (width * 216 <= height * 292 || (width * 81 >= height * 146 && !(width == 146 && height == 81))) {
        fail("invalid native movie view_aspect");
    }
}

void check_version(const Value &movie) {
    const Value &version = member(movie, "version");
    bool wide = movie.contains("view_aspect");
    if (!version.is_int() || version.as_int() < 1 || version.as_int() > LOOK_VERSION ||
        (version.as_int() > SONG_START_VERSION && version.as_int() < AUDIO_VERSION) ||
        (version.as_int() < SONG_START_VERSION && version.as_int() != (wide ? 2 : 1))) {
        fail("unsupported native movie version");
    }
    if (version.as_int() >= PORTS_VERSION) {
        const Value *ports = movie.find("boot_ports");
        if (!ports || !ports->is_int() || ports->as_int() < 1 || ports->as_int() >= 1 << PORTS ||
            !(ports->as_int() & 1)) {
            fail("invalid native movie boot_ports");
        }
    } else if (movie.contains("boot_ports")) {
        fail("invalid native movie boot_ports");
    }
    if (version.as_int() >= PAKS_VERSION) {
        const Value *paks = movie.find("paks");
        if (!paks || !paks->is_int() || paks->as_int() < 0 || paks->as_int() >= 1 << PORTS ||
            (paks->as_int() & ~movie.find("boot_ports")->as_int())) {
            fail("invalid native movie paks");
        }
    } else if (movie.contains("paks")) {
        fail("invalid native movie paks");
    }
    if (wide) check_view(member(movie, "view_aspect"));
    const Value *audio = movie.find("audio");
    if (version.as_int() >= AUDIO_VERSION ? !(audio && audio->is_bool()) : audio != nullptr)
        fail("invalid native movie audio");
    if (version.as_int() >= LOOK_VERSION) look::check_start(movie.find("look"));
    else if (movie.contains("look")) fail("invalid native movie look");
}

std::int64_t check_changes(const Value &changes, std::int64_t after) {
    if (!changes.is_array() || changes.as_array().empty() || changes.as_array().size() > DEVICE_CHANGES_MAX)
        fail("invalid native device changes");
    for (const Value &ordinal : changes.as_array()) {
        if (!ordinal.is_int() || ordinal.as_int() <= after || ordinal.as_int() >= (std::int64_t(1) << 32))
            fail("invalid native device changes");
        after = ordinal.as_int();
    }
    return after;
}

namespace {

// Version 6: "device" lists [read, ordinal] pairs. A change of read n came before pad read n (read `count` is the
// endpoint). Older versions have no device field. The game's byte is 0 until the first read, so a change at read 0 is
// refused. So is a change of a game without its audio path ("audio" false).
void check_device(const Value &movie, std::size_t count) {
    const Value *device = movie.find("device");
    if (member(movie, "version").as_int() < AUDIO_VERSION) {
        if (device) fail("invalid native movie device");
        return;
    }
    if (!device || !device->is_array() || (!device->as_array().empty() && !member(movie, "audio").as_bool()))
        fail("invalid native movie device");
    std::int64_t read = -1, after = -1;
    std::size_t same = 0;
    for (const Value &pair : device->as_array()) {
        if (!pair.is_array() || pair.as_array().size() != 2 || !pair.as_array()[0].is_int() ||
            pair.as_array()[0].as_int() < std::max<std::int64_t>(read, 1) ||
            pair.as_array()[0].as_int() > std::int64_t(count))
            fail("invalid native movie device");
        same = pair.as_array()[0].as_int() == read ? same + 1 : 1;
        if (same > DEVICE_CHANGES_MAX) fail("invalid native movie device");
        read = pair.as_array()[0].as_int();
        after = check_changes(Value(Array{pair.as_array()[1]}), after);
    }
}

}  // namespace

void check_payload(const Value &movie) {
    check_version(movie);
    if (!is_text(member(movie, "rom_sha1"), US_SHA1)) fail("unsupported native movie ROM");
    check_seed_identity(movie);
    if (!is_sha256(member(movie, "final_sha256"))) fail("invalid final_sha256");
    const Value &samples = member(movie, "samples");
    const Value &states = member(movie, "states");
    if (!samples.is_array() || !states.is_array()) fail("native movie requires ordered samples and states");
    const Value &endpoint = member(movie, "endpoint");
    if (!has_exactly(endpoint, {"pad_count", "state"}) || !member(endpoint, "pad_count").is_int()) {
        fail("invalid native movie endpoint");
    }
    std::size_t n = samples.as_array().size();
    if (!n || states.as_array().size() != n || member(endpoint, "pad_count").as_int() != std::int64_t(n)) {
        fail("native movie pad count differs");
    }
    const int version = int(member(movie, "version").as_int());
    for (std::size_t i = 0; i < n; i++) {
        check_sample(samples.as_array()[i], version);
        check_state(states.as_array()[i], version);
    }
    check_state(member(endpoint, "state"), version);
    check_device(movie, n);
}

View wide_view(std::int64_t width, std::int64_t height) {
    if (width == 292 && height == 216) return std::nullopt;
    return std::array<std::int64_t, 2>{width, height};
}

std::int64_t movie_paks(const Value &movie) {
    return movie.find("version")->as_int() >= PAKS_VERSION ? movie.find("paks")->as_int() : 0;
}

Object view_fields(const View &view, int version, bool audio, std::int64_t boot_ports, std::int64_t paks,
                   const look::Start &look) {
    Object fields;
    if (version >= SONG_START_VERSION) {
        fields.emplace_back("version", version);
    } else {
        fields.emplace_back("version", view ? 2 : 1);
    }
    if (view) fields.emplace_back("view_aspect", Array{(*view)[0], (*view)[1]});
    if (version >= AUDIO_VERSION) fields.emplace_back("audio", audio);
    if (version >= PORTS_VERSION) fields.emplace_back("boot_ports", boot_ports);
    if (version >= PAKS_VERSION) fields.emplace_back("paks", paks);
    if (version >= LOOK_VERSION) fields.emplace_back("look", look::start_value(look));
    return fields;
}

Bytes read_file(const fs::path &path) {
    // Path.read_bytes: open(path, "rb") names the file in its error; a read error names none.
    Bytes data;
    char buffer[65536];
#ifdef _WIN32
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) raise_crt(GetLastError(), &path);
    while (true) {
        DWORD got = 0;
        if (!ReadFile(h, buffer, sizeof buffer, &got, nullptr)) {
            DWORD error = GetLastError();
            CloseHandle(h);
            raise_crt(error);
        }
        if (!got) break;
        data.append(buffer, got);
    }
    CloseHandle(h);
#else
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) raise_errno(errno, &path);
    struct stat info;
    if (::fstat(fd, &info) == 0 && S_ISDIR(info.st_mode)) {
        ::close(fd);
        raise_errno(EISDIR, &path);  // Python's open refuses a folder
    }
    while (true) {
        ssize_t got = ::read(fd, buffer, sizeof buffer);
        if (got < 0 && errno == EINTR) continue;
        if (got < 0) {
            int error = errno;
            ::close(fd);
            raise_errno(error);
        }
        if (!got) break;
        data.append(buffer, std::size_t(got));
    }
    ::close(fd);
#endif
    return data;
}

void write_file(const fs::path &path, const Bytes &data) {
    // Path.write_bytes: open(path, "wb") names the file in its error; write and close errors name none.
#ifdef _WIN32
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) raise_crt(GetLastError(), &path);
    std::size_t done = 0;
    while (done < data.size()) {
        DWORD chunk = DWORD(std::min<std::size_t>(data.size() - done, 1u << 30)), wrote = 0;
        if (!WriteFile(h, data.data() + done, chunk, &wrote, nullptr)) {
            DWORD code = GetLastError();
            CloseHandle(h);
            raise_crt(code);
        }
        done += wrote;
    }
    if (!CloseHandle(h)) raise_crt(GetLastError());
#else
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) raise_errno(errno, &path);
    std::size_t done = 0;
    while (done < data.size()) {
        ssize_t wrote = ::write(fd, data.data() + done, data.size() - done);
        if (wrote < 0) {
            if (errno == EINTR) continue;
            int code = errno;
            ::close(fd);
            raise_errno(code);
        }
        done += std::size_t(wrote);
    }
    if (::close(fd) != 0) raise_errno(errno);
#endif
}

void rename_file(const fs::path &from, const fs::path &to) {
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(), to.c_str(), 0)) raise_windows(GetLastError(), &from, &to);
#else
    if (::rename(from.c_str(), to.c_str()) != 0) raise_errno(errno, &from, &to);
#endif
}

std::optional<std::uint64_t> free_space(const fs::path &directory) {
    std::error_code error;
    const fs::space_info info = fs::space(directory, error);
    if (error || info.available == static_cast<std::uintmax_t>(-1)) return std::nullopt;
    return info.available;
}

Bytes verified_image(const fs::path &path, const std::string &digest) { return verified(path, Value(digest)); }

void save_session(const fs::path &directory, const Parent &parent, const Array &samples, const Array &states,
                  const Value &endpoint, const Bytes &final_eeprom, const Bytes &seed, const View &view,
                  int version, bool audio, const Array &device, std::int64_t boot_ports, std::int64_t paks,
                  const look::Start &look) {
    std::string seed_digest = sha256_hex(seed);
    if (seed.size() != EEPROM_SIZE) fail("incomplete native starting EEPROM");
    if (final_eeprom.size() != EEPROM_SIZE) fail("incomplete native final EEPROM");
    Value payload(view_fields(view, version, audio, boot_ports, paks, look));
    payload.set("rom_sha1", US_SHA1);
    payload.set("parent_movie_sha256", parent_value(parent));
    payload.set("seed_sha256", seed_digest);
    payload.set("final_sha256", sha256_hex(final_eeprom));
    payload.set("samples", samples);
    payload.set("states", states);
    payload.set("endpoint", endpoint);
    if (version >= AUDIO_VERSION) payload.set("device", device);
    check_payload(payload);
    payload.set("movie_sha256", sha256_hex(canonical_json(payload)));
    write_file(directory / "final.eep", final_eeprom);
    fs::path tmp = directory / ".native-movie.tmp";
    write_file(tmp, canonical_json(payload));
    verified_image(directory / "start.eep", seed_digest);
    rename_file(tmp, directory / "native-movie.json");
}

Value load_session(const fs::path &directory) {
    fs::path path = directory / "native-movie.json";
    Value movie;
    try {
        movie = json::parse(read_file(path), true);
    } catch (const FormatError &error) {
        // route.py read_json names the file with a repeated key.
        if (std::string_view(error.what()).substr(0, 13) == "duplicate key") fail(name_of(path) + ": " + error.what());
        throw;
    }
    if (!movie.is_object()) fail("invalid native movie fields");
    {
        static const char *const required[] = {"version", "rom_sha1", "parent_movie_sha256", "seed_sha256",
                                               "final_sha256", "samples", "states", "endpoint", "movie_sha256"};
        std::size_t count = movie.as_object().size();
        for (const char *optional : {"view_aspect", "audio", "device", "boot_ports", "paks", "look"})
            count -= movie.contains(optional) ? 1 : 0;
        bool good = count == std::size(required);
        for (const char *key : required) good = good && movie.contains(key);
        if (!good) fail("invalid native movie fields");
    }
    Value digest = member(movie, "movie_sha256");
    movie.erase("movie_sha256");
    if (!digest.is_string() || sha256_hex(canonical_json(movie)) != digest.as_string()) {
        fail("native movie digest differs");
    }
    check_payload(movie);
    verified(directory / "start.eep", member(movie, "seed_sha256"));
    verified(directory / "final.eep", member(movie, "final_sha256"));
    movie.set("movie_sha256", digest);
    return movie;
}

RecordJournal::RecordJournal(const fs::path &directory, const Parent &parent, const Bytes &seed)
    : path_(directory / JOURNAL_NAME) {
    identity_ = Value(Object{{"format", JOURNAL_FORMAT},
                             {"version", 1},
                             {"rom_sha1", US_SHA1},
                             {"status", "incomplete"},
                             {"parent_movie_sha256", parent_value(parent)},
                             {"seed_sha256", sha256_hex(seed)}});
    check_seed_identity(identity_);
    verified_image(directory / "start.eep", member(identity_, "seed_sha256").as_string());
}

namespace {
std::atomic<bool> gTestWriteHold{false};
}  // namespace

void set_test_write_hold(bool on) { gTestWriteHold = on; }

// The queue of RecordJournal and its threads.
struct RecordJournal::Writer {
    std::mutex mutex;
    std::condition_variable changed;
    // The rows in their order, each with its pad count (-1 for the header). The first one is being written.
    std::deque<std::pair<std::string, std::int64_t>> rows;
    bool stopping = false;
    // A signal came, or the signals cannot be caught (write_through()): from then on each boundary waits until its row
    // is written, as before the queue.
    bool synchronous = false;
    bool closed = false;  // close() wrote every row and stopped the thread
    std::uint64_t queued = 0;  // the rows put in the queue
    std::uint64_t done = 0;    // the rows that left it: written, or dropped after a write error
    std::exception_ptr error;  // the first write error
    std::int64_t written = 0;  // the pad count of the last row in the file
    int waiting = 0;    // the threads in wait(), for set_test_write_hold()
    bool full = false;  // a boundary waited for room, for the test's note
    std::thread thread;

    // Waits for the journal's thread until `ready`, at most `seconds` if they are given.
    template<class Ready> void wait(std::unique_lock<std::mutex> &hold, Ready ready,
                                    std::optional<double> seconds = std::nullopt) {
        if (ready()) return;
        waiting++;
        if (gTestWriteHold) changed.notify_all();
        if (seconds) changed.wait_for(hold, std::chrono::duration<double>(*seconds), ready);
        else changed.wait(hold, ready);
        waiting--;
    }
};

RecordJournal::~RecordJournal() { close(); }

void RecordJournal::open() {
#ifdef _WIN32
    // Python's open(path, "xb"): create a new file only, shared for reading and writing as the C runtime opens it.
    HANDLE h = CreateFileW(path_.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) raise_crt(GetLastError(), &path_);
    file_ = h;
#else
    file_ = ::open(path_.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (file_ < 0) raise_errno(errno, &path_);
#endif
    writer_ = std::make_unique<Writer>();
    Writer &w = *writer_;
    w.thread = std::thread([this, &w] {
        std::unique_lock<std::mutex> hold(w.mutex);
        for (;;) {
            w.changed.wait(hold, [&w] {
                return w.stopping || (!w.rows.empty() && (!gTestWriteHold || w.waiting));
            });
            if (w.rows.empty()) return;
            // A deque keeps its elements in place when rows are added at its end.
            const auto &[row, pads] = w.rows.front();
            hold.unlock();
            try {
                write_row(row);
            } catch (...) {
                hold.lock();
                w.error = std::current_exception();
                w.rows.clear();
                w.done = w.queued;
                w.changed.notify_all();
                return;
            }
            hold.lock();
            if (pads >= 0) w.written = pads;
            w.rows.pop_front();
            w.done++;
            w.changed.notify_all();
        }
    });
}

void RecordJournal::write_through() {
    if (!writer_) return;
    std::lock_guard<std::mutex> hold(writer_->mutex);
    writer_->synchronous = true;
}

void RecordJournal::drain(double seconds) {
    if (!writer_) return;
    Writer &w = *writer_;
    std::unique_lock<std::mutex> hold(w.mutex);
    // In one hold of the mutex: the rows that wait now are the target, and every later row waits for itself (write()).
    w.synchronous = true;
    const std::uint64_t target = w.queued;
    w.wait(hold, [&w, target] { return w.done >= target || bool(w.error); }, seconds);
}

void RecordJournal::check() {
    // With the writer's mutex held, or after its thread ended.
    Writer &w = *writer_;
    // Each later boundary and flush() throws it again, as each write call of the synchronous journal failed: no row is
    // written after it. Play ends then, or it goes on without a recording and calls neither of them again.
    if (w.error) {
        pad_count_ = w.written;
        std::rethrow_exception(w.error);
    }
}

void RecordJournal::flush() {
    if (!writer_) return;
    Writer &w = *writer_;
    std::unique_lock<std::mutex> hold(w.mutex);
    w.wait(hold, [&w] { return w.rows.empty() || w.error; });
    check();
}

std::int64_t RecordJournal::pad_count() const {
    if (!writer_) return pad_count_;
    std::lock_guard<std::mutex> hold(writer_->mutex);
    return writer_->error ? writer_->written : pad_count_;
}

std::exception_ptr RecordJournal::error() const {
    if (!writer_) return nullptr;
    std::lock_guard<std::mutex> hold(writer_->mutex);
    return writer_->error;
}

void RecordJournal::close() {
    // The writer stays until the journal goes, so that drain() on the session's signal thread can run while close()
    // writes the rows that wait, and after it.
    if (writer_ && writer_->thread.joinable()) {
        {
            std::lock_guard<std::mutex> hold(writer_->mutex);
            writer_->stopping = true;
        }
        writer_->changed.notify_all();
        writer_->thread.join();  // every row first
        std::lock_guard<std::mutex> hold(writer_->mutex);
        writer_->closed = true;
        if (writer_->error) pad_count_ = writer_->written;
    }
#ifdef _WIN32
    if (file_) CloseHandle(file_);
    file_ = nullptr;
#else
    if (file_ >= 0 && ::close(file_) != 0 && errno != EINTR && writer_) {
        // Some disks tell a failed write only here.
        const int code = errno;
        std::lock_guard<std::mutex> hold(writer_->mutex);
        try {
            if (!writer_->error) raise_errno(code);
        } catch (...) {
            writer_->error = std::current_exception();
        }
    }
    file_ = -1;
#endif
}

namespace {
std::atomic<long long> gTestWriteDelayMs{0};
}  // namespace

void set_test_write_delay(long long milliseconds) { gTestWriteDelayMs = milliseconds; }

void RecordJournal::write(const Value &value, std::int64_t pads) {
    std::string row = canonical_json(value);
    if (!writer_) raise_errno(EBADF);  // not open, as a write to a closed file
    Writer &w = *writer_;
    std::unique_lock<std::mutex> hold(w.mutex);
    if (w.closed) raise_errno(EBADF);
    // A full queue: wait for the disk, as every boundary waited before.
    w.wait(hold, [&w] {
        const bool room = w.rows.size() < JOURNAL_QUEUE_ROWS || w.error;
        if (gTestWriteHold && !w.full && !room) {
            w.full = true;
            std::fprintf(stderr, "test journal full: %zu rows wait\n", w.rows.size());
            std::fflush(stderr);
        }
        return room;
    });
    check();
    w.rows.emplace_back(std::move(row), pads);
    const std::uint64_t mine = ++w.queued;
    w.changed.notify_all();
    // The flag of the session's handler (launcher/session_signals.h), read after the row is in the queue: a signal
    // that comes later finds the row in the queue of the signal thread's drain().
    if (signals::signalled()) w.synchronous = true;
    if (w.synchronous) {
        // The game's answer is in the queue: the end of a session that waits for it goes on to the journal's drain,
        // which writes this row too, in the same time limit.
        signals::answered();
        // After a signal: the row is in the file before the boundary returns.
        w.wait(hold, [&w, mine] { return w.done >= mine || w.error; });
        check();
    }
}

void RecordJournal::write_row(const std::string &row) {
    if (const long long delay = gTestWriteDelayMs) std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    if (reserve) {
        const auto left = free_space(path_.parent_path());
        if (left && *left < reserve) raise_errno(ENOSPC);
    }
    // One write call, as Python's unbuffered FileIO.write. A disk that becomes full takes a part of the row and gives
    // no reason (a short write): the write of the rest then fails with the reason.
    std::size_t done = 0;
    while (done < row.size()) {
#ifdef _WIN32
        DWORD wrote = 0;
        if (!WriteFile(file_, row.data() + done, DWORD(row.size() - done), &wrote, nullptr)) raise_crt(GetLastError());
#else
        ssize_t wrote;
        do {
            // Python retries a write that a signal interrupted (PEP 475)
            wrote = ::write(file_, row.data() + done, row.size() - done);
        } while (wrote < 0 && errno == EINTR);
        if (wrote < 0) raise_errno(errno);
#endif
        if (!wrote) throw FileError("short write to " + name_of(path_));
        done += std::size_t(wrote);
    }
}

void RecordJournal::boundary(const Value &state, const std::optional<Value> &previous_sample,
                             const std::vector<std::uint32_t> &device) {
    check_state(state, version);
    Value row(Object{{"state", state}});
    if (!device.empty()) {
        // The game reports no change at its first read or without its audio path (check_device).
        if (version < AUDIO_VERSION || !audio || !previous_sample) fail("invalid native device changes");
        Array changes(device.begin(), device.end());
        ordinal_ = check_changes(Value(changes), ordinal_);
        row.set("device", std::move(changes));
    }
    if (previous_sample) {
        check_sample(*previous_sample, version);
        row.set("pad_count", pad_count_ + 1);
        row.set("previous_pad", *previous_sample);
        write(row, pad_count_ + 1);
        pad_count_++;
    } else {
        // The game reports its view when it starts, so the header waits for the first boundary.
        for (auto &field : view_fields(view, version, audio, boot_ports, paks, look))
            identity_.set(field.first, field.second);
        check_version(identity_);
        write(Value(Object{{"identity", identity_}, {"sha256", sha256_hex(canonical_json(identity_))}}));
        row.set("pad_count", 0);
        row.set("previous_pad", nullptr);
        write(row, 0);
        flush();
    }
}

Value journal_row(std::string_view line) {
    // json.loads(bytes): it keeps the last of repeated keys, drops a BOM and lets encoded surrogates pass. Such a line
    // is never canonical, so it fails below with Python's text.
    Value row = json::parse_bytes(line);
    if (canonical_json(row) != line || !row.is_object()) fail("invalid native journal row");
    return row;
}

Value load_prefix(const fs::path &directory) {
    fs::path path = directory / JOURNAL_NAME;
    Bytes data = read_file(path);
    Array samples, states;
    Value endpoint;
    Sha256 digest;
    std::int64_t discarded = 0;

    std::size_t end = data.find('\n');
    if (end == Bytes::npos) fail(name_of(path) + " has no complete journal header");
    std::string_view text(data);
    std::string_view line = text.substr(0, end + 1);
    Value header = journal_row(line);
    {
        bool good = has_exactly(header, {"identity", "sha256"});
        const Value *identity = good ? header.find("identity") : nullptr;
        good = good && identity->is_object();
        if (good) {
            static const char *const required[] = {"format", "version", "rom_sha1", "status", "parent_movie_sha256",
                                                   "seed_sha256"};
            std::size_t count = identity->as_object().size() - (identity->contains("view_aspect") ? 1 : 0) -
                                (identity->contains("audio") ? 1 : 0) - (identity->contains("boot_ports") ? 1 : 0) -
                                (identity->contains("paks") ? 1 : 0) - (identity->contains("look") ? 1 : 0);
            good = count == std::size(required);
            for (const char *key : required) good = good && identity->contains(key);
        }
        good = good && is_text(member(header, "sha256"), sha256_hex(canonical_json(*identity)).c_str()) &&
               is_text(member(*identity, "format"), JOURNAL_FORMAT) && is_text(member(*identity, "rom_sha1"), US_SHA1) &&
               is_text(member(*identity, "status"), "incomplete");
        if (!good) fail("invalid native journal identity");
    }
    const Value identity = member(header, "identity");
    check_version(identity);
    verified(directory / "start.eep", member(identity, "seed_sha256"));
    check_seed_identity(identity);
    digest.update(line);

    const bool audio = member(identity, "version").as_int() >= AUDIO_VERSION;
    const bool changing = audio && member(identity, "audio").as_bool();  // rows after the first: device changes
    Array device;
    std::int64_t ordinal = -1;
    std::size_t at = end + 1;
    for (std::int64_t n = 0; at < text.size(); n++) {
        end = text.find('\n', at);
        if (end == std::string_view::npos) {
            discarded = std::int64_t(text.size() - at);
            break;
        }
        line = text.substr(at, end + 1 - at);
        at = end + 1;
        Value row = journal_row(line);
        const Value *changes = row.find("device");
        if (!(changes && changing && n ? has_exactly(row, {"pad_count", "state", "previous_pad", "device"})
                               : has_exactly(row, {"pad_count", "state", "previous_pad"})) ||
            !member(row, "pad_count").is_int() || member(row, "pad_count").as_int() != n) {
            fail("invalid native journal boundary " + std::to_string(n));
        }
        if (changes) {
            ordinal = check_changes(*changes, ordinal);
            for (const Value &k : changes->as_array()) device.push_back(Value(Array{n, k}));
        }
        const Value &state = member(row, "state");
        const Value &pad = member(row, "previous_pad");
        check_state(state, int(member(identity, "version").as_int()));
        if (!endpoint.is_null()) {
            if (!pad.is_array()) fail("missing pad at native journal boundary " + std::to_string(n));
            check_sample(pad, int(member(identity, "version").as_int()));
            states.push_back(member(endpoint, "state"));
            samples.push_back(pad);
        } else if (!pad.is_null()) {
            fail("unexpected pad at the initial native journal boundary");
        }
        endpoint = Value(Object{{"pad_count", n}, {"state", state}});
        digest.update(line);
    }
    if (samples.empty()) fail(name_of(path) + " has no confirmed game input");
    Value result = identity;
    result.set("samples", std::move(samples));
    result.set("states", std::move(states));
    result.set("endpoint", endpoint);
    if (audio) result.set("device", std::move(device));
    result.set("confirmed_prefix_sha256", digest.hexdigest());
    result.set("discarded_tail_bytes", discarded);
    return result;
}

Value recovery_receipt(const Value &prefix, std::int64_t recovered_pad_count) {
    return Value(Object{{"confirmed_prefix_sha256", member(prefix, "confirmed_prefix_sha256")},
                        {"discarded_tail_bytes", member(prefix, "discarded_tail_bytes")},
                        {"version", 1},
                        {"recovered_pad_count", recovered_pad_count}});
}

namespace {

bool is_folder(const fs::path &path) {
#ifdef _WIN32
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat info;
    return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
#endif
}

// Path.mkdir(parents=True, exist_ok=True) with the default mode 0o777: a missing parent is made first, and an error
// counts only if the path is not a folder afterwards (pathlib does not trust EEXIST alone).
void make_folders(const fs::path &path, bool parents = true) {
#ifdef _WIN32
    if (CreateDirectoryW(path.c_str(), nullptr)) return;  // os.mkdir sets a DACL only for the mode 0o700
    DWORD error = GetLastError();
    bool missing = error == ERROR_PATH_NOT_FOUND || error == ERROR_FILE_NOT_FOUND;
#else
    if (::mkdir(path.c_str(), 0777) == 0) return;
    int error = errno;
    bool missing = error == ENOENT;
#endif
    fs::path parent = path.has_relative_path() ? path.parent_path() : path;
    if (parent.empty()) parent = ".";  // PurePath("a").parent
    if (missing && parents && parent != path) {
        make_folders(parent);
        make_folders(path, false);
        return;
    }
    if (is_folder(path)) return;
#ifdef _WIN32
    raise_windows(error, &path);
#else
    raise_errno(error, &path);
#endif
}

// os.mkdir(path, 0o700). On Windows, Python 3.12.4 and later give the folder this protected DACL: full control for
// SYSTEM, the Administrators and the owner only (CPython Modules/posixmodule.c, os_mkdir_impl, v3.12.8 line 5367).
// Returns 0, or the error: the Windows error code on Windows, errno elsewhere.
long make_private(const fs::path &path) {
#ifdef _WIN32
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;OW)",
                                                              SDDL_REVISION_1, &descriptor, nullptr)) {
        return long(GetLastError());
    }
    SECURITY_ATTRIBUTES attributes{sizeof attributes, descriptor, FALSE};
    BOOL made = CreateDirectoryW(path.c_str(), &attributes);
    DWORD code = GetLastError();
    LocalFree(descriptor);
    return made ? 0 : long(code);
#else
    return ::mkdir(path.c_str(), 0700) == 0 ? 0 : errno;
#endif
}

[[noreturn]] void raise_made(long code, const fs::path &path) {
#ifdef _WIN32
    raise_windows(DWORD(code), &path);
#else
    raise_errno(int(code), &path);
#endif
}

}  // namespace

void make_private_folder(const fs::path &path) {
    long code = make_private(path);
    if (!code) return;
#ifdef _WIN32
    const bool missing = code == ERROR_PATH_NOT_FOUND || code == ERROR_FILE_NOT_FOUND;
#else
    const bool missing = code == ENOENT;
#endif
    fs::path parent = path.has_relative_path() ? path.parent_path() : path;
    if (parent.empty()) parent = ".";  // PurePath("a").parent
    if (!missing || parent == path) raise_made(code, path);
    make_folders(parent);
    code = make_private(path);
    if (code) raise_made(code, path);
}

fs::path new_session(const fs::path &base, std::time_t now) {
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &local);
    make_folders(base);
    for (int n = 1;; n++) {
        fs::path path = base / (n == 1 ? std::string(stamp) : std::string(stamp) + "-" + std::to_string(n));
        // path.mkdir(mode=0o700, exist_ok=False); a FileExistsError tries the next name.
        const long code = make_private(path);
        if (!code) return path;
#ifdef _WIN32
        if (code != ERROR_ALREADY_EXISTS) raise_made(code, path);
#else
        if (code != EEXIST) raise_made(code, path);
#endif
    }
}

}  // namespace movie
}  // namespace launcher
