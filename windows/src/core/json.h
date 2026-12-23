// A small JSON reader and writer for the cache and settings files.
//
// Strings are UTF-16, as everywhere else in the app. The writer escapes every non-ASCII
// UTF-16 unit as \uXXXX, as Python's json.dump does, so app.py reads the files whatever
// its code page, and file names with unpaired surrogates (possible on NTFS) round-trip.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ds {

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0;
    bool integral = false;    // the number was written without a fraction or exponent
    int64_t integer = 0;      // its exact value when integral
    std::wstring string;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::wstring, JsonValue>> object;

    bool isNumber() const { return type == Type::Number; }
    // Members by key (the last one wins, as in Python); nullptr when missing or not an object.
    const JsonValue* get(const std::wstring& key) const;
    int64_t asInt64() const { return integral ? integer : static_cast<int64_t>(number); }
};

// Parses UTF-8 JSON. Returns false on any syntax error.
bool parseJson(const std::string& utf8, JsonValue& out);

// Appends JSON text (ASCII only) to `out`.
void appendJsonString(std::string& out, const std::wstring& text);
void appendJsonNumber(std::string& out, int64_t value);
void appendJsonNumber(std::string& out, double value);

}  // namespace ds
