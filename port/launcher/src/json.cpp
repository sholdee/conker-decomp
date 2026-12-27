// The canonical JSON writer and the reader (launcher/json.h). The reader follows Python's json module
// (Lib/json/decoder.py and Modules/_json.c): the same grammar, the same literals and the same surrogate pairing.
#include "launcher/json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace launcher {
namespace json {

namespace {

[[noreturn]] void wrong_type(const char *want) {
    throw FormatError(std::string("JSON value is not ") + want);
}

bool key_less(const std::string &a, const std::string &b) {
    // Byte order of UTF-8 is code point order. Compare the bytes as unsigned.
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
        return static_cast<unsigned char>(x) < static_cast<unsigned char>(y);
    });
}

}  // namespace

bool Value::as_bool() const {
    if (type_ != Type::Bool) wrong_type("a bool");
    return int_ != 0;
}

std::int64_t Value::as_int() const {
    if (type_ != Type::Int) wrong_type("an integer");
    return int_;
}

double Value::as_float() const {
    if (type_ != Type::Float) wrong_type("a float");
    return float_;
}

const std::string &Value::as_string() const {
    if (type_ != Type::String) wrong_type("a string");
    return string_;
}

const Array &Value::as_array() const {
    if (type_ != Type::Array) wrong_type("an array");
    return *array_;
}

Array &Value::as_array() {
    if (type_ != Type::Array) wrong_type("an array");
    if (array_.use_count() > 1) array_ = std::make_shared<json::Array>(*array_);
    return *array_;
}

const Object &Value::as_object() const {
    if (type_ != Type::Object) wrong_type("an object");
    return *object_;
}

Object &Value::as_object() {
    if (type_ != Type::Object) wrong_type("an object");
    if (object_.use_count() > 1) object_ = std::make_shared<json::Object>(*object_);
    return *object_;
}

const Value *Value::find(std::string_view key) const {
    for (const auto &member : as_object()) {
        if (member.first == key) return &member.second;
    }
    return nullptr;
}

Value *Value::find(std::string_view key) {
    for (auto &member : as_object()) {
        if (member.first == key) return &member.second;
    }
    return nullptr;
}

void Value::set(std::string_view key, Value value) {
    if (Value *old = find(key)) {
        *old = std::move(value);
    } else {
        as_object().emplace_back(std::string(key), std::move(value));
    }
}

void Value::erase(std::string_view key) {
    auto &members = as_object();
    members.erase(std::remove_if(members.begin(), members.end(), [&](const auto &m) { return m.first == key; }),
                  members.end());
}

namespace {

// Exact comparison of an integer and a double, as Python compares int and float.
bool int_equals_float(std::int64_t i, double d) {
    if (!std::isfinite(d) || d != std::floor(d)) return false;
    // Every double at or above 2^63 in size is outside int64.
    if (d >= 9223372036854775808.0 || d < -9223372036854775808.0) return false;
    return static_cast<std::int64_t>(d) == i;
}

}  // namespace

bool equal(const Value &a, const Value &b) {
    using T = Value::Type;
    if (a.type() == T::Int && b.type() == T::Float) return int_equals_float(a.as_int(), b.as_float());
    if (a.type() == T::Float && b.type() == T::Int) return int_equals_float(b.as_int(), a.as_float());
    if (a.type() != b.type()) return false;
    switch (a.type()) {
    case T::Null: return true;
    case T::Bool: return a.as_bool() == b.as_bool();
    case T::Int: return a.as_int() == b.as_int();
    case T::Float: return a.as_float() == b.as_float();
    case T::String: return a.as_string() == b.as_string();
    case T::Array: {
        const auto &x = a.as_array(), &y = b.as_array();
        if (x.size() != y.size()) return false;
        for (std::size_t i = 0; i < x.size(); i++) {
            if (!equal(x[i], y[i])) return false;
        }
        return true;
    }
    case T::Object: {
        const auto &x = a.as_object(), &y = b.as_object();
        if (x.size() != y.size()) return false;
        for (const auto &member : x) {
            const Value *other = b.find(member.first);
            if (!other || !equal(member.second, *other)) return false;
        }
        return true;
    }
    }
    return false;
}

namespace {

void put_unit(std::string &out, unsigned unit) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "\\u%04x", unit);
    out += buf;
}

// Python's ensure_ascii form (Lib/json/encoder.py py_encode_basestring_ascii).
void write_string(std::string &out, const std::string &s) {
    out += '"';
    for (std::size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            i++;
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20 || c == 0x7f) {
                    put_unit(out, c);
                } else {
                    out += char(c);
                }
            }
            continue;
        }
        // UTF-8, or the 3-byte form of a lone surrogate. The reader and the code that builds values make only these.
        unsigned length = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : 2;
        if (c < 0xc2 || c > 0xf4 || i + length > s.size()) throw FormatError("invalid UTF-8 in a JSON string");
        unsigned cp = c & (0x3f >> (length - 1));
        for (unsigned j = 1; j < length; j++) {
            unsigned char next = static_cast<unsigned char>(s[i + j]);
            if ((next & 0xc0) != 0x80) throw FormatError("invalid UTF-8 in a JSON string");
            cp = cp << 6 | (next & 0x3f);
        }
        i += length;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            put_unit(out, 0xd800 | (cp >> 10));
            put_unit(out, 0xdc00 | (cp & 0x3ff));
        } else {
            put_unit(out, cp);
        }
    }
    out += '"';
}

void write(std::string &out, const Value &v) {
    using T = Value::Type;
    switch (v.type()) {
    case T::Null: out += "null"; return;
    case T::Bool: out += v.as_bool() ? "true" : "false"; return;
    case T::Int: out += std::to_string(v.as_int()); return;
    case T::Float: out += float_repr(v.as_float()); return;
    case T::String: write_string(out, v.as_string()); return;
    case T::Array: {
        out += '[';
        bool first = true;
        for (const auto &item : v.as_array()) {
            if (!first) out += ',';
            first = false;
            write(out, item);
        }
        out += ']';
        return;
    }
    case T::Object: {
        std::vector<const std::pair<std::string, Value> *> members;
        for (const auto &member : v.as_object()) members.push_back(&member);
        std::sort(members.begin(), members.end(), [](auto *a, auto *b) { return key_less(a->first, b->first); });
        out += '{';
        for (std::size_t i = 0; i < members.size(); i++) {
            if (i) {
                if (members[i - 1]->first == members[i]->first) throw FormatError("JSON object with a repeated key");
                out += ',';
            }
            write_string(out, members[i]->first);
            out += ':';
            write(out, members[i]->second);
        }
        out += '}';
        return;
    }
    }
}

}  // namespace

std::string dumps(const Value &value) {
    std::string out;
    write(out, value);
    return out;
}

std::string canonical(const Value &value) {
    return dumps(value) + "\n";
}

namespace {

// Python's strict UTF-8 decoder: no overlong forms, no encoded surrogates, nothing above U+10FFFF.
// With surrogates, the 3-byte forms of U+D800 to U+DFFF pass too, as Python's "surrogatepass" handler lets them.
bool valid_utf8(std::string_view s, bool surrogates) {
    for (std::size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            i++;
            continue;
        }
        unsigned length;
        unsigned char low = 0x80, high = 0xbf;
        if (c >= 0xc2 && c <= 0xdf) {
            length = 2;
        } else if (c >= 0xe0 && c <= 0xef) {
            length = 3;
            if (c == 0xe0) low = 0xa0;
            if (c == 0xed && !surrogates) high = 0x9f;
        } else if (c >= 0xf0 && c <= 0xf4) {
            length = 4;
            if (c == 0xf0) low = 0x90;
            if (c == 0xf4) high = 0x8f;
        } else {
            return false;
        }
        if (i + length > s.size()) return false;
        for (unsigned j = 1; j < length; j++) {
            unsigned char next = static_cast<unsigned char>(s[i + j]);
            if (j == 1 ? (next < low || next > high) : (next & 0xc0) != 0x80) return false;
        }
        i += length;
    }
    return true;
}

void put_utf8(std::string &out, unsigned cp) {
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xc0 | cp >> 6);
        out += char(0x80 | (cp & 0x3f));
    } else if (cp < 0x10000) {
        out += char(0xe0 | cp >> 12);
        out += char(0x80 | (cp >> 6 & 0x3f));
        out += char(0x80 | (cp & 0x3f));
    } else {
        out += char(0xf0 | cp >> 18);
        out += char(0x80 | (cp >> 12 & 0x3f));
        out += char(0x80 | (cp >> 6 & 0x3f));
        out += char(0x80 | (cp & 0x3f));
    }
}

class Parser {
public:
    Parser(std::string_view text, bool reject_duplicates) : s_(text), unique_(reject_duplicates) {}

    // json.loads(bytes) decodes UTF-8 with "surrogatepass", after it drops a UTF-8 BOM ("utf-8-sig").
    // json.loads(str) of a decoded file refuses a BOM and never sees an encoded surrogate.
    Value document(bool from_bytes) {
        if (s_.size() >= 3 && s_.substr(0, 3) == "\xef\xbb\xbf") {
            if (!from_bytes) fail("Unexpected UTF-8 BOM");
            s_.remove_prefix(3);
        }
        if (!valid_utf8(s_, from_bytes)) fail("invalid UTF-8");
        space();
        Value v = value(0);
        space();
        if (i_ != s_.size()) fail("Extra data");
        return v;
    }

private:
    [[noreturn]] void fail(const char *what) {
        throw FormatError(std::string(what) + ": char " + std::to_string(i_));
    }

    void space() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) i_++;
    }

    bool literal(std::string_view word) {
        if (s_.substr(i_, word.size()) != word) return false;
        i_ += word.size();
        return true;
    }

    Value value(int depth) {
        if (depth >= 500) fail("JSON nested too deeply");  // at most 500 levels of arrays and objects
        if (i_ >= s_.size()) fail("Expecting value");
        switch (s_[i_]) {
        case '"': return Value(string());
        case '{': return object(depth + 1);
        case '[': return array(depth + 1);
        case 'n':
            if (literal("null")) return Value();
            break;
        case 't':
            if (literal("true")) return Value(true);
            break;
        case 'f':
            if (literal("false")) return Value(false);
            break;
        case 'N':
            if (literal("NaN")) return Value(std::nan(""));
            break;
        case 'I':
            if (literal("Infinity")) return Value(HUGE_VAL);
            break;
        case '-':
            if (literal("-Infinity")) return Value(-HUGE_VAL);
            break;
        default: break;
        }
        return number();
    }

    Value number() {
        std::size_t start = i_;
        auto digit = [&] { return i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9'; };
        if (i_ < s_.size() && s_[i_] == '-') i_++;
        if (i_ < s_.size() && s_[i_] >= '1' && s_[i_] <= '9') {
            while (digit()) i_++;
        } else if (i_ < s_.size() && s_[i_] == '0') {
            i_++;
        } else {
            i_ = start;
            fail("Expecting value");
        }
        bool is_float = false;
        if (i_ + 1 < s_.size() && s_[i_] == '.' && s_[i_ + 1] >= '0' && s_[i_ + 1] <= '9') {
            is_float = true;
            i_++;
            while (digit()) i_++;
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            std::size_t mark = i_++;
            if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+')) i_++;
            if (digit()) {
                is_float = true;
                while (digit()) i_++;
            } else {
                i_ = mark;  // as Python: the number ends before the 'e'
            }
        }
        std::string_view text = s_.substr(start, i_ - start);
        if (is_float) {
            double d;
            if (!parse_float(text, d)) fail("Expecting value");
            return Value(d);
        }
        // Python's int: any size. The session formats need 64 bits; a larger one is refused.
        bool negative = text[0] == '-';
        std::uint64_t magnitude = 0;
        for (char c : text.substr(negative)) {
            unsigned d = unsigned(c - '0');
            if (magnitude > (UINT64_MAX - d) / 10) fail("integer out of the 64-bit range");
            magnitude = magnitude * 10 + d;
        }
        if (magnitude > (negative ? std::uint64_t(1) << 63 : (std::uint64_t(1) << 63) - 1)) {
            fail("integer out of the 64-bit range");
        }
        // -0 is the integer 0, which Python writes as 0.
        return Value(static_cast<long long>(negative ? 0 - magnitude : magnitude));
    }

    unsigned hex4() {
        if (i_ + 4 > s_.size()) fail("Invalid \\uXXXX escape");
        unsigned v = 0;
        for (int j = 0; j < 4; j++) {
            char c = s_[i_ + j];
            unsigned d;
            if (c >= '0' && c <= '9') {
                d = unsigned(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                d = unsigned(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                d = unsigned(c - 'A' + 10);
            } else {
                fail("Invalid \\uXXXX escape");
            }
            v = v << 4 | d;
        }
        i_ += 4;
        return v;
    }

    std::string string() {
        i_++;  // the opening quote
        std::string out;
        while (true) {
            if (i_ >= s_.size()) fail("Unterminated string starting at");
            unsigned char c = static_cast<unsigned char>(s_[i_]);
            if (c == '"') {
                i_++;
                return out;
            }
            if (c < 0x20) fail("Invalid control character at");
            if (c != '\\') {
                out += char(c);
                i_++;
                continue;
            }
            i_++;
            if (i_ >= s_.size()) fail("Unterminated string starting at");
            char e = s_[i_++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = hex4();
                // A high surrogate escape followed by a low surrogate escape is one character, as in Python.
                if (cp >= 0xd800 && cp <= 0xdbff && i_ + 1 < s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
                    std::size_t mark = i_;
                    i_ += 2;
                    unsigned low = hex4();
                    if (low >= 0xdc00 && low <= 0xdfff) {
                        cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                    } else {
                        i_ = mark;
                    }
                }
                put_utf8(out, cp);
                break;
            }
            default: i_--; fail("Invalid \\escape");
            }
        }
    }

    Value array(int depth) {
        i_++;
        Array items;
        space();
        if (i_ < s_.size() && s_[i_] == ']') {
            i_++;
            return Value(std::move(items));
        }
        while (true) {
            space();
            items.push_back(value(depth));
            space();
            if (i_ < s_.size() && s_[i_] == ']') {
                i_++;
                return Value(std::move(items));
            }
            if (i_ >= s_.size() || s_[i_] != ',') fail("Expecting ',' delimiter");
            i_++;
        }
    }

    Value object(int depth) {
        i_++;
        Object members;
        std::string duplicate;
        space();
        if (i_ < s_.size() && s_[i_] == '}') {
            i_++;
            return Value(std::move(members));
        }
        while (true) {
            space();
            if (i_ >= s_.size() || s_[i_] != '"') fail("Expecting property name enclosed in double quotes");
            std::string key = string();
            space();
            if (i_ >= s_.size() || s_[i_] != ':') fail("Expecting ':' delimiter");
            i_++;
            space();
            Value v = value(depth);
            bool found = false;
            for (auto &member : members) {
                if (member.first == key) {
                    // read_json's hook sees an object only when it is complete, so an inner object's repeated key
                    // is reported first. Keep the first repeat of this object until its end.
                    if (unique_ && duplicate.empty()) duplicate = "duplicate key " + key;
                    member.second = std::move(v);  // json.loads keeps the last value
                    found = true;
                    break;
                }
            }
            if (!found) members.emplace_back(std::move(key), std::move(v));
            space();
            if (i_ < s_.size() && s_[i_] == '}') {
                i_++;
                if (!duplicate.empty()) throw FormatError(duplicate);
                return Value(std::move(members));
            }
            if (i_ >= s_.size() || s_[i_] != ',') fail("Expecting ',' delimiter");
            i_++;
        }
    }

    std::string_view s_;
    std::size_t i_ = 0;
    bool unique_;
};

}  // namespace

Value parse(std::string_view text, bool reject_duplicates) {
    return Parser(text, reject_duplicates).document(false);
}

Value parse_bytes(std::string_view data) {
    return Parser(data, false).document(true);
}

}  // namespace json
}  // namespace launcher
