// sha256.hpp — self-contained SHA-256 (replaces Python's hashlib.sha256)
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace patcher {

class Sha256 {
public:
    Sha256();
    void update(const void* data, std::size_t len);
    std::string hexdigest();  // finalizes; returns 64 lowercase hex chars

private:
    void transform(const std::uint8_t* chunk);
    std::uint32_t state_[8];
    std::uint8_t buffer_[64];
    std::uint64_t bitlen_;
    std::size_t buflen_;
};

}  // namespace patcher
