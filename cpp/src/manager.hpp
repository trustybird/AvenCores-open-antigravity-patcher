// manager.hpp — port of patcher/manager/discovery.py + patcher/manager/patcher.py
#pragma once

#include <string>

namespace patcher {
namespace manager {

// discovery
std::string find_manager_binary();
std::string resolve_manager_path(const std::string& raw_path);
std::string find_asar_relative_to_manager(const std::string& manager_path);
// Returns the version string, or "" if not found.
std::string read_package_json_from_asar(const std::string& asar_path);
std::string get_antigravity_version(const std::string& manager_path);

// patcher
bool is_already_patched(const std::string& path);  // get_status(path) == "patched"
void do_patch_manager(const std::string& path);
void do_restore_manager(const std::string& path);

// Validates each manager gate (synthesize -> patch -> detect). Returns failures.
int selftest();

}  // namespace manager
}  // namespace patcher
