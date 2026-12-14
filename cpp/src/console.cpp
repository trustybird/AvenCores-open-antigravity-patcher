// console.cpp — port of patcher/utils/console.py
#include "console.hpp"

#include <cstdio>
#include <cstdlib>
#include <iostream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace patcher {

bool USE_COLOR = false;

// Layout constants shared by banner, menu dividers, and summary panels.
static const int BANNER_INNER_WIDTH = 47;
static const int MENU_WIDTH = BANNER_INNER_WIDTH + 2;

static const std::string BOX_H = "\xe2\x94\x80";   // ─ U+2500
static const std::string BOX_V = "\xe2\x95\x91";   // ║ U+2551

static std::string repeat(const std::string& unit, int n) {
    std::string out;
    if (n < 0) n = 0;
    out.reserve(unit.size() * n);
    for (int i = 0; i < n; ++i) out += unit;
    return out;
}

bool enable_ansi() {
#ifndef _WIN32
    return true;
#else
    HANDLE handle = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (!GetConsoleMode(handle, &mode)) return false;
    DWORD new_mode = mode | 0x0004;  // ENABLE_VIRTUAL_TERMINAL_PROCESSING
    if (new_mode == mode) return true;
    return SetConsoleMode(handle, new_mode) != 0;
#endif
}

void setup_console() {
#ifdef _WIN32
    SetConsoleOutputCP(65001);
    SetConsoleCP(65001);
#endif
    USE_COLOR = enable_ansi();
}

std::string color(const std::string& text, const std::string& s1, const std::string& s2,
                  const std::string& s3) {
    if (!USE_COLOR || (s1.empty() && s2.empty() && s3.empty())) return text;
    return s1 + s2 + s3 + text + COLOR_RESET;
}

std::string link(const std::string& url, const std::string& text, const std::string& s1,
                 const std::string& s2, const std::string& s3) {
    std::string label = text.empty() ? url : text;
    std::string styled = (!s1.empty() || !s2.empty() || !s3.empty()) ? color(label, s1, s2, s3)
                                                                     : label;
    if (!USE_COLOR) return label;
    return "\x1b]8;;" + url + "\x1b\\" + styled + "\x1b]8;;\x1b\\";
}

void clear_screen() {
#ifdef _WIN32
    int rc = std::system("cls");
#else
    int rc = std::system("clear");
#endif
    (void)rc;
}

// Visible length ignoring ANSI escapes, counting UTF-8 code points (to match
// Python's len() over str).
int visible_len(const std::string& text) {
    int count = 0;
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == 0x1b) {
            // ESC ] 8 ; ; ... (OSC 8), terminated by ESC \ or BEL.
            if (i + 1 < n && text[i + 1] == ']') {
                i += 2;
                while (i < n) {
                    unsigned char d = static_cast<unsigned char>(text[i]);
                    if (d == 0x07) {
                        ++i;
                        break;
                    }
                    if (d == 0x1b && i + 1 < n && text[i + 1] == '\\') {
                        i += 2;
                        break;
                    }
                    ++i;
                }
                continue;
            }
            // ESC [ ... <letter>  (CSI)
            if (i + 1 < n && text[i + 1] == '[') {
                i += 2;
                while (i < n) {
                    char d = text[i++];
                    if ((d >= 'a' && d <= 'z') || (d >= 'A' && d <= 'Z')) break;
                }
                continue;
            }
            ++i;
            continue;
        }
        // Count one code point: skip UTF-8 continuation bytes.
        ++i;
        while (i < n && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) ++i;
        ++count;
    }
    return count;
}

std::string frame_border(const std::string& left_ch, const std::string& fill_ch,
                         const std::string& right_ch, const std::string& accent) {
    return color(left_ch + repeat(fill_ch, BANNER_INNER_WIDTH) + right_ch, accent, COLOR_BOLD);
}

std::string frame_row(const std::string& left, const std::string& right,
                      const std::string& accent) {
    std::string left_str = "  " + left;
    int fill = BANNER_INNER_WIDTH - visible_len(left_str) - visible_len(right) - 1;
    if (fill < 1) fill = 1;
    std::string body = left_str + std::string(fill, ' ') + right + " ";
    int vis = visible_len(body);
    if (vis < BANNER_INNER_WIDTH) {
        body = left_str + std::string(fill + BANNER_INNER_WIDTH - vis, ' ') + right + " ";
    } else if (vis > BANNER_INNER_WIDTH) {
        while (visible_len(body) > BANNER_INNER_WIDTH && !body.empty()) body.pop_back();
    }
    std::string bar = color(BOX_V, accent, COLOR_BOLD);
    return bar + body + bar;
}

static std::string ljust_ascii(const std::string& s, int width) {
    int len = visible_len(s);
    if (len >= width) return s;
    return s + std::string(width - len, ' ');
}

void print_banner() {
    std::string title_left = color("Open AG Patcher", COLOR_BOLD);
    std::string title_right = color("v" + VERSION, COLOR_GREEN, COLOR_BOLD);

    int label_col = 12;
    std::string telegram = color(ljust_ascii("Telegram", label_col), COLOR_YELLOW) +
                           link("https://t.me/avencoresyt", "t.me/avencoresyt", COLOR_DIM, COLOR_UNDERLINE);
    std::string youtube = color(ljust_ascii("YouTube", label_col), COLOR_YELLOW) +
                          link("https://youtube.com/@avencores", "youtube.com/@avencores", COLOR_DIM, COLOR_UNDERLINE);

    std::printf("\n");
    std::printf("  %s\n", frame_border("\xe2\x95\x94", BOX_H, "\xe2\x95\x97").c_str());  // ╔ ╗
    std::printf("  %s\n", frame_row(title_left, title_right).c_str());
    std::printf("  %s\n", frame_row(color("Region bypass for Antigravity", COLOR_CYAN)).c_str());
    std::printf("  %s\n", frame_row(color("Clean \xe2\x80\xa2 No keys \xe2\x80\xa2 No telemetry", COLOR_GREEN)).c_str());
    std::printf("  %s\n", frame_border("\xe2\x95\x9f", BOX_H, "\xe2\x95\xa2").c_str());  // ╟ ╢
    std::printf("  %s\n", frame_row(telegram).c_str());
    std::printf("  %s\n", frame_row(youtube).c_str());
    std::printf("  %s\n", frame_border("\xe2\x95\x9a", BOX_H, "\xe2\x95\x9d").c_str());  // ╚ ╝
    std::printf("\n");
}

void print_panel(const std::string& title,
                 const std::vector<std::pair<std::string, std::string>>& rows,
                 const std::string& accent) {
    std::printf("\n");
    std::printf("  %s\n", frame_border("\xe2\x95\x94", BOX_H, "\xe2\x95\x97", accent).c_str());
    std::printf("  %s\n", frame_row(color(title, COLOR_BOLD), "", accent).c_str());
    std::printf("  %s\n", frame_border("\xe2\x95\x9f", BOX_H, "\xe2\x95\xa2", accent).c_str());
    for (const auto& kv : rows) {
        std::string val = kv.second;
        if (val.find("\x1b[") == std::string::npos) val = color(val, COLOR_CYAN);
        std::string label_text = color(kv.first + ":", COLOR_WHITE);
        std::printf("  %s\n", frame_row(label_text, val, accent).c_str());
    }
    std::printf("  %s\n", frame_border("\xe2\x95\x9a", BOX_H, "\xe2\x95\x9d", accent).c_str());
    std::printf("\n");
}

void info(const std::string& msg) { std::printf("  [*] %s\n", msg.c_str()); }
void hint(const std::string& msg) { std::printf("  %s\n", color("  [i] " + msg, COLOR_DIM).c_str()); }
void ok(const std::string& msg) { std::printf("  %s\n", color("  [+] " + msg, COLOR_GREEN, COLOR_BOLD).c_str()); }
void warn(const std::string& msg) { std::printf("  %s\n", color("  [!] " + msg, COLOR_YELLOW).c_str()); }
void err(const std::string& msg) { std::printf("  %s\n", color("  [!] " + msg, COLOR_RED).c_str()); }
void cancel(const std::string& msg) { std::printf("  %s\n", color("  [x] " + msg, COLOR_DIM).c_str()); }

void step(const std::string& name, int applied, const std::string& detail) {
    std::string marker;
    if (applied < 0)
        marker = color("\xe2\x80\xa2", COLOR_DIM);                 // •
    else if (applied)
        marker = color("\xe2\x9c\x93", COLOR_GREEN);               // ✓
    else
        marker = color("\xe2\x9c\x97", COLOR_RED);                 // ✗
    std::string line = "  " + marker + " " + name;
    if (!detail.empty()) line += color(" \xe2\x80\x94 " + detail, COLOR_DIM);  // —
    std::printf("%s\n", line.c_str());
}

void print_menu_section(const std::string& title) {
    std::string label = " " + title + " ";
    int visible = visible_len(label);
    int dash_count = MENU_WIDTH - visible - 1;
    if (dash_count < 1) dash_count = 1;
    std::string line = color(BOX_H, COLOR_GRAY) + color(label, COLOR_CYAN, COLOR_BOLD) +
                       color(repeat(BOX_H, dash_count), COLOR_GRAY);
    std::printf("  %s\n", line.c_str());
}

void print_menu_row(const std::string& number, const std::string& label,
                    const std::string& hint_text, const std::string& accent) {
    std::string num_part = number.empty() ? color("  ", COLOR_GRAY)
                                          : color("[" + number + "]", accent, COLOR_BOLD);
    std::string label_part = color(label, COLOR_WHITE);
    std::string left = "  " + num_part + "  " + label_part;
    if (hint_text.empty()) {
        std::printf("%s\n", left.c_str());
        return;
    }
    int gap = MENU_WIDTH + 2 - visible_len(left) - visible_len(hint_text);
    if (gap < 2) gap = 2;
    std::printf("%s%s%s\n", left.c_str(), std::string(gap, ' ').c_str(),
                color(hint_text, COLOR_DIM).c_str());
}

void print_menu_divider() {
    std::printf("  %s\n", color(repeat(BOX_H, MENU_WIDTH), COLOR_GRAY).c_str());
}

void print_menu_footer(const std::string& note) {
    std::printf("  %s\n", color(repeat(BOX_H, MENU_WIDTH), COLOR_GRAY).c_str());
    if (!note.empty()) std::printf("  %s\n", color(note, COLOR_DIM).c_str());
}

}  // namespace patcher
