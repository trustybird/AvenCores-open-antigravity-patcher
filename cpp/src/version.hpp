// version.hpp — minimal stand-in for packaging.version.Version comparisons.
#pragma once

#include <string>
#include <vector>

namespace patcher {

struct ParsedVersion {
    bool valid = false;
    std::vector<int> release;
};

// Parses a dotted numeric version (optional leading v/V, trailing pre/post/dev
// or build metadata tolerated). valid=false mirrors packaging's InvalidVersion.
ParsedVersion parse_version(const std::string& s);

// -1 / 0 / 1 like a<=>b over the numeric release, zero-padded.
int version_compare(const ParsedVersion& a, const ParsedVersion& b);

}  // namespace patcher
