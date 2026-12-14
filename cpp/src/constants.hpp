// constants.hpp — port of patcher/constants.py
#pragma once

#include <string>

namespace patcher {

inline const std::string VERSION = "1.3.8";
inline const std::string MIN_AG_VERSION = "2.5.5";
inline const std::string MIN_ANTIGRAVITY_VERSION = "2.15.0";
inline const std::string DOWNLOAD_URL = "https://antigravity.google/download";

// Единственное место, где хранится GUID установщика Antigravity IDE
inline const std::string AG_REGISTRY_SUBKEY =
    "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\"
    "{AA73B3E3-C6C8-45C8-B1DC-4AE56C751432}_is1";

inline const std::string CSI = "\x1b[";
inline const std::string COLOR_RESET = CSI + "0m";
inline const std::string COLOR_CYAN = CSI + "36m";
inline const std::string COLOR_GREEN = CSI + "32m";
inline const std::string COLOR_YELLOW = CSI + "33m";
inline const std::string COLOR_RED = CSI + "31m";
inline const std::string COLOR_BOLD = CSI + "1m";
inline const std::string COLOR_DIM = CSI + "2m";
inline const std::string COLOR_GRAY = CSI + "90m";
inline const std::string COLOR_WHITE = CSI + "97m";
inline const std::string COLOR_MAGENTA = CSI + "35m";
inline const std::string COLOR_UNDERLINE = CSI + "4m";

}  // namespace patcher
