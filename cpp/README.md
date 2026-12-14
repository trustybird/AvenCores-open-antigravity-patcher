# Open AG Patcher — C++ port

A faithful C++17 rewrite of the Python `source/` tree (an open-source region-lock
bypass patcher for Antigravity IDE, Antigravity 2.0 / `language_server`, the
Antigravity CLI `agy`, and the Google Antigravity VS Code extension).

It mirrors the original module-for-module, keeps the same interactive TUI,
the same backups and the same, fully reversible patches.

## Build

Requires a C++17 compiler and CMake ≥ 3.15. No third-party libraries.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

The executable is `build/open_ag_patcher` (`open_ag_patcher.exe` on Windows).

Run it with no arguments for the interactive menu, or pass a path to a target
(a folder or `main.js` / `language_server` / `agy`) to preselect it:

```bash
./build/open_ag_patcher "/usr/share/antigravity-ide"
```

`--selftest` validates every binary-signature gate (synthesize → patch →
detect) and exits:

```bash
./build/open_ag_patcher --selftest
```

> Patching system install locations needs root/Administrator. On Windows the
> program self-elevates (UAC); on POSIX it offers to relaunch with `sudo`.

## Layout (maps to the Python package)

| C++ file | Python source |
|---|---|
| `src/main.cpp` | `source/main.py` |
| `src/cli.cpp` | `source/patcher/cli.py` |
| `src/constants.hpp` | `source/patcher/constants.py` |
| `src/console.cpp` | `source/patcher/utils/console.py` |
| `src/platform.cpp` | `source/patcher/utils/admin.py` + subprocess/urllib/webbrowser helpers |
| `src/fileutil.cpp` | `source/patcher/utils/file.py` + path/glob helpers |
| `src/atomic.cpp` | `source/patcher/utils/atomic.py` |
| `src/captcha.cpp` | `source/patcher/utils/captcha.py` |
| `src/update.cpp` | `source/patcher/utils/update.py` |
| `src/prompts.cpp` | console-input helpers from `cli.py` |
| `src/ide.cpp` | `source/patcher/ide/{discovery,patcher}.py` |
| `src/agy.cpp` | `source/patcher/agy/{discovery,patcher}.py` |
| `src/manager.cpp` | `source/patcher/manager/{discovery,patcher}.py` |
| `src/vscode.cpp` | `source/patcher/vscode/{discovery,patcher}.py` |
| `src/bytepattern.cpp` | the `re`-based `Gate`/`MultiGate` machine-code matcher |
| `src/sha256.cpp`, `src/json.cpp`, `src/version.cpp` | replace `hashlib`, `json`, `packaging.version` |

## Notes on the port

- **Binary signature patching.** Python drives this with the `re` module over
  raw byte patterns. `std::regex` is unreliable on binary data containing NUL
  bytes, so `bytepattern.cpp` implements a small backtracking matcher for the
  exact subset the signatures use (`\xNN`, `.`, `[...]` with ranges,
  `(?:a|b)`, `{m,n}`). Patterns are copied verbatim from the Python source.
- **Text patching** (`main.js`, `extension.js`) uses `std::regex` (ECMAScript)
  since those targets are plain text.
- **No external dependencies.** SHA-256, JSON parsing, the asar header reader
  and version comparison are implemented locally. The optional GitHub update
  check shells out to `curl`; if `curl` is missing or offline it degrades to
  the same "network error" notice as the original.
- **Platform specifics** (Windows registry + UAC elevation, macOS
  codesign/chflags/xattr/plist, POSIX `sudo`/`chown`, ANSI console, atomic
  replace) are behind `#ifdef`s, matching the Python behaviour per OS.

This port carries over the upstream GPL-3.0 license (see `../LICENSE`).
