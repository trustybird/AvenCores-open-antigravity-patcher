// ide.cpp — port of patcher/ide/discovery.py + patcher/ide/patcher.py
#include "ide.hpp"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <regex>
#include <thread>
#include <vector>

#include "console.hpp"
#include "constants.hpp"
#include "captcha.hpp"
#include "fileutil.hpp"
#include "json.hpp"
#include "platform.hpp"
#include "prompts.hpp"
#include "update.hpp"
#include "version.hpp"

namespace fs = std::filesystem;

namespace patcher {
namespace ide {

// (resetIsTierGCPTos(),)this.<ident>.isGoogleInternal  ->  \1true
static const std::regex IDE_RE(
    R"((resetIsTierGCPTos\(\),)this\.[A-Za-z_$0-9]+\.isGoogleInternal)");
static const std::string IDE_DONE = "resetIsTierGCPTos(),true";

static const char* MAIN_JS_SUBPATHS[] = {
    "resources/app/out/main.js",
    "resources/app/main.js",
    "out/main.js",
    "main.js",
};

bool is_already_patched(const std::string& content) {
    return content.find(IDE_DONE) != std::string::npos && !std::regex_search(content, IDE_RE);
}

struct PatchResult {
    std::string name;
    bool applied;
    std::string detail;
};

// Returns new content; fills results. Mirrors apply_patches().
static std::string apply_patches(const std::string& content, std::vector<PatchResult>& results) {
    bool already = is_already_patched(content);
    std::size_t count = 0;
    for (auto it = std::sregex_iterator(content.begin(), content.end(), IDE_RE);
         it != std::sregex_iterator(); ++it)
        ++count;
    std::string new_content = std::regex_replace(content, IDE_RE, "$1true");
    bool applied = new_content != content;

    std::string detail;
    if (applied)
        detail = "replaced " + std::to_string(count) + " occurrences";
    else if (already)
        detail = "already patched";
    else
        detail = "pattern not found";

    results.push_back({"isGoogleInternal -> true (auth)", (applied || already), detail});
    return new_content;
}

// ------------------------------------------------------------ cache clearing
static std::vector<std::string> ide_cache_dirs() {
    std::string home = expanduser("~");
    std::vector<std::string> bases;
    if (is_windows()) {
        bases.push_back(expandvars("%USERPROFILE%\\scoop\\persist\\antigravity-ide\\data\\user-data"));
        bases.push_back(expandvars("%APPDATA%\\Antigravity IDE"));
    } else if (is_macos()) {
        bases.push_back(path_join(home, "Library/Application Support/Antigravity IDE"));
    } else {
        std::string cfg = get_env("XDG_CONFIG_HOME");
        if (cfg.empty()) cfg = path_join(home, ".config");
        bases.push_back(path_join(cfg, "Antigravity IDE"));
    }
    std::vector<std::string> dirs;
    for (const auto& base : bases) {
        dirs.push_back(path_join(base, "CachedData"));
        dirs.push_back(path_join(base, "Code Cache", "js"));
    }
    return dirs;
}

// -------------------------------------------------------------- version read
static std::string extract_plist_string(const std::string& content, const std::string& key) {
    std::string needle = "<key>" + key + "</key>";
    std::size_t k = content.find(needle);
    if (k == std::string::npos) return "";
    std::size_t s = content.find("<string>", k);
    if (s == std::string::npos) return "";
    s += 8;  // len("<string>")
    std::size_t e = content.find("</string>", s);
    if (e == std::string::npos) return "";
    std::string val = content.substr(s, e - s);
    // trim
    std::size_t a = 0, b = val.size();
    while (a < b && std::isspace((unsigned char)val[a])) ++a;
    while (b > a && std::isspace((unsigned char)val[b - 1])) --b;
    return val.substr(a, b - a);
}

static std::string read_package_json_version(const std::string& main_js_path) {
    std::string dir = path_dirname(main_js_path);
    std::vector<std::string> candidates = {
        path_normpath(path_join(dir, "..", "package.json")),
        path_normpath(path_join(dir, "package.json")),
    };
    for (const auto& pkg : candidates) {
        if (!path_exists(pkg)) continue;
        std::string data;
        if (!read_file(pkg, data)) continue;
        try {
            JsonValue j = json_parse(data);
            std::string ver = j.get_string("version");
            if (!ver.empty()) return ver;
        } catch (...) {
        }
    }
    return "";
}

std::pair<std::string, bool> get_ag_version(const std::string& main_js_path) {
    if (is_macos()) {
        std::string app_path;
        std::string p = path_dirname(main_js_path);
        while (!p.empty() && p != path_dirname(p)) {
            if (ends_with(p, ".app")) {
                app_path = p;
                break;
            }
            p = path_dirname(p);
        }
        if (!app_path.empty()) {
            std::string plist_path = path_join(app_path, "Contents", "Info.plist");
            if (path_exists(plist_path)) {
                std::string content;
                if (read_file(plist_path, content)) {
                    std::string ver = extract_plist_string(content, "CFBundleShortVersionString");
                    if (ver.empty()) ver = extract_plist_string(content, "CFBundleVersion");
                    if (!ver.empty()) return {ver, false};
                }
            }
        }
        std::string ver = read_package_json_version(main_js_path);
        return {ver, false};
    }

    if (is_posix()) {
        const char* pkg_names[] = {"antigravity-ide", "antigravity-ide-bin", "antigravity-ide-custom"};
        for (const char* pkg : pkg_names) {
            ExecResult r = run_capture({"dpkg-query", "-W", "-f=${Version}", pkg});
            if (r.ran && r.rc == 0) {
                std::string ver = r.out;
                while (!ver.empty() && std::isspace((unsigned char)ver.back())) ver.pop_back();
                if (!ver.empty()) return {ver, true};
            }
        }
        for (const char* pkg : pkg_names) {
            ExecResult r = run_capture({"rpm", "-q", "--queryformat", "%{VERSION}", pkg});
            if (r.ran && r.rc == 0) {
                std::string ver = r.out;
                while (!ver.empty() && std::isspace((unsigned char)ver.back())) ver.pop_back();
                if (!ver.empty()) return {ver, true};
            }
        }
        std::string ver = read_package_json_version(main_js_path);
        return {ver, false};
    }

    // Windows: registry DisplayVersion.
    for (int hive = 0; hive <= 1; ++hive) {
        std::string dv = reg_read_string(hive, AG_REGISTRY_SUBKEY, "DisplayVersion");
        if (!dv.empty()) {
            // strip surrounding spaces
            std::size_t a = 0, b = dv.size();
            while (a < b && std::isspace((unsigned char)dv[a])) ++a;
            while (b > a && std::isspace((unsigned char)dv[b - 1])) --b;
            dv = dv.substr(a, b - a);
            if (!dv.empty()) return {dv, true};
        }
    }
    return {"", false};
}

std::pair<VersionStatus, std::string> check_ag_version(const std::string& main_js_path) {
    auto [ver_str, is_pkg_mgr] = get_ag_version(main_js_path);
    if (ver_str.empty()) return {VersionStatus::NOT_FOUND, ""};

    ParsedVersion detected = parse_version(ver_str);
    if (!detected.valid) return {VersionStatus::PARSE_ERROR, ver_str};

    std::string min_ver_str = MIN_AG_VERSION;
    if (is_macos() && !is_pkg_mgr)
        min_ver_str = "1.107.0";
    else if (is_posix() && !is_macos() && !is_pkg_mgr)
        min_ver_str = "1.107.0";

    ParsedVersion minimum = parse_version(min_ver_str);
    VersionStatus status = version_compare(detected, minimum) >= 0 ? VersionStatus::OK : VersionStatus::TOO_OLD;
    return {status, ver_str};
}

// -------------------------------------------------------------- find main.js
std::string find_main_js(const std::string& root_in) {
    std::string root = root_in;
    if (is_macos() && ends_with_ci(root, ".app") && path_isdir(root)) {
        root = path_join(root, "Contents", "Resources", "app");
    }
    for (const char* sub : MAIN_JS_SUBPATHS) {
        std::string p = path_join(root, sub);
        if (path_exists(p)) return p;
    }
    return "";
}

// ------------------------------------------------------- portable candidates
static std::vector<std::string> find_portable_candidates() {
    std::vector<std::string> roots;
    std::string home = is_windows() ? expanduser("~") : get_posix_invoking_user_home();
    if (home.empty()) home = expanduser("~");

    if (!home.empty() && path_isdir(home)) {
        const char* subs[] = {"Downloads", "\xd0\x97\xd0\xb0\xd0\xb3\xd1\x80\xd1\x83\xd0\xb7\xd0\xba\xd0\xb8",
                              "downloads", "Desktop", "Documents", "Documents"};
        for (const char* sub : subs) {
            std::string p = path_join(home, sub);
            if (path_isdir(p)) roots.push_back(p);
        }
    }

    if (is_posix()) {
        std::string sudo_user = get_env("SUDO_USER");
        for (const char* ft : {"DOWNLOAD", "DESKTOP", "DOCUMENTS"}) {
            std::vector<std::string> cmd;
            if (!sudo_user.empty())
                cmd = {"sudo", "-u", sudo_user, "xdg-user-dir", ft};
            else
                cmd = {"xdg-user-dir", ft};
            ExecResult r = run_capture(cmd);
            if (r.ran && r.rc == 0) {
                std::string path = r.out;
                while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
                if (!path.empty() && path_isdir(path)) roots.push_back(path);
            }
        }
    }

    std::string cwd = getcwd_str();
    if (!cwd.empty() && path_isdir(cwd)) roots.push_back(cwd);

    if (is_windows()) {
        for (char letter = 'A'; letter <= 'Z'; ++letter) {
            if (letter == 'C') continue;
            std::string drive = std::string(1, letter) + ":\\";
            if (path_exists(drive)) roots.push_back(drive);
        }
    }

    if (!home.empty() && path_isdir(home)) roots.push_back(home);

    // de-dup preserving order
    std::vector<std::string> unique_roots, seen;
    for (const auto& r : roots) {
        std::string abs = path_abspath(r);
        if (std::find(seen.begin(), seen.end(), abs) == seen.end()) {
            seen.push_back(abs);
            unique_roots.push_back(abs);
        }
    }

    std::vector<std::string> candidates;
    int visited_dirs = 0;
    const int max_dirs = 1500;
    std::vector<std::string> prune_lower = {
        ".git", "node_modules", "appdata", "application data", "library",
        "system volume information", "$recycle.bin", "windows", "program files",
        "program files (x86)", "usr", "var", "sys", "proc", "dev", "dist", "build",
        "__pycache__", ".idea", ".vscode"};

    auto is_pruned = [&](const std::string& name) {
        if (!name.empty() && name[0] == '.') return true;
        std::string lo = to_lower(name);
        return std::find(prune_lower.begin(), prune_lower.end(), lo) != prune_lower.end();
    };

    for (const auto& root : unique_roots) {
        if (!path_isdir(root)) continue;
        // Manual bounded walk (depth from root, prune set, max_dirs cap).
        std::vector<std::string> stack = {root};
        while (!stack.empty()) {
            std::string dirpath = stack.back();
            stack.pop_back();
            if (++visited_dirs > max_dirs) return candidates;

            int depth = 0;
            if (dirpath != root) {
                std::string rel = fs::path(dirpath).lexically_relative(fs::path(root)).string();
                if (!rel.empty() && rel != ".") {
                    depth = 1;
                    for (char c : rel)
                        if (c == '/' || c == '\\') ++depth;
                }
            }

            bool is_match = to_lower(dirpath).find("antigravity") != std::string::npos || dirpath == root;
            if (is_match) {
                for (const char* sub : MAIN_JS_SUBPATHS) {
                    if (path_exists(path_join(dirpath, sub))) {
                        if (std::find(candidates.begin(), candidates.end(), dirpath) == candidates.end()) {
                            candidates.push_back(dirpath);
                            ok("Found portable Antigravity IDE at: " + dirpath);
                        }
                        break;
                    }
                }
            }

            if (depth >= 3) continue;  // do not descend deeper
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(fs::path(dirpath), ec)) {
                if (ec) break;
                if (!entry.is_directory(ec)) continue;
                std::string name = entry.path().filename().string();
                if (is_pruned(name)) continue;
                stack.push_back(entry.path().string());
            }
        }
    }
    return candidates;
}

// -------------------------------------------------------------- install root
std::string find_install_root() {
    std::vector<std::string> candidates;

    if (is_macos()) {
        const char* apps[] = {"/Applications/Antigravity IDE.app", nullptr};
        candidates.push_back(path_join("/Applications/Antigravity IDE.app", "Contents", "Resources", "app"));
        candidates.push_back(path_join(expanduser("~/Applications/Antigravity IDE.app"), "Contents", "Resources", "app"));
        candidates.push_back(path_join("/Applications/antigravity ide.app", "Contents", "Resources", "app"));
        candidates.push_back(path_join(expanduser("~/Applications/antigravity ide.app"), "Contents", "Resources", "app"));
        (void)apps;
    } else if (is_posix()) {
        candidates.push_back("/usr/share/antigravity-ide");
        candidates.push_back("/opt/Antigravity IDE");
        candidates.push_back("/opt/antigravity-ide");
        candidates.push_back("/opt/antigravity ide");
        candidates.push_back("/opt/Antigravity IDE/resources/app/out");
    }

    if (is_windows()) {
        std::string lad = get_env("LOCALAPPDATA");
        if (!lad.empty()) candidates.push_back(path_join(lad, "Programs", "Antigravity IDE"));
        std::string pf = get_env("PROGRAMFILES");
        if (!pf.empty()) candidates.push_back(path_join(pf, "Antigravity IDE"));
        std::string pfx = get_env("PROGRAMFILES(X86)");
        if (!pfx.empty()) candidates.push_back(path_join(pfx, "Antigravity IDE"));
        for (int hive = 0; hive <= 1; ++hive) {
            std::string loc = reg_read_string(hive, AG_REGISTRY_SUBKEY, "InstallLocation");
            if (!loc.empty()) {
                // strip spaces
                std::size_t a = 0, b = loc.size();
                while (a < b && std::isspace((unsigned char)loc[a])) ++a;
                while (b > a && std::isspace((unsigned char)loc[b - 1])) --b;
                loc = loc.substr(a, b - a);
                if (!loc.empty()) candidates.push_back(loc);
            }
        }
    }

    for (const auto& path : candidates) {
        for (const char* sub : MAIN_JS_SUBPATHS) {
            if (path_exists(path_join(path, sub))) return path;
        }
    }

    std::vector<std::string> portable = find_portable_candidates();
    if (!portable.empty()) return portable[0];
    return "";
}

std::string resolve_target_path(const std::string& raw_path) {
    if (raw_path.empty()) return "";
    std::string cleaned = clean_path(raw_path);
    if (cleaned.empty()) return "";
    std::string resolved = path_abspath(expandvars(expanduser(cleaned)));
    if (path_isdir(resolved)) {
        std::string found = find_main_js(resolved);
        return found.empty() ? resolved : found;
    }
    return resolved;
}

// ------------------------------------------------------------------- helpers
static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static std::string hash_short(const std::string& h) {
    if (h.size() >= 64) return h.substr(0, 8) + "..." + h.substr(56);
    return h;
}
static std::string now_hms() {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    return buf;
}

static void macos_prep(const std::string& main_js_path) {
    if (!is_macos()) return;
    std::string app_path = find_app_bundle(main_js_path);
    if (!app_path.empty()) {
        remove_macos_immutable_flags(app_path);
        remove_macos_quarantine(app_path);
    }
}

// (ok, has_warnings)
static std::pair<bool, bool> warn_about_unsafe_backup(const std::string& main_js_path) {
    std::string backup_path = main_js_path + ".bak";
    if (!path_exists(backup_path)) return {true, false};

    std::int64_t backup_size = file_size(backup_path);
    std::int64_t current_size = file_size(main_js_path);
    std::vector<std::string> warnings;

    if (backup_size <= 2048) {
        std::string backup_content;
        if (read_file(backup_path, backup_content)) {
            std::string trimmed = backup_content;
            std::size_t a = 0, b = trimmed.size();
            while (a < b && std::isspace((unsigned char)trimmed[a])) ++a;
            while (b > a && std::isspace((unsigned char)trimmed[b - 1])) --b;
            if (b - a <= 512)
                warnings.push_back("backup size is only " + format_bytes(backup_size) +
                                   " and it looks almost empty");
        } else {
            warn("Backup check error");
            return {false, false};
        }
    } else if (backup_size < 4096 || (current_size > 0 && backup_size < current_size / 10)) {
        warnings.push_back("backup is much smaller than expected (" + format_bytes(backup_size) +
                           " vs " + format_bytes(current_size) + ")");
    }

    if (warnings.empty()) return {true, false};
    for (const auto& w : warnings) warn("Backup warning: " + w);
    warn("Restoring this backup may break Antigravity IDE.");
    warn("Backup kept: " + path_basename(backup_path));
    return {true, true};
}

// ------------------------------------------------------------------- do_patch
void do_patch(const std::string& main_js_path) {
    if (main_js_path.empty() || !path_isfile(main_js_path)) {
        offer_download_and_block("Antigravity IDE", "ide");
        return;
    }

    auto [ver_status, ver_str] = check_ag_version(main_js_path);
    if (ver_status == VersionStatus::TOO_OLD) {
        err("Unsupported version: " + ver_str);
        err("Minimum required: " + MIN_AG_VERSION);
        hint("Please update Antigravity IDE and try again.");
        if (!confirmed("Proceed anyway?")) return;
    } else if (ver_status == VersionStatus::NOT_FOUND) {
        warn("Could not detect Antigravity IDE version (registry key not found).");
        if (!confirmed("Proceed without version check?")) return;
    } else if (ver_status == VersionStatus::PARSE_ERROR) {
        warn("Could not parse version string: " + ver_str);
        if (!confirmed("Proceed anyway?")) return;
    }

    std::string content;
    if (!read_file(main_js_path, content)) {
        err("Read error");
        return;
    }

    bool current_is_patched = is_already_patched(content);
    if (current_is_patched) {
        hint("File appears already patched.");
        if (!confirm_with_captcha("Apply main.js patches anyway?")) return;
    }

    std::string backup_path = main_js_path + ".bak";
    if (!path_exists(backup_path) && !current_is_patched) {
        info("Creating backup...");
        macos_prep(main_js_path);
        if (!copy2(main_js_path, backup_path)) {
            if (is_macos()) {
                warn("Permission denied, retrying after removing flags...");
                macos_prep(main_js_path);
                if (!copy2(main_js_path, backup_path)) {
                    err("Backup error");
                    return;
                }
            } else {
                err("Backup error");
                return;
            }
        }
        fix_posix_permissions(backup_path);
        ok("Backup: " + path_basename(backup_path) + " (" + format_bytes(file_size(backup_path)) + ")");
    } else if (path_exists(backup_path)) {
        hint("Backup already exists \xe2\x80\x94 skipping");
    } else if (current_is_patched) {
        warn("main.js is already patched \xe2\x80\x94 no backup needed");
    }

    std::string hash_before = file_hash(main_js_path);
    info("Applying patches...");
    std::printf("\n");

    std::vector<PatchResult> results;
    std::string new_content = apply_patches(content, results);

    int applied = 0;
    for (const auto& r : results) {
        if (r.applied) ++applied;
        step(r.name, r.applied ? 1 : 0, r.detail);
    }
    std::printf("\n");

    if (new_content == content && current_is_patched) {
        ok("File is already patched \xe2\x80\x94 no changes needed.");
        return;
    }
    if (applied == 0) {
        err("No patches applied.");
        handle_patch_failure();
        return;
    }

    bool write_success = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (write_file(main_js_path, new_content)) {
            fix_posix_permissions(main_js_path);
            write_success = true;
            break;
        }
        if (attempt == 0) {
            if (is_macos()) {
                warn("Permission denied, retrying after removing flags...");
                macos_prep(main_js_path);
                sleep_ms(500);
                continue;
            }
            warn("Permission denied (file locked).");
            if (confirmed("Would you like to automatically close running Antigravity processes and retry?")) {
                terminate_processes({"Antigravity", "Antigravity IDE", "antigravity", "antigravity-ide"});
                sleep_ms(1500);
                continue;
            }
        }
        err("Write error (Permission denied).");
        handle_patch_failure();
        return;
    }
    if (!write_success) {
        handle_patch_failure();
        return;
    }

    info("Clearing IDE compile caches...");
    for (const auto& c : ide_cache_dirs()) {
        std::error_code ec;
        if (path_isdir(c)) fs::remove_all(fs::path(c), ec);
    }

    std::string hash_after = file_hash(main_js_path);
    resign_macos_bundle(main_js_path);

    std::vector<std::pair<std::string, std::string>> rows;
    rows.push_back({"Target", path_basename(main_js_path)});
    rows.push_back({"Patches", std::to_string(applied) + "/" + std::to_string(results.size()) + " applied"});
    if (path_exists(backup_path))
        rows.push_back({"Backup", path_basename(backup_path) + " (" + format_bytes(file_size(backup_path)) + ")"});
    if (!hash_before.empty() && !hash_after.empty()) {
        rows.push_back({"Before", hash_short(hash_before)});
        rows.push_back({"After", hash_short(hash_after)});
    }
    rows.push_back({"Done", now_hms()});
    print_panel("PATCH COMPLETE", rows);
    hint("Restart Antigravity IDE and sign in.");
}

// ----------------------------------------------------------------- do_restore
void do_restore(const std::string& main_js_path) {
    auto [backup_ok, backup_has_warnings] = warn_about_unsafe_backup(main_js_path);
    if (!backup_ok) return;

    std::string backup_path = main_js_path + ".bak";
    if (!path_exists(backup_path)) {
        err("Backup file not found: " + backup_path);
        return;
    }
    std::string data;
    if (!read_file(backup_path, data)) {
        err("Could not read backup");
        return;
    }

    std::int64_t backup_size = file_size(backup_path);
    if (backup_size <= 2048) {
        err("Backup looks too small \xe2\x80\x94 may be corrupted!");
        if (!confirmed("Restore anyway?")) {
            hint("Restore cancelled.");
            return;
        }
    }

    if (is_already_patched(data)) {
        warn("Backup itself appears to be patched!");
        if (!confirmed("Restore this patched backup?")) {
            hint("Restore cancelled.");
            return;
        }
    }

    std::string restore_question = backup_has_warnings ? "Restore this backup anyway?" : "Restore backup?";
    if (!confirmed(restore_question)) {
        hint("Restore cancelled.");
        return;
    }

    std::string hash_before = file_hash(main_js_path);
    std::string tmp_path = main_js_path + ".tmp";
    bool done = false;
    for (int attempt = 0; attempt < 2 && !done; ++attempt) {
        if (is_macos()) macos_prep(main_js_path);
        std::error_code ec;
        if (write_file(tmp_path, data)) {
            fs::rename(fs::path(tmp_path), fs::path(main_js_path), ec);
            if (!ec) {
                fix_posix_permissions(main_js_path);
                done = true;
                break;
            }
        }
        if (attempt == 0 && is_macos()) {
            warn("Restore failed, retrying after removing flags...");
            macos_prep(main_js_path);
            continue;
        }
        err("Restore error");
        if (path_exists(tmp_path)) fs::remove(fs::path(tmp_path), ec);
        return;
    }

    std::string hash_after = file_hash(main_js_path);
    resign_macos_bundle(main_js_path);

    std::vector<std::pair<std::string, std::string>> rows = {{"Target", path_basename(main_js_path)}};
    if (!hash_before.empty() && !hash_after.empty() && hash_before != hash_after) {
        rows.push_back({"Before", hash_short(hash_before)});
        rows.push_back({"After", hash_short(hash_after)});
    }
    rows.push_back({"Done", now_hms()});
    print_panel("RESTORE COMPLETE", rows);
}

}  // namespace ide
}  // namespace patcher
