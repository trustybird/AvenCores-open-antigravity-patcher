// update.hpp — port of patcher/utils/update.py
#pragma once

#include <string>

namespace patcher {

// Checks GitHub releases. Returns true if a newer version is available.
bool check_for_updates(bool silent = true, int timeout = 5);

void print_update_status_notice();
void open_releases_page();
void open_issues_page();
void handle_patch_failure();

}  // namespace patcher
