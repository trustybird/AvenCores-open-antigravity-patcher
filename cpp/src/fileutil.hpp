// fileutil.hpp — port of patcher/utils/file.py plus shared path/glob helpers.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace patcher {

// ---- path helpers (os.path.* equivalents) -------------------------------
std::string clean_path(const std::string& raw);        // strip spaces + quotes
std::string path_join(const std::string& a, const std::string& b);
std::string path_join(const std::string& a, const std::string& b, const std::string& c);
std::string path_join(const std::string& a, const std::string& b, const std::string& c,
                      const std::string& d);
std::string path_basename(const std::string& p);
std::string path_dirname(const std::string& p);
std::string path_abspath(const std::string& p);
std::string path_realpath(const std::string& p);
std::string path_normcase(const std::string& p);
std::string path_normpath(const std::string& p);
bool path_exists(const std::string& p);
bool path_isfile(const std::string& p);
bool path_isdir(const std::string& p);
bool path_islink(const std::string& p);
bool ends_with(const std::string& s, const std::string& suffix);
bool ends_with_ci(const std::string& s, const std::string& suffix);
std::string to_lower(const std::string& s);
std::string getcwd_str();

// mtime as a comparable integer (for newest-first sorting). 0 on error.
std::int64_t path_mtime(const std::string& p);

// glob with '*' and '?' wildcards inside path segments (no '**').
std::vector<std::string> glob(const std::string& pattern);

// ---- file I/O ------------------------------------------------------------
bool read_file(const std::string& path, std::string& out);   // binary read
bool write_file(const std::string& path, const std::string& data);
bool copy2(const std::string& src, const std::string& dst);   // content+perms+times
bool files_equal(const std::string& a, const std::string& b);  // filecmp shallow=False

// ---- file.py ports -------------------------------------------------------
std::string file_hash(const std::string& path);   // SHA-256 hex or "" on error
std::int64_t file_size(const std::string& path);  // 0 on error
std::string format_bytes(std::int64_t size_bytes);

void fix_posix_permissions(const std::string& path);
std::string get_posix_invoking_user_home();

std::string find_app_bundle(const std::string& path);
bool remove_macos_immutable_flags(const std::string& path);
void remove_macos_quarantine(const std::string& path);
void ensure_macos_writable(const std::string& path);
void resign_macos_bundle(const std::string& main_js_path);
void resign_macos_binary(const std::string& path);

}  // namespace patcher
