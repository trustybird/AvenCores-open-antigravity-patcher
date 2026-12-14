// vscode.cpp — port of patcher/vscode/discovery.py + patcher/vscode/patcher.py
#include "vscode.hpp"

#include <algorithm>
#include <cstdio>
#include <regex>
#include <vector>

#include "agy.hpp"
#include "console.hpp"
#include "constants.hpp"
#include "fileutil.hpp"
#include "platform.hpp"
#include "prompts.hpp"
#include "update.hpp"

namespace patcher {
namespace vscode {

static const std::string BAK_EXT = ".vscodebak";

static const std::string PART1_ANCHOR =
    "outputChannel.appendLine('[INSTALL] Checking Antigravity releases...');";

static const std::regex PART1_ANCHOR_RE(
    R"re((outputChannel\s*\.\s*appendLine\s*\(\s*(['"])\[INSTALL\]\s*Checking Antigravity releases[^'"]*\2\s*\)\s*;?))re");

static const std::string PART1_INJECT =
    "{const __primary=options.targetPathOverride||getInstalledTargetPath();"
    "const __candidates=[__primary,"
    "(0,path_1.join)((0,path_1.dirname)(__primary),'antigravity'+((0,path_1.extname)(__primary)||''))];"
    "for(const __p of __candidates){if(__p&&await pathExists(__p)){"
    "outputChannel.appendLine('[INSTALL] Existing binary found at '+__p+'. "
    "Skipping version check and re-download.');return __p;}}}";

static const std::regex PART2_RE(
    R"re(const\s+isChannelChanged\s*=\s*manifestFetched\s*&&\s*lastInstalledUrl\s*!==\s*releaseBaseUrl\s*;)re");
static const std::regex PART2_DONE_RE(R"re(const\s+isChannelChanged\s*=\s*false\s*;)re");
static const std::string PART2_REPLACEMENT = "const isChannelChanged = false;";

bool is_already_patched(const std::string& content) {
    return content.find(PART1_INJECT) != std::string::npos &&
           content.find("const isChannelChanged = false;") != std::string::npos;
}

// (new_content, status). status: "applied" | "already" | "not-found".
static std::pair<std::string, std::string> apply_part1(const std::string& content) {
    if (content.find(PART1_INJECT) != std::string::npos) return {content, "already"};
    std::smatch m;
    if (std::regex_search(content, m, PART1_ANCHOR_RE)) {
        std::size_t insert_at = static_cast<std::size_t>(m.position(1) + m.length(1));
        std::string nc = content.substr(0, insert_at) + PART1_INJECT + content.substr(insert_at);
        return {nc, "applied"};
    }
    std::size_t idx = content.find(PART1_ANCHOR);
    if (idx == std::string::npos) return {content, "not-found"};
    std::size_t insert_at = idx + PART1_ANCHOR.size();
    std::string nc = content.substr(0, insert_at) + PART1_INJECT + content.substr(insert_at);
    return {nc, "applied"};
}

static std::string regex_replace_count(const std::string& content, const std::regex& re,
                                       const std::string& repl, int& n) {
    n = 0;
    for (auto it = std::sregex_iterator(content.begin(), content.end(), re);
         it != std::sregex_iterator(); ++it)
        ++n;
    return std::regex_replace(content, re, repl);
}

static std::pair<std::string, std::string> apply_part2(const std::string& content) {
    if (std::regex_search(content, PART2_DONE_RE)) {
        int n = 0;
        std::string nc = regex_replace_count(content, PART2_RE, PART2_REPLACEMENT, n);
        if (n) return {nc, "applied"};
        return {content, "already"};
    }
    int n = 0;
    std::string nc = regex_replace_count(content, PART2_RE, PART2_REPLACEMENT, n);
    if (!n) return {content, "not-found"};
    return {nc, "applied"};
}

static void make_backup(const std::string& path) {
    std::string bak = path + BAK_EXT;
    if (path_exists(bak)) {
        if (files_equal(path, bak)) return;
        info("Backup is stale (extension updated) \xe2\x80\x94 refreshing " + path_basename(path) + BAK_EXT);
    } else {
        info("Creating backup -> " + path_basename(path) + BAK_EXT);
    }
    if (!copy2(path, bak)) throw std::runtime_error("Backup copy failed");
    fix_posix_permissions(bak);
    ok("Backup: " + path_basename(bak) + " (" + format_bytes(file_size(bak)) + ")");
}

static std::string hash_short(const std::string& h) {
    if (h.size() >= 64) return h.substr(0, 8) + "..." + h.substr(56);
    return "n/a";
}

static std::string part_detail(const std::string& which, const std::string& status) {
    if (which == "1") {
        if (status == "applied") return "injected skip-download guard";
        if (status == "already") return "already patched";
        return "pattern not found";
    }
    if (status == "applied") return "isChannelChanged -> false";
    if (status == "already") return "already patched";
    return "pattern not found";
}

bool do_patch_vscode(const std::string& extension_js_path) {
    if (extension_js_path.empty() || !path_isfile(extension_js_path)) {
        err("Antigravity VS Code extension.js not found.");
        hint("Install the 'Google Antigravity' extension in VS Code and run it once.");
        return false;
    }

    const std::string& path = extension_js_path;
    info("Target: " + color(path, COLOR_CYAN));
    hint("Size: " + color(format_bytes(file_size(path)), COLOR_CYAN));
    std::printf("\n");

    std::string content;
    if (!read_file(path, content)) {
        err("Read error");
        handle_patch_failure();
        return false;
    }

    bool already = is_already_patched(content);

    auto [c1, s1] = apply_part1(content);
    auto [new_content, s2] = apply_part2(c1);

    bool all_not_found = (s1 == "not-found") && (s2 == "not-found");
    if (all_not_found) {
        err("Patch patterns not found in extension.js (unsupported extension version?).");
        handle_patch_failure();
        return false;
    }

    bool all_already_or_nf = (s1 == "already" || s1 == "not-found") && (s2 == "already" || s2 == "not-found");
    if (all_already_or_nf && already) {
        hint("extension.js already patched (both parts).");
        if (!confirmed("Apply patch anyway?")) return true;
        std::string bak = path + BAK_EXT;
        if (path_isfile(bak)) {
            std::string bak_content;
            if (read_file(bak, bak_content)) new_content = bak_content;
            else
                warn("Could not read backup for re-patch");
        }
        auto r1 = apply_part1(new_content);
        s1 = r1.second;
        auto r2 = apply_part2(r1.first);
        new_content = r2.first;
        s2 = r2.second;
    }

    bool changed = new_content != content;
    if (changed) {
        try {
            make_backup(path);
        } catch (const std::exception& e) {
            err(std::string("Backup error: ") + e.what());
            hint("Close VS Code windows and retry. If installed as root, re-run with sudo.");
            handle_patch_failure();
            return false;
        }
        if (!write_file(path, new_content)) {
            err("Write error (file locked?)");
            hint("Close VS Code windows and retry.");
            handle_patch_failure();
            return false;
        }
    }

    int applied_parts = 0;
    for (const std::string& s : {s1, s2})
        if (s == "applied" || s == "already") ++applied_parts;
    std::printf("\n");
    step("Patch Antigravity VS Code extension", (changed || already) ? 1 : 0,
         std::to_string(applied_parts) + "/2 part(s)");
    std::printf("\n");

    std::vector<std::pair<std::string, std::string>> rows = {
        {"Target", path_basename(path_dirname(path))},
        {"File", path_basename(path)},
        {"Part 1", part_detail("1", s1)},
        {"Part 2", part_detail("2", s2)},
    };
    std::string hb = file_hash(path);
    rows.push_back({"Hash", hash_short(hb)});
    print_panel((changed || already) ? "PATCH COMPLETE" : "PATCH SKIPPED", rows);
    if (changed)
        hint("Reload VS Code window (Developer: Reload Window) for the change to take effect.");
    return true;
}

void do_restore_vscode(const std::string& extension_js_path) {
    if (extension_js_path.empty() || !path_isfile(extension_js_path)) {
        err("Antigravity VS Code extension.js not found.");
        return;
    }
    const std::string& path = extension_js_path;
    std::string bak = path + BAK_EXT;
    if (!path_exists(bak)) {
        warn("No backup for " + path_basename(path) + " (nothing to restore).");
        return;
    }
    std::string content;
    if (!read_file(path, content)) {
        err("Read error");
        return;
    }
    if (!is_already_patched(content)) {
        warn("extension.js is not patched \xe2\x80\x94 skipping restore (backup may be a different build).");
        if (!confirmed("Restore from backup anyway?")) {
            hint("Restore cancelled.");
            return;
        }
    }
    if (!confirmed("Restore Antigravity VS Code extension.js from backup?")) {
        hint("Restore cancelled.");
        return;
    }

    std::string hash_before = file_hash(path);
    if (!copy2(bak, path)) {
        err("Restore error (file locked?)");
        hint("Close VS Code windows and retry.");
        return;
    }
    fix_posix_permissions(path);

    std::string hash_after = file_hash(path);
    std::printf("\n");
    std::vector<std::pair<std::string, std::string>> rows = {{"Target", path_basename(path)}};
    if (!hash_before.empty() && !hash_after.empty() && hash_before != hash_after) {
        rows.push_back({"Before", hash_short(hash_before)});
        rows.push_back({"After", hash_short(hash_after)});
    }
    print_panel("RESTORE COMPLETE", rows);
    hint("Reload VS Code window (Developer: Reload Window) for the change to take effect.");

    std::string gemini_bin = find_gemini_antigravity_binary();
    if (!gemini_bin.empty() && path_exists(gemini_bin + ".agybak")) {
        std::printf("\n");
        info("Found patched binary backup: " + color(gemini_bin, COLOR_CYAN));
        agy::do_restore_agy(gemini_bin);
    } else if (!gemini_bin.empty()) {
        hint("Binary " + path_basename(gemini_bin) + " in ~/.gemini/bin has no backup \xe2\x80\x94 nothing to restore.");
    }
}

// ----------------------------------------------------------------- discovery
static std::string user_home() {
    if (is_posix()) {
        std::string home = get_posix_invoking_user_home();
        if (!home.empty()) return home;
    }
    return expanduser("~");
}

static std::vector<std::string> extension_roots() {
    std::string home = user_home();
    std::vector<std::string> roots;
    std::string env = get_env("VSCODE_EXTENSIONS");
    if (!env.empty() && path_isdir(env)) roots.push_back(env);
    roots.push_back(path_join(home, ".vscode", "extensions"));
    roots.push_back(path_join(home, ".vscode-insiders", "extensions"));
    roots.push_back(path_join(home, ".vscode-oss", "extensions"));
    roots.push_back(path_join(home, ".vscode-server", "extensions"));
    roots.push_back(path_join(home, ".vscode-server-insiders", "extensions"));
    std::vector<std::string> out, seen;
    for (const auto& r : roots) {
        std::string key = path_normcase(path_abspath(r));
        if (std::find(seen.begin(), seen.end(), key) == seen.end() && path_isdir(r)) {
            seen.push_back(key);
            out.push_back(r);
        }
    }
    return out;
}

std::string find_extension_dir() {
    std::vector<std::string> dirs;
    for (const auto& root : extension_roots())
        for (const auto& g : glob(path_join(root, "google.google-antigravity-*")))
            if (path_isdir(g)) dirs.push_back(g);
    if (dirs.empty()) return "";
    std::sort(dirs.begin(), dirs.end(),
              [](const std::string& a, const std::string& b) { return path_mtime(a) > path_mtime(b); });
    return dirs[0];
}

std::string find_extension_js() {
    std::string ext_dir = find_extension_dir();
    if (ext_dir.empty()) return "";
    std::string js = path_join(ext_dir, "extension.js");
    return path_isfile(js) ? js : "";
}

std::string resolve_extension_path(const std::string& raw_path) {
    if (raw_path.empty()) return "";
    std::string cleaned = clean_path(raw_path);
    if (cleaned.empty()) return "";
    std::string resolved = path_abspath(expandvars(expanduser(cleaned)));

    if (path_isfile(resolved)) return resolved;

    if (path_isdir(resolved)) {
        std::string direct = path_join(resolved, "extension.js");
        if (path_isfile(direct)) return direct;
        std::vector<std::string> hits;
        for (const auto& g : glob(path_join(resolved, "google.google-antigravity-*", "extension.js")))
            if (path_isfile(g)) hits.push_back(g);
        if (!hits.empty()) {
            std::sort(hits.begin(), hits.end(),
                      [](const std::string& a, const std::string& b) { return path_mtime(a) > path_mtime(b); });
            return hits[0];
        }
    }
    return "";
}

std::string find_gemini_antigravity_binary() {
    std::string home = user_home();
    std::string ext = is_windows() ? ".exe" : "";
    for (const char* name : {"antigravity", "agy"}) {
        std::string p = path_join(home, ".gemini", "bin", std::string(name) + ext);
        if (path_isfile(p)) return p;
    }
    return "";
}

std::string describe_gemini_binary_path() {
    std::string name = is_windows() ? "antigravity.exe" : "antigravity";
    return path_join("~", ".gemini", "bin", name);
}

}  // namespace vscode
}  // namespace patcher
