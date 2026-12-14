// bytepattern.hpp — binary signature matcher + Gate/MultiGate.
//
// The Python patcher scans Go machine code with the `re` module using raw byte
// patterns. std::regex is unreliable on binary data containing NUL bytes, so we
// implement a small backtracking matcher for exactly the subset the signatures
// use:
//
//   \xNN          one literal byte (NN = two hex digits)
//   .             any single byte (Python patterns always use re.S)
//   [ ... ]       a byte class of \xNN items and \xNN-\xNN ranges
//   (?: a | b )   a non-capturing group with alternatives
//   { m , n }     bounded repetition applied to the preceding group
//
// Patterns are written in C++ raw string literals (R"(...)") so that the
// backslash-x-digits stay as plain characters for THIS parser to interpret,
// identical to the Python source and free of C++ escape merging.
#pragma once

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace patcher {

// Compiled pattern. Thread-unsafe to mutate but fine to share read-only.
class BytePattern {
public:
    explicit BytePattern(const std::string& pattern);

    // First match at or after `from`. Returns true and sets out_start/out_len
    // (match length) on success.
    bool search(const std::string& data, std::size_t from, std::size_t& out_start,
                std::size_t& out_len) const;

    // All non-overlapping match start positions (advancing by match length,
    // at least 1), like Python's finditer.
    std::vector<std::size_t> finditer_starts(const std::string& data) const;

    // Produces one concrete byte string that this pattern matches (literals as
    // themselves, wildcards/classes as a fixed filler, groups via their first
    // alternative repeated min times). Used by the gate self-test.
    std::string example() const;

private:
    struct Node;
    using NodeList = std::vector<Node>;

    struct Node {
        enum class Kind { Byte, Any, Class, Group } kind;
        unsigned char byte = 0;              // Kind::Byte
        bool cls[256] = {};                  // Kind::Class
        std::vector<NodeList> alts;          // Kind::Group alternatives
        int min_rep = 1;                     // Kind::Group repetition
        int max_rep = 1;
    };

    // Tries to match the node sequence starting at nodes[idx] against data at
    // position pos. On success returns true and sets end to the position just
    // past the whole sequence.
    static bool match_seq(const NodeList& nodes, std::size_t idx, const std::string& data,
                          std::size_t pos, std::size_t& end);

    NodeList root_;
};

// ----------------------------------------------------------------------- Gate
// Байт-сигнатурный патчинг машинного кода. A Gate carries an unpatched
// signature, the patched signature, the bytes to write (`fix`) and the offset
// from the match start at which to write them.
struct GateMatch {
    std::string kind;                 // "patched" | "unpatched"
    std::vector<std::size_t> offsets; // file offsets to write at
    const struct Gate* gate;          // concrete gate carrying fix/desc
};

struct Gate {
    BytePattern sig;
    BytePattern patched;
    std::string fix;
    std::size_t offset;
    std::string desc;

    Gate(const std::string& sig_pat, const std::string& patched_pat,
         const std::string& fix_bytes, std::size_t off, const std::string& description)
        : sig(sig_pat), patched(patched_pat), fix(fix_bytes), offset(off), desc(description) {}

    // ('patched'|'unpatched', [offsets]). Multiple unpatched matches are patched
    // all (Go may compile one function into several instances). Throws
    // LookupError if neither signature is present.
    GateMatch find_all(const std::string& data) const;

    // Single-match variant with uniqueness check (used by the manager gate):
    // throws if the unpatched signature matches more than once.
    GateMatch find_unique(const std::string& data) const;
};

// Raised when a signature is absent (unknown/unsupported build).
class LookupError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// One logical gate whose machine code differs per CPU arch / build. Declares
// one Gate per variant and resolves every matching sub-gate (finditer style)
// or exactly one (search style, for the manager).
struct MultiGate {
    std::vector<Gate> gates;
    std::string desc;

    MultiGate(std::vector<Gate> g, const std::string& description)
        : gates(std::move(g)), desc(description) {}

    // All matching sub-gates, each via find_all. Throws LookupError if none
    // matched.
    std::vector<GateMatch> resolve_all(const std::string& data) const;

    // Exactly one match via find_unique (first gate that matches wins).
    GateMatch resolve_one(const std::string& data) const;
};

}  // namespace patcher
