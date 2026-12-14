// cli.hpp — port of patcher/cli.py
#pragma once

#include <string>
#include <vector>

namespace patcher {

// argv are the program arguments (argv[0] = program name), used for optional
// path arguments and launch examples.
void run_cli(const std::vector<std::string>& argv);

}  // namespace patcher
