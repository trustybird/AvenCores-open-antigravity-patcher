// main.cpp — port of source/main.py
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>
#include <vector>

#include "agy.hpp"
#include "cli.hpp"
#include "console.hpp"
#include "constants.hpp"
#include "manager.hpp"
#include "platform.hpp"
#include "prompts.hpp"

#ifndef _WIN32
#include <unistd.h>
#endif

using namespace patcher;

static void on_sigint(int) {
    std::fputs("\n  [i] Exiting...\n", stdout);
    std::fflush(stdout);
    std::_Exit(0);
}

#ifndef _WIN32
static std::string self_executable(const std::string& argv0) {
#ifdef __linux__
    char buf[4096];
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        return std::string(buf);
    }
#endif
    return argv0;
}
#endif

int main(int argc, char** argv) {
    std::signal(SIGINT, on_sigint);

    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) args.emplace_back(argv[i]);

    setup_console();

    for (const std::string& a : args) {
        if (a == "--selftest") {
            std::printf("Open AG Patcher (C++) gate self-test:\n");
            int failures = agy::selftest() + manager::selftest();
            std::printf("%s\n", failures == 0 ? "ALL GATES OK" : "SELF-TEST FAILED");
            return failures == 0 ? 0 : 1;
        }
    }

    if (is_windows()) {
        if (get_env("SKIP_ELEVATION") != "1" && !is_admin()) {
            if (run_as_admin(args)) {
                return 0;
            }
            std::printf("  [!] Could not elevate privileges. The script may fail to modify files.\n");
        }
    } else {
        if (!is_admin()) {
            std::printf("  [!] Root access is required to patch files in the root directory.\n");
            if (confirmed("Re-launch with sudo?")) {
#ifndef _WIN32
                std::string exe = self_executable(args.empty() ? "" : args[0]);
                std::vector<std::string> sudo_args = {"sudo", exe};
                for (int i = 1; i < argc; ++i) sudo_args.emplace_back(argv[i]);
                std::vector<char*> cargv;
                for (auto& a : sudo_args) cargv.push_back(const_cast<char*>(a.c_str()));
                cargv.push_back(nullptr);
                ::execvp("sudo", cargv.data());
                std::printf("  [!] Failed to re-launch with sudo.\n");
                return 1;
#endif
            } else {
                std::printf("%s\n", color("  [!] Proceeding without root. Write errors are possible.", COLOR_YELLOW).c_str());
                std::printf("\n");
            }
        }
    }

    try {
        run_cli(args);
    } catch (const std::exception& e) {
        std::printf("\n  [!] Unexpected error: %s\n", e.what());
        std::printf("  [i] Please report it: https://github.com/AvenCores/open-antigravity-unlock/issues\n");
        return 1;
    }
    return 0;
}
