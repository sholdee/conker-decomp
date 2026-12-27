#pragma once

#include "options.h"
#include <filesystem>
#include <map>
#include <set>
#include <string>

// The settings file. Only the presenter program uses it. The launcher asks that program to read or change the file.
struct Settings : Options {
    // The player's ROM, chosen at the first start (port/package/start.py). UTF-8, absolute, or empty for none.
    // Only the presenter and the launcher use it. The menu's Options never hold it.
    std::string romPath;

    static std::filesystem::path path();
    bool set(const std::string &text); // also "rom.path=PATH". An empty PATH removes it.
    void change(int Options::*value, int number); // a change by the player in the menu: the file keeps it
    void change(const Setting &entry, int number);
    void load(const std::filesystem::path &file);
    bool save(const std::filesystem::path &file) const;
    // forFile: the text that save writes. It has the unknown keys, and of the table only the keys of the loaded file,
    // the keys given to set, and values that are not the default. So a later release can change a default. Else every
    // key of the table, for presenter --settings.
    std::string ini(bool forFile) const;

private:
    bool loadFailed = false;
    std::map<std::string, std::map<std::string, std::string>> unknown;
    std::set<std::string> kept; // "section.key" of the table, from the file or from set
};
