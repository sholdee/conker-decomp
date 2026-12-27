// Python's str for the start role: the code points of a text, a lone surrogate included, and the codecs, repr(),
// lower() and strip() that start.py uses. Internal to port/launcher/start.
//
// A name of the file system becomes a str as Python makes it: on Linux and the Mac each byte that is not part of
// UTF-8 becomes U+DC80 to U+DCFF (surrogateescape); on Windows the UTF-16 is read with a lone surrogate kept.
#pragma once

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace launcher::start::py {

using Str = std::u32string;
using Word = std::filesystem::path::string_type;

// Python's UnicodeEncodeError (a ValueError): what() is str() of it.
class EncodeError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// ASCII or UTF-8 text of this program (no lone surrogate).
Str S(const std::string &utf8);

// bytes.decode("utf-8", "surrogateescape"): os.fsdecode on Linux.
Str decodeEscape(const std::string &bytes);
// bytes.decode("utf-8", "replace"): each maximal invalid part becomes U+FFFD.
Str decodeReplace(const std::string &bytes);
// UTF-16 with each lone surrogate kept (Python's str of a Windows name).
Str fromWide(const std::wstring &text);
std::wstring toWide(const Str &text);

// The str of a word of the system (fsdecode), and back (fsencode). fsencode on Linux throws EncodeError for a
// surrogate outside U+DC80 to U+DCFF, as Python does.
Str fromWord(const Word &word);
Word toWord(const Str &text);

enum class Errors { Strict, SurrogateEscape, BackslashReplace, Replace };
// str.encode("utf-8", errors). Strict and SurrogateEscape throw EncodeError with Python's text.
std::string encode(const Str &text, Errors errors);
bool hasSurrogate(const Str &text);

// repr(str), and repr(list of str). One difference from Python 3.12: a code point that Unicode 15.0 does not assign
// is printed as it is, where Python escapes it (the table of the assigned ones is small).
Str repr(const Str &text);
Str repr(const std::vector<Str> &list);
// str.lower() with the mappings of Python 3.12 (Unicode 15.0). One difference: Python lowers a capital sigma at the
// end of a word to the final sigma U+03C2, and this gives U+03C3 everywhere. Only Windows paths use lower().
Str lower(const Str &text);
// str.isspace() of one code point, and str.strip().
bool isSpace(char32_t c);
Str strip(const Str &text);
// str.isprintable() of one code point.
bool isPrintable(char32_t c);

// Decimal text of an integer, as str(int).
Str number(long long value);

// For the test of the tables against the Python that runs it: for each code point a byte (bit 0 printable, 1 space),
// the length of its lower() if that differs, and those code points as 4 little-endian bytes each.
std::string tableFacts();

}  // namespace launcher::start::py
