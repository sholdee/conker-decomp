// Native pad movies and their journal, byte for byte as port/oracle/native_movie.py and port/tools/play write them.
// State i is measured just before input i. The checks, their order and their texts follow native_movie.py, so that
// the native launcher accepts and refuses the same files as Python play. The one exception is in launcher/json.h:
// an integer player coordinate of 2^63 or more, which play never writes.
//
// The files of a session folder (the format of port/oracle/native_movie.py):
//   start.eep             the 2,048-byte starting EEPROM
//   native-partial.jsonl  the journal: a header line, then one canonical JSON line per confirmed game boundary
//   native-movie.json     the finished movie, canonical JSON, written as .native-movie.tmp and renamed
//   final.eep             the 2,048-byte EEPROM that the game sent at the movie's end
//   recovery.json         the receipt of a recovery from a journal
#pragma once

#include "launcher/json.h"
#include "launcher/look.h"

#include <array>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace launcher {
namespace movie {

namespace fs = std::filesystem;

// route.py US_SHA1, and the SHA-256 of a blank EEPROM (2,048 bytes of 0xFF).
extern const char *const US_SHA1;
extern const char *const BLANK_SHA256;
// In place of a parent movie: ordinary play started from the player's save.
extern const char *const PLAYER_SAVE;
extern const char *const JOURNAL_NAME;    // "native-partial.jsonl"
extern const char *const JOURNAL_FORMAT;  // "native-pad-boundaries"
constexpr int SONG_START_VERSION = 3;
// Version 6 adds the game's audio inputs: "audio" (the game's audio path) and "device" (the device byte changes that
// the game used, as AI buffer ordinals). The game reports changes only with its audio path, so the journal and the movie
// refuse changes with "audio" false. It has one controller and no pak.
constexpr int AUDIO_VERSION = 6;
// Version 7: version 6 with up to four controllers (native_movie.PORTS_VERSION). boot_ports is the game's boot mask,
// and each sample lists the pad of each of the four ports, null for a port that does not answer at that read. paks
// is a bit for each port whose controller has a Rumble Pak (native_movie.PAKS_VERSION, PORT_LIVE_PAKS), inside
// boot_ports, 0 for none. Versions 4 and 5 were the ports and the paks alone, before they joined
// version 6: no reader takes them.
constexpr int PORTS_VERSION = 7;
constexpr int PAKS_VERSION = PORTS_VERSION;
// The version of a new movie without the look input.
constexpr int CURRENT_VERSION = PORTS_VERSION;
// Version 8: version 7 of a game with a modern control (launcher/look.h). "look" has the features and the speeds at the
// start, each sample has the look input as a fifth entry, and each state has "view": where player 1's camera is and
// looks. A session without a modern control writes version 7.
constexpr int LOOK_VERSION = 8;
// The most device changes between two pad reads (PORT_DEVICE_CHANGES_MAX, port/include/port/oracle.h).
constexpr std::size_t DEVICE_CHANGES_MAX = 4096;
constexpr int PORTS = 4;
// The live word of a port that does not answer (port/include/port/os.h, PORT_LIVE_PAD_ABSENT).
constexpr std::uint32_t ABSENT_PAD_WORD = 0xFFFFFFFFu;
constexpr std::size_t EEPROM_SIZE = 2048;
// The game's state record: MOVIE_STATE = struct.Struct("<4i3f") in play.
constexpr std::size_t GAME_STATE_SIZE = 28;

using Bytes = std::string;

// One pad: the N64 buttons and the signed stick X and Y.
struct Pad {
    std::int64_t buttons = 0, x = 0, y = 0;
};
// The pads of one read, one per port: nullopt for a port that does not answer.
using Ports = std::array<std::optional<Pad>, PORTS>;

// A widescreen aspect [w, h]. None (std::nullopt) is the original 4:3 view.
using View = std::optional<std::array<std::int64_t, 2>>;
// parent_movie_sha256: null (nullopt), 64 hex digits, or PLAYER_SAVE.
using Parent = std::optional<std::string>;

// The state as play builds it: movie_state(*MOVIE_STATE.unpack(raw)). The game's three f32 coordinates widen to
// double, and Python writes the repr of that double.
json::Value state_from_game(const unsigned char raw[GAME_STATE_SIZE]);
json::Value state_value(std::int64_t level, std::int64_t checkpoint_spawn, std::int64_t frontend,
                        std::int64_t cutscene, double x, double y, double z);
json::Value pad_value(const Pad &pad);
// The sample of a read in a movie of that version: port 1's pad before version 7 (port 1 must answer), else the four
// ports with null for a port that does not answer.
// Version 8 adds the look input (look::entry).
json::Value sample_value(const Ports &ports, int version, const json::Value &look = json::Value(nullptr));
// native_movie.port_pads: the pad of each port of a checked sample.
Ports sample_ports(const json::Value &sample, int version);
// native_movie.pad_words: port 1's live word before version 7, else one per port (ABSENT_PAD_WORD for none).
std::vector<std::uint32_t> pad_words(const json::Value &sample, int version);

// native_movie.py checks. Each throws FormatError with Python's text.
void check_state(const json::Value &state, int version = CURRENT_VERSION);
// live_movie.check_sample([0, *pad]) for a pad of a one-controller movie.
void check_pad(const json::Value &pad);
// native_movie.check_pads: a sample of a movie of that version.
void check_sample(const json::Value &sample, int version);
void check_seed_identity(const json::Value &identity);
void check_version(const json::Value &movie);
void check_payload(const json::Value &movie);
// wide_view: the aspect that the game reports, None for 292:216.
View wide_view(std::int64_t width, std::int64_t height);
// view_fields: {"version": ...}, "view_aspect" if any, "audio" from version 6, and "boot_ports" and "paks" from
// version 7, "look" from version 8 (a recovery keeps the version of its journal).
json::Object view_fields(const View &view, int version = CURRENT_VERSION, bool audio = false,
                         std::int64_t boot_ports = 1, std::int64_t paks = 0, const look::Start &look = {});
// check_changes: the device changes of one read, increasing AI buffer ordinals above `after`. Returns the last.
std::int64_t check_changes(const json::Value &changes, std::int64_t after = -1);
// native_movie.movie_paks: the pak mask that a replay gives the game, 0 before version 7.
std::int64_t movie_paks(const json::Value &movie);

std::string sha256_hex(const Bytes &data);
// live_movie.py canonical_json.
inline std::string canonical_json(const json::Value &value) { return json::canonical(value); }

// File access with Python's meaning. Each call throws FileError with the text of Python's OSError: "[Errno N] TEXT"
// from the C library (on Windows the system error mapped to errno as the C runtime does), or "[WinError N] TEXT" for
// os.mkdir and os.rename on Windows; then ": 'FILE'" and " -> 'FILE'" with Python's repr() of each name it gives.
// Python names the file for open, mkdir and rename, and none for a read, write or close error.
[[noreturn]] void os_error(int errnum, const fs::path *a = nullptr, const fs::path *b = nullptr);
Bytes read_file(const fs::path &path);
// Path.write_bytes: create or truncate, write all.
void write_file(const fs::path &path, const Bytes &data);
// Path.rename (os.rename): replaces the target on Linux, fails if it exists on Windows.
void rename_file(const fs::path &from, const fs::path &to);
// verified_image: the 2,048-byte image whose SHA-256 is `digest`, else FormatError "<name> differs from the native movie".
Bytes verified_image(const fs::path &path, const std::string &digest);

// save_session: check the payload, write final.eep and .native-movie.tmp, check start.eep, rename to
// native-movie.json. `samples` and `states` are lists of sample_value and state values; `endpoint` is
// {"pad_count", "state"}. Version 6 also stores `audio` and `device`, the [read, ordinal] pairs of the changes, and
// version 7 `boot_ports`, and version 8 `look`.
void save_session(const fs::path &directory, const Parent &parent, const json::Array &samples,
                  const json::Array &states, const json::Value &endpoint, const Bytes &final_eeprom,
                  const Bytes &seed, const View &view = std::nullopt, int version = CURRENT_VERSION,
                  bool audio = false, const json::Array &device = {}, std::int64_t boot_ports = 1,
                  std::int64_t paks = 0, const look::Start &look = {});

// load_session: the movie with all of its checks (route.py read_json refuses a repeated key). Returns the object
// of native-movie.json, movie_sha256 included.
json::Value load_session(const fs::path &directory);

// The rows that may wait for the disk. A thread of the journal writes them,
// so that a slow write call does not hold the game, which waits for its next pad while the launcher works.
// When this many rows wait, the next boundary waits for the disk, as every boundary did
// before: no row is ever dropped. At about 30 pads a second it covers about 1 s of a stalled disk; the slowest journal
// write that was measured in play took 236 ms. It is also the most that a killed launcher can lose (RecordJournal).
constexpr std::size_t JOURNAL_QUEUE_ROWS = 32;
// The free space that a recording of ordinary play leaves for the player's save (RecordJournal::reserve): room for the
// save, its older copy and the disk's own records. The journal looks before each row, on its own thread: a few rows are
// already the block that the save needs.
constexpr std::uint64_t SAVE_RESERVE = 1 << 20;

// RecordJournal: appends confirmed game boundaries. Each row is one write call to an unbuffered file, with the bytes
// that native_movie.RecordJournal writes (Python play writes each row before the game goes on). boundary() checks its
// row and puts it in a queue of at most JOURNAL_QUEUE_ROWS rows; a thread of the journal writes the rows in their
// order. The promise:
// - The header and the first row are on the disk before boundary() returns the first time.
// - flush() returns when every row is written; play calls it where the recording ends. close() writes every row that
//   waits first. So when the game ends, fails or is closed, at Ctrl+C and at every error of play, the journal has
//   every confirmed pad, as before.
// - SIGTERM and SIGHUP (Linux: the terminal closes, the desktop session ends) go to the session's owner of the signals
//   (launcher/session_signals.h), which play makes before the journal and removes after the player's save closed. Its
//   handler sets a flag, which each boundary reads: from then on each boundary returns only after its row is written,
//   as before the queue. Its signal thread stops play first (the game gets no more pads), then a helper thread calls
//   drain(), which writes the rows that wait (for at most signals::END_WAIT_SECONDS with the wait for the game's
//   answer), before the save's last write and before the signal ends the launcher. So the journal has every confirmed
//   pad whenever the launcher ends after the signal, unless the disk did not write the rows in that time: the rows
//   that still wait then are lost.
// - If the session cannot take the signals (no pipe for its signal thread), play calls write_through(): the journal is
//   synchronous for the whole recording.
// - The close of the console, a logoff and a shutdown (Windows) take the same way as SIGTERM and SIGHUP.
// - A launcher that is killed without a signal that it can catch (SIGKILL, a fault of the launcher, Windows'
//   TerminateProcess) loses the rows that still wait: at most JOURNAL_QUEUE_ROWS rows, the last confirmed pads. In
//   play, with a pad every 33 ms, a row usually waits only for its own write call.
// - A write error is thrown by the next boundary() or flush(), with the text it had, and again by each later one, as
//   each write call of the synchronous journal failed. The rows after it are not written, and pad_count() is then the
//   number of pads in the file. close() throws nothing. The error is the reason (a full disk), also if the disk first
//   took a part of a row. --recover ignores that part. In ordinary play the error ends only the recording
//   (play/movie_loop.cpp movie_play): play closes the journal then and goes on without it.
class RecordJournal {
public:
    // Checks the seed identity and start.eep. open() creates the journal, which must not exist yet.
    RecordJournal(const fs::path &directory, const Parent &parent, const Bytes &seed);
    ~RecordJournal();
    RecordJournal(const RecordJournal &) = delete;
    RecordJournal &operator=(const RecordJournal &) = delete;

    void open();
    // Writes the rows that wait, then closes the file.
    void close();
    // Waits until every row is in the file.
    void flush();
    // From now on each boundary waits until its row is written, for the rest of the recording.
    void write_through();
    // The step of the session's signal thread (launcher/session_signals.h): from now on each boundary waits until its
    // row is written, and this waits until the rows that wait now are written, for at most `seconds`. It may run on
    // another thread, also while close() runs and after it, until the journal goes.
    void drain(double seconds);
    // The launcher sets a widescreen aspect, from version 6 the audio path and from version 7 the game's boot mask
    // before the first boundary. Tests write older versions.
    View view;
    bool audio = false;
    int version = CURRENT_VERSION;
    std::int64_t boot_ports = 1;
    std::int64_t paks = 0;
    look::Start look;  // version 8
    // Ordinary play: the bytes of free space that the journal leaves on its disk, for the player's save. With less, a
    // row is the write error of a full disk (ENOSPC). 0: none. Set it before the first boundary.
    std::uint64_t reserve = 0;
    // A boundary: the game's state before a pad read. previous_sample is the sample (sample_value) of the read before
    // it, or none at the first boundary, which also writes the header. `device`: the device changes that the game
    // reported with the state (version 6).
    void boundary(const json::Value &state, const std::optional<json::Value> &previous_sample,
                  const std::vector<std::uint32_t> &device = {});
    // The confirmed pads. After a write error: the pads in the file.
    std::int64_t pad_count() const;
    // The write error, or nothing. After close() it is final: close() throws nothing. Any thread can ask.
    std::exception_ptr error() const;
    const fs::path &path() const { return path_; }

private:
    struct Writer;
    // Puts one row in the queue. pads: the pad count of the row, or -1 for the header.
    void write(const json::Value &row, std::int64_t pads = -1);
    // One write call of a row, on the writer's thread.
    void write_row(const std::string &row);
    void check();
    fs::path path_;
    std::int64_t pad_count_ = 0;
    std::int64_t ordinal_ = -1;  // the last device change
    json::Value identity_;
    std::unique_ptr<Writer> writer_;
#ifdef _WIN32
    void *file_ = nullptr;
#else
    int file_ = -1;
#endif
};

// The free space of the disk of a folder in bytes, for this user, or nothing if the system does not tell it.
std::optional<std::uint64_t> free_space(const fs::path &directory);

// For the tests only (the SLOPRANO64_TEST line "journal-delay MS"): each write call of a RecordJournal row waits this
// many milliseconds first, as on a slow disk. 0, the default, waits not at all.
void set_test_write_delay(long long milliseconds);
// For the tests only (the line "journal-hold"): the journal's thread writes a row only while another thread waits for
// it, as a disk that is slower than any game. So the queue always fills, at any speed of the machine. The first
// boundary that waits for room writes "test journal full: N rows wait" to stderr. Call it before any thread starts.
void set_test_write_hold(bool on);

// journal_row: one journal line (with its "\n") that must be the canonical form of its own parse, and an object.
json::Value journal_row(std::string_view line);

// load_prefix: the pads followed by a complete measured boundary. The identity's fields, then samples, states,
// endpoint, confirmed_prefix_sha256 and discarded_tail_bytes, as the dict that native_movie.load_prefix returns.
json::Value load_prefix(const fs::path &directory);

// The recovery.json that play writes after a recovery saved its movie.
json::Value recovery_receipt(const json::Value &prefix, std::int64_t recovered_pad_count);

// new_session in play: a new folder base/YYYYMMDD-HHMMSS (local time `now`), or with -2, -3 ... if that exists.
// Making the folder is the claim on its name. Its access is the owner's only, as Python's mkdir(mode=0o700) gives:
// mode 0700 on Linux, and on Windows the protected DACL of Python 3.12.4 and later (SYSTEM, Administrators and the
// owner of the folder). base is made first as Path.mkdir(parents=True, exist_ok=True) makes it, with the same errors: a
// file in the way, a parent that is a file, no access, a full disk.
fs::path new_session(const fs::path &base, std::time_t now);

// Path.mkdir(mode=0o700, parents=True, exist_ok=False), as play makes the folder of --record and --out: the folder
// with the access of new_session, and its missing parents first as Path.mkdir makes them. An existing folder is an
// error ("[Errno 17] File exists: 'PATH'"), as every other error of the last step.
void make_private_folder(const fs::path &path);

}  // namespace movie
}  // namespace launcher
