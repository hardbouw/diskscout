#include "core/json.h"

#include <charconv>
#include <cmath>
#include <cstring>

namespace ds {
namespace {

constexpr int kMaxNesting = 64;

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    bool parseDocument(JsonValue& out) {
        skipSpace();
        if (pos_ + 3 <= text_.size() && std::memcmp(text_.data() + pos_, "\xEF\xBB\xBF", 3) == 0) {
            pos_ += 3;  // a UTF-8 byte-order mark, as Notepad writes
            skipSpace();
        }
        if (!parseValue(out, 0)) return false;
        skipSpace();
        return pos_ == text_.size();
    }

private:
    void skipSpace() {
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c != ' ' && c != '\t' && c != '\n' && c != '\r') break;
            ++pos_;
        }
    }

    bool literal(const char* word) {
        size_t length = std::strlen(word);
        if (text_.compare(pos_, length, word) != 0) return false;
        pos_ += length;
        return true;
    }

    bool parseValue(JsonValue& out, int depth) {
        if (depth > kMaxNesting || pos_ >= text_.size()) return false;
        char c = text_[pos_];
        if (c == '{') return parseObject(out, depth);
        if (c == '[') return parseArray(out, depth);
        if (c == '"') {
            out.type = JsonValue::Type::String;
            return parseString(out.string);
        }
        if (literal("true")) { out.type = JsonValue::Type::Bool; out.boolean = true; return true; }
        if (literal("false")) { out.type = JsonValue::Type::Bool; out.boolean = false; return true; }
        if (literal("null")) { out.type = JsonValue::Type::Null; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber(out);
        // Python writes these for non-finite numbers; accept them as numbers.
        if (literal("NaN")) { out.type = JsonValue::Type::Number; out.number = std::nan(""); return true; }
        if (literal("Infinity")) { out.type = JsonValue::Type::Number; out.number = HUGE_VAL; return true; }
        if (literal("-Infinity")) { out.type = JsonValue::Type::Number; out.number = -HUGE_VAL; return true; }
        return false;
    }

    bool parseObject(JsonValue& out, int depth) {
        out.type = JsonValue::Type::Object;
        ++pos_;
        skipSpace();
        if (pos_ < text_.size() && text_[pos_] == '}') { ++pos_; return true; }
        while (true) {
            skipSpace();
            if (pos_ >= text_.size() || text_[pos_] != '"') return false;
            std::wstring key;
            if (!parseString(key)) return false;
            skipSpace();
            if (pos_ >= text_.size() || text_[pos_] != ':') return false;
            ++pos_;
            skipSpace();
            out.object.emplace_back(std::move(key), JsonValue{});
            if (!parseValue(out.object.back().second, depth + 1)) return false;
            skipSpace();
            if (pos_ >= text_.size()) return false;
            if (text_[pos_] == ',') { ++pos_; continue; }
            if (text_[pos_] == '}') { ++pos_; return true; }
            return false;
        }
    }

    bool parseArray(JsonValue& out, int depth) {
        out.type = JsonValue::Type::Array;
        ++pos_;
        skipSpace();
        if (pos_ < text_.size() && text_[pos_] == ']') { ++pos_; return true; }
        while (true) {
            skipSpace();
            out.array.emplace_back();
            if (!parseValue(out.array.back(), depth + 1)) return false;
            skipSpace();
            if (pos_ >= text_.size()) return false;
            if (text_[pos_] == ',') { ++pos_; continue; }
            if (text_[pos_] == ']') { ++pos_; return true; }
            return false;
        }
    }

    bool parseNumber(JsonValue& out) {
        size_t start = pos_;
        if (text_[pos_] == '-') ++pos_;
        bool integral = true;
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c >= '0' && c <= '9') { ++pos_; continue; }
            if (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') { integral = false; ++pos_; continue; }
            break;
        }
        const char* first = text_.data() + start;
        const char* last = text_.data() + pos_;
        out.type = JsonValue::Type::Number;
        if (integral) {
            auto result = std::from_chars(first, last, out.integer);
            if (result.ec == std::errc() && result.ptr == last) {
                out.integral = true;
                out.number = static_cast<double>(out.integer);
                return true;
            }
        }
        auto result = std::from_chars(first, last, out.number);
        return result.ec == std::errc() && result.ptr == last;
    }

    bool hex4(unsigned& value) {
        if (pos_ + 4 > text_.size()) return false;
        value = 0;
        for (int i = 0; i < 4; ++i) {
            char c = text_[pos_++];
            value <<= 4;
            if (c >= '0' && c <= '9') value |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<unsigned>(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    // Decodes one UTF-8 sequence; invalid bytes become U+FFFD.
    void appendUtf8(std::wstring& out) {
        unsigned char lead = static_cast<unsigned char>(text_[pos_++]);
        unsigned codePoint = 0xFFFD;
        int extra = 0;
        if (lead >= 0xC2 && lead <= 0xDF) { codePoint = lead & 0x1Fu; extra = 1; }
        else if (lead >= 0xE0 && lead <= 0xEF) { codePoint = lead & 0x0Fu; extra = 2; }
        else if (lead >= 0xF0 && lead <= 0xF4) { codePoint = lead & 0x07u; extra = 3; }
        else { out.push_back(L'\xFFFD'); return; }
        for (int i = 0; i < extra; ++i) {
            if (pos_ >= text_.size() || (static_cast<unsigned char>(text_[pos_]) & 0xC0) != 0x80) {
                out.push_back(L'\xFFFD');
                return;
            }
            codePoint = (codePoint << 6) | (static_cast<unsigned char>(text_[pos_++]) & 0x3Fu);
        }
        if (codePoint >= 0x10000) {
            codePoint -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (codePoint >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (codePoint & 0x3FF)));
        } else {
            out.push_back(static_cast<wchar_t>(codePoint));
        }
    }

    bool parseString(std::wstring& out) {
        ++pos_;  // opening quote
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c == '"') { ++pos_; return true; }
            if (static_cast<unsigned char>(c) < 0x20) return false;
            if (c != '\\') {
                if (static_cast<unsigned char>(c) < 0x80) { out.push_back(static_cast<wchar_t>(c)); ++pos_; }
                else appendUtf8(out);
                continue;
            }
            if (++pos_ >= text_.size()) return false;
            char e = text_[pos_++];
            switch (e) {
            case '"': out.push_back(L'"'); break;
            case '\\': out.push_back(L'\\'); break;
            case '/': out.push_back(L'/'); break;
            case 'b': out.push_back(L'\b'); break;
            case 'f': out.push_back(L'\f'); break;
            case 'n': out.push_back(L'\n'); break;
            case 'r': out.push_back(L'\r'); break;
            case 't': out.push_back(L'\t'); break;
            case 'u': {
                unsigned unit;
                if (!hex4(unit)) return false;
                out.push_back(static_cast<wchar_t>(unit));  // surrogates kept as they are
                break;
            }
            default: return false;
            }
        }
        return false;
    }

    const std::string& text_;
    size_t pos_ = 0;
};

}  // namespace

const JsonValue* JsonValue::get(const std::wstring& key) const {
    if (type != Type::Object) return nullptr;
    for (auto it = object.rbegin(); it != object.rend(); ++it) {
        if (it->first == key) return &it->second;
    }
    return nullptr;
}

bool parseJson(const std::string& utf8, JsonValue& out) {
    out = JsonValue{};
    Parser parser(utf8);
    return parser.parseDocument(out);
}

void appendJsonString(std::string& out, const std::wstring& text) {
    static const char kHex[] = "0123456789abcdef";
    out.push_back('"');
    for (wchar_t c : text) {
        switch (c) {
        case L'"': out += "\\\""; break;
        case L'\\': out += "\\\\"; break;
        case L'\n': out += "\\n"; break;
        case L'\r': out += "\\r"; break;
        case L'\t': out += "\\t"; break;
        case L'\b': out += "\\b"; break;
        case L'\f': out += "\\f"; break;
        default:
            if (c < 0x20 || c > 0x7E) {
                unsigned unit = static_cast<unsigned>(c);
                out += "\\u";
                out.push_back(kHex[(unit >> 12) & 0xF]);
                out.push_back(kHex[(unit >> 8) & 0xF]);
                out.push_back(kHex[(unit >> 4) & 0xF]);
                out.push_back(kHex[unit & 0xF]);
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
}

void appendJsonNumber(std::string& out, int64_t value) {
    char buffer[32];
    auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

void appendJsonNumber(std::string& out, double value) {
    if (!std::isfinite(value)) {
        out += "0";
        return;
    }
    char buffer[64];
    auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    std::string text(buffer, result.ptr);
    // Keep it a float in Python's eyes ("1731850000" would load as an int; both work, but match).
    if (text.find_first_of(".eE") == std::string::npos) text += ".0";
    out += text;
}

}  // namespace ds
