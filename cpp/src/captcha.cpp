// captcha.cpp — port of patcher/utils/captcha.py
#include "captcha.hpp"

#include <cstdio>
#include <random>
#include <string>

#include "console.hpp"
#include "constants.hpp"
#include "prompts.hpp"

namespace patcher {

static std::mt19937& rng() {
    static std::mt19937 engine(std::random_device{}());
    return engine;
}

// (question, expected answer) — addition of two two-digit numbers.
static std::pair<std::string, std::string> generate_math_captcha() {
    std::uniform_int_distribution<int> dist(10, 99);
    int a = dist(rng());
    int b = dist(rng());
    return {std::to_string(a) + " + " + std::to_string(b) + " = ?", std::to_string(a + b)};
}

static std::string strip_ws(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

bool confirm_with_captcha(const std::string& message) {
    warn("Warning: this file appears to be already patched.");
    warn("Re-patching is most likely unnecessary and may cause issues.");
    warn("If you are sure, solve the CAPTCHA below to proceed.");
    hint("Leave the answer empty and press Enter to return to the main menu.");

    while (true) {
        auto qa = generate_math_captcha();
        std::printf("  [?] %s\n", message.c_str());
        std::string prompt = "        " + qa.first + " (" + color("answer", COLOR_CYAN) + "): ";
        std::string raw = strip_ws(read_console_line(prompt));
        if (raw.empty()) return false;
        if (raw == qa.second) return true;
        warn("Incorrect answer. Try again with a new CAPTCHA.");
    }
}

}  // namespace patcher
