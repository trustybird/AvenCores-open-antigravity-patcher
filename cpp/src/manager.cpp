// manager.cpp — port of patcher/manager/discovery.py + patcher/manager/patcher.py
#include "manager.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>

#include "atomic.hpp"
#include "bytepattern.hpp"
#include "captcha.hpp"
#include "console.hpp"
#include "constants.hpp"
#include "fileutil.hpp"
#include "json.hpp"
#include "platform.hpp"
#include "prompts.hpp"
#include "update.hpp"
#include "version.hpp"

namespace patcher {
namespace manager {

static const std::string BAK_EXT = ".agybak";

enum class VersionStatus { OK, TOO_OLD, NOT_FOUND, PARSE_ERROR };

// language_server (Go binary) hasValidAuth validator gate.
static const MultiGate& manager_gate() {
    static const MultiGate gate(
        {
            // x64: cmp byte[rax+8],0 ; je  ->  mov byte[rax+8],1 ; nop nop
            Gate(R"(\x80\x78\x08\x00\x74.\x48\x8b.\x24.\x48\x89.\x60)",
                 R"(\xc6\x40\x08\x01\x90\x90\x48\x8b.\x24.\x48\x89.\x60)",
                 std::string("\xc6\x40\x08\x01\x90\x90", 6), 0, "hasValidAuth=true (x64)"),
            // arm64: ldrb w3,[x0,#8] ; tbz ...  ->  mov w3,#1 ; strb w3,[x0,#8]
            Gate(R"(\x03\x20\x40\x39[\x03\x23\x43\x63\x83\xa3\xc3\xe3]..\x36(?:....){1,2}\x03\x10\x06\xa9)",
                 R"(\x23\x00\x80\x52\x03\x20\x00\x39(?:....){1,2}\x03\x10\x06\xa9)",
                 std::string("\x23\x00\x80\x52\x03\x20\x00\x39", 8), 0, "hasValidAuth=true (arm64)"),
        },
        "hasValidAuth=true");
    return gate;
}

// ----------------------------------------------------------------- asar read
// header (JSON) + payload offset, or {false} on error.
static bool read_asar_header(std::ifstream& f, JsonValue& header, std::uint64_t& payload_offset) {
    f.seekg(0);
    unsigned char hdr[16];
    f.read(reinterpret_cast<char*>(hdr), 16);
    if (f.gcount() != 16) return false;
    auto rd32 = [&](int o) -> std::uint32_t {
        return std::uint32_t(hdr[o]) | (std::uint32_t(hdr[o + 1]) << 8) |
               (std::uint32_t(hdr[o + 2]) << 16) | (std::uint32_t(hdr[o + 3]) << 24);
    };
    std::uint32_t header_size = rd32(4);
    std::uint32_t json_size = rd32(12);
    std::string json_bytes(json_size, '\0');
    f.read(&json_bytes[0], json_size);
    if (static_cast<std::uint32_t>(f.gcount()) != json_size) return false;
    try {
        header = json_parse(json_bytes);
    } catch (...) {
        return false;
    }
    payload_offset = 8ull + header_size;
    return true;
}

std::string read_package_json_from_asar(const std::string& asar_path) {
    if (!path_exists(asar_path)) return "";
    std::ifstream f(asar_path, std::ios::binary);
    if (!f) return "";
    JsonValue header;
    std::uint64_t payload_offset = 0;
    if (!read_asar_header(f, header, payload_offset)) return "";
    const JsonValue* files = header.get("files");
    if (!files) return "";
    const JsonValue* pkg = files->get("package.json");
    if (!pkg) return "";
    const JsonValue* off = pkg->get("offset");
    const JsonValue* sz = pkg->get("size");
    if (!off || !sz) return "";
    std::uint64_t offset = 0;
    try {
        offset = std::stoull(off->type == JsonValue::Type::String ? off->str
                                                                  : std::to_string((long long)off->num));
    } catch (...) {
        return "";
    }
    std::uint64_t size = static_cast<std::uint64_t>(sz->num);
    f.seekg(static_cast<std::streamoff>(payload_offset + offset));
    std::string data(size, '\0');
    f.read(&data[0], static_cast<std::streamsize>(size));
    if (static_cast<std::uint64_t>(f.gcount()) != size) return "";
    try {
        JsonValue pkg_data = json_parse(data);
        return pkg_data.get_string("version");
    } catch (...) {
        return "";
    }
}

std::string find_asar_relative_to_manager(const std::string& manager_path) {
    std::string parent = path_dirname(manager_path);
    for (int i = 0; i < 4; ++i) {
        if (parent.empty() || parent == path_dirname(parent)) break;
        for (const char* sub :
             {"resources/app.asar", "resources/app1.asar", "app.asar", "app1.asar",
              "Contents/Resources/app.asar", "Contents/Resources/app1.asar",
              "Contents/resources/app.asar", "Contents/resources/app1.asar"}) {
            std::string p = path_join(parent, sub);
            if (path_exists(p)) return p;
        }
        parent = path_dirname(parent);
    }
    return "";
}

std::string get_antigravity_version(const std::string& manager_path) {
    std::string asar_path = find_asar_relative_to_manager(manager_path);
    if (asar_path.empty()) return "";
    return read_package_json_from_asar(asar_path);
}

static VersionStatus check_antigravity_version(const std::string& asar_path, std::string& ver_out) {
    std::string ver_str = read_package_json_from_asar(asar_path);
    if (ver_str.empty()) return VersionStatus::NOT_FOUND;
    ver_out = ver_str;
    ParsedVersion detected = parse_version(ver_str);
    if (!detected.valid) return VersionStatus::PARSE_ERROR;
    ParsedVersion minimum = parse_version(MIN_ANTIGRAVITY_VERSION);
    return version_compare(detected, minimum) >= 0 ? VersionStatus::OK : VersionStatus::TOO_OLD;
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

// (state, matched desc). state is "patched"/"unpatched"/"unknown".
static std::string get_status(const std::string& path, std::string& desc_out) {
    desc_out.clear();
    if (path.empty() || !path_isfile(path)) return "unknown";
    std::string data;
    if (!read_file(path, data)) return "unknown";
    try {
        GateMatch m = manager_gate().resolve_one(data);
        desc_out = m.gate->desc;
        return m.kind;
    } catch (const LookupError&) {
        return "unknown";
    }
}

bool is_already_patched(const std::string& path) {
    std::string d;
    return get_status(path, d) == "patched";
}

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

static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static std::string hash_short(const std::string& h) {
    if (h.size() >= 64) return h.substr(0, 8) + "..." + h.substr(56);
    return h;
}

// ------------------------------------------------------------------- flows
void do_patch_manager(const std::string& path) {
    if (path.empty() || !path_isfile(path)) {
        offer_download_and_block("Antigravity 2.0", "manager");
        return;
    }

    std::string hash_before = file_hash(path);
    info("Target: " + color(path, COLOR_CYAN));
    hint("Size: " + color(format_bytes(file_size(path)), COLOR_CYAN));

    std::string asar_path = find_asar_relative_to_manager(path);
    if (!asar_path.empty()) {
        std::string ver_str;
        VersionStatus st = check_antigravity_version(asar_path, ver_str);
        if (st == VersionStatus::TOO_OLD) {
            err("Unsupported version: " + ver_str);
            err("Minimum required: " + MIN_ANTIGRAVITY_VERSION);
            hint("Please update Antigravity and try again.");
            if (!confirmed("Proceed anyway?")) return;
        } else if (st == VersionStatus::NOT_FOUND) {
            warn("Could not detect Antigravity version (package.json not found in ASAR).");
            if (!confirmed("Proceed without version check?")) return;
        } else if (st == VersionStatus::PARSE_ERROR) {
            warn("Could not parse version string: " + ver_str);
            if (!confirmed("Proceed anyway?")) return;
        }
    }
    std::printf("\n");

    bool write_success = false;
    std::size_t off = 0;
    const Gate* matched_gate = nullptr;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (is_locked(path)) {
            if (attempt == 0) {
                warn("Binary is locked (Antigravity Manager is running).");
                if (confirmed("Would you like to automatically close running Antigravity processes and retry?")) {
                    terminate_processes({"Antigravity", "Antigravity IDE", "antigravity", "antigravity-ide", "language_server"});
                    sleep_ms(1500);
                    continue;
                }
            }
            err("File is locked \xe2\x80\x94 close the app first.");
            return;
        }

        std::string data;
        if (!read_file(path, data)) {
            err("Read error");
            return;
        }
        try {
            GateMatch m = manager_gate().resolve_one(data);
            off = m.offsets[0];
            matched_gate = m.gate;
            if (m.kind == "patched") {
                hint("Antigravity Manager already patched.");
                if (!confirm_with_captcha("Apply patch anyway?")) return;
            }
        } catch (const LookupError& e) {
            err(e.what());
            handle_patch_failure();
            return;
        }

        try {
            make_backup(path);
        } catch (const std::exception& e) {
            err(std::string("Backup error: ") + e.what());
            if (is_macos()) {
                hint("macOS blocked writing inside Antigravity.app (Errno 1 Operation not permitted).");
                hint("Close Antigravity, then re-run the patcher with sudo:");
                hint("  sudo ./open_ag_patcher");
            } else {
                hint("No write access \xe2\x80\x94 re-run as admin/root and close Antigravity first.");
            }
            handle_patch_failure();
            return;
        }

        try {
            std::string bdata;
            if (!read_file(path, bdata)) throw std::runtime_error("read failed");
            apply_patches_to_data(bdata, {{off, matched_gate}});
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
                if (confirmed("Would you like to automatically close running processes and retry?")) {
                    terminate_processes({"Antigravity", "Antigravity IDE", "antigravity", "antigravity-ide", "language_server"});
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
    std::printf("\n");
    step("Patch manager binary", 1, matched_gate ? matched_gate->desc : "");
    std::printf("\n");
    std::vector<std::pair<std::string, std::string>> rows;
    rows.push_back({"Target", path_basename(path)});
    {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%s @ 0x%zx", matched_gate ? matched_gate->desc.c_str() : "", off);
        rows.push_back({"Gate", buf});
    }
    if (!hash_before.empty() && !hash_after.empty()) {
        rows.push_back({"Before", hash_short(hash_before)});
        rows.push_back({"After", hash_short(hash_after)});
    }
    print_panel("PATCH COMPLETE", rows);
    hint("Restart Antigravity/Antigravity IDE for the changes to take effect.");
}

void do_restore_manager(const std::string& path) {
    if (!path_isfile(path)) {
        err("Target is not a file: " + path);
        return;
    }
    std::string bak = path + BAK_EXT;
    if (!path_exists(bak)) {
        warn("No backup for " + path_basename(path) + " (nothing to restore).");
        return;
    }
    std::string d;
    if (get_status(path, d) != "patched") {
        warn("Manager is not patched \xe2\x80\x94 skipping restore (backup may be a different build).");
        if (!confirmed("Restore from backup anyway?")) {
            hint("Restore cancelled.");
            return;
        }
    }
    if (is_locked(path)) {
        err("Binary is locked \xe2\x80\x94 close the app first.");
        return;
    }
    if (!confirmed("Restore Manager from backup?")) {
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
    for (const Gate& g : manager_gate().gates) {
        ++idx;
        std::string buf = g.sig.example();
        bool ok_gate = true;
        std::string why;
        try {
            GateMatch m = g.find_unique(buf);
            if (m.kind != "unpatched") { ok_gate = false; why = "expected unpatched, got " + m.kind; }
            apply_patches_to_data(buf, {{m.offsets[0], m.gate}});
            GateMatch m2 = g.find_unique(buf);
            if (m2.kind != "patched") { ok_gate = false; why = "after fix expected patched, got " + m2.kind; }
        } catch (const std::exception& e) {
            ok_gate = false;
            why = e.what();
        }
        if (ok_gate) {
            std::printf("  [+] manager gate %d (%s): OK\n", idx, g.desc.c_str());
        } else {
            std::printf("  [!] manager gate %d (%s): FAIL — %s\n", idx, g.desc.c_str(), why.c_str());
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
    std::sort(existing.begin(), existing.end(),
              [](const std::string& a, const std::string& b) { return path_mtime(a) > path_mtime(b); });
    std::vector<std::string> out, seen;
    for (const auto& p : existing) {
        std::string key = path_normcase(path_realpath(p));
        if (std::find(seen.begin(), seen.end(), key) == seen.end()) {
            seen.push_back(key);
            out.push_back(p);
        }
    }
    return out;
}

#ifndef _WIN32
static std::vector<std::string> posix_candidate_roots() {
    std::string user_home = get_posix_invoking_user_home();
    std::vector<std::string> out = {"/opt", "/usr/share", "/usr/lib", "/usr/local/share", "/usr/local/lib"};
    if (is_macos()) {
        out.push_back("/Applications");
        out.push_back(!user_home.empty() ? path_join(user_home, "Applications") : expanduser("~/Applications"));
    }
    out.push_back(!user_home.empty() ? path_join(user_home, ".local/share") : expanduser("~/.local/share"));
    std::vector<std::string> res;
    for (auto& p : out)
        if (!p.empty() && path_isdir(p)) res.push_back(p);
    return res;
}
#else
static std::vector<std::string> win_candidate_roots() {
    std::vector<std::string> out;
    for (const char* var : {"LOCALAPPDATA", "PROGRAMFILES", "PROGRAMFILES(X86)", "ProgramData", "APPDATA"}) {
        std::string p = get_env(var);
        if (p.empty()) continue;
        out.push_back(path_join(p, "Programs"));
        out.push_back(p);
    }
    std::string up = get_env("USERPROFILE");
    if (!up.empty()) out.push_back(path_join(up, "scoop", "apps"));
    std::string scoop = get_env("SCOOP");
    if (!scoop.empty()) out.push_back(path_join(scoop, "apps"));
    // Registry Uninstall enumeration: any product whose DisplayName mentions
    // "antigravity" contributes its InstallLocation.
    const char* subkeys[] = {
        "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall",
        "SOFTWARE\\Wow6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall"};
    for (int hive = 0; hive <= 1; ++hive) {
        for (const char* subkey : subkeys) {
            for (const std::string& name : reg_enum_subkeys(hive, subkey)) {
                std::string full = std::string(subkey) + "\\" + name;
                std::string disp = reg_read_string(hive, full, "DisplayName");
                if (disp.empty()) continue;
                if (to_lower(disp).find("antigravity") == std::string::npos) continue;
                std::string loc = reg_read_string(hive, full, "InstallLocation");
                if (!loc.empty()) out.push_back(loc);
            }
        }
    }
    std::vector<std::string> res;
    for (auto& p : out)
        if (!p.empty() && path_isdir(p)) res.push_back(p);
    return res;
}
#endif

std::string find_manager_binary() {
    std::string rel = path_join("resources", "bin", std::string("language_server") + (is_windows() ? ".exe" : ""));
    std::string w = which("language_server");
    if (!w.empty()) return w;

    std::vector<std::string> cands;
#ifdef _WIN32
    for (const auto& root : win_candidate_roots()) {
        for (const auto& g : glob(path_join(root, "*ntigravity*", rel))) cands.push_back(g);
        for (const auto& g : glob(path_join(root, "*ntigravity*", "*", rel))) cands.push_back(g);
        std::string direct = path_join(root, rel);
        if (path_isfile(direct)) cands.push_back(direct);
    }
#else
    for (const auto& root : posix_candidate_roots()) {
        for (const auto& g : glob(path_join(root, "*ntigravity*", rel))) cands.push_back(g);
        for (const auto& g : glob(path_join(root, "*ntigravity*", "*", rel))) cands.push_back(g);
        if (is_macos()) {
            for (const auto& g : glob(path_join(root, "*ntigravity*.app", "Contents", "Resources/bin/language_server"))) cands.push_back(g);
            for (const auto& g : glob(path_join(root, "*ntigravity*.app", "Contents", "resources/bin/language_server"))) cands.push_back(g);
        }
        std::string direct = path_join(root, rel);
        if (path_isfile(direct)) cands.push_back(direct);
    }
#endif
    std::vector<std::string> deduped = dedup_newest(cands);
    return deduped.empty() ? "" : deduped[0];
}

std::string resolve_manager_path(const std::string& raw_path) {
    if (raw_path.empty()) return "";
    std::string cleaned = clean_path(raw_path);
    if (cleaned.empty()) return "";
    std::string resolved = path_abspath(expandvars(expanduser(cleaned)));

    if (path_isfile(resolved)) return resolved;

    if (path_isdir(resolved)) {
        std::string rel = path_join("resources", "bin", std::string("language_server") + (is_windows() ? ".exe" : ""));
        std::string path1 = path_join(resolved, rel);
        if (path_isfile(path1)) return path1;
        if (is_macos()) {
            for (const char* sub : {"Contents/Resources/bin/language_server", "Contents/resources/bin/language_server"}) {
                std::string path2 = path_join(resolved, sub);
                if (path_isfile(path2)) return path2;
            }
        }
        std::string path3 = path_join(resolved, std::string("language_server") + (is_windows() ? ".exe" : ""));
        if (path_isfile(path3)) return path3;
    }
    return "";
}

}  // namespace manager
}  // namespace patcher
