// The name of a texture pack: one file or folder name in the folder of the packs, not a path. The settings
// file, the menu and the renderer check it with the same rule.
#pragma once

#include <string>

constexpr size_t PACK_NAME_BYTES = 128;

// Well-formed UTF-8 (RFC 3629) without control characters, and without the marks that change the direction of the text:
// they can make a line of the log or of the menu look like another one.
inline bool cleanText(const std::string &text) {
    for (size_t i = 0; i < text.size();) {
        const unsigned char lead = (unsigned char)text[i];
        const size_t length = lead < 0x80 ? 1 : lead >> 5 == 6 ? 2 : lead >> 4 == 14 ? 3 : lead >> 3 == 30 ? 4 : 0;
        if (!length || i + length > text.size() || lead < 0x20 || lead == 0x7f) return false;
        unsigned code = length == 1 ? lead : lead & (0x7fu >> length);
        for (size_t k = 1; k < length; ++k) {
            const unsigned char next = (unsigned char)text[i + k];
            if (next >> 6 != 2) return false;
            code = code << 6 | (next & 0x3f);
        }
        constexpr unsigned smallest[] = {0, 0, 0x80, 0x800, 0x10000};
        if (code < smallest[length] || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
        if ((code >= 0x80 && code < 0xa0) || code == 0x61c || code == 0x200e || code == 0x200f || (code >= 0x202a && code <= 0x202e) ||
            (code >= 0x2066 && code <= 0x2069)) return false;
        i += length;
    }
    return true;
}

// A name that starts with a dot is no pack: a converter writes its unfinished pack there. Windows takes no name that
// ends with a dot or a space, and the settings file trims spaces.
inline bool packName(const std::string &name) {
    if (name.empty() || name.size() > PACK_NAME_BYTES || !cleanText(name)) return false;
    if (name.front() == '.' || name.front() == ' ' || name.back() == '.' || name.back() == ' ') return false;
    return name.find_first_of("/\\:*?\"<>|") == name.npos;
}
