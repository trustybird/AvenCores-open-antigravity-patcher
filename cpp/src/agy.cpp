// agy.cpp — port of patcher/agy/discovery.py + patcher/agy/patcher.py
#include "agy.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <vector>

#include "atomic.hpp"
#include "bytepattern.hpp"
#include "console.hpp"
#include "constants.hpp"
#include "captcha.hpp"
#include "fileutil.hpp"
#include "platform.hpp"
#include "prompts.hpp"
#include "update.hpp"

namespace patcher {
namespace agy {

static const std::string BAK_EXT = ".agybak";

// ------------------------------------------------------------------- Gates
// Байт-сигнатурный патчинг машинного кода Go-бинаря agy/agy.exe. Patterns use
// '.' as any byte (Python re.S) via the BytePattern mini-syntax.

static const MultiGate& cli_gate() {
    static const MultiGate gate(
        {
            // Gate 1: CLI eligibility screen — x64.
            Gate(R"(\x48\x85\xc0\x0f\x84....\x80\x78\x08\x00\x0f\x85....)",
                 R"(\x48\x85\xc0\x0f\x84....\x48\x85\xc0\x90\x0f\x85....)",
                 std::string("\x48\x85\xc0\x90", 4), 9, "eligibility screen off (x64)"),
            // arm64 (classic + macOS tails).
            Gate(R"(...\xb5...\xb4\x01\x20\x40\x39[\x01\x21\x41\x61\x81\xa1\xc1\xe1].[\x00-\x07]\x37...[\x94-\x97](?:\xe0\x4b\x00\xf9\xe1\x33\x00\xf9\xe2\x43\x00\xf9|\xe0\x4f\x00\xf9\xe1\x33\x00\xf9\xe2\x47\x00\xf9\xe3\x2f\x00\xf9))",
                 R"(...\xb5...\xb4\x21\x00\x80\x52[\x01\x21\x41\x61\x81\xa1\xc1\xe1].[\x00-\x07]\x37...[\x94-\x97](?:\xe0\x4b\x00\xf9\xe1\x33\x00\xf9\xe2\x43\x00\xf9|\xe0\x4f\x00\xf9\xe1\x33\x00\xf9\xe2\x47\x00\xf9\xe3\x2f\x00\xf9))",
                 std::string("\x21\x00\x80\x52", 4), 8, "eligibility screen off (arm64)"),
            // arm64 (CLI 1.2.7+ inline w2 check in the screen function).
            Gate(R"([\x01\x21\x41\x61\x81\xa1\xc1\xe1]..\xb5[\x00\x20\x40\x60\x80\xa0\xc0\xe0]..\xb4\x02\x20\x40\x39[\x02\x22\x42\x62\x82\xa2\xc2\xe2].[\x00-\x07]\x37...[\x94-\x97])",
                 R"([\x01\x21\x41\x61\x81\xa1\xc1\xe1]..\xb5[\x00\x20\x40\x60\x80\xa0\xc0\xe0]..\xb4\x22\x00\x80\x52[\x02\x22\x42\x62\x82\xa2\xc2\xe2].[\x00-\x07]\x37...[\x94-\x97])",
                 std::string("\x22\x00\x80\x52", 4), 8, "eligibility screen off (arm64, w2)"),
            // arm64 (CLI 1.2.7+ w4 check inside the check helper).
            Gate(R"([\x00\x20\x40\x60\x80\xa0\xc0\xe0]..\xb4\x04\x20\x40\x39[\x04\x24\x44\x64\x84\xa4\xc4\xe4].[\x00-\x07]\x37\x04\x94\x44\xa9)",
                 R"([\x00\x20\x40\x60\x80\xa0\xc0\xe0]..\xb4\x24\x00\x80\x52[\x04\x24\x44\x64\x84\xa4\xc4\xe4].[\x00-\x07]\x37\x04\x94\x44\xa9)",
                 std::string("\x24\x00\x80\x52", 4), 4, "eligibility screen off (arm64, w4)"),
        },
        "eligibility screen off");
    return gate;
}

// ------------------------------------------------------------------- helpers
static bool is_locked(const std::string& path) {
    if (!is_windows()) return false;
    FILE* f = std::fopen(path.c_str(), "r+b");
    if (f) {
        std::fclose(f);
        return false;
    }
    return true;
}

// ('patched'|'unpatched'|'unknown'). 'patched' only if ALL gates applied.
static std::string get_status(const std::string& path) {
    if (path.empty() || !path_isfile(path)) return "unknown";
    std::string data;
    if (!read_file(path, data)) return "unknown";
    try {
        std::vector<std::string> states;
        for (const GateMatch& m : cli_gate().resolve_all(data)) states.push_back(m.kind);
        bool all_patched = !states.empty();
        for (const auto& s : states)
            if (s != "patched") all_patched = false;
        if (all_patched) return "patched";
        return "unpatched";  // partial counts as unpatched
    } catch (const LookupError&) {
        return "unknown";
    }
}

bool is_already_patched(const std::string& path) { return get_status(path) == "patched"; }

static void make_backup(const std::string& path) {
    std::string bak = path + BAK_EXT;
    if (path_exists(bak)) {
        if (files_equal(path, bak)) return;
        info("Backup is stale (app updated) \xe2\x80\x94 refreshing " + path_basename(path) + BAK_EXT);
    } else {
        info("Creating backup -> " + path_basename(path) + BAK_EXT);
    }
    if (is_macos()) ensure_macos_writable(path);
    if (!copy2(path, bak)) {
        if (is_macos()) {
            warn("Backup blocked by macOS flags, retrying after removing flags...");
            ensure_macos_writable(path);
            if (!copy2(path, bak)) throw std::runtime_error("Backup copy failed");
        } else {
            throw std::runtime_error("Backup copy failed");
        }
    }
    fix_posix_permissions(bak);
    ok("Backup: " + path_basename(bak) + " (" + format_bytes(file_size(bak)) + ")");
}

static void copy_to_user_bin(const std::string& path) {
    std::string user_home = get_posix_invoking_user_home();
    std::string dest_dir = !user_home.empty() ? path_join(user_home, ".local", "bin")
                                               : expanduser("~/.local/bin");
    std::string dest_path = path_join(dest_dir, "agy");
    if (path_abspath(path) == path_abspath(dest_path)) return;
    info("Storing file in user system folder -> " + dest_path);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(dest_dir), ec);
    if (path_exists(dest_path)) std::filesystem::remove(std::filesystem::path(dest_path), ec);
    if (!copy2(path, dest_path)) {
        warn("Could not copy file to " + dest_path);
        return;
    }
    std::filesystem::permissions(std::filesystem::path(dest_path),
                                 std::filesystem::perms::owner_all | std::filesystem::perms::group_read |
                                     std::filesystem::perms::group_exec |
                                     std::filesystem::perms::others_read |
                                     std::filesystem::perms::others_exec,
                                 ec);
    ok("File successfully copied to: " + dest_path);
}

static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

static std::string hash_short(const std::string& h) {
    if (h.size() >= 64) return h.substr(0, 8) + "..." + h.substr(56);
    return h;
}

// ------------------------------------------------------------------- flows
void do_patch_agy(const std::string& path) {
    if (path.empty() || !path_isfile(path)) {
        offer_download_and_block("Antigravity CLI", "agy");
        return;
    }

    std::string hash_before = file_hash(path);
    info("Target: " + color(path, COLOR_CYAN));
    hint("Size: " + color(format_bytes(file_size(path)), COLOR_CYAN));
    std::printf("\n");

    bool write_success = false;
    std::vector<Patch> patches;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (is_locked(path)) {
            if (attempt == 0) {
                warn("Binary is locked (Antigravity CLI is running).");
                if (confirmed("Would you like to automatically close running agy processes and retry?")) {
                    terminate_processes({"agy"});
                    sleep_ms(1500);
                    continue;
                }
            }
            err("File is locked \xe2\x80\x94 close Antigravity CLI first.");
            return;
        }

        patches.clear();
        std::string data;
        if (!read_file(path, data)) {
            err("Read error");
            return;
        }
        try {
            bool all_patched = true;
            std::vector<GateMatch> matches = cli_gate().resolve_all(data);
            for (const GateMatch& m : matches) {
                if (m.kind == "unpatched") {
                    all_patched = false;
                    for (std::size_t off : m.offsets) patches.push_back({off, m.gate});
                }
            }
            if (all_patched) {
                hint("agy already patched (all gates).");
                if (!confirm_with_captcha("Apply patch anyway?")) return;
                patches.clear();
                for (const GateMatch& m : cli_gate().resolve_all(data))
                    for (std::size_t off : m.offsets) patches.push_back({off, m.gate});
            }
        } catch (const LookupError& e) {
            err(std::string("eligibility screen off: ") + e.what());
            handle_patch_failure();
            return;
        }

        if (patches.empty()) return;

        try {
            make_backup(path);
        } catch (const std::exception& e) {
            err(std::string("Backup error: ") + e.what());
            if (is_macos()) {
                hint("macOS blocked writing (Errno 1 Operation not permitted).");
                hint("Close Antigravity, then re-run the patcher with sudo:");
                hint("  sudo ./open_ag_patcher");
            } else {
                hint("No write access \xe2\x80\x94 re-run as admin/root and close agy first.");
            }
            handle_patch_failure();
            return;
        }

        try {
            std::string bdata;
            if (!read_file(path, bdata)) throw std::runtime_error("read failed");
            apply_patches_to_data(bdata, patches);
            if (is_windows()) {
                if (!write_file(path, bdata)) throw std::runtime_error("write failed");
            } else {
                if (is_macos()) ensure_macos_writable(path);
                atomic_replace_posix(path, bdata);
            }
            write_success = true;
            break;
        } catch (const std::exception& e) {
            if (attempt == 0 && is_macos()) {
                warn(std::string("Write blocked by macOS (flags/owner): ") + e.what());
                ensure_macos_writable(path);
                sleep_ms(500);
                continue;
            }
            if (attempt == 0 && is_windows()) {
                warn(std::string("Permission denied (file locked): ") + e.what());
                if (confirmed("Would you like to automatically close running agy processes and retry?")) {
                    terminate_processes({"agy"});
                    sleep_ms(1500);
                    continue;
                }
            }
            err(std::string("Write error: ") + e.what());
            handle_patch_failure();
            return;
        }
    }

    if (!write_success) {
        handle_patch_failure();
        return;
    }

    std::string hash_after = file_hash(path);
    resign_macos_bundle(path);
    resign_macos_binary(path);
    if (is_posix()) copy_to_user_bin(path);
    std::printf("\n");
    step("Patch agy binary", 1, std::to_string(patches.size()) + " gate(s)");
    std::printf("\n");

    std::vector<std::pair<std::string, std::string>> rows;
    rows.push_back({"Target", path_basename(path)});
    for (const Patch& p : patches) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s @ 0x%zx", p.gate->desc.c_str(), p.off);
        rows.push_back({"Gate", buf});
    }
    if (!hash_before.empty() && !hash_after.empty()) {
        rows.push_back({"Before", hash_short(hash_before)});
        rows.push_back({"After", hash_short(hash_after)});
    }
    print_panel("PATCH COMPLETE", rows);
    hint("Restart Antigravity CLI for the change to take effect.");
}

void do_restore_agy(const std::string& path) {
    if (!path_isfile(path)) {
        err("Target is not a file: " + path);
        return;
    }
    std::string bak = path + BAK_EXT;
    if (!path_exists(bak)) {
        warn("No backup for " + path_basename(path) + " (nothing to restore).");
        return;
    }
    if (get_status(path) != "patched") {
        warn("agy is not patched \xe2\x80\x94 skipping restore (backup may be a different build).");
        if (!confirmed("Restore from backup anyway?")) {
            hint("Restore cancelled.");
            return;
        }
    }
    if (is_locked(path)) {
        err("Binary is locked \xe2\x80\x94 close Antigravity CLI first.");
        return;
    }
    if (!confirmed("Restore agy from backup?")) {
        hint("Restore cancelled.");
        return;
    }

    std::string hash_before = file_hash(path);
    try {
        if (is_windows()) {
            if (!copy2(bak, path)) throw std::runtime_error("copy failed");
        } else {
            std::string bak_data;
            if (!read_file(bak, bak_data)) throw std::runtime_error("read backup failed");
            atomic_replace_posix(path, bak_data, bak);
        }
        fix_posix_permissions(path);
    } catch (const std::exception& e) {
        err(std::string("Restore error: ") + e.what());
        return;
    }

    std::string hash_after = file_hash(path);
    resign_macos_bundle(path);
    resign_macos_binary(path);
    if (is_posix()) copy_to_user_bin(path);
    std::printf("\n");
    std::vector<std::pair<std::string, std::string>> rows = {{"Target", path_basename(path)}};
    if (!hash_before.empty() && !hash_after.empty() && hash_before != hash_after) {
        rows.push_back({"Before", hash_short(hash_before)});
        rows.push_back({"After", hash_short(hash_after)});
    }
    print_panel("RESTORE COMPLETE", rows);
}

// ----------------------------------------------------------------- selftest
int selftest() {
    int failures = 0;
    int idx = 0;
    for (const Gate& g : cli_gate().gates) {
        ++idx;
        std::string buf = g.sig.example();
        bool ok_gate = true;
        std::string why;
        try {
            GateMatch m = g.find_all(buf);
            if (m.kind != "unpatched") { ok_gate = false; why = "expected unpatched, got " + m.kind; }
            std::vector<Patch> patches;
            for (std::size_t off : m.offsets) patches.push_back({off, m.gate});
            apply_patches_to_data(buf, patches);
            GateMatch m2 = g.find_all(buf);
            if (m2.kind != "patched") { ok_gate = false; why = "after fix expected patched, got " + m2.kind; }
        } catch (const std::exception& e) {
            ok_gate = false;
            why = e.what();
        }
        if (ok_gate) {
            std::printf("  [+] agy gate %d (%s): OK\n", idx, g.desc.c_str());
        } else {
            std::printf("  [!] agy gate %d (%s): FAIL — %s\n", idx, g.desc.c_str(), why.c_str());
            ++failures;
        }
    }
    return failures;
}

// ----------------------------------------------------------------- discovery
static std::vector<std::string> dedup_newest(const std::vector<std::string>& paths) {
    std::vector<std::string> existing;
    for (const auto& p : paths)
        if (!p.empty() && path_exists(p)) existing.push_back(p);
    std::sort(existing.begin(), existing.end(), [](const std::string& a, const std::string& b) {
        return path_mtime(a) > path_mtime(b);
    });
    std::vector<std::string> out;
    std::vector<std::string> seen;
    for (const auto& p : existing) {
        std::string key = path_normcase(path_realpath(p));
        if (std::find(seen.begin(), seen.end(), key) == seen.end()) {
            seen.push_back(key);
            out.push_back(p);
        }
    }
    return out;
}

#ifdef _WIN32
static std::vector<std::string> win_candidate_dirs() {
    std::vector<std::string> out;
    for (const char* var : {"LOCALAPPDATA", "PROGRAMFILES", "PROGRAMFILES(X86)", "ProgramData", "APPDATA"}) {
        std::string p = get_env(var);
        if (p.empty()) continue;
        out.push_back(p);
        std::string programs = path_join(p, "Programs");
        if (path_isdir(programs)) out.push_back(programs);
    }
    std::string up = get_env("USERPROFILE");
    if (!up.empty()) out.push_back(path_join(up, "scoop", "apps"));
    std::string scoop = get_env("SCOOP");
    if (!scoop.empty()) out.push_back(path_join(scoop, "apps"));
    std::vector<std::string> res;
    for (auto& p : out)
        if (!p.empty() && path_isdir(p)) res.push_back(p);
    return res;
}

static std::vector<std::string> win_find() {
    std::vector<std::string> cands;
    std::string w = which("agy");
    if (!w.empty()) {
        std::string base = w, ext;
        std::size_t dot = w.find_last_of('.');
        if (dot != std::string::npos) {
            base = w.substr(0, dot);
            ext = to_lower(w.substr(dot));
        }
        cands.push_back(base + ext);
    }
    for (const auto& root : win_candidate_dirs()) {
        for (const auto& g : glob(path_join(root, "agy", "bin", "agy.exe"))) cands.push_back(g);
        for (const auto& g : glob(path_join(root, "agy", "*", "bin", "agy.exe"))) cands.push_back(g);
        for (const auto& g : glob(path_join(root, "agy*", "agy.exe"))) cands.push_back(g);
    }
    return dedup_newest(cands);
}
#else
static std::vector<std::string> posix_candidate_dirs() {
    std::string user_home = get_posix_invoking_user_home();
    std::vector<std::string> out = {"/usr/local/bin", "/usr/bin", "/opt/antigravity/bin", "/opt/antigravity"};
    if (!user_home.empty()) {
        out.push_back(path_join(user_home, ".local/bin"));
        out.push_back(path_join(user_home, "bin"));
    } else {
        out.push_back(expanduser("~/.local/bin"));
        out.push_back(expanduser("~/bin"));
    }
    std::vector<std::string> res;
    for (auto& p : out)
        if (!p.empty() && path_isdir(p)) res.push_back(p);
    return res;
}

static std::vector<std::string> posix_find() {
    std::vector<std::string> cands;
    std::string local_agy = path_join(getcwd_str(), "agy");
    if (path_isfile(local_agy)) cands.push_back(local_agy);
    std::string w = which("agy");
    if (!w.empty()) cands.push_back(w);
    for (const auto& root : posix_candidate_dirs())
        for (const auto& g : glob(path_join(root, "agy"))) cands.push_back(g);
    return dedup_newest(cands);
}
#endif

std::string find_agy_binary() {
    std::vector<std::string> hits;
#ifdef _WIN32
    hits = win_find();
#else
    hits = posix_find();
#endif
    return hits.empty() ? "" : hits[0];
}

std::string resolve_agy_path(const std::string& raw_path) {
    if (raw_path.empty()) return "";
    std::string cleaned = clean_path(raw_path);
    if (cleaned.empty()) return "";
    std::string resolved = path_abspath(expandvars(expanduser(cleaned)));

    if (path_isfile(resolved)) return resolved;  // name "agy"/"agy.exe" or any file: accept

    if (path_isdir(resolved)) {
        std::vector<std::string> patterns;
        if (is_windows())
            patterns = {"agy.exe", path_join("bin", "agy.exe")};
        else
            patterns = {"agy", path_join("bin", "agy")};
        std::vector<std::string> hits;
        for (const auto& pat : patterns) {
            for (const auto& g : glob(path_join(resolved, pat))) hits.push_back(g);
            for (const auto& g : glob(path_join(resolved, "*", pat))) hits.push_back(g);
        }
        std::vector<std::string> deduped = dedup_newest(hits);
        if (!deduped.empty()) return deduped[0];
    }
    return "";
}

}  // namespace agy
}  // namespace patcher
