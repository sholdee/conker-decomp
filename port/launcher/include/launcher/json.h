// The canonical JSON of the session files, byte for byte as Python writes it:
//
//     json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False)
//
// (port/oracle/live_movie.py canonical_json adds "\n"). Keys sort by code point. Every character outside
// 0x20..0x7E is a \u escape with lowercase hex (a surrogate pair above U+FFFF), except the short escapes
// \" \\ \n \r \t \b \f. Integers are plain. A float is Python's repr(float): the shortest digits that read back
// as the same double, in plain form with ".0" for a whole number, or in exponent form ("1e+16", "9.99e-05")
// when the decimal exponent is below -4 or 16 or more.
//
// The reader accepts what Python's json.loads accepts, with two limits: an integer must fit in 64 bits, and
// nesting of more than 500 arrays and objects is refused (Python raises RecursionError near 1000). Play never writes such a file.
// Python's checks refuse nearly all of them too; the one exception is an integer player coordinate of 2^63 or more
// (check_state allows integers up to 3.4e38), which a person would have to type in and digest again. The native
// reader refuses that file (tests/compare_python.py pins the case). NaN, Infinity and -Infinity are read as Python
// reads them; the writer then refuses them, as allow_nan=False does.
//
// The texts of syntax errors are not Python's JSONDecodeError texts (Python adds a line and a column). An invalid
// UTF-8 file is a UnicodeDecodeError in Python and "invalid UTF-8" here. The session checks have Python's texts. Strings are kept as UTF-8, with a lone surrogate from a \u escape
// kept as its 3-byte form, so that byte order is code point order.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace launcher {

// Python's ValueError: a file or a value that the session format refuses. The texts follow Python's.
class FormatError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Python's OSError: a file that could not be read or written.
class FileError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace json {

class Value;
using Array = std::vector<Value>;
// The members in their order of insertion. The writer sorts them; a key may appear only once.
using Object = std::vector<std::pair<std::string, Value>>;

class Value {
public:
    enum class Type { Null, Bool, Int, Float, String, Array, Object };

    Value() : type_(Type::Null) {}
    Value(std::nullptr_t) : type_(Type::Null) {}
    Value(bool b) : type_(Type::Bool), int_(b) {}
    Value(int i) : type_(Type::Int), int_(i) {}
    Value(long i) : type_(Type::Int), int_(i) {}
    Value(long long i) : type_(Type::Int), int_(i) {}
    Value(unsigned i) : type_(Type::Int), int_(i) {}
    Value(double d) : type_(Type::Float), float_(d) {}
    Value(const char *s) : type_(Type::String), string_(s) {}
    Value(std::string s) : type_(Type::String), string_(std::move(s)) {}
    Value(Array a) : type_(Type::Array), array_(std::make_shared<json::Array>(std::move(a))) {}
    Value(Object o) : type_(Type::Object), object_(std::make_shared<json::Object>(std::move(o))) {}

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::Null; }
    bool is_bool() const { return type_ == Type::Bool; }
    // As Python's type(x) is int: a bool is not an int.
    bool is_int() const { return type_ == Type::Int; }
    bool is_float() const { return type_ == Type::Float; }
    bool is_string() const { return type_ == Type::String; }
    bool is_array() const { return type_ == Type::Array; }
    bool is_object() const { return type_ == Type::Object; }

    // Each accessor throws FormatError for a value of another type.
    bool as_bool() const;
    std::int64_t as_int() const;
    double as_float() const;
    const std::string &as_string() const;
    const json::Array &as_array() const;
    json::Array &as_array();
    const json::Object &as_object() const;
    json::Object &as_object();

    // For an object: the value of a key, or nullptr.
    const Value *find(std::string_view key) const;
    Value *find(std::string_view key);
    // For an object: set a key, replacing its value where it is if it exists (as Python's d[key] = value).
    void set(std::string_view key, Value value);
    // For an object: remove a key if it exists.
    void erase(std::string_view key);
    bool contains(std::string_view key) const { return find(key) != nullptr; }

private:
    Type type_;
    std::int64_t int_ = 0;
    double float_ = 0;
    std::string string_;
    // A copy shares nested containers. A write through as_array() or as_object() first makes them its own.
    std::shared_ptr<json::Array> array_;
    std::shared_ptr<json::Object> object_;
};

// Python's ==, as the launcher uses it on states: numbers compare by exact value (1 == 1.0), a bool equals only a
// bool, arrays element by element, objects as sets of keys with equal values.
bool equal(const Value &a, const Value &b);

// json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False). Throws FormatError for a NaN or an
// infinity, and for an object with a repeated key.
std::string dumps(const Value &value);
// dumps(value) + "\n": live_movie.py canonical_json.
std::string canonical(const Value &value);

// json.loads of a file's text, as route.py read_json gives it: strict UTF-8, and a BOM is refused. Throws
// FormatError for anything Python refuses. With reject_duplicates, a repeated key is refused, as read_json does; the
// first repeat of the innermost object is the one named, as in Python.
Value parse(std::string_view text, bool reject_duplicates = true);
// json.loads(bytes), as journal_row calls it: a UTF-8 BOM is dropped, the 3-byte forms of surrogates pass
// ("surrogatepass"), and a repeated key keeps its last value. Python also detects UTF-16 and UTF-32 by their zero
// bytes; this reader refuses them. A journal line in those forms is refused by both, with other texts.
Value parse_bytes(std::string_view data);

// repr(float). Throws FormatError for a NaN or an infinity.
std::string float_repr(double value);

// float(text) for a text of JSON's number form (-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][-+]?[0-9]+)?), correctly
// rounded to nearest with ties to even, for any length of digits and any exponent, as Python's float() is. It
// does not use the C library or the C locale. Returns false, and sets nothing, for a text of any other form.
//
// The session files hold only texts that Python's repr or float_repr wrote, and those read back to the same
// bits. The parser is exact for every input of the form above anyway, so a file that a person edited reads as
// Python reads it. Nothing is guessed: each result is the double nearest to the decimal value.
bool parse_float(std::string_view text, double &out);

}  // namespace json
}  // namespace launcher
