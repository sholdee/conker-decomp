// Python's float repr and a correctly rounded float() for the canonical JSON (launcher/json.h).
//
// The writer takes the shortest round-trip digits from std::to_chars (C++17), which picks, among the shortest texts
// that read back as the same double, the one nearest to it, as Python's repr does (David Gay's dtoa, mode 0). Python's
// layout differs from to_chars, so this file places the point and the exponent itself (Python/pystrtod.c,
// format_float_short with repr's rules).
//
// The reader cannot use std::from_chars, which the libc++ of llvm-mingw lacks for floating point, nor strtod, which
// depends on the C locale. It computes the nearest double with exact integer arithmetic: the decimal value D * 10^E
// becomes a quotient q of at least 62 bits and a sticky bit for the rest, and q is rounded once to the precision of
// the result's binade (round half to even), subnormals included.
#include "launcher/json.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace launcher {
namespace json {
namespace {

// An unsigned integer of any size, little-endian 32-bit limbs, no leading zero limbs.
struct Big {
    std::vector<std::uint32_t> limb;

    bool zero() const { return limb.empty(); }

    void trim() {
        while (!limb.empty() && limb.back() == 0) limb.pop_back();
    }

    void mul_add(std::uint32_t factor, std::uint32_t add) {
        std::uint64_t carry = add;
        for (auto &l : limb) {
            std::uint64_t v = std::uint64_t(l) * factor + carry;
            l = std::uint32_t(v);
            carry = v >> 32;
        }
        if (carry) limb.push_back(std::uint32_t(carry));
    }

    void shift_left(unsigned bits) {
        if (zero()) return;
        unsigned words = bits / 32, rest = bits % 32;
        if (rest) {
            std::uint32_t carry = 0;
            for (auto &l : limb) {
                std::uint32_t next = l >> (32 - rest);
                l = (l << rest) | carry;
                carry = next;
            }
            if (carry) limb.push_back(carry);
        }
        limb.insert(limb.begin(), words, 0);
    }

    void shift_right1() {
        for (std::size_t i = 0; i < limb.size(); i++) {
            limb[i] = (limb[i] >> 1) | (i + 1 < limb.size() ? limb[i + 1] << 31 : 0);
        }
        trim();
    }

    unsigned bits() const {
        if (zero()) return 0;
        unsigned n = unsigned(limb.size() - 1) * 32;
        for (std::uint32_t top = limb.back(); top; top >>= 1) n++;
        return n;
    }

    bool bit(unsigned i) const {
        return i / 32 < limb.size() && (limb[i / 32] >> (i % 32)) & 1;
    }

    // Any bit below position n.
    bool any_below(unsigned n) const {
        for (unsigned w = 0; w < n / 32 && w < limb.size(); w++) {
            if (limb[w]) return true;
        }
        return n % 32 && n / 32 < limb.size() && (limb[n / 32] & ((1u << (n % 32)) - 1));
    }

    // 64 bits starting at bit position `from`.
    std::uint64_t bits64(unsigned from) const {
        std::uint64_t v = 0;
        for (unsigned i = 0; i < 64; i++) {
            if (bit(from + i)) v |= std::uint64_t(1) << i;
        }
        return v;
    }

    static int compare(const Big &a, const Big &b) {
        if (a.limb.size() != b.limb.size()) return a.limb.size() < b.limb.size() ? -1 : 1;
        for (std::size_t i = a.limb.size(); i-- > 0;) {
            if (a.limb[i] != b.limb[i]) return a.limb[i] < b.limb[i] ? -1 : 1;
        }
        return 0;
    }

    // this -= b, with this >= b.
    void subtract(const Big &b) {
        std::int64_t borrow = 0;
        for (std::size_t i = 0; i < limb.size(); i++) {
            std::int64_t v = std::int64_t(limb[i]) - (i < b.limb.size() ? b.limb[i] : 0) - borrow;
            borrow = v < 0;
            limb[i] = std::uint32_t(v + (borrow << 32));
        }
        trim();
    }
};

void mul_pow10(Big &n, long e) {
    // 10^e = 5^e * 2^e. 5^13 is the largest power of 5 below 2^32.
    long left = e;
    for (; left >= 13; left -= 13) n.mul_add(1220703125u, 0);
    std::uint32_t p = 1;
    for (; left > 0; left--) p *= 5;
    n.mul_add(p, 0);
    n.shift_left(unsigned(e));
}

// The nearest double to q * 2^-k, where `sticky` says that the true value is a little above q * 2^-k.
double round_binary(std::uint64_t q, long k, bool sticky) {
    int len = 64;
    while (len > 0 && !(q >> (len - 1) & 1)) len--;
    long e = len - 1 - k;  // floor(log2(value))
    long p = std::max(e - 52, -1074L);  // the exponent of the result's last bit
    long drop = p + k;  // bits of q below that last bit
    if (drop <= 0) return std::ldexp(double(q), int(-k));  // q has at most 53 bits and no rest: exact
    if (drop > 64) return 0.0;  // below half of the smallest subnormal
    std::uint64_t mant = drop == 64 ? 0 : q >> drop;
    std::uint64_t rest = drop == 64 ? q : q & ((std::uint64_t(1) << drop) - 1);
    std::uint64_t half = std::uint64_t(1) << (drop - 1);
    if (rest > half || (rest == half && (sticky || (mant & 1)))) mant++;
    return std::ldexp(double(mant), int(p));  // an overflow gives infinity, as float() does
}

// The nearest double to digits * 10^e10. `digits` holds only '0'..'9'.
double decimal_value(std::string_view digits, long e10) {
    std::size_t start = digits.find_first_not_of('0');
    if (start == std::string_view::npos) return 0.0;
    digits.remove_prefix(start);
    while (digits.back() == '0') {
        digits.remove_suffix(1);
        e10++;
    }
    // A midpoint between two doubles has at most 767 significant digits. Past 800 digits, the rest only says that
    // the value is a little higher: keep 800 digits and add a final 1, which gives the same rounding.
    std::string kept;
    if (digits.size() > 800) {
        e10 += long(digits.size()) - 801;
        kept.assign(digits.substr(0, 800));
        kept += '1';
        digits = kept;
    }
    long magnitude = long(digits.size()) + e10;  // value < 10^magnitude, value >= 10^(magnitude-1)
    if (magnitude > 310) return HUGE_VAL;
    if (magnitude < -324) return 0.0;

    Big d;
    for (std::size_t i = 0; i < digits.size();) {
        std::size_t n = std::min<std::size_t>(9, digits.size() - i);
        std::uint32_t chunk = 0, scale = 1;
        for (std::size_t j = 0; j < n; j++) {
            chunk = chunk * 10 + std::uint32_t(digits[i + j] - '0');
            scale *= 10;
        }
        d.mul_add(scale, chunk);
        i += n;
    }
    if (e10 >= 0) {
        mul_pow10(d, e10);
        unsigned len = d.bits();
        if (len <= 64) return round_binary(d.bits64(0), 0, false);
        unsigned s = len - 64;
        return round_binary(d.bits64(s), -long(s), d.any_below(s));
    }
    Big m;
    m.limb.push_back(1);
    mul_pow10(m, -e10);
    // q = floor(d * 2^k / m) with 2^62 <= q < 2^64.
    long k = 63 - long(d.bits()) + long(m.bits());
    if (k >= 0) {
        d.shift_left(unsigned(k));
    } else {
        m.shift_left(unsigned(-k));
    }
    // Long division, one quotient bit at a time from bit 63 down.
    Big t = m;
    t.shift_left(63);
    std::uint64_t q = 0;
    for (int i = 63; i >= 0; i--) {
        if (Big::compare(d, t) >= 0) {
            d.subtract(t);
            q |= std::uint64_t(1) << i;
        }
        t.shift_right1();
    }
    return round_binary(q, k, !d.zero());
}

}  // namespace

std::string float_repr(double value) {
    if (!std::isfinite(value)) throw FormatError("Out of range float values are not JSON compliant");
    char buf[64];
    auto result = std::to_chars(buf, buf + sizeof buf, value, std::chars_format::scientific);
    std::string_view text(buf, std::size_t(result.ptr - buf));
    // The shortest form: "-d.ddde-05", "de+16", "0e+00".
    std::string out;
    if (text.front() == '-') {
        out += '-';
        text.remove_prefix(1);
    }
    std::size_t e_at = text.find('e');
    std::string digits;
    for (char c : text.substr(0, e_at)) {
        if (c != '.') digits += c;
    }
    int exponent = 0;
    std::from_chars(text.data() + e_at + 1 + (text[e_at + 1] == '+'), text.data() + text.size(), exponent);
    if (digits == "0") return out + "0.0";
    int n = int(digits.size());
    if (exponent < -4 || exponent >= 16) {
        out += digits[0];
        if (n > 1) {
            out += '.';
            out.append(digits, 1, std::string::npos);
        }
        char e[8];
        std::snprintf(e, sizeof e, "e%c%02d", exponent < 0 ? '-' : '+', exponent < 0 ? -exponent : exponent);
        return out + e;
    }
    if (exponent < 0) return out + "0." + std::string(std::size_t(-exponent - 1), '0') + digits;
    if (exponent + 1 < n) return out + digits.substr(0, std::size_t(exponent + 1)) + "." + digits.substr(std::size_t(exponent + 1));
    return out + digits + std::string(std::size_t(exponent + 1 - n), '0') + ".0";
}

bool parse_float(std::string_view text, double &out) {
    std::size_t i = 0, n = text.size();
    bool negative = i < n && text[i] == '-';
    if (negative) i++;
    auto digit = [&](std::size_t at) { return at < n && text[at] >= '0' && text[at] <= '9'; };
    if (!digit(i)) return false;
    std::string digits;
    if (text[i] == '0') {
        digits += '0';
        i++;
    } else {
        while (digit(i)) digits += text[i++];
    }
    long e10 = 0;
    if (i < n && text[i] == '.') {
        i++;
        if (!digit(i)) return false;
        while (digit(i)) {
            digits += text[i++];
            e10--;
        }
    }
    if (i < n && (text[i] == 'e' || text[i] == 'E')) {
        i++;
        bool minus = i < n && text[i] == '-';
        if (i < n && (text[i] == '-' || text[i] == '+')) i++;
        if (!digit(i)) return false;
        long long exp = 0;
        // Saturate: an exponent past a billion gives infinity or zero for any digit count that fits in memory.
        // (long is 32 bits on Windows, so the sum is long long and is capped before each multiplication.)
        while (digit(i)) exp = std::min(exp * 10 + (text[i++] - '0'), 1000000000LL);
        e10 = minus ? e10 - long(exp) : e10 + long(exp);
    }
    if (i != n) return false;
    double v = decimal_value(digits, e10);
    out = negative ? -v : v;
    return true;
}

}  // namespace json
}  // namespace launcher
