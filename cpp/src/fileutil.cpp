// fileutil.cpp — port of patcher/utils/file.py plus path/glob helpers
#include "fileutil.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <system_error>

#include "console.hpp"
#include "platform.hpp"
#include "sha256.hpp"

#ifndef _WIN32
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace patcher {

// --------------------------------------------------------------- path helpers
std::string clean_path(const std::string& raw) {
    std::string s = raw;
    auto strip = [](std::string& str) {
        std::size_t a = 0, b = str.size();
        while (a < b && std::isspace((unsigned char)str[a])) ++a;
        while (b > a && std::isspace((unsigned char)str[b - 1])) --b;
        str = str.substr(a, b - a);
    };
    strip(s);
    auto strip_char = [](std::string& str, char ch) {
        std::size_t a = 0, b = str.size();
        while (a < b && str[a] == ch) ++a;
        while (b > a && str[b - 1] == ch) --b;
        str = str.substr(a, b - a);
    };
    strip_char(s, '"');
    strip_char(s, '\'');
    return s;
}

std::string path_join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    return (fs::path(a) / fs::path(b)).string();
}
std::string path_join(const std::string& a, const std::string& b, const std::string& c) {
    return path_join(path_join(a, b), c);
}
std::string path_join(const std::string& a, const std::string& b, const std::string& c,
                      const std::string& d) {
    return path_join(path_join(path_join(a, b), c), d);
}

std::string path_basename(const std::string& p) {
    // Mimic os.path.basename: trailing separator yields "".
    if (p.empty()) return "";
    char last = p.back();
    if (last == '/' || last == '\\') return "";
    return fs::path(p).filename().string();
}

std::string path_dirname(const std::string& p) {
    fs::path pp(p);
    std::string parent = pp.parent_path().string();
    return parent;
}

std::string path_abspath(const std::string& p) {
    std::error_code ec;
    fs::path r = fs::absolute(fs::path(p), ec);
    if (ec) return p;
    return r.lexically_normal().string();
}

std::string path_realpath(const std::string& p) {
    std::error_code ec;
    fs::path r = fs::weakly_canonical(fs::path(p), ec);
    if (ec) return path_abspath(p);
    return r.string();
}

std::string to_lower(const std::string& s) {
    std::string out = s;
    for (auto& c : out) c = static_cast<char>(std::tolower((unsigned char)c));
    return out;
}

std::string path_normcase(const std::string& p) {
#ifdef _WIN32
    std::string out = to_lower(p);
    for (auto& c : out)
        if (c == '/') c = '\\';
    return out;
#else
    return p;
#endif
}

std::string path_normpath(const std::string& p) {
    if (p.empty()) return ".";
    return fs::path(p).lexically_normal().string();
}

bool path_exists(const std::string& p) {
    std::error_code ec;
    return fs::exists(fs::path(p), ec);
}
bool path_isfile(const std::string& p) {
    std::error_code ec;
    return fs::is_regular_file(fs::path(p), ec);
}
bool path_isdir(const std::string& p) {
    std::error_code ec;
    return fs::is_directory(fs::path(p), ec);
}
bool path_islink(const std::string& p) {
    std::error_code ec;
    return fs::is_symlink(fs::symlink_status(fs::path(p), ec));
}

bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
bool ends_with_ci(const std::string& s, const std::string& suffix) {
    return ends_with(to_lower(s), to_lower(suffix));
}

std::string getcwd_str() {
    std::error_code ec;
    fs::path c = fs::current_path(ec);
    if (ec) return "";
    return c.string();
}

std::int64_t path_mtime(const std::string& p) {
    std::error_code ec;
    auto t = fs::last_write_time(fs::path(p), ec);
    if (ec) return 0;
    return std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count();
}

// --------------------------------------------------------------------- glob
namespace {

bool wildcard_match(const std::string& pat, const std::string& name) {
    // Supports '*' (any run) and '?' (one char). Iterative with backtracking.
    std::size_t p = 0, s = 0, star = std::string::npos, mark = 0;
    while (s < name.size()) {
        if (p < pat.size() && (pat[p] == '?' || pat[p] == name[s])) {
            ++p;
            ++s;
        } else if (p < pat.size() && pat[p] == '*') {
            star = p++;
            mark = s;
        } else if (star != std::string::npos) {
            p = star + 1;
            s = ++mark;
        } else {
            return false;
        }
    }
    while (p < pat.size() && pat[p] == '*') ++p;
    return p == pat.size();
}

void split_segments(const std::string& pattern, std::vector<std::string>& segs,
                    std::string& prefix) {
    // Determine an absolute/root prefix and split the remainder on / or \.
    std::size_t i = 0;
    prefix.clear();
#ifdef _WIN32
    if (pattern.size() >= 2 && std::isalpha((unsigned char)pattern[0]) && pattern[1] == ':') {
        prefix = pattern.substr(0, 2);
        i = 2;
        if (i < pattern.size() && (pattern[i] == '/' || pattern[i] == '\\')) {
            prefix += pattern[i];
            ++i;
        }
    }
#endif
    if (i < pattern.size() && (pattern[i] == '/' || pattern[i] == '\\')) {
        if (prefix.empty()) prefix = "/";
        ++i;
    }
    std::string cur;
    for (; i < pattern.size(); ++i) {
        char c = pattern[i];
        if (c == '/' || c == '\\') {
            segs.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    segs.push_back(cur);
}

void glob_rec(const std::string& base, const std::vector<std::string>& segs, std::size_t idx,
              std::vector<std::string>& out) {
    if (idx == segs.size()) {
        if (!base.empty() && path_exists(base)) out.push_back(base);
        return;
    }
    const std::string& seg = segs[idx];
    bool has_wild = seg.find('*') != std::string::npos || seg.find('?') != std::string::npos;
    if (!has_wild) {
        std::string next = base.empty() ? seg : path_join(base, seg);
        // For intermediate segments require existence to keep recursion bounded.
        if (idx + 1 == segs.size()) {
            if (path_exists(next)) out.push_back(next);
        } else if (path_isdir(next)) {
            glob_rec(next, segs, idx + 1, out);
        }
        return;
    }
    std::string dir = base.empty() ? getcwd_str() : base;
    std::error_code ec;
    if (!fs::is_directory(fs::path(dir), ec)) return;
    for (const auto& entry : fs::directory_iterator(fs::path(dir), ec)) {
        if (ec) break;
        std::string name = entry.path().filename().string();
        if (!wildcard_match(seg, name)) continue;
        std::string next = base.empty() ? name : path_join(base, name);
        if (idx + 1 == segs.size()) {
            out.push_back(next);
        } else if (entry.is_directory(ec)) {
            glob_rec(next, segs, idx + 1, out);
        }
    }
}

}  // namespace

std::vector<std::string> glob(const std::string& pattern) {
    std::vector<std::string> segs;
    std::string prefix;
    split_segments(pattern, segs, prefix);
    std::vector<std::string> out;
    glob_rec(prefix, segs, 0, out);
    return out;
}

// -------------------------------------------------------------------- file I/O
bool read_file(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return static_cast<bool>(f) || f.eof();
}

bool write_file(const std::string& path, const std::string& data) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
    f.flush();
    return static_cast<bool>(f);
}

bool copy2(const std::string& src, const std::string& dst) {
    std::error_code ec;
    fs::copy_file(fs::path(src), fs::path(dst), fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
    // Preserve permissions and mtime (shutil.copy2 semantics).
    auto perms = fs::status(fs::path(src), ec).permissions();
    if (!ec) fs::permissions(fs::path(dst), perms, ec);
    auto t = fs::last_write_time(fs::path(src), ec);
    if (!ec) fs::last_write_time(fs::path(dst), t, ec);
    return true;
}

bool files_equal(const std::string& a, const std::string& b) {
    std::string da, db;
    if (!read_file(a, da)) return false;
    if (!read_file(b, db)) return false;
    return da == db;
}

// -------------------------------------------------------------------- file.py
std::string file_hash(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return "";
    Sha256 h;
    char buf[1 << 20];
    while (f) {
        f.read(buf, sizeof(buf));
        std::streamsize n = f.gcount();
        if (n > 0) h.update(buf, static_cast<std::size_t>(n));
    }
    if (f.bad()) return "";
    return h.hexdigest();
}

std::int64_t file_size(const std::string& path) {
    std::error_code ec;
    auto s = fs::file_size(fs::path(path), ec);
    if (ec) return 0;
    return static_cast<std::int64_t>(s);
}

std::string format_bytes(std::int64_t size_bytes) {
    char buf[64];
    if (size_bytes >= 1024 * 1024) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", double(size_bytes) / 1024.0 / 1024.0);
        return buf;
    }
    if (size_bytes >= 1024) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", double(size_bytes) / 1024.0);
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%lld B", static_cast<long long>(size_bytes));
    return buf;
}

void fix_posix_permissions(const std::string& path) {
#ifndef _WIN32
    if (geteuid() != 0) return;
    std::string sudo_uid = get_env("SUDO_UID");
    std::string sudo_gid = get_env("SUDO_GID");
    if (!sudo_uid.empty() && !sudo_gid.empty()) {
        run_capture({"chown", "-R", sudo_uid + ":" + sudo_gid, path});
    }
#else
    (void)path;
#endif
}

std::string get_posix_invoking_user_home() {
#ifndef _WIN32
    std::string sudo_uid = get_env("SUDO_UID");
    if (!sudo_uid.empty()) {
        try {
            struct passwd* pw = getpwuid(static_cast<uid_t>(std::stoul(sudo_uid)));
            if (pw && pw->pw_dir) return pw->pw_dir;
        } catch (...) {
        }
    }
    std::string sudo_user = get_env("SUDO_USER");
    if (!sudo_user.empty()) {
        struct passwd* pw = getpwnam(sudo_user.c_str());
        if (pw && pw->pw_dir) return pw->pw_dir;
    }
    std::string home = get_env("HOME");
    if (!home.empty()) return home;
    return expanduser("~");
#else
    return "";
#endif
}

std::string find_app_bundle(const std::string& path) {
    std::string p = path_abspath(path);
    while (!p.empty() && p != path_dirname(p)) {
        if (ends_with(p, ".app")) return p;
        p = path_dirname(p);
    }
    return "";
}

bool remove_macos_immutable_flags(const std::string& path) {
    if (!is_macos()) return true;
    const std::vector<std::vector<std::string>> attempts = {
        {"/usr/bin/chflags", "-R", "nouchg,noschg", path},
        {"/usr/bin/chflags", "-R", "nouchg", path},
        {"/usr/bin/chflags", "nouchg", path},
    };
    for (const auto& args : attempts) {
        ExecResult r = run_capture(args, true);
        if (!r.ran) break;  // FileNotFoundError equivalent
        if (r.rc == 0) return true;
    }
    return false;
}

void remove_macos_quarantine(const std::string& path) {
    if (!is_macos()) return;
    run_capture({"/usr/bin/xattr", "-dr", "com.apple.quarantine", path}, true);
}

void ensure_macos_writable(const std::string& path) {
    if (!is_macos()) return;
    if (path_isfile(path) || path_isdir(path)) remove_macos_immutable_flags(path);
    std::string app_path = find_app_bundle(path);
    if (!app_path.empty() && path_normcase(app_path) != path_normcase(path)) {
        remove_macos_immutable_flags(app_path);
        remove_macos_quarantine(app_path);
    }
}

void resign_macos_bundle(const std::string& main_js_path) {
    if (!is_macos()) return;
    std::string app_path = find_app_bundle(main_js_path);
    if (app_path.empty()) return;
    info("Re-signing " + path_basename(app_path) + " (ad-hoc)...");
    ExecResult r = run_capture({"/usr/bin/codesign", "--force", "--deep", "--sign", "-", app_path}, true);
    if (!r.ran) {
        warn("codesign not found - install Xcode Command Line Tools");
        return;
    }
    if (r.rc != 0) {
        warn("codesign failed: " + r.out);
        return;
    }
    ok("Ad-hoc signature applied");
    remove_macos_quarantine(app_path);
}

void resign_macos_binary(const std::string& path) {
    if (!is_macos()) return;
    std::string real = path_realpath(path);
    info("Re-signing " + path_basename(real) + " (ad-hoc)...");
    ExecResult r = run_capture({"/usr/bin/codesign", "--force", "--sign", "-", real}, true);
    if (!r.ran) {
        warn("codesign not found \xe2\x80\x94 install Xcode Command Line Tools");
        return;
    }
    if (r.rc != 0) {
        warn("codesign failed: " + r.out);
        return;
    }
    ok("Ad-hoc signature applied");
}

}  // namespace patcher
