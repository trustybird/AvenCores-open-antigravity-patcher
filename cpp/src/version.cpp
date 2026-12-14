// version.cpp — minimal packaging.version.Version stand-in
#include "version.hpp"

#include <algorithm>
#include <cctype>

namespace patcher {

ParsedVersion parse_version(const std::string& in) {
    ParsedVersion v;
    std::string s = in;
    // Trim surrounding whitespace.
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    s = s.substr(a, b - a);
    if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(s.begin());
    if (s.empty() || !std::isdigit((unsigned char)s[0])) return v;  // invalid

    std::size_t i = 0;
    while (i < s.size()) {
        if (!std::isdigit((unsigned char)s[i])) break;
        int num = 0;
        while (i < s.size() && std::isdigit((unsigned char)s[i])) {
            num = num * 10 + (s[i] - '0');
            ++i;
        }
        v.release.push_back(num);
        if (i < s.size() && s[i] == '.') {
            ++i;
            continue;
        }
        break;  // a non-dot separator ends the release segment (pre/post/dev/+)
    }
    if (v.release.empty()) return v;
    v.valid = true;
    return v;
}

int version_compare(const ParsedVersion& a, const ParsedVersion& b) {
    std::size_t n = std::max(a.release.size(), b.release.size());
    for (std::size_t i = 0; i < n; ++i) {
        int av = i < a.release.size() ? a.release[i] : 0;
        int bv = i < b.release.size() ? b.release[i] : 0;
        if (av < bv) return -1;
        if (av > bv) return 1;
    }
    return 0;
}

}  // namespace patcher
