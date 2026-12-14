// platform.hpp — OS-specific helpers (admin, processes, exec, browser, HTTP).
// Ports patcher/utils/admin.py plus the subprocess/urllib/webbrowser bits used
// across the Python modules.
#pragma once

#include <string>
#include <vector>

namespace patcher {

struct ExecResult {
    bool ran = false;   // false if the executable could not be launched
    int rc = -1;        // process exit code when ran
    std::string out;    // captured stdout (+ stderr when requested)
};

// Runs argv[0] with argv as arguments (no shell), capturing stdout. When
// capture_stderr is true, stderr is merged into out.
ExecResult run_capture(const std::vector<std::string>& argv, bool capture_stderr = false);

// Convenience: ran && rc == 0.
bool run_check(const std::vector<std::string>& argv);

bool is_admin();
bool run_as_admin(const std::vector<std::string>& argv);  // Windows elevation
bool terminate_processes(const std::vector<std::string>& names);

void open_url(const std::string& url);

// Locate an executable on PATH (like shutil.which). Returns "" if not found.
std::string which(const std::string& name);

// HTTP GET to a URL; returns true and fills body on success (curl-based).
bool http_get(const std::string& url, const std::vector<std::string>& headers,
              std::string& body, int timeout_sec = 5);

// Environment / path expansion (os.path.expanduser / expandvars).
std::string get_env(const std::string& name, const std::string& fallback = "");
std::string expanduser(const std::string& path);
std::string expandvars(const std::string& path);

bool is_windows();
bool is_macos();
bool is_posix();

// Windows registry helpers (no-ops returning ""/empty on other platforms).
// hive: 0 = HKEY_CURRENT_USER, 1 = HKEY_LOCAL_MACHINE.
std::string reg_read_string(int hive, const std::string& subkey, const std::string& value);
std::vector<std::string> reg_enum_subkeys(int hive, const std::string& subkey);

}  // namespace patcher
