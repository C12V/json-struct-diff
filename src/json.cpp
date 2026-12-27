#include "jdiff/json.hpp"

#include <charconv>
#include <cmath>
#include <sstream>

namespace jdiff {
namespace {

constexpr std::size_t kMaxDepth = 512;

void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view input) : input_(input) {}

    JsonValue parse() {
        skip_ws();
        JsonValue val = parse_value(0);
        skip_ws();
        if (pos_ != input_.size()) {
            fail("unexpected trailing token");
        }
        return val;
    }

private:
    [[noreturn]] void fail(const std::string& msg) const {
        throw JsonError(msg, line_, col_);
    }

    char peek() const noexcept {
        return pos_ < input_.size() ? input_[pos_] : '\0';
    }

    char advance() noexcept {
        char c = input_[pos_++];
        if (c == '\n') {
            ++line_;
            col_ = 1;
        } else {
            ++col_;
        }
        return c;
    }

    void skip_ws() noexcept {
        while (pos_ < input_.size()) {
            char c = input_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                advance();
            } else {
                break;
            }
        }
    }

    bool consume(std::string_view lit) {
        if (input_.substr(pos_, lit.size()) != lit) {
            return false;
        }
        for (std::size_t i = 0; i < lit.size(); ++i) {
            advance();
        }
        return true;
    }

    std::uint32_t parse_hex4() {
        if (pos_ + 4 > input_.size()) {
            fail("truncated unicode escape");
        }
        std::uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = advance();
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') val |= static_cast<std::uint32_t>(c - 'A' + 10);
            else fail("invalid hex digit in unicode escape");
        }
        return val;
    }

    std::string parse_string() {
        if (pos_ >= input_.size() || peek() != '"') {
            fail("expected '\"'");
        }
        advance();
        std::string out;
        while (pos_ < input_.size()) {
            unsigned char c = static_cast<unsigned char>(advance());
            if (c == '"') {
                return out;
            }
            if (c < 0x20) {
                fail("unescaped control character in string");
            }
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= input_.size()) {
                fail("unterminated escape sequence");
            }
            char esc = advance();
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp = parse_hex4();
                    if (cp >= 0xD800u && cp <= 0xDBFFu) {
                        // UTF-16 surrogate pair must be followed immediately by low surrogate \uDC00..\uDFFF
                        if (!consume("\\u")) {
                            fail("unpaired high surrogate in unicode escape");
                        }
                        std::uint32_t low = parse_hex4();
                        if (low < 0xDC00u || low > 0xDFFFu) {
                            fail("invalid low surrogate in unicode escape");
                        }
                        cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                    } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                        fail("unexpected low surrogate in unicode escape");
                    }
                    append_utf8(out, cp);
                    break;
                }
                default:
                    fail(std::string("invalid escape character: \\") + esc);
            }
        }
        fail("unterminated string literal");
    }

    JsonValue parse_number() {
        std::size_t start = pos_;
        if (peek() == '-') advance();
        if (pos_ >= input_.size()) fail("invalid number");

        if (peek() == '0') {
            advance();
            if (pos_ < input_.size() && peek() >= '0' && peek() <= '9') {
                fail("leading zeros are not allowed in JSON numbers");
            }
        } else if (peek() >= '1' && peek() <= '9') {
            while (pos_ < input_.size() && peek() >= '0' && peek() <= '9') advance();
        } else {
            fail("invalid number");
        }

        bool is_float = false;
        if (pos_ < input_.size() && peek() == '.') {
            is_float = true;
            advance();
            if (pos_ >= input_.size() || peek() < '0' || peek() > '9') {
                fail("expected digit after decimal point");
            }
            while (pos_ < input_.size() && peek() >= '0' && peek() <= '9') advance();
        }

        if (pos_ < input_.size() && (peek() == 'e' || peek() == 'E')) {
            is_float = true;
            advance();
            if (pos_ < input_.size() && (peek() == '+' || peek() == '-')) advance();
            if (pos_ >= input_.size() || peek() < '0' || peek() > '9') {
                fail("expected digit in exponent");
            }
            while (pos_ < input_.size() && peek() >= '0' && peek() <= '9') advance();
        }

        std::string_view token = input_.substr(start, pos_ - start);
        if (!is_float) {
            std::int64_t iv = 0;
            auto res = std::from_chars(token.data(), token.data() + token.size(), iv);
            if (res.ec == std::errc{} && res.ptr == token.data() + token.size()) {
                return JsonValue(iv);
            }
        }
        double dv = 0.0;
        auto res = std::from_chars(token.data(), token.data() + token.size(), dv);
        if (res.ec != std::errc{} || res.ptr != token.data() + token.size() || !std::isfinite(dv)) {
            fail("number out of range");
        }
        return JsonValue(dv);
    }

    JsonValue parse_array(std::size_t depth) {
        if (depth >= kMaxDepth) fail("maximum nesting depth exceeded");
        advance();
        skip_ws();
        JsonValue::Array arr;
        if (pos_ < input_.size() && peek() == ']') {
            advance();
            return JsonValue(std::move(arr));
        }
        while (true) {
            skip_ws();
            arr.push_back(parse_value(depth + 1));
            skip_ws();
            if (pos_ >= input_.size()) fail("unterminated array");
            char c = advance();
            if (c == ']') return JsonValue(std::move(arr));
            if (c != ',') fail("expected ',' or ']' in array");
        }
    }

    JsonValue parse_object(std::size_t depth) {
        if (depth >= kMaxDepth) fail("maximum nesting depth exceeded");
        advance();
        skip_ws();
        JsonValue::Object obj;
        if (pos_ < input_.size() && peek() == '}') {
            advance();
            return JsonValue(std::move(obj));
        }
        while (true) {
            skip_ws();
            if (pos_ >= input_.size() || peek() != '"') {
                fail("expected string key in object");
            }
            std::string key = parse_string();
            skip_ws();
            if (pos_ >= input_.size() || advance() != ':') {
                fail("expected ':' after object key");
            }
            skip_ws();
            obj.insert_or_assign(std::move(key), parse_value(depth + 1));
            skip_ws();
            if (pos_ >= input_.size()) fail("unterminated object");
            char c = advance();
            if (c == '}') return JsonValue(std::move(obj));
            if (c != ',') fail("expected ',' or '}' in object");
        }
    }

    JsonValue parse_value(std::size_t depth) {
        if (pos_ >= input_.size()) fail("unexpected end of input");
        char c = peek();
        if (c == '{') return parse_object(depth);
        if (c == '[') return parse_array(depth);
        if (c == '"') return JsonValue(parse_string());
        if (c == '-' || (c >= '0' && c <= '9')) return parse_number();
        if (consume("true")) return JsonValue(true);
        if (consume("false")) return JsonValue(false);
        if (consume("null")) return JsonValue(nullptr);
        fail(std::string("unexpected character: '") + c + "'");
    }

    std::string_view input_;
    std::size_t pos_ = 0;
    std::size_t line_ = 1;
    std::size_t col_ = 1;
};

void write_escaped_string(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b"); break;
            case '\f': out.append("\\f"); break;
            case '\n': out.append("\\n"); break;
            case '\r': out.append("\\r"); break;
            case '\t': out.append("\\t"); break;
            default:
                if (c < 0x20) {
                    static constexpr char kHex[] = "0123456789abcdef";
                    out.append("\\u00");
                    out.push_back(kHex[(c >> 4) & 0x0fu]);
                    out.push_back(kHex[c & 0x0fu]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

void write_value(std::string& out, const JsonValue& v, int indent, int level) {
    auto newline_indent = [&](int lv) {
        if (indent > 0) {
            out.push_back('\n');
            out.append(static_cast<std::size_t>(indent * lv), ' ');
        }
    };

    switch (v.type()) {
        case JsonValue::Type::Null:
            out.append("null");
            return;
        case JsonValue::Type::Bool:
            out.append(v.as_bool() ? "true" : "false");
            return;
        case JsonValue::Type::Int: {
            char buf[32];
            auto res = std::to_chars(buf, buf + sizeof(buf), v.as_int());
            out.append(buf, static_cast<std::size_t>(res.ptr - buf));
            return;
        }
        case JsonValue::Type::Double: {
            char buf[64];
            auto res = std::to_chars(buf, buf + sizeof(buf), v.as_double());
            std::string_view s(buf, static_cast<std::size_t>(res.ptr - buf));
            out.append(s);
            // Keep integral-valued doubles distinguishable from int64 across JSON round-trips
            if (s.find('.') == std::string_view::npos &&
                s.find('e') == std::string_view::npos &&
                s.find('E') == std::string_view::npos) {
                out.append(".0");
            }
            return;
        }
        case JsonValue::Type::String:
            write_escaped_string(out, v.as_string());
            return;
        case JsonValue::Type::Array: {
            const auto& arr = v.as_array();
            if (arr.empty()) {
                out.append("[]");
                return;
            }
            out.push_back('[');
            for (std::size_t i = 0; i < arr.size(); ++i) {
                if (i > 0) out.push_back(',');
                newline_indent(level + 1);
                write_value(out, arr[i], indent, level + 1);
            }
            newline_indent(level);
            out.push_back(']');
            return;
        }
        case JsonValue::Type::Object: {
            const auto& obj = v.as_object();
            if (obj.empty()) {
                out.append("{}");
                return;
            }
            out.push_back('{');
            bool first = true;
            for (const auto& [k, val] : obj) {
                if (!first) out.push_back(',');
                first = false;
                newline_indent(level + 1);
                write_escaped_string(out, k);
                out.append(indent > 0 ? ": " : ":");
                write_value(out, val, indent, level + 1);
            }
            newline_indent(level);
            out.push_back('}');
            return;
        }
    }
}

}  // namespace

JsonError::JsonError(std::string message, std::size_t line, std::size_t column)
    : std::runtime_error(line > 0 ? (message + " (line " + std::to_string(line) +
                                     ", col " + std::to_string(column) + ")")
                                  : message),
      line_(line),
      column_(column) {}

bool JsonValue::operator==(const JsonValue& other) const noexcept {
    return data_ == other.data_;
}

JsonValue parse_json(std::string_view input) {
    JsonParser parser(input);
    return parser.parse();
}

std::string serialize_json(const JsonValue& value, int indent) {
    std::string out;
    write_value(out, value, indent, 0);
    return out;
}

}  // namespace jdiff
