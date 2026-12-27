// Fixed answers for the float text and the canonical JSON, from Python 3, so
// that a fault shows without the Python comparison (tests/compare_python.py).
#include "launcher/json.h"
#include "launcher/movie.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace json = launcher::json;

namespace {

int failures = 0;

void expect(const std::string &got, const std::string &want, const char *what) {
    if (got != want) {
        std::fprintf(stderr, "FAIL %s: got %s, want %s\n", what, got.c_str(), want.c_str());
        failures++;
    }
}

float f32_bits(std::uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

}  // namespace

int main() {
    struct {
        double value;
        const char *text;
    } floats[] = {
        {0.0, "0.0"},
        {-0.0, "-0.0"},
        {double(0.1f), "0.10000000149011612"},
        {double(-123.456f), "-123.45600128173828"},
        {double(1e-4f), "9.999999747378752e-05"},
        {double(1e-5f), "9.999999747378752e-06"},
        {1e15, "1000000000000000.0"},
        {1e16, "1e+16"},
        {double(3.4e38f), "3.3999999521443642e+38"},
        {double(f32_bits(1)), "1.401298464324817e-45"},
        {16777216.0, "16777216.0"},
        {1e-4, "0.0001"},
        {1e-5, "1e-05"},
        {123456789012345680.0, "1.2345678901234568e+17"},
        {5e-324, "5e-324"},
        {1.7976931348623157e308, "1.7976931348623157e+308"},
        {0.5, "0.5"},
        {-2.5e-7, "-2.5e-07"},
        {1e100, "1e+100"},
        {9999999999999998.0, "9999999999999998.0"},
    };
    for (const auto &f : floats) {
        expect(json::float_repr(f.value), f.text, f.text);
        double back = 0;
        if (!json::parse_float(f.text, back) || std::memcmp(&back, &f.value, 8) != 0) {
            std::fprintf(stderr, "FAIL read of %s\n", f.text);
            failures++;
        }
    }
    struct {
        const char *text;
        double value;
    } reads[] = {
        {"2.4703282292062327e-324", 0.0},       // below half of the smallest subnormal
        {"2.4703282292062328e-324", 5e-324},    // above it
        {"9007199254740993", 9007199254740992.0},  // halfway, to even
        {"9007199254740995", 9007199254740996.0},  // halfway, to even
        {"1e400", HUGE_VAL},
        {"-0", -0.0},
        {"1E5", 100000.0},
    };
    for (const auto &r : reads) {
        double back = 1;
        if (!json::parse_float(r.text, back) || std::memcmp(&back, &r.value, 8) != 0) {
            std::fprintf(stderr, "FAIL read of %s\n", r.text);
            failures++;
        }
    }
    for (const char *bad : {"", "-", "01", "1.", ".5", "1e", "+1", "1e+", " 1", "0x10", "NaN", "1.5e3x"}) {
        double back;
        if (json::parse_float(bad, back)) {
            std::fprintf(stderr, "FAIL accepted %s\n", bad);
            failures++;
        }
    }
    bool refused = false;
    try {
        json::float_repr(std::nan(""));
    } catch (const launcher::FormatError &) {
        refused = true;
    }
    if (!refused) failures++;

    // json.dumps({"b": [1, 2.0, None, True], "a": "é\U0001F600\x7f\"\\\n"}, sort_keys=True, separators=(",", ":"))
    json::Value v(json::Object{{"b", json::Array{1, 2.0, nullptr, true}}, {"a", "\xc3\xa9\xf0\x9f\x98\x80\x7f\"\\\n"}});
    expect(json::canonical(v), "{\"a\":\"\\u00e9\\ud83d\\ude00\\u007f\\\"\\\\\\n\",\"b\":[1,2.0,null,true]}\n",
           "canonical");
    expect(json::dumps(json::parse(" {\"x\" : [ -0, -0.0, 1e2, \"\\ud800\" ] } ")),
           "{\"x\":[0,-0.0,100.0,\"\\ud800\"]}", "parse");
    // Keys sort by code point: U+E000 before U+1F600, which UTF-16 order would reverse.
    expect(json::dumps(json::parse("{\"\\ud83d\\ude00\":1,\"\\ue000\":2,\"z\":3}")),
           "{\"z\":3,\"\\ue000\":2,\"\\ud83d\\ude00\":1}", "key order");

    // json::equal is Python's == on states: 1 == 1.0, but not 2^53 + 1 == 2^53, and a bool is not a number here.
    {
        auto check_equal = [](const char *a, const char *b, bool want) {
            if (json::equal(json::parse(a), json::parse(b)) != want) {
                std::fprintf(stderr, "FAIL equal(%s, %s)\n", a, b);
                failures++;
            }
        };
        check_equal("[1, -0.0, {\"a\": 2}]", "[1.0, 0, {\"a\": 2.0}]", true);
        check_equal("9007199254740993", "9007199254740992.0", false);
        check_equal("{\"a\": 1, \"b\": 2}", "{\"b\": 2, \"a\": 1}", true);
        check_equal("{\"a\": 1}", "{\"a\": 1, \"b\": 2}", false);
        check_equal("true", "1", false);
        check_equal("[1, 2]", "[1, 2, 3]", false);
        check_equal("NaN", "NaN", false);
    }

    // A missing key is a FormatError, not a null dereference (Python raises KeyError).
    {
        namespace movie = launcher::movie;
        auto refused = [](const char *what, auto &&call) {
            try {
                call();
            } catch (const launcher::FormatError &) {
                return;
            }
            std::fprintf(stderr, "FAIL %s was not refused\n", what);
            failures++;
        };
        json::Value empty(json::Object{});
        refused("check_version({})", [&] { movie::check_version(empty); });
        refused("check_seed_identity({})", [&] { movie::check_seed_identity(empty); });
        refused("check_payload({version: 3})", [&] { movie::check_payload(json::parse("{\"version\": 3}")); });
        refused("recovery_receipt({}, 1)", [&] { movie::recovery_receipt(empty, 1); });
        refused("check_state(null)", [&] { movie::check_state(json::Value()); });
        refused("check_version(null)", [&] { movie::check_version(json::Value()); });
    }

    // Nesting: 500 levels pass, 501 are refused (launcher/json.h).
    {
        std::string ok = std::string(500, '[') + std::string(500, ']');
        std::string deep = std::string(501, '[') + std::string(501, ']');
        expect(json::dumps(json::parse(ok)), ok, "500 levels");
        bool refused = false;
        try {
            json::parse(deep);
        } catch (const launcher::FormatError &) {
            refused = true;
        }
        if (!refused) {
            std::fprintf(stderr, "FAIL 501 levels were read\n");
            failures++;
        }
    }

    // A repeated key: the innermost complete object is named first, as read_json's hook does it.
    try {
        json::parse("{\"a\": 1, \"a\": 2, \"b\": {\"c\": 1, \"c\": 2}}");
        failures++;
    } catch (const launcher::FormatError &error) {
        expect(error.what(), "duplicate key c", "inner repeat first");
    }
    // json.loads(bytes): a BOM is dropped and an encoded surrogate passes.
    expect(json::dumps(json::parse_bytes("\xef\xbb\xbf[\"\xed\xa0\x80\"]")), "[\"\\ud800\"]", "bytes form");

    // The state as play builds it from the game's 28 bytes.
    unsigned char raw[28] = {12, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
    float x = 0.1f, y = -0.0f, z = 1e16f;
    std::memcpy(raw + 16, &x, 4);
    std::memcpy(raw + 20, &y, 4);
    std::memcpy(raw + 24, &z, 4);
    expect(json::dumps(launcher::movie::state_from_game(raw)),
           "{\"checkpoint_spawn\":5,\"cutscene\":1,\"frontend\":0,\"level\":12,"
           "\"player\":[0.10000000149011612,-0.0,1.0000000272564224e+16]}",
           "state");

    if (failures) return 1;
    std::puts("core: float texts, canonical JSON and the game state match Python's answers");
    return 0;
}
