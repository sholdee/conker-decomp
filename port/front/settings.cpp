#include "settings.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

std::filesystem::path Settings::path() {
#ifdef _WIN32
    if (const wchar_t *base = _wgetenv(L"APPDATA")) {
        std::filesystem::path root(base);
        if (root.is_absolute()) return root / L"sloprano64" / L"settings.ini";
    }
#else
    const char *config = std::getenv("XDG_CONFIG_HOME");
    if (config && *config == '/') return std::filesystem::path(config) / "sloprano64/settings.ini";
    const char *home = std::getenv("HOME");
    if (home && *home == '/') return std::filesystem::path(home) / ".config/sloprano64/settings.ini";
#endif
    return {};
}

// Well-formed UTF-8 (RFC 3629): no overlong form, no surrogate, nothing above U+10FFFF.
static bool validUtf8(const std::string &text) {
    for (size_t i = 0; i < text.size();) {
        unsigned char lead = text[i];
        size_t length = lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 0;
        if (!length || i + length > text.size()) return false;
        unsigned code = length == 1 ? lead : lead & (0x7f >> length);
        for (size_t k = 1; k < length; ++k) {
            unsigned char next = text[i + k];
            if ((next >> 6) != 2) return false;
            code = code << 6 | (next & 0x3f);
        }
        static constexpr unsigned smallest[] = {0, 0, 0x80, 0x800, 0x10000};
        if (code < smallest[length] || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
        i += length;
    }
    return true;
}

// A ROM path that the file keeps as it is: absolute UTF-8 on one line, no space at either end that a load would
// trim. The launcher reads the file as UTF-8.
static bool validRomPath(const std::string &text) {
    if (text.empty() || text.find_first_of("\r\n", 0, 3) != text.npos || !validUtf8(text)) return false;
    if (std::string(" \t").find(text.front()) != std::string::npos ||
        std::string(" \t").find(text.back()) != std::string::npos) return false;
    return std::filesystem::u8path(text).is_absolute();
}

bool Settings::set(const std::string &text) {
    static const std::string key = "rom.path=";
    if (text.compare(0, key.size(), key)) {
        if (!Options::set(text)) return false;
        kept.insert(text.substr(0, text.find('=')));
        return true;
    }
    auto value = text.substr(key.size());
    if (!value.empty() && !validRomPath(value)) return false;
    romPath = value;
    return true;
}

void Settings::change(int Options::*value, int number) {
    for (const auto &entry : settingsTable)
        if (entry.value == value) change(entry, number);
}

void Settings::change(const Setting &entry, int number) {
    at(entry) = number;
    kept.insert(std::string(entry.section) + "." + entry.key);
}

static std::string trim(const std::string &s) {
    auto first = s.find_first_not_of(" \t\r");
    if (first == s.npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

static int parse(const Setting &entry, const std::string &text) {
    if (auto value = entry.read(text)) return *value;
    std::fprintf(stderr, "Invalid value for %s.%s. Using the default.\n", entry.section, entry.key);
    return entry.initial;
}

static constexpr size_t maxSettingsBytes = 64 * 1024;

#ifdef _WIN32
static const char *readSettings(const std::filesystem::path &file, std::string &data) {
    data.resize(maxSettingsBytes + 1);
    HANDLE input = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (input == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        data.clear();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return nullptr;
        return "Cannot open settings";
    }
    BY_HANDLE_FILE_INFORMATION info;
    DWORD count = 0;
    const char *error = nullptr;
    if (GetFileType(input) != FILE_TYPE_DISK || !GetFileInformationByHandle(input, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
        error = "Expected a regular file";
    else if (info.nFileSizeHigh || info.nFileSizeLow > maxSettingsBytes)
        error = "Settings exceed 64 KiB";
    else if (!ReadFile(input, data.data(), data.size(), &count, nullptr) || count != info.nFileSizeLow)
        error = "Cannot read settings";
    if (!CloseHandle(input) && !error) error = "Cannot close settings";
    data.resize(count);
    return error;
}

static bool replaceSettings(const std::filesystem::path &file, const std::string &data) {
    DWORD attrs = GetFileAttributesW(file.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return false;

    // CREATE_NEW leaves a stale temporary file or a link untouched.
    for (int i = 0; i < 100; ++i) {
        auto temp = file.native() + L"." + std::to_wstring(GetCurrentProcessId()) +
                    L"." + std::to_wstring(i) + L".tmp";
        HANDLE output = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            return false;
        }
        DWORD count;
        bool written = WriteFile(output, data.data(), data.size(), &count, nullptr) &&
                       count == data.size() && FlushFileBuffers(output);
        if (CloseHandle(output) && written &&
            MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        DeleteFileW(temp.c_str());
        return false;
    }
    return false;
}
#else
static const char *readSettings(int fd, std::string &data) {
    struct stat info;
    if (fstat(fd, &info) < 0) return std::strerror(errno);
    if (!S_ISREG(info.st_mode)) return "Expected a regular file";

    // Read one extra byte to detect overflow even if the file grows after fstat.
    data.resize(maxSettingsBytes + 1);
    size_t offset = 0;
    while (offset < data.size()) {
        auto count = read(fd, data.data() + offset, data.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return std::strerror(errno);
        if (count == 0) {
            data.resize(offset);
            return nullptr;
        }
        offset += count;
    }
    return "Settings exceed 64 KiB";
}
#endif

void Settings::load(const std::filesystem::path &file) {
    *this = Settings{};
    if (file.empty()) return;
    // Saving replaces the directory entry, so never follow a settings symlink.
#ifdef _WIN32
    std::string data;
    const char *error = readSettings(file, data);
    auto name = file.u8string();
#else
    const auto &name = file;
    int fd = open(file.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_NOCTTY | O_CLOEXEC);
    if (fd < 0 && errno == ENOENT) return;
    std::string data;
    const char *error = fd < 0 ? std::strerror(errno) : readSettings(fd, data);
    if (fd >= 0 && close(fd) < 0 && !error) error = std::strerror(errno);
#endif
    if (error) {
        loadFailed = true;
        std::fprintf(stderr, "%s: %s. Using defaults. Saving is disabled.\n", name.c_str(), error);
        return;
    }
    std::istringstream input(data);
    std::string line, section;
    int number = 0;
    while (std::getline(input, line)) {
        ++number;
        line = trim(line);
        if (line.empty() || line.front() == '#' || line.front() == ';') continue;
        if (line.front() == '[') {
            section = line.back() == ']' ? trim(line.substr(1, line.size() - 2)) : "";
            if (!section.empty()) continue;
        }
        auto split = line.find('=');
        auto key = trim(line.substr(0, split));
        if (split == line.npos || key.empty() || section.empty()) {
            std::fprintf(stderr, "Ignoring malformed line %d in %s\n", number, name.c_str());
            continue;
        }
        // Earlier versions saved this hidden key as false without a choice by the player.
        if (section == "video" && key == "interpolation") continue;
        auto value = trim(line.substr(split + 1));
        if (section == "rom" && key == "path") {
            if (validRomPath(value)) romPath = value;
            else std::fprintf(stderr, "Ignoring the ROM path in line %d of %s. It is not an absolute UTF-8 path.\n",
                              number, name.c_str());
            continue;
        }
        if (section + "." + key == TEXTURE_PACK_KEY) {
            if (!Options::set(section + "." + key + "=" + value))
                std::fprintf(stderr, "Ignoring the texture pack in line %d of %s. It is not the name of a pack.\n", number,
                             name.c_str());
            continue;
        }
        auto it = std::find_if(settingsTable.begin(), settingsTable.end(), [&](const Setting &entry) {
            return section == entry.section && key == entry.key;
        });
        if (it == settingsTable.end()) {
            std::fprintf(stderr, "Keeping unknown setting %s.%s\n", section.c_str(), key.c_str());
            unknown[section][key] = value;
        } else {
            at(*it) = parse(*it, value);
            kept.insert(section + "." + key);
        }
    }
}

std::string Settings::ini(bool forFile) const {
    decltype(unknown) sections;
    if (forFile) sections = unknown;
    for (const auto &entry : settingsTable) {
        bool written = !forFile || at(entry) != entry.initial ||
                       kept.count(std::string(entry.section) + "." + entry.key);
        if (written) sections[entry.section][entry.key] = entry.text(at(entry));
    }
    if (!texturePack.empty()) sections["video"]["texture_pack"] = texturePack;
    if (!romPath.empty()) sections["rom"]["path"] = romPath;
    std::ostringstream out;
    for (const auto &[section, values] : sections) {
        out << '[' << section << "]\n";
        for (const auto &[key, value] : values) out << key << " = " << value << '\n';
    }
    return out.str();
}

bool Settings::save(const std::filesystem::path &file) const {
    if (loadFailed) return false;
    if (file.empty()) {
        std::fprintf(stderr, "No configuration directory. Cannot save settings.\n");
        return false;
    }
    std::error_code error;
#ifdef _WIN32
    auto name = file.u8string();
#else
    const auto &name = file;
#endif
    std::filesystem::create_directories(file.parent_path(), error);
    if (error) {
        std::fprintf(stderr, "%s: %s\n", name.c_str(), error.message().c_str());
        return false;
    }
    auto data = ini(true);
    if (data.size() > maxSettingsBytes) {
        std::fprintf(stderr, "%s: Settings exceed 64 KiB. Cannot save.\n", name.c_str());
        return false;
    }
#ifdef _WIN32
    if (replaceSettings(file, data)) return true;
    std::fprintf(stderr, "%s: Cannot replace settings.\n", name.c_str());
#else
    auto temp = file.string() + ".XXXXXX";
    int fd = mkstemp(temp.data());
    if (fd < 0) {
        std::perror(file.c_str());
        return false;
    }
    size_t offset = 0;
    while (offset < data.size()) {
        auto written = write(fd, data.data() + offset, data.size() - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        offset += written;
    }
    if (close(fd) == 0 && offset == data.size() && rename(temp.c_str(), file.c_str()) == 0) return true;
    std::perror(file.c_str());
    unlink(temp.c_str());
#endif
    return false;
}
