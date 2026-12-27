// SHA-1 and SHA-256 (FIPS 180-4) for the native launcher: the ROM check (SHA-1 of 64 MiB) and the digests of the
// session files (SHA-256). This is the port's own code, written from the standard. It has no third-party licence.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace launcher {

class Sha1 {
public:
    using Digest = std::array<std::uint8_t, 20>;
    Sha1();
    void update(const void *data, std::size_t size);
    void update(std::string_view text) { update(text.data(), text.size()); }
    // The digest of everything given so far. The object starts again empty afterwards.
    Digest digest();
    std::string hexdigest();

private:
    void block(const std::uint8_t *p);
    std::uint32_t h_[5];
    std::uint8_t buffer_[64];
    std::size_t used_;
    std::uint64_t length_;
};

class Sha256 {
public:
    using Digest = std::array<std::uint8_t, 32>;
    Sha256();
    void update(const void *data, std::size_t size);
    void update(std::string_view text) { update(text.data(), text.size()); }
    // The digest of everything given so far. The object starts again empty afterwards.
    Digest digest();
    std::string hexdigest();

private:
    void block(const std::uint8_t *p);
    std::uint32_t h_[8];
    std::uint8_t buffer_[64];
    std::size_t used_;
    std::uint64_t length_;
};

// Lowercase hexadecimal, as Python's hexdigest().
std::string hex(const std::uint8_t *data, std::size_t size);
std::string sha1_hex(std::string_view data);
std::string sha256_hex(std::string_view data);

}  // namespace launcher
