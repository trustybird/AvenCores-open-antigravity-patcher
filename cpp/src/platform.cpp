// platform.cpp — OS-specific helpers
#include "platform.hpp"

#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "constants.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <pwd.h>
#endif

namespace patcher {

bool is_windows() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

bool is_macos() {
#ifdef __APPLE__
    return true;
#else
    return false;
#endif
}

bool is_posix() { return !is_windows(); }

std::string get_env(const std::string& name, const std::string& fallback) {
    const char* v = std::getenv(name.c_str());
    return v ? std::string(v) : fallback;
}

// --------------------------------------------------------------- run_capture
#ifndef _WIN32
ExecResult run_capture(const std::vector<std::string>& argv, bool capture_stderr) {
    ExecResult res;
    if (argv.empty()) return res;

    int pipefd[2];
    if (pipe(pipefd) != 0) return res;

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return res;
    }
    if (pid == 0) {
        // Child.
        dup2(pipefd[1], STDOUT_FILENO);
        if (capture_stderr) {
            dup2(pipefd[1], STDERR_FILENO);
        } else {
            int devnull = open("/dev/null", O_WRONLY);
            if (devnull >= 0) dup2(devnull, STDERR_FILENO);
        }
        close(pipefd[0]);
        close(pipefd[1]);

        std::vector<char*> cargv;
        cargv.reserve(argv.size() + 1);
        for (const auto& a : argv) cargv.push_back(const_cast<char*>(a.c_str()));
        cargv.push_back(nullptr);
        execvp(cargv[0], cargv.data());
        _exit(127);  // exec failed
    }

    // Parent.
    close(pipefd[1]);
    std::array<char, 4096> buf;
    ssize_t n;
    while ((n = read(pipefd[0], buf.data(), buf.size())) > 0) {
        res.out.append(buf.data(), static_cast<std::size_t>(n));
    }
    close(pipefd[0]);

    int status = 0;
    waitpid(pid, &status, 0);
    if (WIFEXITED(status)) {
        res.ran = true;
        res.rc = WEXITSTATUS(status);
        if (res.rc == 127) res.ran = false;  // exec failure sentinel
    } else {
        res.ran = true;
        res.rc = -1;
    }
    return res;
}
#else
static std::string quote_arg(const std::string& a) {
    // Minimal CommandLineToArgvW-compatible quoting.
    if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos) return a;
    std::string out = "\"";
    std::size_t backslashes = 0;
    for (char c : a) {
        if (c == '\\') {
            ++backslashes;
        } else if (c == '"') {
            out.append(backslashes * 2 + 1, '\\');
            out.push_back('"');
            backslashes = 0;
        } else {
            out.append(backslashes, '\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, '\\');
    out.push_back('"');
    return out;
}

ExecResult run_capture(const std::vector<std::string>& argv, bool capture_stderr) {
    ExecResult res;
    if (argv.empty()) return res;

    std::string cmdline;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i) cmdline += ' ';
        cmdline += quote_arg(argv[i]);
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return res;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = capture_stderr ? wr : GetStdHandle(STD_ERROR_HANDLE);
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};

    std::vector<char> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back('\0');

    BOOL okp = CreateProcessA(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE,
                              CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!okp) {
        CloseHandle(rd);
        return res;
    }
    std::array<char, 4096> buf;
    DWORD n = 0;
    while (ReadFile(rd, buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr) && n > 0) {
        res.out.append(buf.data(), n);
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    res.ran = true;
    res.rc = static_cast<int>(code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return res;
}
#endif

bool run_check(const std::vector<std::string>& argv) {
    ExecResult r = run_capture(argv);
    return r.ran && r.rc == 0;
}

// -------------------------------------------------------------------- is_admin
bool is_admin() {
#ifdef _WIN32
    BOOL is = FALSE;
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        TOKEN_ELEVATION elevation{};
        DWORD sz = sizeof(elevation);
        if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &sz)) {
            is = elevation.TokenIsElevated;
        }
        CloseHandle(token);
    }
    return is != FALSE;
#else
    return geteuid() == 0;
#endif
}

bool run_as_admin(const std::vector<std::string>& argv) {
#ifdef _WIN32
    if (is_admin()) return true;
    if (argv.empty()) return false;
    std::string params;
    for (std::size_t i = 1; i < argv.size(); ++i) {
        if (i > 1) params += ' ';
        params += quote_arg(argv[i]);
    }
    HINSTANCE ret = ShellExecuteA(nullptr, "runas", argv[0].c_str(),
                                  params.empty() ? nullptr : params.c_str(), nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(ret) > 32;
#else
    (void)argv;
    return true;
#endif
}

bool terminate_processes(const std::vector<std::string>& names) {
    bool success = false;
    for (const std::string& name : names) {
#ifdef _WIN32
        std::string exec_name = name;
        std::string lower = name;
        for (auto& c : lower) c = static_cast<char>(std::tolower((unsigned char)c));
        if (lower.size() < 4 || lower.substr(lower.size() - 4) != ".exe") exec_name = name + ".exe";
        if (run_check({"taskkill", "/F", "/IM", exec_name})) success = true;
#else
        if (run_check({"pkill", "-f", name})) success = true;
#endif
    }
    return success;
}

void open_url(const std::string& url) {
#ifdef _WIN32
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__APPLE__)
    run_capture({"open", url});
#else
    run_capture({"xdg-open", url});
#endif
}

std::string which(const std::string& name) {
    std::string path_env = get_env("PATH");
    if (path_env.empty()) return "";
#ifdef _WIN32
    const char sep = ';';
    std::vector<std::string> exts;
    std::string pathext = get_env("PATHEXT", ".COM;.EXE;.BAT;.CMD");
    {
        std::size_t start = 0;
        while (start <= pathext.size()) {
            std::size_t pos = pathext.find(';', start);
            std::string e = pathext.substr(start, pos == std::string::npos ? std::string::npos : pos - start);
            if (!e.empty()) exts.push_back(e);
            if (pos == std::string::npos) break;
            start = pos + 1;
        }
    }
#else
    const char sep = ':';
#endif
    std::size_t start = 0;
    while (start <= path_env.size()) {
        std::size_t pos = path_env.find(sep, start);
        std::string dir = path_env.substr(start, pos == std::string::npos ? std::string::npos : pos - start);
        if (!dir.empty()) {
#ifdef _WIN32
            // Try name as-is, then with each extension.
            std::string direct = dir + "\\" + name;
            FILE* f = std::fopen(direct.c_str(), "rb");
            if (f) { std::fclose(f); return direct; }
            for (const auto& e : exts) {
                std::string cand = dir + "\\" + name + e;
                FILE* g = std::fopen(cand.c_str(), "rb");
                if (g) { std::fclose(g); return cand; }
            }
#else
            std::string cand = dir + "/" + name;
            if (access(cand.c_str(), X_OK) == 0) return cand;
#endif
        }
        if (pos == std::string::npos) break;
        start = pos + 1;
    }
    return "";
}

bool http_get(const std::string& url, const std::vector<std::string>& headers, std::string& body,
              int timeout_sec) {
    std::vector<std::string> argv = {"curl", "-fsSL", "--max-time", std::to_string(timeout_sec)};
    for (const std::string& h : headers) {
        argv.push_back("-H");
        argv.push_back(h);
    }
    argv.push_back(url);
    ExecResult r = run_capture(argv);
    if (!r.ran || r.rc != 0 || r.out.empty()) return false;
    body = r.out;
    return true;
}

// ------------------------------------------------------------ registry
#ifdef _WIN32
static HKEY hive_handle(int hive) {
    return hive == 0 ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
}

std::string reg_read_string(int hive, const std::string& subkey, const std::string& value) {
    HKEY key = nullptr;
    if (RegOpenKeyExA(hive_handle(hive), subkey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return "";
    char buf[4096];
    DWORD len = sizeof(buf);
    DWORD type = 0;
    LONG rc = RegQueryValueExA(key, value.c_str(), nullptr, &type,
                               reinterpret_cast<LPBYTE>(buf), &len);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return "";
    std::string out(buf, len > 0 ? len - 1 : 0);  // strip trailing NUL
    return out;
}

std::vector<std::string> reg_enum_subkeys(int hive, const std::string& subkey) {
    std::vector<std::string> out;
    HKEY key = nullptr;
    if (RegOpenKeyExA(hive_handle(hive), subkey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return out;
    DWORD count = 0;
    if (RegQueryInfoKeyA(key, nullptr, nullptr, nullptr, &count, nullptr, nullptr, nullptr,
                         nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        for (DWORD i = 0; i < count; ++i) {
            char name[256];
            DWORD nlen = sizeof(name);
            if (RegEnumKeyExA(key, i, name, &nlen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS)
                out.emplace_back(name, nlen);
        }
    }
    RegCloseKey(key);
    return out;
}
#else
std::string reg_read_string(int, const std::string&, const std::string&) { return ""; }
std::vector<std::string> reg_enum_subkeys(int, const std::string&) { return {}; }
#endif

// ------------------------------------------------------------ path expansion
std::string expanduser(const std::string& path) {
    if (path.empty() || path[0] != '~') return path;
    // Only "~" or "~/..." (no "~user" support, matching how it is used here).
    std::string home;
#ifdef _WIN32
    home = get_env("USERPROFILE");
    if (home.empty()) {
        std::string drive = get_env("HOMEDRIVE");
        std::string hpath = get_env("HOMEPATH");
        if (!drive.empty() || !hpath.empty()) home = drive + hpath;
    }
#else
    home = get_env("HOME");
    if (home.empty()) {
        struct passwd* pw = getpwuid(getuid());
        if (pw && pw->pw_dir) home = pw->pw_dir;
    }
#endif
    if (home.empty()) return path;
    if (path.size() == 1) return home;  // just "~"
    if (path[1] == '/' || path[1] == '\\') return home + path.substr(1);
    return path;  // "~something" left untouched
}

std::string expandvars(const std::string& path) {
    std::string out;
    out.reserve(path.size());
    for (std::size_t i = 0; i < path.size();) {
#ifdef _WIN32
        if (path[i] == '%') {
            std::size_t end = path.find('%', i + 1);
            if (end != std::string::npos) {
                std::string var = path.substr(i + 1, end - i - 1);
                const char* v = std::getenv(var.c_str());
                if (v) {
                    out += v;
                } else {
                    out += path.substr(i, end - i + 1);
                }
                i = end + 1;
                continue;
            }
        }
#endif
        if (path[i] == '$') {
            if (i + 1 < path.size() && path[i + 1] == '{') {
                std::size_t end = path.find('}', i + 2);
                if (end != std::string::npos) {
                    std::string var = path.substr(i + 2, end - i - 2);
                    const char* v = std::getenv(var.c_str());
                    out += v ? std::string(v) : path.substr(i, end - i + 1);
                    i = end + 1;
                    continue;
                }
            } else {
                std::size_t j = i + 1;
                while (j < path.size() &&
                       (std::isalnum((unsigned char)path[j]) || path[j] == '_'))
                    ++j;
                if (j > i + 1) {
                    std::string var = path.substr(i + 1, j - i - 1);
                    const char* v = std::getenv(var.c_str());
                    out += v ? std::string(v) : path.substr(i, j - i);
                    i = j;
                    continue;
                }
            }
        }
        out.push_back(path[i]);
        ++i;
    }
    return out;
}

}  // namespace patcher
