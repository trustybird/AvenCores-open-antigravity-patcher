// prompts.hpp — console input helpers (from cli.py) shared by patcher modules.
#pragma once

#include <string>

namespace patcher {

std::string read_console_line(const std::string& prompt);
std::string prompt_yn(const std::string& question);
bool confirmed(const std::string& question);  // true when the user answers yes
void pause(const std::string& prompt = "  Press Enter to return to menu...");

// Defined in cli.cpp (needs the discovery resolvers). Prints the download/
// manual-path options when a target is missing and returns a resolved path or
// "". target_type is one of "ide", "manager", "agy".
std::string offer_download_and_block(const std::string& software_name,
                                     const std::string& target_type);

}  // namespace patcher
