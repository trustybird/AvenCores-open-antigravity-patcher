// cli.cpp — port of patcher/cli.py
#include "cli.hpp"

#include <cstdio>
#include <string>
#include <vector>

#include "agy.hpp"
#include "console.hpp"
#include "constants.hpp"
#include "fileutil.hpp"
#include "ide.hpp"
#include "json.hpp"
#include "manager.hpp"
#include "platform.hpp"
#include "prompts.hpp"
#include "update.hpp"
#include "vscode.hpp"

namespace patcher {

static std::string g_argv0 = "open_ag_patcher";

static std::string strip_ws(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

static void print_path_examples() {
    hint("Path examples:");
    std::printf("      Windows: %s\n", color("C:\\Users\\Name\\AppData\\Local\\Programs\\Antigravity IDE", COLOR_YELLOW).c_str());
    std::printf("      macOS:   %s\n", color("/Applications/Antigravity IDE.app", COLOR_YELLOW).c_str());
    std::printf("      Linux:   %s\n", color("/usr/share/antigravity-ide", COLOR_YELLOW).c_str());
}

// ---------------------------------------------------------------- key/value
static void kv(const std::string& label, const std::string& value, const std::string& value_color) {
    std::string lab = label;
    if (lab.size() < 9) lab += std::string(9 - lab.size(), ' ');
    std::printf("      %s%s\n", lab.c_str(), color(value, value_color).c_str());
}

// ---------------------------------------------------- offer_download_and_block
std::string offer_download_and_block(const std::string& software_name, const std::string& target_type) {
    err(software_name + " path is not set or software is not installed.");
    err("Patching attempt blocked.");
    hint("Download URL: " + color(DOWNLOAD_URL, COLOR_CYAN));
    std::printf("\n");
    print_menu_row("1", "Open download page in browser", DOWNLOAD_URL, COLOR_GREEN);
    print_menu_row("2", "Specify path to installed " + software_name, "manual path selection", COLOR_CYAN);
    print_menu_row("0", "Return to main menu", "", COLOR_RED);
    std::printf("\n");

    std::string action = strip_ws(read_console_line(color("  Select option > ", COLOR_CYAN, COLOR_BOLD)));
    if (action == "1") {
        open_url(DOWNLOAD_URL);
        ok("Opening: " + color(DOWNLOAD_URL, COLOR_CYAN));
        return "";
    }
    if (action == "2") {
        std::printf("\n");
        hint("Enter the path to " + software_name + ".");
        print_path_examples();
        std::string raw = strip_ws(read_console_line(color("\n  " + software_name + " Path > ", COLOR_CYAN, COLOR_BOLD)));
        if (!raw.empty()) {
            if (target_type == "ide") {
                std::string np = ide::resolve_target_path(raw);
                if (!np.empty() && path_isdir(np)) np = ide::find_main_js(np);
                if (!np.empty() && path_isfile(np) && ends_with(np, "main.js")) {
                    ok(software_name + " path updated!");
                    return np;
                }
                err("Could not resolve a valid " + software_name + " target (main.js not found).");
            } else if (target_type == "manager") {
                std::string np = manager::resolve_manager_path(raw);
                if (!np.empty() && path_isfile(np)) {
                    ok(software_name + " path updated!");
                    return np;
                }
                err("Could not resolve a valid " + software_name + " target (language_server not found).");
            } else if (target_type == "agy") {
                std::string np = agy::resolve_agy_path(raw);
                if (!np.empty() && path_isfile(np)) {
                    ok(software_name + " path updated!");
                    return np;
                }
                err("Could not resolve a valid " + software_name + " target.");
            }
        }
        return "";
    }
    cancel("Cancelled.");
    return "";
}

// ------------------------------------------------------------- target info
static void print_target_info(const std::string& main_js_path, const std::string& manager_path,
                              const std::string& agy_path, const std::string& vscode_path,
                              const std::string& vscode_agy_path, bool show_search_line) {
    if (show_search_line) info("Searching for installations...");

    print_menu_section("ANTIGRAVITY IDE");
    kv("Target:", main_js_path.empty() ? "Not found" : main_js_path, COLOR_CYAN);
    if (!main_js_path.empty() && path_exists(main_js_path)) {
        std::string content;
        if (read_file(main_js_path, content)) {
            kv("Status:", "found", COLOR_GREEN);
            bool patched = ide::is_already_patched(content);
            kv("Patch:", patched ? "already patched" : "not patched", patched ? COLOR_YELLOW : COLOR_GREEN);
        } else {
            kv("Status:", "unreadable", COLOR_RED);
            kv("Patch:", "unreadable", COLOR_RED);
        }
        auto [ver_str, _] = ide::get_ag_version(main_js_path);
        kv("Version:", ver_str.empty() ? "not detected" : ver_str, ver_str.empty() ? COLOR_YELLOW : COLOR_GREEN);
        std::int64_t size = file_size(main_js_path);
        kv("Size:", format_bytes(size), size > 0 ? COLOR_GREEN : COLOR_YELLOW);
    } else {
        kv("Status:", "not found", COLOR_RED);
    }
    std::printf("\n");

    print_menu_section("ANTIGRAVITY 2.0");
    kv("Target:", manager_path.empty() ? "Not found" : manager_path, COLOR_CYAN);
    if (!manager_path.empty() && path_isfile(manager_path)) {
        kv("Status:", "found", COLOR_GREEN);
        bool patched = manager::is_already_patched(manager_path);
        kv("Patch:", patched ? "already patched" : "not patched", patched ? COLOR_YELLOW : COLOR_GREEN);
        std::string ver_str = manager::get_antigravity_version(manager_path);
        kv("Version:", ver_str.empty() ? "not detected" : ver_str, ver_str.empty() ? COLOR_YELLOW : COLOR_GREEN);
        std::int64_t size = file_size(manager_path);
        kv("Size:", format_bytes(size), size > 0 ? COLOR_GREEN : COLOR_YELLOW);
    } else {
        kv("Status:", "not found", COLOR_YELLOW);
    }
    std::printf("\n");

    print_menu_section("ANTIGRAVITY CLI");
    kv("Target:", agy_path.empty() ? "Not found" : agy_path, COLOR_CYAN);
    if (!agy_path.empty() && path_isfile(agy_path)) {
        kv("Status:", "found", COLOR_GREEN);
        bool patched = agy::is_already_patched(agy_path);
        kv("Patch:", patched ? "already patched" : "not patched", patched ? COLOR_YELLOW : COLOR_GREEN);
        std::int64_t size = file_size(agy_path);
        kv("Size:", format_bytes(size), size > 0 ? COLOR_GREEN : COLOR_YELLOW);
    } else {
        kv("Status:", "not found", COLOR_YELLOW);
    }
    std::printf("\n");

    print_menu_section("ANTIGRAVITY VS CODE EXTENSION");
    kv("Target:", vscode_path.empty() ? "Not found" : vscode_path, COLOR_CYAN);
    if (!vscode_path.empty() && path_isfile(vscode_path)) {
        kv("Status:", "found", COLOR_GREEN);
        std::string content;
        if (read_file(vscode_path, content)) {
            bool patched = vscode::is_already_patched(content);
            kv("Patch:", patched ? "already patched" : "not patched", patched ? COLOR_YELLOW : COLOR_GREEN);
        } else {
            kv("Patch:", "unreadable", COLOR_RED);
        }
        std::int64_t size = file_size(vscode_path);
        kv("Size:", format_bytes(size), size > 0 ? COLOR_GREEN : COLOR_YELLOW);
    } else {
        kv("Status:", "not found", COLOR_YELLOW);
    }
    std::printf("\n");

    kv("AGY Bin:", vscode_agy_path.empty() ? "Not found" : vscode_agy_path, COLOR_CYAN);
    if (!vscode_agy_path.empty() && path_isfile(vscode_agy_path)) {
        kv("Status:", "found", COLOR_GREEN);
        bool patched = agy::is_already_patched(vscode_agy_path);
        kv("Patch:", patched ? "already patched" : "not patched", patched ? COLOR_YELLOW : COLOR_GREEN);
        std::int64_t size = file_size(vscode_agy_path);
        kv("Size:", format_bytes(size), size > 0 ? COLOR_GREEN : COLOR_YELLOW);
    } else {
        kv("Status:", "not found", COLOR_YELLOW);
    }
}

static void show_about() {
    clear_screen();
    print_banner();
    print_menu_section("ABOUT OPEN AG PATCHER");
    std::printf("\n");
    std::printf("  %s v%s\n", color("Open AG Patcher", COLOR_BOLD, COLOR_CYAN).c_str(), VERSION.c_str());
    std::printf("  Open-source region lock bypass tool for Antigravity products:\n");
    std::printf("  Antigravity IDE, Antigravity 2.0 (language_server), and Antigravity CLI (agy).\n");
    std::printf("  Allows using Antigravity without VPN or changing Google account region.\n\n");
    hint("Features:");
    std::printf("   \xe2\x80\xa2 %s \xe2\x80\x94 main.js isGoogleInternal bypass\n", color("Antigravity IDE patch", COLOR_GREEN).c_str());
    std::printf("   \xe2\x80\xa2 %s \xe2\x80\x94 language_server binary patch\n", color("Antigravity 2.0 patch", COLOR_GREEN).c_str());
    std::printf("   \xe2\x80\xa2 %s \xe2\x80\x94 agy eligibility check bypass\n", color("Antigravity CLI patch", COLOR_GREEN).c_str());
    std::printf("   \xe2\x80\xa2 %s     \xe2\x80\x94 safe, fully reversible modifications\n", color("Backup & Restore", COLOR_GREEN).c_str());
    std::printf("\n");
    hint("Author & Community:");
    std::printf("   \xe2\x80\xa2 Author:   %s\n", color("AvenCores", COLOR_YELLOW).c_str());
    std::printf("   \xe2\x80\xa2 Telegram: %s (Chat: %s)\n",
                link("https://t.me/avencoresyt", "t.me/avencoresyt", COLOR_CYAN, COLOR_UNDERLINE).c_str(),
                link("https://t.me/avencoreschat", "t.me/avencoreschat", COLOR_CYAN, COLOR_UNDERLINE).c_str());
    std::printf("   \xe2\x80\xa2 YouTube:  %s\n", link("https://youtube.com/@avencores", "youtube.com/@avencores", COLOR_CYAN, COLOR_UNDERLINE).c_str());
    std::printf("   \xe2\x80\xa2 VK:       %s\n", link("https://vk.ru/avencoresreuploads", "vk.ru/avencoresreuploads", COLOR_CYAN, COLOR_UNDERLINE).c_str());
    std::printf("   \xe2\x80\xa2 Dzen:     %s\n", link("https://dzen.ru/avencores", "dzen.ru/avencores", COLOR_CYAN, COLOR_UNDERLINE).c_str());
    std::printf("\n");
    hint("License:");
    std::printf("   \xe2\x80\xa2 GPL-3.0 License (Attribution: %s / MIT)\n",
                link("https://github.com/QNIX-Dev/eligibility-antigravity-patcher", "eligibility-antigravity-patcher", COLOR_CYAN, COLOR_UNDERLINE).c_str());
}

static void redraw_main_screen(const std::string& main_js_path, const std::string& manager_path,
                               const std::string& agy_path, const std::string& vscode_path,
                               const std::string& vscode_agy_path, bool show_search_line) {
    clear_screen();
    print_banner();
    print_target_info(main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path, show_search_line);
    std::printf("\n");
    print_update_status_notice();
}

static bool do_patch_vscode_flow(std::string& vscode_path, std::string& vscode_agy_path) {
    if (vscode_path.empty() || !path_isfile(vscode_path)) {
        std::string f = vscode::find_extension_js();
        if (!f.empty()) vscode_path = f;
    }
    if (vscode_agy_path.empty() || !path_isfile(vscode_agy_path)) {
        std::string f = vscode::find_gemini_antigravity_binary();
        if (!f.empty()) vscode_agy_path = f;
    }

    std::vector<std::string> missing;
    if (vscode_path.empty() || !path_isfile(vscode_path))
        missing.push_back("extension.js (VS Code extension 'google.google-antigravity')");
    if (vscode_agy_path.empty() || !path_isfile(vscode_agy_path))
        missing.push_back("agy binary (" + vscode::describe_gemini_binary_path() + ")");

    if (!missing.empty()) {
        err("Antigravity VS Code Patch blocked \xe2\x80\x94 required files not found:");
        for (const auto& m : missing) err("  - " + m);
        hint("Install the 'Google Antigravity' extension in VS Code first");
        hint("(Extensions view -> search 'Antigravity' -> Install),");
        hint("run it once \xe2\x80\x94 it downloads the binary to ~/.gemini/bin automatically.");
        return false;
    }

    vscode::do_patch_vscode(vscode_path);
    std::printf("\n");
    info("Found downloaded binary: " + color(vscode_agy_path, COLOR_CYAN));
    agy::do_patch_agy(vscode_agy_path);
    return true;
}

// -------------------------------------------------------------- custom path
static void custom_path_submenu(std::string& main_js_path, std::string& manager_path,
                                std::string& agy_path, std::string& vscode_path,
                                std::string& vscode_agy_path, bool& searched) {
    while (true) {
        redraw_main_screen(main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path, searched);
        print_menu_section("SELECT CUSTOM PATH");
        print_menu_row("1", "Antigravity IDE path", "folder or main.js", COLOR_GREEN);
        print_menu_row("2", "Antigravity 2.0 path", "folder or language_server binary", COLOR_GREEN);
        print_menu_row("3", "Antigravity CLI path", "agy.exe or folder", COLOR_GREEN);
        print_menu_row("4", "VS Code extension path (JS)", "extension.js or extensions folder", COLOR_GREEN);
        print_menu_row("5", "VS Code binary path (agy)", "agy/antigravity binary in ~/.gemini/bin", COLOR_GREEN);
        std::printf("\n");
        print_menu_row("0", "Back", "return to main menu", COLOR_RED);
        print_menu_footer("Leaves auto-detection results intact for other targets.");

        std::string sub = strip_ws(read_console_line(color("\n  Select option > ", COLOR_CYAN, COLOR_BOLD)));
        if (sub == "0") return;

        if (sub == "1") {
            std::printf("\n");
            hint("Enter the path to Antigravity IDE folder or main.js file.");
            print_path_examples();
            std::string raw = strip_ws(read_console_line(color("\n  IDE Path > ", COLOR_CYAN, COLOR_BOLD)));
            if (!raw.empty()) {
                std::string np = ide::resolve_target_path(raw);
                if (!np.empty() && path_exists(np)) {
                    if (path_isdir(np)) np = ide::find_main_js(np);
                    if (!np.empty() && path_isfile(np)) {
                        main_js_path = np;
                        searched = false;
                        ok("Antigravity IDE path updated!");
                    } else {
                        err("Could not resolve a valid Antigravity IDE target (main.js not found).");
                    }
                } else {
                    err("Path does not exist.");
                }
            }
            std::printf("\n");
            pause();
        } else if (sub == "2") {
            std::printf("\n");
            hint("Enter the path to Antigravity 2.0 app folder or language_server binary.");
            print_path_examples();
            std::string raw = strip_ws(read_console_line(color("\n  Antigravity 2.0 Path > ", COLOR_CYAN, COLOR_BOLD)));
            if (!raw.empty()) {
                std::string np = manager::resolve_manager_path(raw);
                if (!np.empty() && path_isfile(np)) {
                    manager_path = np;
                    searched = false;
                    ok("Antigravity 2.0 path updated!");
                } else {
                    err("Could not resolve a valid Antigravity 2.0 target (language_server not found).");
                }
            }
            std::printf("\n");
            pause();
        } else if (sub == "3") {
            std::printf("\n");
            hint("Enter the path to the agy binary (agy.exe) or its folder.");
            print_path_examples();
            std::string raw = strip_ws(read_console_line(color("\n  AGY Path > ", COLOR_CYAN, COLOR_BOLD)));
            if (!raw.empty()) {
                std::string np = agy::resolve_agy_path(raw);
                if (!np.empty() && path_isfile(np)) {
                    agy_path = np;
                    searched = false;
                    ok("Antigravity CLI path updated!");
                } else {
                    err("Could not resolve a valid Antigravity CLI target.");
                }
            }
            std::printf("\n");
            pause();
        } else if (sub == "4") {
            std::printf("\n");
            hint("Enter the path to extension.js, the google.google-antigravity-*");
            hint("extension folder, or the .vscode/extensions root folder.");
            std::string raw = strip_ws(read_console_line(color("\n  VS Code Extension Path (JS) > ", COLOR_CYAN, COLOR_BOLD)));
            if (!raw.empty()) {
                std::string np = vscode::resolve_extension_path(raw);
                if (!np.empty() && path_isfile(np)) {
                    vscode_path = np;
                    searched = false;
                    ok("Antigravity VS Code extension path updated!");
                } else {
                    err("Could not resolve a valid VS Code extension target (extension.js not found).");
                }
            }
            std::printf("\n");
            pause();
        } else if (sub == "5") {
            std::printf("\n");
            hint("Enter the path to the agy/antigravity binary downloaded");
            hint("by the extension (" + vscode::describe_gemini_binary_path() + ") or any agy file.");
            std::string raw = strip_ws(read_console_line(color("\n  VS Code Binary Path (agy) > ", COLOR_CYAN, COLOR_BOLD)));
            if (!raw.empty()) {
                std::string np = agy::resolve_agy_path(raw);
                if (!np.empty() && path_isfile(np)) {
                    vscode_agy_path = np;
                    searched = false;
                    ok("VS Code agy binary path updated!");
                } else {
                    err("Could not resolve a valid VS Code agy binary target.");
                }
            }
            std::printf("\n");
            pause();
        }
    }
}

// ------------------------------------------------------------------- run_cli
void run_cli(const std::vector<std::string>& argv) {
    if (!argv.empty()) g_argv0 = argv[0];

    std::string main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path;
    bool searched = false;

    // 1. Command-line arguments (ignoring --rollback / -r).
    std::vector<std::string> args;
    for (std::size_t i = 1; i < argv.size(); ++i)
        if (argv[i] != "--rollback" && argv[i] != "-r") args.push_back(argv[i]);
    if (!args.empty()) {
        std::string arg;
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (i) arg += " ";
            arg += args[i];
        }
        std::string ide_path = ide::resolve_target_path(arg);
        if (!ide_path.empty() && path_isdir(ide_path)) ide_path = ide::find_main_js(ide_path);
        if (!ide_path.empty() && path_isfile(ide_path) && ends_with(ide_path, "main.js")) {
            main_js_path = ide_path;
        } else {
            std::string mgr = manager::resolve_manager_path(arg);
            if (!mgr.empty() && path_isfile(mgr)) {
                manager_path = mgr;
            } else {
                std::string ap = agy::resolve_agy_path(arg);
                if (!ap.empty() && path_isfile(ap))
                    agy_path = ap;
                else
                    err("Provided path does not exist or invalid: " + arg);
            }
        }
    }

    // 2. Current directory (Antigravity IDE main.js).
    if (main_js_path.empty() && manager_path.empty() && agy_path.empty()) {
        std::string local = path_join(getcwd_str(), "main.js");
        if (path_exists(local)) {
            main_js_path = local;
            info("Found main.js in current directory");
        }
    }

    // 3. System-wide auto-detection.
    if (main_js_path.empty() && manager_path.empty() && agy_path.empty()) {
        info("Searching for installations...");
        searched = true;
        std::string ide_root = ide::find_install_root();
        if (!ide_root.empty()) main_js_path = ide::find_main_js(ide_root);
        manager_path = manager::find_manager_binary();
        agy_path = agy::find_agy_binary();
    }

    // VS Code extension + its agy binary (independent product).
    if (vscode_path.empty() || vscode_agy_path.empty()) {
        if (!searched) info("Searching for installations...");
        if (vscode_path.empty()) vscode_path = vscode::find_extension_js();
        if (vscode_agy_path.empty()) vscode_agy_path = vscode::find_gemini_antigravity_binary();
    }

    if (main_js_path.empty() && manager_path.empty() && agy_path.empty()) {
        warn("No installations found automatically.");
        hint("Download URL: " + color(DOWNLOAD_URL, COLOR_CYAN));
        std::printf("\n");
        print_menu_row("1", "Open download page in browser", DOWNLOAD_URL, COLOR_GREEN);
        print_menu_row("2", "Specify path to installed software", "manual path selection", COLOR_CYAN);
        print_menu_row("0", "Skip for now (go to main menu)", "", COLOR_YELLOW);
        std::printf("\n");
        std::string act = strip_ws(read_console_line(color("  Select option > ", COLOR_CYAN, COLOR_BOLD)));
        if (act == "1") {
            open_url(DOWNLOAD_URL);
            ok("Opening: " + color(DOWNLOAD_URL, COLOR_CYAN));
            std::printf("\n");
        } else if (act == "2") {
            std::printf("\n");
            hint("Please specify the path to Antigravity IDE, Antigravity 2.0, or agy.");
            print_path_examples();
            std::string raw = strip_ws(read_console_line(color("\n  Path > ", COLOR_CYAN, COLOR_BOLD)));
            if (!raw.empty()) {
                std::string ide_path = ide::resolve_target_path(raw);
                if (!ide_path.empty() && path_isdir(ide_path)) ide_path = ide::find_main_js(ide_path);
                if (!ide_path.empty() && path_isfile(ide_path) && ends_with(ide_path, "main.js")) {
                    main_js_path = ide_path;
                } else {
                    std::string mgr = manager::resolve_manager_path(raw);
                    if (!mgr.empty() && path_isfile(mgr)) {
                        manager_path = mgr;
                    } else {
                        std::string ap = agy::resolve_agy_path(raw);
                        if (!ap.empty() && path_isfile(ap)) agy_path = ap;
                    }
                }
            }
        }
    }

    check_for_updates(true);
    redraw_main_screen(main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path, searched);

    while (true) {
        print_menu_section("PATCH");
        print_menu_row("1", "Antigravity IDE patch", "bypass region lock (isGoogleInternal)", COLOR_GREEN);
        print_menu_row("2", "Antigravity 2.0 patch", "patch language_server binary", COLOR_GREEN);
        print_menu_row("3", "Antigravity CLI (agy) patch", "unlock agy tool", COLOR_GREEN);
        print_menu_row("4", "Antigravity VS Code Patch", "patch google.google-antigravity extension.js + agy binary", COLOR_GREEN);

        print_menu_section("RESTORE");
        print_menu_row("5", "Antigravity IDE", "from backup", COLOR_YELLOW);
        print_menu_row("6", "Antigravity 2.0", "from backup", COLOR_YELLOW);
        print_menu_row("7", "Antigravity CLI", "from backup", COLOR_YELLOW);
        print_menu_row("8", "Antigravity VS Code extension", "from backup", COLOR_YELLOW);

        print_menu_section("TOOLS");
        print_menu_row("9", "Check for updates", "check GitHub releases", COLOR_CYAN);
        print_menu_row("10", "Open GitHub repository", "source & updates", COLOR_CYAN);
        print_menu_row("11", "Select custom path", "override auto-detected target", COLOR_CYAN);
        print_menu_row("12", "About program", "information & author links", COLOR_CYAN);

        std::printf("\n");
        print_menu_row("0", "Exit", "quit the patcher", COLOR_RED);
        print_menu_footer("Tip: patches are reversible \xe2\x80\x94 use RESTORE any time.");

        std::string choice = strip_ws(read_console_line(color("\n  Select option > ", COLOR_CYAN, COLOR_BOLD)));
        std::printf("\n");

        if (choice == "0") return;
        if (choice.empty()) {
            redraw_main_screen(main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path, searched);
            continue;
        }

        bool valid = false;
        for (int i = 1; i <= 12; ++i)
            if (choice == std::to_string(i)) valid = true;
        if (!valid) {
            err("Invalid choice");
            std::printf("\n");
            pause();
            redraw_main_screen(main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path, searched);
            continue;
        }

        bool handled = true;
        clear_screen();
        print_banner();

        if (choice == "1") {
            if (!main_js_path.empty() && path_isfile(main_js_path)) {
                ide::do_patch(main_js_path);
            } else {
                std::string np = offer_download_and_block("Antigravity IDE", "ide");
                if (!np.empty()) {
                    main_js_path = np;
                    searched = false;
                    ide::do_patch(main_js_path);
                }
            }
        } else if (choice == "2") {
            if (!manager_path.empty() && path_isfile(manager_path)) {
                manager::do_patch_manager(manager_path);
            } else {
                std::string np = offer_download_and_block("Antigravity 2.0", "manager");
                if (!np.empty()) {
                    manager_path = np;
                    searched = false;
                    manager::do_patch_manager(manager_path);
                }
            }
        } else if (choice == "3") {
            if (!agy_path.empty() && path_isfile(agy_path)) {
                agy::do_patch_agy(agy_path);
            } else {
                std::string np = offer_download_and_block("Antigravity CLI", "agy");
                if (!np.empty()) {
                    agy_path = np;
                    searched = false;
                    agy::do_patch_agy(agy_path);
                }
            }
        } else if (choice == "4") {
            do_patch_vscode_flow(vscode_path, vscode_agy_path);
        } else if (choice == "5") {
            if (!main_js_path.empty())
                ide::do_restore(main_js_path);
            else
                err("Antigravity IDE path is not set. Please select custom path (Option 11) first.");
        } else if (choice == "6") {
            if (!manager_path.empty())
                manager::do_restore_manager(manager_path);
            else
                err("Antigravity 2.0 (language_server) path is not set. Please select custom path (Option 11) first.");
        } else if (choice == "7") {
            if (!agy_path.empty())
                agy::do_restore_agy(agy_path);
            else
                err("Antigravity CLI path is not set. Please select custom path (Option 11) first.");
        } else if (choice == "8") {
            if (!vscode_path.empty())
                vscode::do_restore_vscode(vscode_path);
            else
                err("Antigravity VS Code extension path is not set. Please select custom path (Option 11) first.");
        } else if (choice == "9") {
            check_for_updates(false);
        } else if (choice == "10") {
            print_target_info(main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path, searched);
            std::printf("\n");
            if (confirmed("Open GitHub repository in browser?")) {
                std::string url = "https://github.com/AvenCores/open-antigravity-unlock";
                open_url(url);
                ok("Opening: " + color(url, COLOR_CYAN));
            } else {
                cancel("Cancelled.");
            }
        } else if (choice == "11") {
            custom_path_submenu(main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path, searched);
            handled = true;
        } else if (choice == "12") {
            show_about();
        }

        std::printf("\n");
        if (handled) pause();
        redraw_main_screen(main_js_path, manager_path, agy_path, vscode_path, vscode_agy_path, searched);
    }
}

}  // namespace patcher
