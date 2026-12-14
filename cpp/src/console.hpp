// console.hpp — port of patcher/utils/console.py
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "constants.hpp"

namespace patcher {

extern bool USE_COLOR;

bool enable_ansi();
void setup_console();

// color(text, styles...) — wraps text in ANSI styles + reset when colour is on.
std::string color(const std::string& text, const std::string& s1 = "",
                  const std::string& s2 = "", const std::string& s3 = "");

// OSC 8 terminal hyperlink with optional styling.
std::string link(const std::string& url, const std::string& text = "",
                 const std::string& s1 = "", const std::string& s2 = "",
                 const std::string& s3 = "");

void clear_screen();

void print_banner();
void print_panel(const std::string& title,
                 const std::vector<std::pair<std::string, std::string>>& rows,
                 const std::string& accent = COLOR_GREEN);

// Marker helpers.
void info(const std::string& msg);
void hint(const std::string& msg);
void ok(const std::string& msg);
void warn(const std::string& msg);
void err(const std::string& msg);
void cancel(const std::string& msg);
void step(const std::string& name, int applied, const std::string& detail = "");
// `applied`: 1 = done (✓), 0 = failed (✗), -1 = skipped (•).

// Menu helpers.
void print_menu_section(const std::string& title);
void print_menu_row(const std::string& number, const std::string& label,
                    const std::string& hint_text = "",
                    const std::string& accent = COLOR_GREEN);
void print_menu_divider();
void print_menu_footer(const std::string& note = "");

// Frame helpers (also used by update.cpp for the network-error banner).
std::string frame_border(const std::string& left_ch, const std::string& fill_ch,
                         const std::string& right_ch, const std::string& accent = COLOR_CYAN);
std::string frame_row(const std::string& left, const std::string& right = "",
                      const std::string& accent = COLOR_CYAN);

int visible_len(const std::string& text);

}  // namespace patcher
