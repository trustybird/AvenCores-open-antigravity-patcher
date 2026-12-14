// json.hpp — minimal JSON parser (replaces Python's json module).
// Supports objects, arrays, strings (with escapes), numbers, bool, null —
// enough for package.json, the asar header and the GitHub releases API.
#pragma once

#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace patcher {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<JsonValue> arr;
    std::map<std::string, JsonValue> obj;

    bool is_object() const { return type == Type::Object; }
    bool is_string() const { return type == Type::String; }
    bool is_number() const { return type == Type::Number; }

    // Returns nullptr when this is not an object or the key is absent.
    const JsonValue* get(const std::string& key) const;

    // Like Python's data.get(key, "") for string fields.
    std::string get_string(const std::string& key) const;
};

class JsonParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Throws JsonParseError on malformed input.
JsonValue json_parse(const std::string& text);

}  // namespace patcher
