// The native side of the comparison with Python (tests/compare_python.py). Each command reads its input from files
// or stdin and writes bytes to stdout, which the Python driver compares with what Python play and native_movie.py
// make from the same input. All input and output is binary.
//
//   core_probe hashes            stdin: one hex line per message; out: "SHA1 SHA256" per line
//   core_probe floats            stdin: "R BITS TEXT" (repr and read back) or "P TEXT BITS" (read only) lines;
//                                out: the count, and each mismatch
//   core_probe json STRICT LIST  for each file named in LIST (one path a line): "OK " + dumps, or "ERROR " + message
//                                (STRICT 1 refuses repeated keys, as route.py read_json)
//   core_probe record LIST       for each "SPEC<tab>DIR" line: play's recording path (start.eep, the journal,
//                                save_session) into DIR; out: "OK" or "ERROR ..." per line
//   core_probe load LIST         for each folder named in LIST: "OK " + dumps(load_session), or "ERROR ..."
//   core_probe prefix LIST       for each folder named in LIST: "OK " + dumps(load_prefix), or "ERROR ..."
//   core_probe recover LIST      for each "SRC<tab>DIR<tab>POLLS" line: a recovery that replayed the prefix of SRC,
//                                recovery.json and the movie in DIR; out: "OK" or "ERROR ..." per line
//   core_probe session BASE TIME COUNT  out: the names of COUNT new sessions at TIME (seconds since 1970)
//   core_probe acl DIR           Windows: the DACL of DIR in SDDL, or "none" if the system keeps none
//   core_probe plainmkdir DIR    Windows: CreateDirectoryW with no security attributes, the control for acl
#include "launcher/json.h"
#include "launcher/movie.h"
#include "launcher/sha.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>
#endif

namespace json = launcher::json;
namespace movie = launcher::movie;
namespace fs = std::filesystem;

namespace {

std::string unhex(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        out += char(std::stoi(std::string(text.substr(i, 2)), nullptr, 16));
    }
    return out;
}

std::uint64_t bits_of(double d) {
    std::uint64_t u;
    std::memcpy(&u, &d, 8);
    return u;
}

double from_bits(std::uint64_t u) {
    double d;
    std::memcpy(&d, &u, 8);
    return d;
}

void out(const std::string &text) { std::fwrite(text.data(), 1, text.size(), stdout); }

std::string error_line(const std::exception &e) {
    std::string text = e.what();
    for (char &c : text) {
        if (c == '\n') c = ' ';
    }
    return "ERROR " + text + "\n";
}

int hashes() {
    std::string line;
    while (std::getline(std::cin, line)) {
        std::string data = unhex(line);
        out(launcher::sha1_hex(data) + " " + launcher::sha256_hex(data) + "\n");
    }
    return 0;
}

int floats() {
    std::string line;
    long checks = 0, bad = 0;
    while (std::getline(std::cin, line)) {
        if (line.size() < 3) continue;
        std::size_t space = line.find(' ', 2);
        std::string a = line.substr(2, space - 2), b = line.substr(space + 1);
        std::string problem;
        if (line[0] == 'R') {
            double d = from_bits(std::stoull(a, nullptr, 16));
            std::string text = json::float_repr(d);
            if (text != b) problem = "repr " + a + " gives " + text + ", Python " + b;
            double back;
            if (!json::parse_float(b, back) || bits_of(back) != bits_of(d)) problem += " read of " + b + " differs";
        } else {
            double back = 0;
            std::uint64_t want = std::stoull(b, nullptr, 16);
            if (!json::parse_float(a, back)) {
                problem = "refused " + a;
            } else if (bits_of(back) != want) {
                char buf[64];
                std::snprintf(buf, sizeof buf, "%016llx", (unsigned long long)bits_of(back));
                problem = "read of " + a.substr(0, 80) + " gives " + buf + ", Python " + b;
            }
        }
        checks++;
        if (!problem.empty() && ++bad <= 20) out("MISMATCH " + problem + "\n");
    }
    out("checked " + std::to_string(checks) + " mismatches " + std::to_string(bad) + "\n");
    return bad ? 1 : 0;
}

// The paths in a list file, one a line. Windows limits the length of a command line.
std::vector<std::string> paths(const char *list) {
    std::vector<std::string> result;
    std::string text = movie::read_file(list), line;
    for (char c : text) {
        if (c == '\n') {
            result.push_back(line);
            line.clear();
        } else {
            line += c;
        }
    }
    return result;
}

int json_files(const char *strict_flag, const char *list) {
    bool strict = std::strcmp(strict_flag, "1") == 0;
    for (const auto &path : paths(list)) {
        try {
            out("OK " + json::dumps(json::parse(movie::read_file(path), strict)) + "\n");
        } catch (const std::exception &e) {
            out(error_line(e));
        }
    }
    return 0;
}

// A recording as play makes it (movie_play and run): start.eep, then a journal boundary for each game state with
// the pad confirmed before it, then save_session with the confirmed reads. The spec is JSON with hex fields.
int record(const char *spec_path, const fs::path &directory) {
    json::Value spec = json::parse(movie::read_file(spec_path));
    try {
        std::string seed = unhex(spec.find("seed")->as_string());
        std::string final_eeprom = unhex(spec.find("final")->as_string());
        movie::Parent parent;
        if (!spec.find("parent")->is_null()) parent = spec.find("parent")->as_string();
        movie::View view;
        if (!spec.find("view")->is_null()) {
            const auto &v = spec.find("view")->as_array();
            view = movie::wide_view(v[0].as_int(), v[1].as_int());
        }
        int version = int(spec.find("version")->as_int());
        const auto &raws = spec.find("states")->as_array();
        const auto &pads = spec.find("pads")->as_array();
        movie::write_file(directory / "start.eep", seed);
        movie::RecordJournal journal(directory, parent, seed);
        journal.open();
        const json::Value *boot = spec.find("boot_ports");
        const std::int64_t boot_ports = boot && !boot->is_null() ? boot->as_int() : 1;
        journal.view = view;
        journal.version = version;
        journal.boot_ports = boot_ports;
        // Version 6: the audio path and, for each state, the device changes that the game reported with it.
        const bool audio = spec.contains("audio") && spec.find("audio")->as_bool();
        const json::Value *device_spec = spec.find("device");
        journal.audio = audio;
        const json::Value *paks = spec.find("paks");
        journal.paks = paks && !paks->is_null() ? paks->as_int() : 0;
        // Version 8: the start of the look input, then the camera of each state.
        if (version >= movie::LOOK_VERSION) {
            launcher::look::check_start(spec.find("look"));
            journal.look = launcher::look::start_of(*spec.find("look"));
        }
        launcher::look::Percent percent = journal.look.percent;
        json::Array samples, states, device;
        std::optional<json::Value> pad;
        json::Value state;
        for (std::size_t n = 0; n < raws.size(); n++) {
            std::string raw = unhex(raws[n].as_string());
            state = movie::state_from_game(reinterpret_cast<const unsigned char *>(raw.data()));
            if (version >= movie::LOOK_VERSION) state.set("view", spec.find("views")->as_array()[n]);
            std::vector<std::uint32_t> changes;
            if (device_spec)
                for (const json::Value &k : device_spec->as_array()[n].as_array()) changes.push_back(std::uint32_t(k.as_int()));
            journal.boundary(state, pad, changes);
            for (std::uint32_t k : changes) device.push_back(json::Value(json::Array{std::int64_t(n), k}));
            if (n == pads.size()) break;
            // As play: the checked sample, kept as the pads of its ports, then written back in the version's form.
            movie::check_sample(pads[n], version);
            json::Value looked(nullptr);
            if (version >= movie::LOOK_VERSION) {
                const json::Value &entry = pads[n].as_array().back();
                const launcher::look::Look look = launcher::look::look_of(entry, percent);
                looked = launcher::look::entry(look, !entry.is_null() && entry.as_array().size() > 14);
                percent = look.percent;
            }
            pad = movie::sample_value(movie::sample_ports(pads[n], version), version, looked);
            states.push_back(state);
            samples.push_back(*pad);
        }
        json::Value endpoint(json::Object{{"pad_count", std::int64_t(samples.size())}, {"state", state}});
        journal.close();
        movie::save_session(directory, parent, samples, states, endpoint, final_eeprom, seed, view, version, audio, device,
                            boot_ports, journal.paks, journal.look);
        out("OK\n");
    } catch (const std::exception &e) {
        out(error_line(e));
    }
    return 0;
}

int recover(const fs::path &source, const fs::path &directory, std::int64_t polls) {
    try {
        json::Value replay = movie::load_prefix(source);
        std::string seed = movie::verified_image(source / "start.eep", replay.find("seed_sha256")->as_string());
        movie::write_file(directory / "start.eep", seed);
        movie::write_file(directory / "recovery.json", movie::canonical_json(movie::recovery_receipt(replay, polls)));
        movie::Parent parent;
        if (!replay.find("parent_movie_sha256")->is_null()) parent = replay.find("parent_movie_sha256")->as_string();
        movie::View view;
        if (const json::Value *v = replay.find("view_aspect")) {
            view = movie::wide_view(v->as_array()[0].as_int(), v->as_array()[1].as_int());
        }
        std::string final_eeprom(movie::EEPROM_SIZE, '\x5a');
        const json::Value *audio = replay.find("audio");
        const json::Value *device = replay.find("device");
        const json::Value *boot = replay.find("boot_ports");
        movie::save_session(directory, parent, replay.find("samples")->as_array(), replay.find("states")->as_array(),
                            *replay.find("endpoint"), final_eeprom, seed, view,
                            int(replay.find("version")->as_int()), audio && audio->as_bool(),
                            device ? device->as_array() : json::Array(), boot ? boot->as_int() : 1,
                            movie::movie_paks(replay),
                            replay.contains("look") ? launcher::look::start_of(*replay.find("look"))
                                                    : launcher::look::Start());
        out("OK\n");
    } catch (const std::exception &e) {
        out(error_line(e));
    }
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    if (argc < 2) return 2;
    std::string command = argv[1];
    try {
        if (command == "hashes") return hashes();
        if (command == "floats") return floats();
        if (command == "json" && argc == 4) return json_files(argv[2], argv[3]);
        if ((command == "record" || command == "recover") && argc == 3) {
            for (const auto &line : paths(argv[2])) {
                std::size_t tab = line.find('\t'), tab2 = line.find('\t', tab + 1);
                if (command == "record") {
                    record(line.substr(0, tab).c_str(), line.substr(tab + 1));
                } else {
                    recover(line.substr(0, tab), line.substr(tab + 1, tab2 - tab - 1),
                            std::atoll(line.substr(tab2 + 1).c_str()));
                }
            }
            return 0;
        }
        if ((command == "load" || command == "prefix") && argc == 3) {
            for (const auto &path : paths(argv[2])) {
                try {
                    json::Value v = command == "load" ? movie::load_session(path) : movie::load_prefix(path);
                    out("OK " + json::dumps(v) + "\n");
                } catch (const std::exception &e) {
                    out(error_line(e));
                }
            }
            return 0;
        }
        // Python's OSError texts: the text of errno N with one or two names, and the calls that meet them.
        if (command == "oserror" && (argc == 4 || argc == 5)) {
            fs::path a = argv[3], b = argc == 5 ? argv[4] : "";
            try {
                movie::os_error(std::atoi(argv[2]), &a, argc == 5 ? &b : nullptr);
            } catch (const std::exception &e) {
                out(error_line(e));
            }
            return 0;
        }
        if ((command == "trysession" && argc == 4) || (command == "readfile" && argc == 3) ||
            (command == "writefile" && argc == 3) || (command == "rename" && argc == 4)) {
            try {
                if (command == "trysession") {
                    out("OK " + movie::new_session(argv[2], std::time_t(std::atoll(argv[3]))).filename().u8string() +
                        "\n");
                } else if (command == "readfile") {
                    out("OK " + std::to_string(movie::read_file(argv[2]).size()) + "\n");
                } else if (command == "writefile") {
                    movie::write_file(argv[2], "data");
                    out("OK \n");
                } else {
                    movie::rename_file(argv[2], argv[3]);
                    out("OK \n");
                }
            } catch (const std::exception &e) {
                out(error_line(e));
            }
            return 0;
        }
#ifdef _WIN32
        if (command == "plainmkdir" && argc == 3) {
            return CreateDirectoryW(fs::path(argv[2]).wstring().c_str(), nullptr) ? 0 : 1;
        }
        if (command == "acl" && argc == 3) {
            PSECURITY_DESCRIPTOR descriptor = nullptr;
            PACL dacl = nullptr;
            std::wstring path = fs::path(argv[2]).wstring();
            if (GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                      &dacl, nullptr, &descriptor) != ERROR_SUCCESS || !dacl) {
                out("none\n");
                return 0;
            }
            LPSTR text = nullptr;
            ConvertSecurityDescriptorToStringSecurityDescriptorA(descriptor, SDDL_REVISION_1, DACL_SECURITY_INFORMATION,
                                                                 &text, nullptr);
            out(std::string(text ? text : "none") + "\n");
            LocalFree(text);
            LocalFree(descriptor);
            return 0;
        }
#endif
        if (command == "session" && argc == 5) {
            for (int i = 0; i < std::atoi(argv[4]); i++) {
                out(movie::new_session(argv[2], std::time_t(std::atoll(argv[3]))).filename().u8string() + "\n");
            }
            return 0;
        }
    } catch (const std::exception &e) {
        std::fprintf(stderr, "core_probe: %s\n", e.what());
        return 1;
    }
    std::fprintf(stderr, "core_probe: unknown command\n");
    return 2;
}
