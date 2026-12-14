// prompts.cpp — console input helpers (from cli.py)
#include "prompts.hpp"

#include <cstdio>
#include <iostream>

#include "console.hpp"
#include "constants.hpp"

namespace patcher {

static std::string rstrip_crlf(const std::string& s) {
    std::size_t end = s.size();
    while (end > 0 && (s[end - 1] == '\r' || s[end - 1] == '\n')) --end;
    return s.substr(0, end);
}

static std::string strip_ws(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

std::string read_console_line(const std::string& prompt) {
    std::fputs(prompt.c_str(), stdout);
    std::fflush(stdout);
    std::string line;
    if (!std::getline(std::cin, line)) return "";
    return rstrip_crlf(line);
}

std::string prompt_yn(const std::string& question) {
    std::string q = question;
    while (!q.empty() && std::isspace((unsigned char)q.back())) q.pop_back();
    std::string prompt = "  [?] " + q + " (" + color("y", COLOR_GREEN) + "/" +
                         color("n", COLOR_RED) + "): ";
    std::string ans = read_console_line(prompt);
    ans = strip_ws(ans);
    for (auto& c : ans) c = static_cast<char>(std::tolower((unsigned char)c));
    return ans;
}

bool confirmed(const std::string& question) {
    std::string a = prompt_yn(question);
    // y / yes / д / да (Cyrillic, UTF-8)
    return a == "y" || a == "yes" || a == "\xd0\xb4" || a == "\xd0\xb4\xd0\xb0";
}

void pause(const std::string& prompt) {
    std::fputs(color(prompt, COLOR_DIM).c_str(), stdout);
    std::fflush(stdout);
    std::string line;
    std::getline(std::cin, line);
    std::printf("\n");
}

}  // namespace patcher
