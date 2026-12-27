// The option parser of the play role: play's argparse definition (port/tools/play __main__ and
// oschannel.render_options) with the options that the native launcher keeps. Long options only, no abbreviations
// (allow_abbrev=False), --name=value or --name value, the last of a repeated option wins, and the error texts of
// argparse after "PROG: error: ". The usage line is shorter than argparse's.
#include "launcher/play.h"

#include "launcher/audio.h"  // python_int
#include "launcher/paths.h"
#include "pack_name.h"  // port/front

#include <functional>
#include <map>

namespace launcher::play {

namespace {

// Python's repr() of a str, for the texts of argparse.
std::string repr(const std::string &text) {
    const bool single = text.find('\'') != std::string::npos, dbl = text.find('"') != std::string::npos;
    const char quote = single && !dbl ? '"' : '\'';
    std::string out(1, quote);
    static const char digits[] = "0123456789abcdef";
    for (unsigned char c : text) {
        if (c == static_cast<unsigned char>(quote) || c == '\\') {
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
        } else {
            out += char(c);
        }
    }
    return out + quote;
}

// pathlib's form of a path argument (Path(value)).
fs::path path_of(const std::string &value) {
    const fs::path given = fs::u8path(value);
    return fs::path(paths::pure(given.native()));
}

struct Usage {
    std::string text;
};

// oschannel.frame_rate: 31 to 1000 written with 2 to 4 digits, or "display".
bool frame_rate(const std::string &text, std::string &rate) {
    if (text == "display") {
        rate = text;
        return true;
    }
    if (text.size() < 2 || text.size() > 4) return false;
    int value = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + (c - '0');
    }
    if (value < 31 || value > 1000) return false;
    rate = std::to_string(value);
    return true;
}

const char *const kHelp =
    "Run the native game from a cold US boot with software or RT64 graphics.\n"
    "\n"
    "options:\n"
    "  -h, --help            show this help message and exit\n"
    "  --rom ROM\n"
    "  --renderer {software,rt64}\n"
    "                        play renderer (default: rt64, or the saved choice in free play)\n"
    "  --original            the Original preset: N64 mode, as --renderer software. Checked frame by frame against the\n"
    "                        original game running on a reference emulator.\n"
    "  --interpolation, --no-interpolation\n"
    "                        draw pictures between the game's pictures (RT64 only, default: the saved choice, which\n"
    "                        starts on)\n"
    "  --frame-rate N|display\n"
    "                        pictures per second with interpolation, 31 to 1000, or display for every refresh (RT64\n"
    "                        only, default: the saved choice, which starts at 60; the game uses the nearest rate that\n"
    "                        divides the refresh of the display)\n"
    "  --widescreen, --no-widescreen\n"
    "                        widen the view up to 16:9, which changes the game (RT64 only, default: the saved choice, a\n"
    "                        replay keeps the recorded view)\n"
    "  --texture-pack NAME   the texture pack of this run, a name in the texture-packs folder, or none (RT64 only,\n"
    "                        default: the saved choice, which starts with none)\n"
    "  --window              start in a window even if fullscreen is saved\n"
    "  --message-window      also show why a session failed in a window, for a start without a terminal\n"
    "  --no-record           play without a recording, also if Record sessions is on in the menu\n"
    "  --recover SESSION     cold replay a partial native journal\n"
    "  --out SESSION         write recovered replay to a new directory\n"
    "  --no-save             start with a blank save and leave your save as it is. If Record sessions is on in the\n"
    "                        menu, the session is still recorded: add --no-record to keep no recording.\n"
    "  --best-model          Conker keeps his most detailed model at every distance (RT64 only, not in\n"
    "                        multiplayer). The session is not recorded.\n";

// argparse's _negative_number_matcher: '^-\d+$|^-\d*\.\d+$'. play has no option that looks like a negative number,
// so such a word is a value, not an option.
bool negative_number(const std::string &word) {
    if (word.size() < 2 || word[0] != '-') return false;
    const std::size_t dot = word.find('.');
    const auto digits = [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; i++)
            if (word[i] < '0' || word[i] > '9') return false;
        return true;
    };
    if (dot == std::string::npos) return digits(1, word.size());
    return dot + 1 < word.size() && digits(1, dot) && digits(dot + 1, word.size());
}

// A word that argparse reads as an option ('O'), not as a value ('A').
bool option_like(const std::string &word) {
    return word.size() > 1 && word[0] == '-' && !negative_number(word);
}

}  // namespace

Parsed parseOptions(const std::vector<std::string> &arguments, const std::string &program) {
    Parsed result;
    Args &a = result.args;
    // argparse parses a string default too. paths::processEnv reads the wide environment on Windows.
    if (auto rom = paths::processEnv()("CONKER_ROM")) a.rom = path_of(paths::text(*rom));
    const std::string usage = "usage: " + program + " [options]\n";
    auto fail = [&](const std::string &message) {
        result.exitStatus = 2;
        result.output = usage + program + ": error: " + message + "\n";
        return result;
    };

    // The mutually exclusive group of play: --record, --no-record, --replay, --recover.
    std::string modeSeen;
    std::vector<std::string> unknown;
    using Setter = std::function<void(const std::string &)>;
    struct Option {
        bool value;  // takes one argument
        Setter set;
        const char *group;  // the exclusive group's member name, or nullptr
    };
    auto integer = [](const char *name, std::optional<long long> &target) {
        return [name, &target](const std::string &value) {
            long long number = 0;
            if (!audio::python_int(value, number))
                throw Usage{std::string("argument ") + name + ": invalid int value: " + repr(value)};
            target = number;
        };
    };
    auto flag = [](bool &target) { return [&target](const std::string &) { target = true; }; };
    const std::map<std::string, Option> table = {
        {"--rom", {true, [&](const std::string &v) { a.rom = path_of(v); }, nullptr}},
        {"--renderer",
         {true,
          [&](const std::string &v) {
              if (v != "software" && v != "rt64")
                  throw Usage{"argument --renderer: invalid choice: " + repr(v) + " (choose from 'software', 'rt64')"};
              a.renderer = v;
          },
          nullptr}},
        // The Original preset is this start option: the
        // menu never switches the renderer.
        {"--original", {false, [&](const std::string &) { a.renderer = "software"; }, nullptr}},
        {"--interpolation", {false, [&](const std::string &) { a.interpolation = true; }, nullptr}},
        {"--no-interpolation", {false, [&](const std::string &) { a.interpolation = false; }, nullptr}},
        {"--frame-rate",
         {true,
          [&](const std::string &v) {
              std::string rate;
              if (!frame_rate(v, rate)) throw Usage{"argument --frame-rate: use a rate from 31 to 1000 or display"};
              a.frameRate = rate;
          },
          nullptr}},
        {"--widescreen", {false, [&](const std::string &) { a.widescreen = true; }, nullptr}},
        {"--no-widescreen", {false, [&](const std::string &) { a.widescreen = false; }, nullptr}},
        {"--texture-pack",
         {true,
          [&](const std::string &v) {
              if (v != "none" && !packName(v)) throw Usage{"argument --texture-pack: use the name of a pack or none"};
              a.texturePack = v == "none" ? "" : v;
          },
          nullptr}},
        {"--window", {false, flag(a.window), nullptr}},
        {"--message-window", {false, flag(a.messageWindow), nullptr}},
        {"--frames", {true, integer("--frames", a.frames), nullptr}},
        {"--trace", {false, flag(a.trace), nullptr}},
        {"--fast", {false, flag(a.fast), nullptr}},
        {"--record", {true, [&](const std::string &v) { a.record = path_of(v); }, "--record"}},
        {"--no-record", {false, flag(a.noRecord), "--no-record"}},
        {"--replay", {true, [&](const std::string &v) { a.replay = path_of(v); }, "--replay"}},
        {"--recover", {true, [&](const std::string &v) { a.recover = path_of(v); }, "--recover"}},
        {"--out", {true, [&](const std::string &v) { a.out = path_of(v); }, nullptr}},
        {"--no-save", {false, flag(a.noSave), nullptr}},
        {"--best-model", {false, flag(a.bestModel), nullptr}},
        {"--stop-after-pads", {true, integer("--stop-after-pads", a.stopAfterPads), nullptr}},
    };
    // argparse's names for the BooleanOptionalAction pairs in its texts.
    auto shown = [](const std::string &name) -> std::string {
        if (name == "--interpolation" || name == "--no-interpolation") return "--interpolation/--no-interpolation";
        if (name == "--widescreen" || name == "--no-widescreen") return "--widescreen/--no-widescreen";
        return name;
    };
    try {
        for (std::size_t i = 0; i < arguments.size(); i++) {
            const std::string &word = arguments[i];
            if (word == "--") {
                // After "--" every word is positional, and play has no positional: all of them, "--" too, are left.
                unknown.insert(unknown.end(), arguments.begin() + std::ptrdiff_t(i), arguments.end());
                break;
            }
            if (word == "-h" || word == "--help") {
                result.exitStatus = 0;
                result.output = usage + "\n" + kHelp;
                return result;
            }
            if (!option_like(word)) {
                unknown.push_back(word);
                continue;
            }
            const std::size_t equal = word.find('=');
            const std::string name = word.substr(0, equal);
            auto found = table.find(name);
            if (found == table.end()) {
                unknown.push_back(word);
                // argparse keeps the words after an unknown option with it.
                while (i + 1 < arguments.size() && !option_like(arguments[i + 1]) && arguments[i + 1] != "--")
                    unknown.push_back(arguments[++i]);
                continue;
            }
            const Option &option = found->second;
            if (option.group) {
                if (!modeSeen.empty() && modeSeen != option.group)
                    throw Usage{"argument " + std::string(option.group) + ": not allowed with argument " + modeSeen};
                modeSeen = option.group;
            }
            if (!option.value) {
                if (equal != std::string::npos)
                    throw Usage{"argument " + shown(name) + ": ignored explicit argument " +
                                repr(word.substr(equal + 1))};
                option.set("");
                continue;
            }
            std::string value;
            if (equal != std::string::npos) {
                value = word.substr(equal + 1);
            } else {
                if (i + 1 >= arguments.size() || option_like(arguments[i + 1]) || arguments[i + 1] == "--")
                    throw Usage{"argument " + name + ": expected one argument"};
                value = arguments[++i];
            }
            option.set(value);
        }
    } catch (const Usage &error) {
        return fail(error.text);
    }
    if (!unknown.empty()) {
        std::string words;
        for (const auto &word : unknown) words += (words.empty() ? "" : " ") + word;
        return fail("unrecognized arguments: " + words);
    }
    return result;
}

}  // namespace launcher::play
