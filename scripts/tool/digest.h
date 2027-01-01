// SHA-256, as 64 lowercase digits
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

std::string sha256(std::string_view data);
std::string sha256_of_file(const std::filesystem::path &path);

// The same for data that comes in parts
class Digest {
public:
    void add(std::string_view data);
    void add_file(const std::filesystem::path &path);
    std::string finish();

private:
    void mix();

    std::array<uint32_t, 8> state = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::array<uint8_t, 64> block;
    size_t used = 0;
    uint64_t length = 0;
};
