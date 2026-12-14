// bytepattern.cpp — binary signature matcher + Gate/MultiGate
#include "bytepattern.hpp"

#include <functional>

namespace patcher {

namespace {

int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Parses \xNN at p[i..]; advances i past it; returns the byte value.
unsigned char parse_hex_byte(const std::string& p, std::size_t& i) {
    // Expects p[i]=='\\', p[i+1]=='x', then two hex digits.
    if (i + 4 > p.size())
        throw std::runtime_error("truncated \\x escape in byte pattern");
    if (p[i] != '\\' || p[i + 1] != 'x')
        throw std::runtime_error("expected \\x in byte pattern");
    int hi = hexval(p[i + 2]);
    int lo = hexval(p[i + 3]);
    if (hi < 0 || lo < 0) throw std::runtime_error("bad hex in byte pattern");
    i += 4;
    return static_cast<unsigned char>((hi << 4) | lo);
}

}  // namespace

// --------------------------------------------------------------- compilation
// The mini-syntax compiler is implemented directly in the constructor because
// Node is a private nested type of BytePattern. It is a recursive-descent parse
// producing a sequence of nodes until end-of-input or a group delimiter.
BytePattern::BytePattern(const std::string& pattern) {
    const std::string& p = pattern;
    std::size_t i = 0;

    // Recursive lambda to parse a sequence until end or a group delimiter.
    std::function<NodeList(bool)> parse_seq = [&](bool in_group) -> NodeList {
        NodeList seq;
        while (i < p.size()) {
            char c = p[i];
            if (in_group && (c == '|' || c == ')')) break;

            if (c == '\\') {
                Node n;
                n.kind = Node::Kind::Byte;
                n.byte = parse_hex_byte(p, i);
                seq.push_back(std::move(n));
            } else if (c == '.') {
                Node n;
                n.kind = Node::Kind::Any;
                ++i;
                seq.push_back(std::move(n));
            } else if (c == '[') {
                ++i;  // consume '['
                Node n;
                n.kind = Node::Kind::Class;
                while (i < p.size() && p[i] != ']') {
                    unsigned char lo = parse_hex_byte(p, i);
                    if (i < p.size() && p[i] == '-') {
                        ++i;  // consume '-'
                        unsigned char hi = parse_hex_byte(p, i);
                        for (int v = lo; v <= hi; ++v) n.cls[v] = true;
                    } else {
                        n.cls[lo] = true;
                    }
                }
                if (i >= p.size() || p[i] != ']')
                    throw std::runtime_error("byte pattern: unterminated class");
                ++i;  // consume ']'
                seq.push_back(std::move(n));
            } else if (c == '(') {
                // Expect "(?:"
                if (p.compare(i, 3, "(?:") != 0)
                    throw std::runtime_error("byte pattern: only (?:...) groups supported");
                i += 3;
                Node n;
                n.kind = Node::Kind::Group;
                n.alts.push_back(parse_seq(true));
                while (i < p.size() && p[i] == '|') {
                    ++i;  // consume '|'
                    n.alts.push_back(parse_seq(true));
                }
                if (i >= p.size() || p[i] != ')')
                    throw std::runtime_error("byte pattern: unterminated group");
                ++i;  // consume ')'
                // Optional {m,n} quantifier.
                if (i < p.size() && p[i] == '{') {
                    ++i;  // consume '{'
                    int m = 0;
                    bool got_m = false;
                    while (i < p.size() && p[i] >= '0' && p[i] <= '9') {
                        m = m * 10 + (p[i] - '0');
                        ++i;
                        got_m = true;
                    }
                    int mx = m;
                    if (i < p.size() && p[i] == ',') {
                        ++i;  // consume ','
                        int q = 0;
                        bool got_q = false;
                        while (i < p.size() && p[i] >= '0' && p[i] <= '9') {
                            q = q * 10 + (p[i] - '0');
                            ++i;
                            got_q = true;
                        }
                        mx = got_q ? q : -1;  // {m,} => unbounded (not used, but handled)
                    }
                    if (i >= p.size() || p[i] != '}')
                        throw std::runtime_error("byte pattern: unterminated quantifier");
                    ++i;  // consume '}'
                    if (!got_m) throw std::runtime_error("byte pattern: bad quantifier");
                    n.min_rep = m;
                    n.max_rep = mx;
                }
                seq.push_back(std::move(n));
            } else {
                throw std::runtime_error(std::string("byte pattern: unexpected char '") + c + "'");
            }
        }
        return seq;
    };

    root_ = parse_seq(false);
    if (i != p.size()) throw std::runtime_error("byte pattern: trailing input");
}

// ------------------------------------------------------------------ matching
bool BytePattern::match_seq(const NodeList& nodes, std::size_t idx, const std::string& data,
                            std::size_t pos, std::size_t& end) {
    if (idx == nodes.size()) {
        end = pos;
        return true;
    }
    const Node& n = nodes[idx];
    switch (n.kind) {
        case Node::Kind::Byte:
            if (pos < data.size() &&
                static_cast<unsigned char>(data[pos]) == n.byte)
                return match_seq(nodes, idx + 1, data, pos + 1, end);
            return false;
        case Node::Kind::Any:
            if (pos < data.size())
                return match_seq(nodes, idx + 1, data, pos + 1, end);
            return false;
        case Node::Kind::Class:
            if (pos < data.size() &&
                n.cls[static_cast<unsigned char>(data[pos])])
                return match_seq(nodes, idx + 1, data, pos + 1, end);
            return false;
        case Node::Kind::Group: {
            // Greedy backtracking over repetition count and alternatives.
            // match_rep tries to consume `remaining` repetitions, each choosing
            // any alternative, then continues with the rest of the sequence.
            std::function<bool(std::size_t, int)> match_rep =
                [&](std::size_t p, int done) -> bool {
                bool can_stop = done >= n.min_rep;
                bool can_more = (n.max_rep < 0) || (done < n.max_rep);
                // Greedy: try to consume one more repetition first.
                if (can_more) {
                    for (const NodeList& alt : n.alts) {
                        std::size_t after = 0;
                        if (match_seq(alt, 0, data, p, after)) {
                            // Avoid infinite loop on zero-width alternatives.
                            if (after > p || n.max_rep >= 0) {
                                if (match_rep(after, done + 1)) return true;
                            }
                        }
                    }
                }
                if (can_stop) {
                    return match_seq(nodes, idx + 1, data, p, end);
                }
                return false;
            };
            return match_rep(pos, 0);
        }
    }
    return false;
}

bool BytePattern::search(const std::string& data, std::size_t from, std::size_t& out_start,
                         std::size_t& out_len) const {
    for (std::size_t start = from; start <= data.size(); ++start) {
        std::size_t end = 0;
        if (match_seq(root_, 0, data, start, end)) {
            out_start = start;
            out_len = end - start;
            return true;
        }
    }
    return false;
}

std::vector<std::size_t> BytePattern::finditer_starts(const std::string& data) const {
    std::vector<std::size_t> out;
    std::size_t pos = 0;
    while (pos <= data.size()) {
        std::size_t start = 0, len = 0;
        if (!search(data, pos, start, len)) break;
        out.push_back(start);
        pos = start + (len > 0 ? len : 1);
    }
    return out;
}

// ---------------------------------------------------------------- example()
std::string BytePattern::example() const {
    std::string out;
    std::function<void(const NodeList&)> emit = [&](const NodeList& nodes) {
        for (const Node& n : nodes) {
            switch (n.kind) {
                case Node::Kind::Byte:
                    out.push_back(static_cast<char>(n.byte));
                    break;
                case Node::Kind::Any:
                    out.push_back(static_cast<char>(0xAA));
                    break;
                case Node::Kind::Class: {
                    int v = 0;
                    for (int i = 0; i < 256; ++i)
                        if (n.cls[i]) { v = i; break; }
                    out.push_back(static_cast<char>(v));
                    break;
                }
                case Node::Kind::Group: {
                    int reps = n.min_rep > 0 ? n.min_rep : 0;
                    for (int r = 0; r < reps; ++r)
                        if (!n.alts.empty()) emit(n.alts.front());
                    break;
                }
            }
        }
    };
    emit(root_);
    return out;
}

// ---------------------------------------------------------------------- Gate
GateMatch Gate::find_all(const std::string& data) const {
    std::vector<std::size_t> patched_starts = patched.finditer_starts(data);
    if (!patched_starts.empty()) {
        GateMatch m;
        m.kind = "patched";
        for (std::size_t s : patched_starts) m.offsets.push_back(s + offset);
        m.gate = this;
        return m;
    }
    std::vector<std::size_t> starts = sig.finditer_starts(data);
    if (starts.empty())
        throw LookupError("gate signature not found (unsupported version?)");
    GateMatch m;
    m.kind = "unpatched";
    for (std::size_t s : starts) m.offsets.push_back(s + offset);
    m.gate = this;
    return m;
}

GateMatch Gate::find_unique(const std::string& data) const {
    std::size_t start = 0, len = 0;
    if (patched.search(data, 0, start, len)) {
        GateMatch m;
        m.kind = "patched";
        m.offsets.push_back(start + offset);
        m.gate = this;
        return m;
    }
    if (!sig.search(data, 0, start, len))
        throw LookupError("gate signature not found (unsupported version?)");
    std::size_t s2 = 0, l2 = 0;
    if (sig.search(data, start + len, s2, l2))
        throw LookupError("gate signature is not unique — refusing to guess");
    GateMatch m;
    m.kind = "unpatched";
    m.offsets.push_back(start + offset);
    m.gate = this;
    return m;
}

// ------------------------------------------------------------------ MultiGate
std::vector<GateMatch> MultiGate::resolve_all(const std::string& data) const {
    std::vector<GateMatch> matches;
    std::string last_err;
    for (const Gate& g : gates) {
        try {
            matches.push_back(g.find_all(data));
        } catch (const LookupError& e) {
            last_err = e.what();
        }
    }
    if (matches.empty())
        throw LookupError(last_err.empty() ? "no gate signature matched" : last_err);
    return matches;
}

GateMatch MultiGate::resolve_one(const std::string& data) const {
    std::string last_err;
    for (const Gate& g : gates) {
        try {
            return g.find_unique(data);
        } catch (const LookupError& e) {
            last_err = e.what();
        }
    }
    throw LookupError(last_err.empty() ? "no gate signature matched" : last_err);
}

}  // namespace patcher
