// The saved settings and the graphics that they choose.
#include "launcher_impl.h"

namespace launcher::play {

// The text that `presenter --settings` prints, read as configparser reads it.
SavedValues snapshot_now() {
    Settings settings;
    settings.load(Settings::path());  // the same messages on stderr as the presenter's
    const std::string ini = settings.ini(false);
    SavedValues saved;
    std::string section;
    std::size_t start = 0;
    while (start < ini.size()) {
        std::size_t end = ini.find('\n', start);
        if (end == std::string::npos) end = ini.size();
        const std::string line = ini.substr(start, end - start);
        start = end + 1;
        if (line.size() > 2 && line.front() == '[' && line.back() == ']') {
            section = line.substr(1, line.size() - 2);
            continue;
        }
        const std::size_t equal = line.find(" = ");
        if (equal == std::string::npos) continue;
        const std::string key = line.substr(0, equal), value = line.substr(equal + 3);
        saved.sections[section][key] = value;
        if (section != "rom") saved.values.emplace_back(section + "." + key, value);
    }
    return saved;
}

long long Launcher::preferences() {
    if (!(args_.record || args_.replay || args_.recover) && !args_.renderer)
        args_.renderer = settings().get("video", "renderer").value_or("rt64");
    const auto volume = settings().get("audio", "volume");
    long long value = 100;
    if (volume) audio::python_int(*volume, value);
    return value;
}

void Launcher::no_best_model() {
    if (!args_.bestModel) return;
    args_.bestModel = false;
    say("Best model: off. N64 mode always keeps the original models.");
}

// front_control.play_graphics and play_frame_rate, with chosen_graphics and chosen_frame_rate of play.
std::vector<std::string> Launcher::chosen_graphics() {
    std::vector<std::string> chosen;
    const auto on = [&](const char *key, bool initial) {
        return settings().get("video", key).value_or(initial ? "true" : "false") == "true";
    };
    if (args_.interpolation ? *args_.interpolation : on("frame_interpolation", true)) chosen.push_back("interpolation");
    if (args_.widescreen ? *args_.widescreen : on("widescreen", false)) chosen.push_back("widescreen");
    return chosen;
}

// tools/play camera_play: ordinary play and play without a recording, where camera inversion acts.
// --record, --replay and --recover keep the fixed map, also after a change in the menu.
bool Launcher::camera_play() const { return !(args_.replay || args_.recover || (args_.record && !args_.defaultRecord)); }

// front_control.play_invert_camera: the saved camera inversion, in the play of camera_play.
bool Launcher::camera_inverted() {
    return camera_play() && settings().get("input", "invert_camera_x").value_or("false") == "true";
}

std::string Launcher::chosen_frame_rate() {
    if (args_.frameRate) return *args_.frameRate;
    const bool match = settings().get("video", "frame_rate_match_display").value_or("false") == "true";
    std::string rate = "60";
    const std::string text = settings().get("video", "frame_rate").value_or("");
    // saved_frame_rate: 2 to 4 digits, 31 to 1000.
    if (text.size() >= 2 && text.size() <= 4 && text.find_first_not_of("0123456789") == std::string::npos) {
        const int value = std::stoi(text);
        if (value >= 31 && value <= 1000) rate = std::to_string(value);
    }
    return match ? "display" : rate;
}

// front_control.play_antialiasing: the game's options for the saved multisampling and supersampling.
// Off, the default, and an unknown value give none.
std::vector<std::string> Launcher::chosen_antialiasing() {
    static const struct { const char *key, *option; std::vector<std::string> values; } settings_[] = {
        {"msaa", "--msaa", {"2x", "4x", "8x"}}, {"supersampling", "--supersample", {"2x", "3x", "4x"}}};
    std::vector<std::string> options;
    for (const auto &entry : settings_) {
        const std::string value = settings().get("video", entry.key).value_or("off");
        if (std::find(entry.values.begin(), entry.values.end(), value) != entry.values.end())
            options.push_back(std::string(entry.option) + "=" + value.substr(0, value.size() - 1));
    }
    return options;
}

// The pack of --texture-pack, or the saved one. Empty for none.
std::string Launcher::chosen_texture_pack() {
    return args_.texturePack ? *args_.texturePack : settings().get("video", "texture_pack").value_or("");
}

// front_control.play_resolution: the game's option for the saved resolution. Auto, the default, and an
// unknown value give none.
std::vector<std::string> Launcher::chosen_resolution() {
    const std::string value = settings().get("video", "resolution").value_or("auto");
    if (value.size() == 2 && value[0] >= '1' && value[0] <= '7' && value[1] == 'x')
        return {"--resolution=" + value.substr(0, 1)};
    return {};
}

movie::View stored_view(const Value *replay) {
    if (!replay) return std::nullopt;
    const Value *view = replay->find("view_aspect");
    if (!view || view->is_null()) return std::nullopt;
    const auto &items = view->as_array();
    return std::array<std::int64_t, 2>{items.at(0).as_int(), items.at(1).as_int()};
}

// [146, 81] is the shape of a 16:9 window. Any other shape can come from two kinds of movie, so its numbers
// do not say the form of the window.
std::string view_name(const movie::View &view) {
    if (!view) return "4:3";
    return (*view)[0] == 146 && (*view)[1] == 81 ? "16:9 widescreen" : "widescreen";
}

std::string view_shape(const movie::View &view) {
    if (!view) return view_name(view);
    return view_name(view) + " (shape " + std::to_string((*view)[0]) + ":" + std::to_string((*view)[1]) + ")";
}

std::vector<std::string> Launcher::graphics_arguments(const std::vector<std::string> &saved, const Value *replay,
                                                      const std::string &rate) {
    const auto has = [&](const char *name) { return std::find(saved.begin(), saved.end(), name) != saved.end(); };
    std::vector<std::string> arguments;
    if (has("interpolation")) arguments = {"--interpolation", "--frame-rate=" + rate};
    if (!replay) {
        if (has("widescreen")) arguments.push_back("--widescreen");
        return arguments;
    }
    const movie::View view = stored_view(replay);
    if (bool(view) != has("widescreen"))
        say("The widescreen setting is ignored: this recording uses " + view_name(view) + ".");
    if (view) arguments.push_back("--widescreen=" + std::to_string((*view)[0]) + ":" + std::to_string((*view)[1]));
    return arguments;
}

std::vector<std::pair<std::string, std::string>> Launcher::running_values(std::optional<bool> sound, bool mix) {
    auto values = runningValues(args_.frameRate, sound, mix);
    if (settings().get("menu", "record_sessions") == "default" && !records())
        values.emplace_back("menu.record_sessions", "false");
    if (args_.bestModel) values.emplace_back("video.best_model", "true");  // --best-model, not only the row
    return values;
}

void Launcher::report_ignored() {
    std::vector<std::string> ignored;
    for (const auto &name : chosen_graphics())
        if (name != "interpolation" || (args_.interpolation && *args_.interpolation)) ignored.push_back(name);
    if (args_.frameRate) {
        const bool wide = std::find(ignored.begin(), ignored.end(), "widescreen") != ignored.end();
        ignored.insert(ignored.end() - (wide ? 1 : 0), "frame rate");
    }
    if (args_.texturePack && !args_.texturePack->empty()) ignored.push_back("texture pack");
    if (ignored.empty()) return;
    std::string names;
    for (const auto &name : ignored) names += (names.empty() ? "" : ", ") + name;
    say("Ignored graphics settings: " + names + ". This mode draws the original 4:3 picture. Each setting " +
        NEEDS_RT64 + ".");
}

}  // namespace launcher::play
