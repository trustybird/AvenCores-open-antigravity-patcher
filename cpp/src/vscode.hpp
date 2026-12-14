// vscode.hpp — port of patcher/vscode/discovery.py + patcher/vscode/patcher.py
#pragma once

#include <string>

namespace patcher {
namespace vscode {

// discovery
std::string find_extension_dir();
std::string find_extension_js();
std::string resolve_extension_path(const std::string& raw_path);
std::string find_gemini_antigravity_binary();
std::string describe_gemini_binary_path();

// patcher
bool is_already_patched(const std::string& content);
bool do_patch_vscode(const std::string& extension_js_path);
void do_restore_vscode(const std::string& extension_js_path);

}  // namespace vscode
}  // namespace patcher
