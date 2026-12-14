// update.cpp — port of patcher/utils/update.py
#include "update.hpp"

#include <cstdio>
#include <vector>

#include "console.hpp"
#include "constants.hpp"
#include "json.hpp"
#include "platform.hpp"
#include "prompts.hpp"

namespace patcher {

static const std::string GITHUB_REPO = "AvenCores/open-antigravity-patcher";
static const std::string RELEASES_URL = "https://github.com/" + GITHUB_REPO + "/releases";
static const std::string ISSUES_URL = "https://github.com/" + GITHUB_REPO + "/issues";
static const std::string API_URL = "https://api.github.com/repos/" + GITHUB_REPO + "/releases/latest";
static const std::string GOIDA_VPN_URL = "https://github.com/AvenCores/goida-vpn-configs";

// LAST_UPDATE_RESULT: NONE | NETWORK_ERROR | UPDATE_AVAILABLE | UP_TO_DATE
namespace {
enum class Result { None, NetworkError, UpdateAvailable, UpToDate };
Result g_result = Result::None;
std::string g_tag;
std::string g_url;
}  // namespace

static std::vector<int> parse_version(const std::string& ver) {
    std::string v = ver;
    std::size_t a = 0;
    while (a < v.size() && (v[a] == ' ' || v[a] == '\t')) ++a;
    std::size_t b = v.size();
    while (b > a && (v[b - 1] == ' ' || v[b - 1] == '\t')) --b;
    v = v.substr(a, b - a);
    while (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(v.begin());
    std::vector<int> parts;
    std::size_t i = 0;
    while (i < v.size()) {
        std::size_t dot = v.find('.', i);
        std::string seg = v.substr(i, dot == std::string::npos ? std::string::npos : dot - i);
        try {
            std::size_t consumed = 0;
            int val = std::stoi(seg, &consumed);
            if (consumed != seg.size()) break;  // non-int segment stops parsing
            parts.push_back(val);
        } catch (...) {
            break;
        }
        if (dot == std::string::npos) break;
        i = dot + 1;
    }
    return parts;
}

static bool version_greater(const std::vector<int>& a, const std::vector<int>& b) {
    // Tuple comparison like Python (shorter tuple is smaller when equal prefix).
    std::size_t n = std::max(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        int av = i < a.size() ? a[i] : 0;
        int bv = i < b.size() ? b[i] : 0;
        // Python tuple compare: (1,2) < (1,2,0) is True. Emulate by length tiebreak.
        if (av != bv) return av > bv;
    }
    return a.size() > b.size();
}

// (tag, html_url); returns false on any failure.
static bool fetch_latest_release(int timeout, std::string& tag, std::string& html_url) {
    std::vector<std::string> headers = {
        "Accept: application/vnd.github.v3+json",
        "User-Agent: OpenAGPatcher/" + VERSION,
    };
    std::string body;
    if (!http_get(API_URL, headers, body, timeout)) return false;
    try {
        JsonValue data = json_parse(body);
        tag = data.get_string("tag_name");
        html_url = data.get_string("html_url");
        return true;
    } catch (...) {
        return false;
    }
}

static void print_network_error_warning() {
    warn("Could not check for updates (network error).");
    std::string vpn_link = link(GOIDA_VPN_URL, "goida-vpn-configs", COLOR_CYAN, COLOR_UNDERLINE);
    hint("Recommendation: Turn on VPN to connect to GitHub and check for updates.");
    hint("Free VPN configs: " + vpn_link +
         " (auto-updated V2Ray/VLESS/Hysteria configs by AvenCores)");
}

static void print_network_error_banner() {
    std::string vpn_link = link(GOIDA_VPN_URL, "goida-vpn-configs", COLOR_CYAN, COLOR_UNDERLINE);
    std::printf("  %s\n", frame_border("\xe2\x95\x94", "\xe2\x95\x90", "\xe2\x95\x97", COLOR_YELLOW).c_str());
    std::printf("  %s\n", frame_row(color("WARNING: Update check failed (network error)", COLOR_YELLOW, COLOR_BOLD), "", COLOR_YELLOW).c_str());
    std::printf("  %s\n", frame_row(color("Turn on VPN to check for updates on GitHub", COLOR_CYAN, COLOR_BOLD), "", COLOR_YELLOW).c_str());
    std::printf("  %s\n", frame_row(color("Free VPN configs: " + vpn_link, COLOR_CYAN), "", COLOR_YELLOW).c_str());
    std::printf("  %s\n", frame_border("\xe2\x95\x9a", "\xe2\x95\x90", "\xe2\x95\x9d", COLOR_YELLOW).c_str());
    std::printf("\n");
}

void print_update_status_notice() {
    if (g_result == Result::NetworkError) {
        print_network_error_banner();
    } else if (g_result == Result::UpdateAvailable) {
        info("New version available: " + color(g_tag, COLOR_GREEN, COLOR_BOLD) + " (current: " +
             color(VERSION, COLOR_YELLOW) + ")");
        hint("Download: " + color(g_url, COLOR_CYAN));
        std::printf("\n");
    } else if (g_result == Result::UpToDate) {
        ok("Patcher is up to date (v" + VERSION + ")");
        std::printf("\n");
    }
}

bool check_for_updates(bool silent, int timeout) {
    std::string tag, url;
    if (!fetch_latest_release(timeout, tag, url) || tag.empty()) {
        // Python treats a failed fetch as network_error (tag is None).
        g_result = Result::NetworkError;
        if (!silent) print_network_error_warning();
        return false;
    }
    std::vector<int> current = parse_version(VERSION);
    std::vector<int> latest = parse_version(tag);
    if (version_greater(latest, current)) {
        g_result = Result::UpdateAvailable;
        g_tag = tag;
        g_url = url;
        if (!silent) {
            info("New version available: " + color(tag, COLOR_GREEN, COLOR_BOLD) + " (current: " +
                 color(VERSION, COLOR_YELLOW) + ")");
            hint("Download: " + color(url, COLOR_CYAN));
        }
        return true;
    }
    g_result = Result::UpToDate;
    if (!silent) ok("Already up to date (v" + VERSION + ")");
    return false;
}

void open_releases_page() {
    open_url(RELEASES_URL);
    ok("Opening: " + color(RELEASES_URL, COLOR_CYAN));
}

void open_issues_page() {
    open_url(ISSUES_URL);
    ok("Opening: " + color(ISSUES_URL, COLOR_CYAN));
}

void handle_patch_failure() {
    std::printf("\n");
    info("Checking for patcher updates...");
    bool has_update = check_for_updates(true);

    if (has_update && g_result == Result::UpdateAvailable) {
        info("An update for Open Antigravity Patcher is available: " +
             color(g_tag, COLOR_GREEN, COLOR_BOLD) + " (current: " + color(VERSION, COLOR_YELLOW) + ")");
        hint("Download: " + color(g_url, COLOR_CYAN));
        if (confirmed("A patcher update is available. Would you like to open the releases page to install it?")) {
            std::string target = g_url.empty() ? RELEASES_URL : g_url;
            open_url(target);
            ok("Opening: " + color(target, COLOR_CYAN));
        }
    } else {
        if (g_result == Result::UpToDate)
            ok("You are using the latest version of Open Antigravity Patcher (v" + VERSION + ").");
        hint("Issue tracker: " + color(ISSUES_URL, COLOR_CYAN));
        if (confirmed("Would you like to open GitHub to create an issue?")) {
            open_url(ISSUES_URL);
            ok("Opening: " + color(ISSUES_URL, COLOR_CYAN));
        }
    }
}

}  // namespace patcher
