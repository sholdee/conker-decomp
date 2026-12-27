#include "pystr.h"

#include <algorithm>
#include <cstdint>

namespace launcher::start::py {

namespace {

struct CodeRange {
    char32_t first, last;
};
struct LowerRun {
    char32_t first;
    std::uint32_t count;
    std::int32_t difference;
    std::uint32_t step;
};
#include "unicode_tables.inc"

template <std::size_t N>
bool inRanges(const CodeRange (&table)[N], char32_t c) {
    auto it = std::upper_bound(std::begin(table), std::end(table), c,
                               [](char32_t value, const CodeRange &range) { return value < range.first; });
    return it != std::begin(table) && c <= (it - 1)->last;
}

bool surrogate(char32_t c) { return c >= 0xd800 && c <= 0xdfff; }

void utf8(std::string &out, char32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xc0 | c >> 6));
        out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | c >> 12));
        out.push_back(static_cast<char>(0x80 | (c >> 6 & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | c >> 18));
        out.push_back(static_cast<char>(0x80 | (c >> 12 & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (c >> 6 & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3f)));
    }
}

// Python's UTF-8 decoder: the code point at bytes[i] and its length, or the length of the maximal invalid part
// (at least 1) with ok false.
struct Step {
    char32_t code;
    std::size_t length;
    bool ok;
};
Step step(const std::string &bytes, std::size_t i) {
    auto at = [&](std::size_t k) { return static_cast<unsigned char>(bytes[k]); };
    unsigned char b = at(i);
    if (b < 0x80) return {b, 1, true};
    std::size_t need;
    unsigned char low = 0x80, high = 0xbf;
    char32_t code;
    if (b >= 0xc2 && b <= 0xdf) {
        need = 1;
        code = b & 0x1f;
    } else if (b >= 0xe0 && b <= 0xef) {
        need = 2;
        code = b & 0x0f;
        if (b == 0xe0) low = 0xa0;
        if (b == 0xed) high = 0x9f;
    } else if (b >= 0xf0 && b <= 0xf4) {
        need = 3;
        code = b & 0x07;
        if (b == 0xf0) low = 0x90;
        if (b == 0xf4) high = 0x8f;
    } else {
        return {0, 1, false};
    }
    std::size_t k = 1;
    for (; k <= need; ++k) {
        if (i + k >= bytes.size()) return {0, k, false};
        unsigned char next = at(i + k);
        unsigned char lo = k == 1 ? low : 0x80, hi = k == 1 ? high : 0xbf;
        if (next < lo || next > hi) return {0, k, false};
        code = code << 6 | (next & 0x3f);
    }
    return {code, need + 1, true};
}

const char kHex[] = "0123456789abcdef";

void hexEscape(Str &out, char32_t c) {
    int width = c <= 0xff ? 2 : c <= 0xffff ? 4 : 8;
    out += width == 2 ? U"\\x" : width == 4 ? U"\\u" : U"\\U";
    for (int shift = (width - 1) * 4; shift >= 0; shift -= 4) out.push_back(char32_t(kHex[c >> shift & 15]));
}

std::string hexEscapeText(char32_t c) {
    Str s;
    hexEscape(s, c);
    std::string out;
    for (char32_t x : s) out.push_back(static_cast<char>(x));
    return out;
}

[[noreturn]] void encodeError(const Str &text, std::size_t start, std::size_t end) {
    std::string message = "'utf-8' codec can't encode ";
    if (end == start + 1)
        message += "character '" + hexEscapeText(text[start]) + "' in position " + std::to_string(start);
    else
        message += "characters in position " + std::to_string(start) + "-" + std::to_string(end - 1);
    throw EncodeError(message + ": surrogates not allowed");
}

}  // namespace

Str S(const std::string &text) { return decodeEscape(text); }

Str decodeEscape(const std::string &bytes) {
    Str out;
    for (std::size_t i = 0; i < bytes.size();) {
        Step s = step(bytes, i);
        if (s.ok) {
            out.push_back(s.code);
        } else {
            for (std::size_t k = 0; k < s.length; ++k)
                out.push_back(0xdc00 + static_cast<unsigned char>(bytes[i + k]));
        }
        i += s.length;
    }
    return out;
}

Str decodeReplace(const std::string &bytes) {
    Str out;
    for (std::size_t i = 0; i < bytes.size();) {
        Step s = step(bytes, i);
        out.push_back(s.ok ? s.code : char32_t(0xfffd));
        i += s.length;
    }
    return out;
}

Str fromWide(const std::wstring &text) {
    Str out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        char32_t c = static_cast<std::uint16_t>(text[i]);
        if (c >= 0xd800 && c < 0xdc00 && i + 1 < text.size()) {
            char32_t low = static_cast<std::uint16_t>(text[i + 1]);
            if (low >= 0xdc00 && low < 0xe000) {
                out.push_back(0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00));
                ++i;
                continue;
            }
        }
        out.push_back(c);
    }
    return out;
}

std::wstring toWide(const Str &text) {
    std::wstring out;
    for (char32_t c : text) {
        if (c >= 0x10000) {
            c -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xd800 + (c >> 10)));
            out.push_back(static_cast<wchar_t>(0xdc00 + (c & 0x3ff)));
        } else {
            out.push_back(static_cast<wchar_t>(c));
        }
    }
    return out;
}

Str fromWord(const Word &word) {
#ifdef _WIN32
    return fromWide(word);
#else
    return decodeEscape(word);
#endif
}

Word toWord(const Str &text) {
#ifdef _WIN32
    return toWide(text);
#else
    return encode(text, Errors::SurrogateEscape);
#endif
}

bool hasSurrogate(const Str &text) { return std::any_of(text.begin(), text.end(), surrogate); }

std::string encode(const Str &text, Errors errors) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        char32_t c = text[i];
        if (!surrogate(c)) {
            utf8(out, c);
            continue;
        }
        // The encoder hands the whole run of surrogates to the error handler.
        std::size_t end = i;
        while (end < text.size() && surrogate(text[end])) ++end;
        switch (errors) {
        case Errors::Strict:
            encodeError(text, i, end);
        case Errors::SurrogateEscape:
            for (std::size_t k = i; k < end; ++k) {
                if (text[k] < 0xdc80 || text[k] > 0xdcff) encodeError(text, k, end);
                out.push_back(static_cast<char>(text[k] & 0xff));
            }
            break;
        case Errors::BackslashReplace:
            for (std::size_t k = i; k < end; ++k) {
                Str escaped;
                hexEscape(escaped, text[k]);
                for (char32_t x : escaped) out.push_back(static_cast<char>(x));
            }
            break;
        case Errors::Replace:
            out.append(end - i, '?');
            break;
        }
        i = end - 1;
    }
    return out;
}

bool isPrintable(char32_t c) { return !inRanges(kNotPrintable, c); }
bool isSpace(char32_t c) { return inRanges(kSpace, c); }

Str repr(const Str &text) {
    bool single = text.find(U'\'') != Str::npos, dbl = text.find(U'"') != Str::npos;
    char32_t quote = single && !dbl ? U'"' : U'\'';
    Str out(1, quote);
    for (char32_t c : text) {
        if (c == quote || c == U'\\') {
            out.push_back(U'\\');
            out.push_back(c);
        } else if (c == U'\t') {
            out += U"\\t";
        } else if (c == U'\n') {
            out += U"\\n";
        } else if (c == U'\r') {
            out += U"\\r";
        } else if (c < 0x20 || c == 0x7f) {
            hexEscape(out, c);
        } else if (c < 0x7f || isPrintable(c)) {
            out.push_back(c);
        } else {
            hexEscape(out, c);
        }
    }
    out.push_back(quote);
    return out;
}

Str repr(const std::vector<Str> &list) {
    Str out = U"[";
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (i) out += U", ";
        out += repr(list[i]);
    }
    return out + U"]";
}

// One code point of str.lower(), without the final sigma rule (see pystr.h).
void lowerOne(Str &out, char32_t c) {
    if (c == 0x130) {  // LATIN CAPITAL LETTER I WITH DOT ABOVE: i and COMBINING DOT ABOVE
        out += U"i\u0307";
        return;
    }
    auto it = std::upper_bound(std::begin(kLower), std::end(kLower), c,
                               [](char32_t value, const LowerRun &run) { return value < run.first; });
    if (it != std::begin(kLower)) {
        const LowerRun &run = *(it - 1);
        std::uint32_t offset = c - run.first;
        if (offset % run.step == 0 && offset / run.step < run.count) {
            out.push_back(static_cast<char32_t>(static_cast<std::int64_t>(c) + run.difference));
            return;
        }
    }
    out.push_back(c);
}

Str lower(const Str &text) {
    Str out;
    for (char32_t c : text) lowerOne(out, c);
    return out;
}

Str strip(const Str &text) {
    std::size_t first = 0, last = text.size();
    while (first < last && isSpace(text[first])) ++first;
    while (last > first && isSpace(text[last - 1])) --last;
    return text.substr(first, last - first);
}

Str number(long long value) { return S(std::to_string(value)); }

std::string tableFacts() {
    std::string out;
    for (char32_t c = 0; c <= 0x10ffff; ++c) {
        out.push_back(static_cast<char>(isPrintable(c) | isSpace(c) << 1));
        Str one(1, c), low = lower(one);
        if (low == one) low.clear();
        out.push_back(static_cast<char>(low.size()));
        for (char32_t x : low)
            for (int k = 0; k < 4; ++k) out.push_back(static_cast<char>(x >> (8 * k) & 0xff));
    }
    return out;
}

}  // namespace launcher::start::py
