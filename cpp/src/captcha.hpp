// captcha.hpp — port of patcher/utils/captcha.py
#pragma once

#include <string>

namespace patcher {

// Shows a warning and requires the user to solve a math CAPTCHA.
// Returns true if solved, false if cancelled (empty input).
bool confirm_with_captcha(const std::string& message);

}  // namespace patcher
