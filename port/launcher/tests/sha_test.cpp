// The hashes against the known answers of FIPS 180-4 (the NIST examples), and the same digests for any split of
// the input into update calls.
#include "launcher/sha.h"

#include <cstdio>
#include <string>

namespace {

int failures = 0;

void expect(const std::string &got, const char *want, const char *what) {
    if (got != want) {
        std::fprintf(stderr, "FAIL %s: got %s, want %s\n", what, got.c_str(), want);
        failures++;
    }
}

}  // namespace

int main() {
    using launcher::Sha1;
    using launcher::Sha256;
    const std::string two_blocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    const std::string four_blocks =
        "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    const std::string million(1000000, 'a');

    expect(launcher::sha1_hex(""), "da39a3ee5e6b4b0d3255bfef95601890afd80709", "sha1 empty");
    expect(launcher::sha1_hex("abc"), "a9993e364706816aba3e25717850c26c9cd0d89d", "sha1 abc");
    expect(launcher::sha1_hex(two_blocks), "84983e441c3bd26ebaae4aa1f95129e5e54670f1", "sha1 448 bits");
    expect(launcher::sha1_hex(four_blocks), "a49b2446a02c645bf419f995b67091253a04a259", "sha1 896 bits");
    expect(launcher::sha1_hex(million), "34aa973cd4c4daa4f61eeb2bdbad27316534016f", "sha1 million a");

    expect(launcher::sha256_hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
           "sha256 empty");
    expect(launcher::sha256_hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
           "sha256 abc");
    expect(launcher::sha256_hex(two_blocks), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
           "sha256 448 bits");
    expect(launcher::sha256_hex(four_blocks), "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1",
           "sha256 896 bits");
    expect(launcher::sha256_hex(million), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0",
           "sha256 million a");

    // Every split of the 896-bit message into two update calls, and a feed of one byte at a time, give the same
    // digest. The cut points cover a partly filled buffer and the padding that needs a second block (55 to 64).
    for (std::size_t cut = 0; cut <= four_blocks.size(); cut++) {
        Sha1 a;
        Sha256 b;
        a.update(four_blocks.substr(0, cut));
        a.update(four_blocks.substr(cut));
        b.update(four_blocks.substr(0, cut));
        b.update(four_blocks.substr(cut));
        expect(a.hexdigest(), "a49b2446a02c645bf419f995b67091253a04a259", "sha1 split");
        expect(b.hexdigest(), "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1", "sha256 split");
    }
    // An empty update, also from an empty view with a null pointer, changes nothing.
    Sha1 empty1;
    Sha256 empty256;
    empty1.update(std::string_view());
    empty1.update(nullptr, 0);
    empty256.update(std::string_view());
    empty256.update(nullptr, 0);
    empty256.update("abc");
    empty256.update(std::string_view());
    expect(empty1.hexdigest(), "da39a3ee5e6b4b0d3255bfef95601890afd80709", "sha1 empty updates");
    expect(empty256.hexdigest(), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
           "sha256 empty updates");

    Sha256 bytes;
    for (char c : million) bytes.update(&c, 1);
    expect(bytes.hexdigest(), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "sha256 bytewise");
    // A digest resets the object, so it can hash the next input.
    expect(bytes.hexdigest(), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 reset");

    if (failures) return 1;
    std::puts("sha: all known answers match");
    return 0;
}
