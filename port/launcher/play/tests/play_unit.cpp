// Unit tests of the play role's parts that need no child: the option parser (argparse's texts) and the test script.
#include "launcher/controls.h"
#include "launcher/keyboard.h"
#include "options.h"
#include "launcher/paths.h"
#include "launcher/play.h"
#include "launcher/paths.h"
#include "launcher/play_script.h"
#include "../menu.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace play = launcher::play;
namespace paths = launcher::paths;
namespace proc = launcher::proc;

namespace {

int failures = 0;

void check(bool ok, const std::string &what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        failures++;
    }
}

play::Parsed parse(std::vector<std::string> words) { return play::parseOptions(words, "play"); }

void error(std::vector<std::string> words, const std::string &message) {
    const play::Parsed parsed = parse(words);
    std::string all;
    for (const auto &w : words) all += w + " ";
    check(parsed.exitStatus == std::optional<int>(2), "status 2 for " + all);
    check(parsed.output == "usage: play [options]\nplay: error: " + message + "\n",
          "text for " + all + ": " + parsed.output);
}

// front_control.MixChannel: a send never waits. The game reads its volume channel only when an audio task starts, and
// it runs none while its menu is open, so a slider that moves for a long time fills the channel. The launcher must go
// on (and take Close), and the latest volumes must reach the game when it reads again.
void mixChannelNeverBlocks() {
    // More messages than a Linux socket or a 64 KiB Windows message pipe holds.
    const int MESSAGES = 20000;
    proc::ChannelPair pair = proc::socketPair(proc::ChannelKind::Messages);
    play::MixChannel mix(pair.a);
    std::atomic<bool> done{false};
    std::thread watchdog([&done] {
        for (int i = 0; i < 200 && !done; i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!done) {
            std::fprintf(stderr, "FAIL: the volume channel blocked the launcher when it was full\n");
            std::fflush(stderr);
            std::_Exit(1);
        }
    });
    std::string last;
    for (int n = 1; n <= MESSAGES; n++) {
        const std::string music = std::to_string(n % 101), effects = std::to_string(n * 7 % 101),
                          speech = std::to_string(n * 13 % 101);
        mix.send({{"audio.music", music}, {"audio.effects", effects}, {"audio.speech", speech}});
        last = music + " " + effects + " " + speech;
    }
    done = true;
    watchdog.join();
    pair.b.setTimeout(0);
    int received = 0;
    for (;;) {
        try {
            pair.b.recv(64);
            received++;
        } catch (const proc::ChannelTimeout &) {
            break;
        }
    }
    check(received > 0 && received < MESSAGES, "the channel was full after " + std::to_string(received) + " messages");
    mix.flush();
    pair.b.setTimeout(1);
    check(pair.b.recv(64) == last, "the latest volumes reach the game after it reads again");
}

struct NoPlatform : play::Platform {
    launcher::PadApi &pads() override { throw std::logic_error("no controllers in this test"); }
    void startControllers() override {}
    bool controllerRemoved() override { return false; }
    void flushMotion() override {}
    void watchReleases(std::vector<std::pair<int, launcher::HeldButtons *>>) override {}
    void stopWatching() override {}
    bool showMessage(const std::string &) override { return false; }
    bool keepsMonitor() const override { return false; }
};

// The window opens its menu only after "held", and the game waits until that menu closes. A channel that is full at
// that moment must not lose the message: the game would wait forever.
void heldReachesTheMenu() {
    proc::ChannelPair pair = proc::socketPair(proc::ChannelKind::Messages);
    NoPlatform platform;
    play::MenuRenderer window{[] { return std::nullopt; }, [](double) { return proc::Status(0); }};
    play::MenuControl menu(pair.a, nullptr, window, false, "100", nullptr, platform, nullptr);
    try {
        for (;;) pair.a.sendAll("full");
    } catch (const std::system_error &) {
    }
    pair.b.sendAll("open");
    std::atomic<bool> late{false};
    std::thread reader([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));  // the launcher tries to send "held" now
        pair.b.setTimeout(5);
        try {
            while (pair.b.recv(256) != "held") {}
            pair.b.sendAll("close");
        } catch (const proc::ChannelTimeout &) {
            late = true;
        }
    });
    const bool goes_on = menu.wait(nullptr, [&] { return late.load(); });
    reader.join();
    check(goes_on, "\"held\" reaches the window after its channel was full");
}

// The game never waits forever for a menu that cannot come: play ends with a message if the channel stays full or if
// the window closes its end while the game waits.
void menuFailureEndsTheWait() {
    for (bool full : {true, false}) {
        proc::ChannelPair pair = proc::socketPair(proc::ChannelKind::Messages);
        NoPlatform platform;
        play::MenuRenderer window{[] { return std::nullopt; },
                                  [](double) -> proc::Status { throw proc::TimeoutExpired("the window still runs"); }};
        play::MenuControl menu(pair.a, nullptr, window, false, "100", nullptr, platform, nullptr);
        try {
            while (full) pair.a.sendAll("full");
        } catch (const std::system_error &) {
        }
        pair.b.sendAll("open");
        std::thread closer([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            if (!full) pair.b.close();
        });
        const double start = proc::monotonic();
        std::string error;
        try {
            menu.wait(nullptr, [&] { return proc::monotonic() - start > 20; });
        } catch (const std::exception &failure) {
            error = failure.what();
        }
        closer.join();
        const char *expected = full ? "Cannot open the menu: the window of the game does not answer"
                                    : "The presenter closed the menu connection";
        check(error.rfind(expected, 0) == 0,
              "a menu that cannot open ends the wait: " + error);
    }
}

// paths::release. start_play.py tests it with the texts of the packagers.
void releaseText() {
    const auto folder = std::filesystem::temp_directory_path() / ("play_unit-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(folder);
    check(!paths::release(folder), "no version.txt: no release");
    for (const auto &[text, release] : {std::pair<const char *, bool>{"Sloprano 64 1.0.0 for Windows\n", true},
                                        {"Sloprano 64 1.0.0 for Linux\r\n", true},
                                        {"Sloprano 64 1.0.0 for Linux, test package, commit abc\n", false},
                                        {"start_play\n", false},
                                        {"\nSloprano 64 1.0.0 for Linux\n", false},
                                        {"", false}}) {
        std::ofstream(folder / "version.txt", std::ios::binary) << text;
        check(paths::release(folder) == release, std::string("release: ") + text);
    }
    std::filesystem::remove_all(folder);
}

}  // namespace

int main() {
    // front_control.running_values: the frame rate rows that --frame-rate sets for this run.
    using Values = std::vector<std::pair<std::string, std::string>>;
    check(play::runningValues(std::nullopt).empty(), "running values without --frame-rate");
    // With the sound helper, the window shows the sound that runs.
    check(play::runningValues(std::nullopt, false) == Values{{"audio.enabled", "false"}}, "running values, muted");
    check(play::runningValues(std::string("display"), true) ==
              Values{{"video.frame_rate_match_display", "true"}, {"audio.enabled", "true"}},
          "running values with sound");
    // Without the volume channel (a replay, --record, --frames) the game plays its own mix: 100 for each part. Without
    // the sound helper nothing runs, so the saved volumes show.
    check(play::runningValues(std::nullopt, true, false) == Values{{"audio.enabled", "true"}, {"audio.music", "100"},
                                                                   {"audio.effects", "100"}, {"audio.speech", "100"}},
          "running values without the volume channel");
    check(play::runningValues(std::nullopt, std::nullopt, false).empty(), "running values without sound");
    // N64 mode gets them as CONKER_RUNNING_VALUES, because its menu reads the file itself.
    check(play::runningText({}).empty(), "running text, empty");
    check(play::runningText(play::runningValues(std::string("display"), true)) ==
              "video.frame_rate_match_display=true,audio.enabled=true",
          "running text");
    check(play::runningValues(std::string("display")) == Values{{"video.frame_rate_match_display", "true"}},
          "running values of --frame-rate display");
    check(play::runningValues(std::string("120")) ==
              Values{{"video.frame_rate", "120"}, {"video.frame_rate_match_display", "false"}},
          "running values of --frame-rate 120");
    // The start of the menu: a saved value, or the running value in its place, then the running values that the
    // file does not name (front_control.MenuControl).
    check(play::startValues({{"audio.volume", "70"}, {"video.frame_rate", "60"}},
                            play::runningValues(std::string("144"))) ==
              Values{{"audio.volume", "70"}, {"video.frame_rate", "144"}, {"video.frame_rate_match_display", "false"}},
          "start values with --frame-rate 144");
    check(play::startValues({{"video.frame_rate", "60"}}, {}) == Values{{"video.frame_rate", "60"}},
          "start values without --frame-rate");
    mixChannelNeverBlocks();
    heldReachesTheMenu();
    menuFailureEndsTheWait();
    releaseText();

    // The texture pack.
    check(!play::parseOptions({}, "play").args.texturePack, "no --texture-pack");
    check(play::parseOptions({"--texture-pack", "My pack.rtz"}, "play").args.texturePack ==
              std::optional<std::string>("My pack.rtz"), "--texture-pack NAME");
    check(play::parseOptions({"--texture-pack=none"}, "play").args.texturePack == std::optional<std::string>(""),
          "--texture-pack none");
    for (const char *bad : {"../x", "a/b", "", "."})
        error({std::string("--texture-pack=") + bad}, "argument --texture-pack: use the name of a pack or none");
    {
        using namespace launcher::paths;
        auto folder = [](std::map<std::string, std::filesystem::path::string_type> env, System system) {
            return text(texturePacks(mapEnv(std::move(env)), system));
        };
        auto native = [](const char *value) { return std::filesystem::path(value).native(); };
        check(folder({{"HOME", native("/h")}}, System::Linux) == "/h/.local/share/sloprano64/texture-packs", "packs, home");
        check(folder({{"HOME", native("/h")}, {"XDG_DATA_HOME", native("/d")}}, System::Linux) ==
                  "/d/sloprano64/texture-packs", "packs, XDG_DATA_HOME");
        check(folder({{"LOCALAPPDATA", native("C:\\L")}}, System::Windows) == "C:\\L\\Sloprano64\\texture-packs",
              "packs, Windows");
        check(folder({{"HOME", native("/h")}, {"CONKER_TEXTURE_PACKS", native("/p")}}, System::Linux) == "/p",
              "packs, CONKER_TEXTURE_PACKS");
        bool refused = false;
        try {
            folder({}, System::Windows);
        } catch (const launcher::PathError &) {
            refused = true;
        }
        check(refused, "packs, no LOCALAPPDATA");
        // The file with the monitor of the last play.
        auto monitorFile = [](std::map<std::string, std::filesystem::path::string_type> env, System system) {
            return text(monitor(mapEnv(std::move(env)), system));
        };
        check(monitorFile({{"HOME", native("/h")}}, System::Linux) == "/h/.local/state/sloprano64/monitor", "monitor, home");
        check(monitorFile({{"HOME", native("/h")}, {"XDG_STATE_HOME", native("/s")}}, System::Linux) ==
                  "/s/sloprano64/monitor", "monitor, XDG_STATE_HOME");
        check(monitorFile({{"LOCALAPPDATA", native("C:\\L")}, {"APPDATA", native("C:\\A")}}, System::Windows) ==
                  "C:\\L\\Sloprano64\\monitor", "monitor, Windows");
    }

    // The texts of argparse (Python 3.15, allow_abbrev=False).
    error({"--renderer", "x"}, "argument --renderer: invalid choice: 'x' (choose from 'software', 'rt64')");
    error({"--frames", "x"}, "argument --frames: invalid int value: 'x'");
    error({"--frames"}, "argument --frames: expected one argument");
    error({"--frames", "--window"}, "argument --frames: expected one argument");
    error({"--window=1"}, "argument --window: ignored explicit argument '1'");
    error({"--interpolation=1"}, "argument --interpolation/--no-interpolation: ignored explicit argument '1'");
    error({"--rec", "x"}, "unrecognized arguments: --rec x");
    error({"x"}, "unrecognized arguments: x");
    error({"--record", "a", "--no-record"}, "argument --no-record: not allowed with argument --record");
    error({"--replay", "a", "--recover", "b"}, "argument --recover: not allowed with argument --replay");
    error({"--frame-rate", "30"}, "argument --frame-rate: use a rate from 31 to 1000 or display");
    error({"--frame-rate", "01001"}, "argument --frame-rate: use a rate from 31 to 1000 or display");
    error({"--controllers"}, "unrecognized arguments: --controllers");
    error({"--save", "x"}, "unrecognized arguments: --save x");

    // Values.
    {
        const auto p = parse({"--rom=a//b/", "--frame-rate", "060", "--no-interpolation", "--widescreen", "--frames",
                              " 1_0 ", "--record", "s", "--record", "t", "--window", "--fast", "--trace"});
        check(!p.exitStatus, "values parse");
        check(p.args.rom && p.args.rom->generic_u8string() == "a/b", "--rom is pathlib's form");
        check(p.args.frameRate == std::optional<std::string>("60"), "--frame-rate 060 is 60");
        check(p.args.interpolation == std::optional<bool>(false), "--no-interpolation");
        check(p.args.widescreen == std::optional<bool>(true), "--widescreen");
        check(p.args.frames == std::optional<long long>(10), "--frames takes Python's int()");
        check(p.args.record && p.args.record->u8string() == "t", "the last --record wins");
        check(p.args.window && p.args.fast && p.args.trace, "flags");
    }
    {
        const auto p = parse({"--frame-rate=display", "--renderer", "software", "--recover", "a", "--out", "b"});
        check(!p.exitStatus && p.args.frameRate == std::optional<std::string>("display"), "--frame-rate display");
        check(p.args.renderer == std::optional<std::string>("software"), "--renderer software");
        check(p.args.recover && p.args.out, "--recover and --out");
    }
    // The Original preset is --renderer software; the later of the two wins.
    error({"--original=1"}, "argument --original: ignored explicit argument '1'");
    check(!parse({}).args.bestModel, "--best-model is off by default");
    check(parse({"--best-model"}).args.bestModel, "--best-model");
    check(parse({"--original"}).args.renderer == std::optional<std::string>("software"), "--original");
    check(parse({"--original", "--renderer", "rt64"}).args.renderer == std::optional<std::string>("rt64"),
          "--renderer after --original");
    check(parse({"--renderer", "rt64", "--original"}).args.renderer == std::optional<std::string>("software"),
          "--original after --renderer");
    check(parse({"--help"}).output.find("--original") != std::string::npos, "--help names --original");
    const std::string label = "Checked frame by frame against the\n                        original game running on a "
                              "reference emulator.\n";
    check(parse({"--help"}).output.find(label) != std::string::npos,
          "--help gives the label of Original");
    check(parse({"--help"}).exitStatus == std::optional<int>(0), "--help ends with 0");

    // The test script and its controller.
    const play::TestScript script = play::parseTestScript(
        "# comment\ncontroller Scripted Pad  \nbutton 0 2 3\naxis 0 32767 1 2\naxis 0 -5 2 1\ndetach 6\nattach 8\n"
        "messages /tmp/a b\n");
    check(script.controllers.size() == 1 && script.controllers[0].name == "Scripted Pad", "controller name");
    check(script.messages && script.messages->u8string() == "/tmp/a b", "messages path");
    play::ScriptPadApi api(script);
    check(api.count() == 1, "attached before the first read");
    void *h = api.open(0);
    check(h != nullptr, "open");
    std::vector<std::string> seen;
    for (int read = 0; read < 10; read++) {
        api.update();
        seen.push_back(std::to_string(api.attached(h)) + std::to_string(api.button(h, 0)) + ":" +
                       std::to_string(api.axis(h, 0)));
    }
    const std::vector<std::string> want = {"10:0", "10:32767", "11:-5", "11:0", "11:0", "10:0", "00:0", "00:0",
                                           "10:0", "10:0"};
    check(seen == want, "the controller's reads");
    check(api.removed() && !api.removed(), "one removed event for the detach");
    bool threw = false;
    try {
        play::parseTestScript("press 1\n");
    } catch (const play::ValueError &) {
        threw = true;
    }
    check(threw, "an unknown line is refused");
    check(play::parseTestScript("button 0 0 1\n").controllers.empty(), "inputs without a controller line");
    {
        play::ScriptPadApi none(play::parseTestScript(""));
        none.update();
        check(none.count() == 0 && none.removed() && !none.removed(), "no controller: one removed event at first");
    }

    // Four controllers, one per port: connect order at the start, a detached port stays empty, and a
    // controller that comes back takes its port again; a fifth waits for a free port.
    {
        const play::TestScript four = play::parseTestScript(
            "controller A\nguid 0300000000000000000000000000000a\nbutton 0 0 100\n"
            "controller B\nguid 0300000000000000000000000000000b\nbutton 1 0 100\ndetach 3\nattach 6\n"
            "controller C\nguid 0300000000000000000000000000000c\naxis 0 32767 0 100\n"
            "controller D\nguid 0300000000000000000000000000000d\nbutton 6 0 100\ndetach 1\nattach 2\n");
        check(four.controllers.size() == 4, "four controllers");
        play::ScriptPadApi pads(four);
        launcher::Xbox port1(pads);
        std::vector<std::string> said;
        launcher::PadPorts ports(port1, [&said](const std::string &line) { said.push_back(line); });
        check(port1.open(-1) == "A", "port 1 takes the first connected");
        ports.open_others();
        check(ports.mask() == 0xF, "the others fill ports 2 to 4 in order");
        std::vector<std::string> seen;
        for (int read = 0; read < 8; read++) {
            const launcher::N64Pad one = port1.sample();
            const auto more = ports.read();
            std::string line = std::to_string(one.buttons);
            for (const auto &pad : more) line += pad ? " " + std::to_string(pad->buttons) + "," + std::to_string(pad->x) : " -";
            seen.push_back(line);
        }
        // D (port 4) detaches at read 1 and comes back at 2 with a new SDL instance: port 4 again. B (port 2) is gone
        // from read 3 to 5, and comes back to port 2.
        const std::vector<std::string> want = {"32768 16384,0 0,80 4096,0", "32768 16384,0 0,80 -",
                                               "32768 16384,0 0,80 4096,0", "32768 - 0,80 4096,0",
                                               "32768 - 0,80 4096,0", "32768 - 0,80 4096,0",
                                               "32768 16384,0 0,80 4096,0", "32768 16384,0 0,80 4096,0"};
        check(seen == want, "the reads of four ports");
        const std::vector<std::string> reports = {
            "Controller 2 attached: B", "Controller 3 attached: C", "Controller 4 attached: D",
            "Controller 4 disconnected. The game reads no controller in port 4 until one attaches again.",
            "Controller 4 attached: D",
            "Controller 2 disconnected. The game reads no controller in port 2 until one attaches again.",
            "Controller 2 attached: B"};
        check(said == reports, "the port messages");
        // The rule of choose(): the same GUID's empty port first, else the lowest empty port.
        check(ports.choose("0300000000000000000000000000000e", 0xE) == 1, "a new model takes the lowest empty port");
        check(ports.choose("0300000000000000000000000000000c", 0xE) == 2, "a model takes the port it had");
        check(ports.choose("0300000000000000000000000000000c", 0x2) == 1, "else the lowest empty port");
        check(ports.choose("0300000000000000000000000000000c", 0) == -1, "no empty port");
    }
    {
        // Port 1 goes while port 2 plays: the message names port 1, because the game still reads
        // port 2. Alone, the message stays the one of Python play (sdl_pad_compare).
        const play::TestScript two = play::parseTestScript(
            "controller A\nguid 0300000000000000000000000000000a\ndetach 2\n"
            "controller B\nguid 0300000000000000000000000000000b\n");
        play::ScriptPadApi pads(two);
        launcher::Xbox port1(pads);
        std::vector<std::string> said;
        const auto keep = [&said](const std::string &line) { said.push_back(line); };
        launcher::PadPorts ports(port1, keep);
        check(port1.open(-1) == "A", "port 1 takes A");
        ports.open_others();
        launcher::ReconnectingPad free(port1, keep);
        free.others = [&ports] { return (ports.mask() & ~1u) != 0; };
        for (int read = 0; read < 3; read++) {
            free.word();
            ports.read();
        }
        const std::vector<std::string> reports = {
            "Controller 2 attached: B",
            "Controller 1 disconnected. The game reads no controller in port 1 until one attaches again."};
        check(said == reports, "port 1's message with another port");
    }
    {
        // A new model takes a port that never had a controller, not the port that another model left (the
        // rule, launcher/pad.h): B leaves port 2, C comes and takes port 3, and B comes back to port 2.
        const play::TestScript three = play::parseTestScript(
            "controller A\nguid 0300000000000000000000000000000a\n"
            "controller B\nguid 0300000000000000000000000000000b\nbutton 1 0 100\ndetach 2\nattach 5\n"
            "controller C\nguid 0300000000000000000000000000000c\nbutton 0 0 100\ndetach 0\nattach 3\n");
        play::ScriptPadApi pads(three);
        launcher::Xbox port1(pads);
        launcher::PadPorts ports(port1, [](const std::string &) {});
        port1.open(-1);
        ports.open_others();
        std::vector<std::string> seen;
        for (int read = 0; read < 7; read++) {
            port1.sample();
            std::string line;
            for (const auto &pad : ports.read()) line += pad ? std::to_string(pad->buttons) + " " : "- ";
            seen.push_back(line);
        }
        const std::vector<std::string> want = {"16384 - - ", "16384 - - ", "- - - ", "- 32768 - ",
                                               "- 32768 - ", "16384 32768 - ", "16384 32768 - "};
        if (seen != want)
            for (const auto &line : seen) std::fprintf(stderr, "[%s]\n", line.c_str());
        check(seen == want, "a new model takes a never used port");
    }
    {
        // A replaced controller: A plays alone and leaves, and E, a new model,
        // attaches. With no controller on any port, E takes port 1, not port
        // 2, which never had a controller. The game then reads E in port 1.
        const play::TestScript alone = play::parseTestScript(
            "controller A\nguid 0300000000000000000000000000000a\nbutton 1 0 100\ndetach 2\n"
            "controller E\nguid 0300000000000000000000000000000e\nbutton 0 0 100\ndetach 0\nattach 4\n");
        play::ScriptPadApi pads(alone);
        launcher::Xbox port1(pads);
        std::vector<std::string> said;
        launcher::PadPorts ports(port1, [&said](const std::string &line) { said.push_back(line); });
        check(port1.open(-1) == "A", "port 1 takes A");
        ports.open_others();
        launcher::ReconnectingPad free(port1, [&said](const std::string &line) { said.push_back(line); });
        free.others = [&ports] { return (ports.mask() & ~1u) != 0; };
        std::vector<std::string> seen;
        for (int read = 0; read < 6; read++) {
            const std::uint32_t word = free.word();
            std::string line = word == launcher::ABSENT_WORD ? "- " : std::to_string(word >> 16) + " ";
            for (const auto &pad : ports.read()) line += pad ? std::to_string(pad->buttons) + " " : "- ";
            seen.push_back(line);
        }
        const std::vector<std::string> want = {"16384 - - - ", "16384 - - - ", "- - - - ", "- - - - ",
                                               "32768 - - - ", "32768 - - - "};
        if (seen != want)
            for (const auto &line : seen) std::fprintf(stderr, "[%s]\n", line.c_str());
        check(seen == want, "a replaced controller takes port 1 when no port has a controller");
        check(said.size() == 2 && said[1] == "Controller 1 attached: E", "E is controller 1");
        // Another controller still plays (port 2): then the usual rule places a new model.
        check(ports.choose("0300000000000000000000000000000f", 0xD) == 2, "port 1 empty beside port 2: the usual rule");
    }
    {
        // Two players with controllers of two models both leave, and player 2's comes back first: it
        // takes its own port 2, not port 1, and player 1's then takes port 1 again. The same model
        // comes first, and only a new model takes port 1 when no port has a controller.
        const play::TestScript gap = play::parseTestScript(
            "controller A\nguid 0300000000000000000000000000000a\nbutton 0 0 100\ndetach 2\nattach 8\n"
            "controller B\nguid 0300000000000000000000000000000b\nbutton 1 0 100\ndetach 2\nattach 5\n");
        play::ScriptPadApi pads(gap);
        launcher::Xbox port1(pads);
        std::vector<std::string> said;
        const auto keep = [&said](const std::string &line) { said.push_back(line); };
        launcher::PadPorts ports(port1, keep);
        check(port1.open(-1) == "A", "port 1 takes A");
        ports.open_others();
        launcher::ReconnectingPad free(port1, keep);
        free.others = [&ports] { return (ports.mask() & ~1u) != 0; };
        std::vector<std::string> seen;
        for (int read = 0; read < 10; read++) {
            const std::uint32_t word = free.word();
            std::string line = word == launcher::ABSENT_WORD ? "- " : std::to_string(word >> 16) + " ";
            for (const auto &pad : ports.read()) line += pad ? std::to_string(pad->buttons) + " " : "- ";
            seen.push_back(line);
        }
        const std::vector<std::string> want = {
            "32768 16384 - - ", "32768 16384 - - ", "- - - - ", "- - - - ", "- - - - ",
            "- 16384 - - ", "- 16384 - - ", "- 16384 - - ", "32768 16384 - - ", "32768 16384 - - "};
        if (seen != want)
            for (const auto &line : seen) std::fprintf(stderr, "[%s]\n", line.c_str());
        check(seen == want, "a returning controller takes its own port before port 1");
        check(std::count(said.begin(), said.end(), "Controller 2 attached: B") == 2 &&
                  std::count(said.begin(), said.end(), "Controller 1 attached: A") == 1,
              "B is controller 2 again and A controller 1");
    }
    {
        // A fifth controller waits; port 1's reconnect never takes a controller of another port.
        const play::TestScript five = play::parseTestScript(
            "controller A\ndetach 2\ncontroller B\ncontroller C\ncontroller D\n");
        play::ScriptPadApi pads(five);
        launcher::Xbox port1(pads);
        std::vector<std::string> said;
        launcher::PadPorts ports(port1, [&said](const std::string &line) { said.push_back(line); });
        port1.open(-1);
        ports.open_others();
        launcher::ReconnectingPad source(port1, [&said](const std::string &line) { said.push_back(line); });
        for (int read = 0; read < 4; read++) {
            source.word();
            ports.read();
        }
        check(source.absent && ports.mask() == 0xE, "port 1 stays empty: B, C and D keep their ports");
    }

    // The keyboard of player 1 (launcher/keyboard.h).
    {
        launcher::KeyboardPad keys;
        check(!keys.joined() && keys.combine(launcher::ABSENT_WORD) == launcher::ABSENT_WORD &&
                  keys.combine(0x40000000) == 0x40000000, "before a bound key, port 1 is the controller alone");
        check(keys.message("key 41 1") && !keys.joined(), "Escape (no binding) does not join");
        check(keys.message("mouse 1 1") && !keys.joined(), "a mouse button without a binding does not join");
        check(!keys.message("open") && !keys.message("keyboard 1 1"), "other messages are not key messages");
        check(keys.message("key 44 1") && keys.joined(), "Space joins");
        check(keys.combine(launcher::ABSENT_WORD) == 0x80000000, "no controller: the keyboard is port 1");
        check(keys.combine(0x4000b000) == 0xc000b000, "a controller: the buttons of both, the controller's stick");
        keys.message("key 26 1");
        keys.message("key 7 1");
        check(keys.combine(0x4000b000) == 0xc0005050, "the keyboard's stick (W and D) wins while a stick key is down");
        keys.message("key 22 1");
        check(keys.pad().x == 80 && keys.pad().y == 0, "W and S together: no vertical");
        keys.message("keys clear");
        check(keys.joined() && keys.combine(launcher::ABSENT_WORD) == 0 && keys.combine(0x4000b000) == 0x4000b000,
              "after clear: joined, nothing down");
        const std::vector<std::pair<const char *, std::uint32_t>> layout = {
            {"key 26 1", 0x00000050}, {"key 22 1", 0x000000b0}, {"key 4 1", 0x0000b000}, {"key 7 1", 0x00005000},
            {"key 44 1", 0x80000000}, {"key 9 1", 0x40000000}, {"key 225 1", 0x20000000}, {"key 40 1", 0x10000000},
            {"key 20 1", 0x00200000}, {"key 8 1", 0x00100000}, {"key 82 1", 0x00080000}, {"key 81 1", 0x00040000},
            {"key 80 1", 0x00020000}, {"key 79 1", 0x00010000}, {"key 12 1", 0x08000000}, {"key 14 1", 0x04000000},
            {"key 13 1", 0x02000000}, {"key 15 1", 0x01000000}};
        for (const auto &[message, word] : layout) {
            launcher::KeyboardPad one;
            one.message(message);
            if (one.combine(launcher::ABSENT_WORD) != word) std::fprintf(stderr, "%s: %08x\n", message, one.combine(launcher::ABSENT_WORD));
            check(one.combine(launcher::ABSENT_WORD) == word, "the default layout");
        }
        launcher::KeyboardPad mouse({{launcher::KeyBinding::Source::Mouse, 3, launcher::N64Input::R}});
        mouse.message("mouse 3 1");
        check(mouse.joined() && mouse.combine(launcher::ABSENT_WORD) == 0x00100000, "a bound mouse button");
        mouse.message("mouse 3 0");
        check(mouse.combine(launcher::ABSENT_WORD) == 0, "its release");
        bool threw = false;
        try {
            mouse.message("key 4");
        } catch (const std::invalid_argument &) {
            threw = true;
        }
        check(threw, "a malformed key message is refused");
    }

    // The controls (launcher/controls.h).
    {
        const launcher::PadMap fixed;
        check(fixed.fixed() && fixed.buttons_read() == 0x7e43u, "the default controls are the fixed map");
        // The rule with the defaults is map_pad over every button and a sweep of each axis.
        const int values[] = {-32768, -32767, -20000, -16385, -16384, -4097, -4096, -4095, -1, 0, 1, 4095, 4096, 4097,
                              16384, 16385, 20000, 32766, 32767};
        bool same = true;
        for (std::uint32_t pressed = 0; pressed < (1u << launcher::PAD_BUTTONS) && same; pressed++) {
            const std::array<int, launcher::PAD_AXES> axes{values[pressed % 19], values[pressed / 19 % 19],
                values[pressed / 7 % 19], values[pressed / 3 % 19], values[pressed / 11 % 19], values[pressed / 5 % 19]};
            same = fixed.rule(pressed, axes) == launcher::map_pad(pressed, axes);
        }
        for (int axis = 0; axis < launcher::PAD_AXES && same; axis++)
            for (int value = -32768; value <= 32767 && same; value += 7) {
                std::array<int, launcher::PAD_AXES> axes{};
                axes[std::size_t(axis)] = value;
                same = fixed.rule(0, axes) == launcher::map_pad(0, axes);
            }
        check(same, "the rule with the defaults equals map_pad");
        for (int b = 0; b < launcher::PAD_BUTTONS; b++)
            check(fixed.button_bits(b) == launcher::n64_button(b), "the buttons of an SDL button, defaults");
        check(fixed.axis_bits(0) == 0 && fixed.axis_bits(1) == 0 && fixed.axis_bits(2) == 3 && fixed.axis_bits(3) == 12 &&
                  fixed.axis_bits(4) == 0x2000 && fixed.axis_bits(5) == 0, "the buttons of an axis, defaults");

        Options options;
        for (const char *text : {"player2.a=x", "player2.b=none", "player2.z=righttrigger", "player2.stick_up=dpup",
                                 "player2.stick_left=-rightx", "player2.stick_right=+rightx", "player2.c_left=-leftx",
                                 "player2.c_right=+leftx", "player2.dead_zone=0", "player1.key_a=mouse_left",
                                 "player1.key_b=none"})
            check(options.set(text), text);
        const launcher::Controls controls = launcher::Controls::from(options);
        check(controls.pads[0].fixed() && controls.pads[2].fixed() && controls.pads[3].fixed(), "other players");
        const launcher::PadMap &map = controls.pads[1];
        check(!map.fixed() && map.dead_zone() == 0, "player 2 is remapped");
        std::array<int, launcher::PAD_AXES> axes{-32768, 0, 16384, 0, 0, 32767};
        // X (2) is A, B (1) is none, D-pad up (11) is the stick up and still D-pad up. The right stick is the stick:
        // 16384 * 80 // 32767 = 40. The left stick is C: -32768 presses C left. The right trigger is Z.
        const launcher::N64Pad pad = map.map(1u << 2 | 1u << 1 | 1u << 11, axes);
        check(pad.buttons == (0x8000 | 0x0800 | 0x0002 | 0x2000) && pad.x == 40 && pad.y == 80,
              "a remapped pad: " + std::to_string(pad.buttons) + " " + std::to_string(pad.x) + " " +
                  std::to_string(pad.y));
        check(map.buttons_read() == (0x7e43u & ~0x2u) + 0x4u - 0x1u, "the remapped buttons read");
        check(map.button_bits(2) == 0x8000 && map.button_bits(0) == 0 && map.button_bits(1) == 0 &&
                  map.button_bits(11) == 0x0800 && map.axis_bits(0) == 3 && map.axis_bits(2) == 0 &&
                  map.axis_bits(5) == 0x2000, "the buttons of the remapped sources");
        // The stick from two opposite buttons cancels, and a small push counts with no dead zone.
        options.set("player2.stick_down=dpup");
        const launcher::PadMap both = launcher::Controls::from(options).pads[1];
        check(both.map(1u << 11, {}).y == 0, "opposite directions cancel");
        check(map.map(0, {0, 0, -100, 0, 0, 0}).x == -100 * 80 / 32768, "no dead zone");
        options.set("player2.dead_zone=30");
        check(launcher::Controls::from(options).pads[1].map(0, {0, 0, 9830, 0, 0, 0}).x == 0 &&
                  launcher::Controls::from(options).pads[1].map(0, {0, 0, 32767, 0, 0, 0}).x == 80, "dead zone 30%");
        // A release of a remapped source frees its N64 buttons.
        launcher::HeldButtons held;
        held.map = &map;
        held.resume(0x8000 | 0x2000 | 0x0002);
        held.button_up(0);
        check(held.held() == (0x8000 | 0x2000 | 0x0002), "a button with no N64 input frees nothing");
        held.button_up(2);
        held.axis_motion(5, 100);
        check(held.held() == 0x0002, "the release of X frees A, and of the right trigger Z");
        held.axis_motion(0, -30000);
        check(held.held() == 0x0002, "the left stick still holds C left");
        held.axis_motion(0, 0);
        check(held.held() == 0, "and frees it");
        // Player 1's keyboard: the left mouse button is A, F is unbound.
        launcher::KeyboardPad keys(controls.keys);
        keys.message("key 9 1");
        check(!keys.joined(), "an unbound key does not join");
        keys.message("mouse 1 1");
        check(keys.combine(launcher::ABSENT_WORD) == 0x80000000, "a bound mouse button");
        check(launcher::Controls::from(Options()).keys.size() == launcher::default_key_bindings().size(),
              "the default keys");
    }

    // The look stick (launcher/look.h, look_stick): the way beyond the round dead zone, in any direction. If the N64
    // stick is bound to the right stick, the left one looks.
    {
        launcher::N64Pad c;
        c.buttons = 0xF;
        const auto stick = [&c](std::array<int, launcher::PAD_AXES> axes, const launcher::PadMap *map) {
            const launcher::look::Stick look = launcher::look_stick(c, axes, map);
            return std::to_string(look.x) + "," + std::to_string(look.y) + "," + std::to_string(look.c);
        };
        const auto is = [](const std::string &got, const std::string &want, const char *what) {
            check(got == want, std::string("look stick, ") + what + ": " + got);
        };
        is(stick({}, nullptr), "0,0,15", "at rest");
        is(stick({0, 0, 4096, 0, 0, 0}, nullptr), "0,0,15", "at the edge of the dead zone");
        is(stick({0, 0, 2800, -2800, 0, 0}, nullptr), "0,0,15", "a diagonal in the dead zone");
        is(stick({0, 0, 3200, -3200, 0, 0}, nullptr), "1,1,15", "a diagonal just beyond the dead zone");
        is(stick({0, 0, 4096 + 28671 / 8, 0, 0, 0}, nullptr), "10,0,15", "an eighth of the way");
        is(stick({0, 0, 0, -32768, 0, 0}, nullptr), "0,80,15", "up");
        is(stick({0, 0, -32768, 32767, 0, 0}, nullptr), "-57,-57,15", "left and down");
        is(stick({32767, 0, 0, 0, 0, 0}, nullptr), "0,0,15", "the left stick does not look");
        Options options;
        for (const char *text : {"player1.stick_up=-righty", "player1.stick_down=+righty", "player1.stick_left=-rightx",
                                 "player1.stick_right=+rightx", "player1.c_right=+leftx", "player1.c_left=none",
                                 "player1.c_up=none", "player1.c_down=none", "player1.dead_zone=0"})
            check(options.set(text), std::string("control ") + text);
        const launcher::Controls swapped = launcher::Controls::from(options);
        is(stick({32767, 0, 0, 0, 0, 0}, &swapped.pads[0]), "80,0,1", "the left stick with the sticks changed");
        is(stick({0, 0, 32767, 0, 0, 0}, &swapped.pads[0]), "0,0,1", "the N64 stick does not look");
        is(stick({410, 0, 0, 0, 0, 0}, &swapped.pads[0]), "1,0,1", "a small push without a dead zone");
        // The way counts only where the X axis presses C left or C right (launcher::look::Stick).
        check(options.set("player2.c_right=-righty") && options.set("player2.c_left=x"), "the controls of player 2");
        const launcher::Controls upright = launcher::Controls::from(options);
        check(options.set("player3.c_right=-righty") && options.set("player3.c_left=+rightx"), "the controls of player 3");
        const launcher::Controls mixed = launcher::Controls::from(options);
        check(launcher::look_stick(c, {0, 0, 32767, -32767, 0, 0}, &mixed.pads[2]).side == 2 &&
                  launcher::look_stick(c, {0, 0, 3000, -32767, 0, 0}, &upright.pads[1]).side == 0 &&
                  launcher::look_stick(c, {0, 0, 32767, 0, 0, 0}, nullptr).way == 1 &&
                  launcher::look_stick(c, {0, 0, 32767, 0, 0, 0}, nullptr).side == 3 &&
                  launcher::look_stick(c, {0, 0, -32767, 0, 0, 0}, nullptr).way == -1, "the way of the X axis");
    }

    // The button "Modern layout", pressed after the places of the older button: left and right of the right
    // stick are C left and C right for the game and named as the stick's own, and up and down are only look input.
    {
        Options options;
        for (const char *text : {"player1.c_left=x", "player1.c_right=rightshoulder", "player1.l=none"})
            check(options.set(text), std::string("control ") + text);
        for (const auto &[entry, value] : modernLayout(options)) options.at(*entry) = value;
        const launcher::Controls controls = launcher::Controls::from(options);
        const launcher::PadMap &map = controls.pads[0];
        const auto read = [&map](std::uint32_t pressed, int x, int y) {
            const std::array<int, launcher::PAD_AXES> axes{0, 0, x, y, 0, 0};
            const launcher::N64Pad pad = map.map(pressed, axes);
            const launcher::look::Stick look = launcher::look_stick(pad, axes, &map);
            return std::to_string(pad.buttons) + ":" + std::to_string(look.x) + "," + std::to_string(look.y) + "," +
                   std::to_string(look.c) + (look.way ? look.way > 0 ? ",right" : ",left" : "");
        };
        const auto is = [](const std::string &got, const std::string &want, const char *what) {
            check(got == want, std::string("modern layout, ") + what + ": " + got);
        };
        is(read(0, 32767, 0), "1:80,0,1,right", "stick right");
        is(read(0, -32767, 0), "2:-80,0,2,left", "stick left");
        is(read(0, 0, -32767), "0:0,80,0", "stick up");
        is(read(0, 0, 32767), "0:0,-80,0", "stick down");
        is(read(1u << 2 | 1u << 10, 0, 0), "0:0,0,0", "X and RB");
        is(read(1u << 9, 0, 0), "32:0,0,0", "LB");
        is(read(1u << 3 | 1u << 8, 0, 0), "12:0,0,0", "Y and a press on the right stick");
        is(read(1u << 8, 32767, 0), "5:80,0,1,right", "a press on the stick keeps its C down");
        // "Classic layout" then gives the fixed map and the default keys back.
        check(!map.fixed(), "modern layout: not the fixed map");
        for (const auto &[entry, value] : classicLayout(options)) options.at(*entry) = value;
        const launcher::Controls classic = launcher::Controls::from(options);
        const launcher::Controls fresh = launcher::Controls::from(Options());
        for (const launcher::PadMap &pad : classic.pads) check(pad.fixed(), "classic layout: the fixed map");
        check(controls.keys != fresh.keys && classic.keys == fresh.keys, "classic layout: the default keys");
    }

    // The C buttons of a look stick are in the pad word of the read, or the movie is not valid (check_entry). The
    // keyboard keeps its own, and a port that does not answer has no stick.
    {
        using launcher::look::Stick;
        using launcher::look::Sticks;
        const std::uint32_t absent = 0xFFFFFFFFu;
        using launcher::look::Away;
        const auto finish = [](Sticks &sticks, std::vector<std::uint32_t> words, std::uint16_t keyboard, unsigned turns, bool invert,
                               bool free_camera, Away away = {}) {
            launcher::look::finish(sticks, words, keyboard, turns, invert, free_camera, away);
            return words;
        };
        using Words = std::vector<std::uint32_t>;
        Sticks sticks{{{80, -3, 15}, {1, 2, 15}, {5, 6, 1}, {7, 8, 2}}};
        check(finish(sticks, {0x000B0000u, 0x00040000u, absent}, 0x0002, 0, true, true) == Words{0x000B0000u, 0x00040000u, absent} &&
                  sticks == Sticks{{{80, -3, 9}, {1, 2, 4}, {}, {}}}, "look: the C buttons of the words");
        sticks = {{{0, 0, 1}, {0, 0, 2}, {0, 0, 14}, {0, 0, 1}}};
        check(finish(sticks, {0x00010000u, 0x00020000u, 0x000F0000u, 0x00020000u}, 0, 15, true, false) ==
                      Words{0x00020000u, 0x00010000u, 0x000F0000u, 0x00010000u} &&
                  sticks == Sticks{{{0, 0, 2}, {0, 0, 1}, {0, 0, 13}, {}}}, "look: the camera inversion");
        sticks = {{{0, 0, 1}, {0, 0, 2}, {0, 0, 1}, {0, 0, 2}}};
        check(finish(sticks, {0x00010000u, 0x00020000u, 0x00010000u, 0x00020000u}, 0, 5, true, false) ==
                      Words{0x00020000u, 0x00020000u, 0x00020000u, 0x00020000u} &&
                  sticks == Sticks{{{0, 0, 2}, {0, 0, 2}, {0, 0, 2}, {0, 0, 2}}}, "look: only the cameras that turn");

        // The free camera is on, but the game's own camera leads. One stick of port 1: the buttons of its pad, those
        // of them that the stick presses, the way of its X axis, and the keys. The answer: the game's word and the stick's part.
        const auto side = [&finish](unsigned pad, unsigned own, int way, unsigned keys, unsigned turns, bool invert, bool free_camera) {
            Sticks one{};
            one[0].c = own;
            one[0].side = way ? own & 3 : 0;
            one[0].way = way;
            const std::vector<std::uint32_t> words = finish(one, {(pad | keys) << 16 | 0x0A00u}, std::uint16_t(keys), turns, invert, free_camera);
            check((words[0] & 0xFFFFu) == 0x0A00u, "look: the N64 stick stays");
            return std::to_string(words[0] >> 16) + ":" + std::to_string(one[0].c);
        };
        const auto gets = [](const std::string &got, const char *want, const char *what) {
            check(got == want, std::string("the stick where the game's camera leads, ") + what + ": " + got);
        };
        gets(side(1, 1, 1, 0, 1, false, true), "2:2", "right");
        gets(side(2, 2, -1, 0, 1, false, true), "1:1", "left");
        gets(side(9, 9, 1, 0, 1, false, true), "10:10", "right and up");
        gets(side(0x8021, 1, 1, 0, 1, false, true), "32802:2", "right, with A and L");
        gets(side(1, 1, 1, 0, 1, true, true), "1:1", "right, inverted");
        gets(side(2, 2, -1, 0, 1, true, true), "2:2", "left, inverted");
        gets(side(1, 1, 1, 0, 1, false, false), "1:1", "right, with the free camera off");
        gets(side(1, 1, 1, 0, 1, true, false), "2:2", "right, with the free camera off, inverted");
        gets(side(1, 1, 1, 0, 14, false, true), "1:1", "right, where C walks to the side");
        gets(side(1, 1, 1, 0, 14, true, true), "1:1", "right, where C walks to the side, inverted");
        gets(side(2, 2, 1, 0, 1, false, true), "2:2", "right, bound to C left");
        gets(side(2, 2, 1, 0, 1, true, true), "1:1", "right, bound to C left, inverted");
        gets(side(1, 1, 0, 0, 1, false, true), "1:1", "up, bound to C right");
        // Another source keeps the side of its button. The word has both sides if they ask for both.
        gets(side(1, 0, 0, 0, 1, false, true), "1:0", "C right alone");
        gets(side(1, 0, 0, 0, 1, true, true), "2:0", "C right alone, inverted");
        gets(side(0, 0, 0, 1, 1, false, true), "1:0", "the key of C right alone");
        gets(side(3, 1, 1, 0, 1, false, true), "2:0", "right, with C left");
        gets(side(1, 1, 1, 2, 1, false, true), "2:0", "right, with the key of C left");
        gets(side(1, 1, 1, 1, 1, false, true), "3:2", "right, with the key of C right");
        gets(side(1, 1, 1, 1, 1, true, true), "3:1", "right, with the key of C right, inverted");
        gets(side(3, 2, -1, 0, 1, false, true), "1:0", "left, with C right");
        gets(side(1, 1, 1, 1, 0, false, true), "1:0", "right, with the key of C right, where C walks");
        // The keyboard is player 1's. Its C right does not touch the same button of the stick in port 2.
        for (const unsigned turns : {0u, 2u}) {
            Sticks two{};
            two[1].c = two[1].side = 1;
            two[1].way = 1;
            const std::uint32_t want = turns ? 2 : 1;
            check(finish(two, {0x00010000u, 0x00010000u}, 1, turns, false, true) == Words{0x00010000u, want << 16} && two[1].c == want,
                  "look: a key of player 1 and the stick of port 2");
        }
        // The player bound C left to the stick's right and C right to its up. The stick was to the right in the menu, so the menu
        // holds C left back. Up then gives a real C right, and the way of the X axis does not count for it.
        for (const bool right : {true, false}) {
            Sticks one{};
            one[0].c = right ? 3 : 1;
            one[0].side = right ? 2 : 0;
            one[0].way = right ? 1 : 0;
            check(finish(one, {0x00010000u}, 0, 1, false, true) == Words{0x00010000u} && one[0].c == 1,
                  "look: a button of the Y axis has no side of the X axis");
        }
        // The game's rule for a hold (play_look.c, pads): a stick that turned the free camera keeps its C buttons away until its part
        // of the read is 0. Where that was so with the stick's plain buttons, it is so with the swap. The stick, the keys, the camera
        // that leads and the answer of the game change at random.
        {
            std::mt19937 random(176);
            Away away;
            bool used = false, plain = false;
            unsigned stick = 0, keys = 0, pressed = 0, holds = 0, turned = 0;
            bool free_view = false;
            for (int i = 0; i < 200000; i++) {
                if (random() % 8 == 0) stick = random() % 3 | random() % 3 << 2;  // no side with its opposite
                if (random() % 8 == 0) keys = random() % 4 ? 0 : random() & 15;
                if (random() % 16 == 0) free_view = random() & 1;
                Sticks one{};
                one[0].c = stick;
                one[0].side = stick & 3;
                one[0].way = stick & 1 ? 1 : stick & 2 ? -1 : 0;
                std::vector<std::uint32_t> word{(stick | keys) << 16};
                launcher::look::finish(one, word, std::uint16_t(keys), free_view || random() % 4, false, true, away);
                used = one[0].c && (used || free_view);
                plain = (stick & ~keys) && (plain || free_view);
                const unsigned got = word[0] >> 16 & ~(used ? one[0].c : 0u);
                if (plain && !free_view && keys == 0) {
                    holds++;
                    pressed += got != 0;
                }
                turned += !free_view && keys == 0 && got & 3;
            }
            check(pressed == 0 && holds > 1000 && turned > 1000, "look: a hold of the free camera pressed a button " +
                  std::to_string(pressed) + " of " + std::to_string(holds) + " times, turns " + std::to_string(turned));
        }
        // Each entry that finish makes is one that a movie can hold.
        for (unsigned word = 0; word < 16; word++)
            for (unsigned i = 0; i < 3 * 512; i++) {
                // The buttons of the stick (4 bits), the keys of C right and C left (2), turns, invert, the row, and the way.
                const unsigned c = i & 15, keys = i >> 4 & 3;
                launcher::look::Look look;
                look.sticks = {{{80, 0, c}, {1, 1, c}, {}, {}}};
                look.sticks[0].way = int(i / 512) - 1;
                look.sticks[0].side = look.sticks[0].way ? c & 3 : 0;
                const std::vector<std::uint32_t> words = finish(look.sticks, {(word | keys) << 16, absent, 0, 0}, std::uint16_t(keys),
                                                                i & 64 ? 15 : 0, i & 128, i & 256);
                const unsigned final = words[0] >> 16;
                bool good = true;
                try {
                    launcher::look::check_entry(launcher::look::entry(look, false), {{final, std::nullopt, 0, 0}});
                } catch (const launcher::FormatError &) {
                    good = false;
                }
                check(good, "look: an entry that no movie takes");
            }
    }

    // The controller of port 1 leaves and comes back in free play: its look stick does too.
    {
        play::ScriptPadApi pads(play::parseTestScript("controller A\naxis 2 32767 0 100\ndetach 2\nattach 4\n"));
        launcher::Xbox xbox(pads);
        launcher::ReconnectingPad pad(xbox, [](const std::string &) {});
        xbox.open(-1);
        std::string seen;
        for (int read = 0; read < 6; read++) {
            const bool gone = pad.word() == 0xFFFFFFFFu;
            seen += (gone ? "-" : "") + std::to_string(pad.look.x) + " ";
        }
        check(seen == "80 80 -0 -0 80 80 ", "the look stick of a controller that comes back: " + seen);
    }

    // Rumble Paks (launcher/pad.h Motors) with the scripted controllers: a port with a pak rumbles while its motor
    // runs, renews the call at each read, and stops when the motor or play stops. A replay's Motors has no pak.
    {
        const std::filesystem::path log = std::filesystem::temp_directory_path() / "play_unit_rumble.log";
        std::filesystem::remove(log);
        play::ScriptPadApi api(play::parseTestScript("controller One\nrumble\ncontroller Two\ncontroller Three\n"
                                                     "rumble\nrumble-log " + log.u8string() + "\n"));
        launcher::Xbox xbox(api);
        launcher::PadPorts ports(xbox, [](const std::string &) {});
        api.update();
        xbox.open(-1);
        ports.open_others();
        check(ports.mask() == 0x7 && ports.rumble_mask() == 0x5, "rumble mask " + std::to_string(ports.rumble_mask()));
        launcher::Motors motors(api, &ports, xbox, 0x5);
        motors.apply(0x0);
        motors.apply(0x7);  // the motor of port 2 has no pak: nothing
        motors.apply(0x4);
        motors.apply(0x4);
        motors.stop();
        motors.stop();
        launcher::Motors replay(api, nullptr, xbox, 0);
        replay.apply(0xF);
        replay.stop();
        std::string text;
        {
            // Closed before the remove below: Windows does not remove an open file.
            std::ifstream in(log);
            text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        check(text == "One 49152 49152 250\nThree 49152 49152 250\nOne 0 0 0\nThree 49152 49152 250\n"
                      "Three 49152 49152 250\nThree 0 0 0\n",
              "rumble calls: " + text);
        std::filesystem::remove(log);
    }

    if (failures) return 1;
    std::puts("play_unit: all passed");
    return 0;
}
