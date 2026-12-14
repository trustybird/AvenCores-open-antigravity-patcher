// ide.hpp — port of patcher/ide/discovery.py + patcher/ide/patcher.py
#pragma once

#include <string>
#include <utility>

namespace patcher {
namespace ide {

enum class VersionStatus { OK, TOO_OLD, NOT_FOUND, PARSE_ERROR };

// discovery
std::string find_install_root();
std::string find_main_js(const std::string& root);
// (version_str, is_pkg_mgr). version_str empty if not detected.
std::pair<std::string, bool> get_ag_version(const std::string& main_js_path);
std::pair<VersionStatus, std::string> check_ag_version(const std::string& main_js_path);
std::string resolve_target_path(const std::string& raw_path);

// patcher
bool is_already_patched(const std::string& content);
void do_patch(const std::string& main_js_path);
void do_restore(const std::string& main_js_path);

}  // namespace ide
}  // namespace patcher
