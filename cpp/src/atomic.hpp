// atomic.hpp — port of patcher/utils/atomic.py
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "bytepattern.hpp"

namespace patcher {

struct Patch {
    std::size_t off;
    const Gate* gate;
};

// Validates and applies patches in place (writes gate->fix at each offset).
// Throws std::runtime_error (ValueError equivalent) on bad parameters.
void apply_patches_to_data(std::string& bdata, const std::vector<Patch>& patches);

// Atomic file replacement on POSIX using a safe temp file. meta_source supplies
// owner/permissions (defaults to the target path). Throws std::runtime_error /
// std::system_error on failure. On Windows, falls back to temp-write + rename.
void atomic_replace_posix(const std::string& path, const std::string& data,
                          const std::string& meta_source = "");

}  // namespace patcher
