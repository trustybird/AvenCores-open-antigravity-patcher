// agy.hpp — port of patcher/agy/discovery.py + patcher/agy/patcher.py
#pragma once

#include <string>

namespace patcher {
namespace agy {

// discovery
std::string find_agy_binary();
std::string resolve_agy_path(const std::string& raw_path);

// patcher
bool is_already_patched(const std::string& path);  // get_status(path) == "patched"
void do_patch_agy(const std::string& path);
void do_restore_agy(const std::string& path);

// Validates each CLI gate (synthesize -> patch -> detect). Returns failures.
int selftest();

}  // namespace agy
}  // namespace patcher
