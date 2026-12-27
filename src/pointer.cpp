#include "jdiff/pointer.hpp"

#include <charconv>
#include <stdexcept>

namespace jdiff {

std::string escape_pointer_token(std::string_view token) {
    std::string out;
    out.reserve(token.size());
    for (char c : token) {
        if (c == '~') out.append("~0");
        else if (c == '/') out.append("~1");
        else out.push_back(c);
    }
    return out;
}

std::string unescape_pointer_token(std::string_view token) {
    std::string out;
    out.reserve(token.size());
    for (std::size_t i = 0; i < token.size(); ++i) {
        if (token[i] != '~') {
            out.push_back(token[i]);
            continue;
        }
        if (i + 1 >= token.size()) {
            throw std::runtime_error("invalid JSON pointer escape: trailing '~'");
        }
        char next = token[++i];
        if (next == '0') out.push_back('~');
        else if (next == '1') out.push_back('/');
        else throw std::runtime_error(std::string("invalid JSON pointer escape: ~") + next);
    }
    return out;
}

std::vector<std::string> parse_pointer(std::string_view pointer) {
    std::vector<std::string> tokens;
    if (pointer.empty()) {
        return tokens;
    }
    if (pointer.front() != '/') {
        throw std::runtime_error("JSON pointer must be empty or start with '/'");
    }
    std::size_t pos = 1;
    while (true) {
        std::size_t slash = pointer.find('/', pos);
        if (slash == std::string_view::npos) {
            tokens.push_back(unescape_pointer_token(pointer.substr(pos)));
            break;
        }
        tokens.push_back(unescape_pointer_token(pointer.substr(pos, slash - pos)));
        pos = slash + 1;
    }
    return tokens;
}

std::string format_pointer(const std::vector<std::string>& tokens) {
    std::string out;
    for (const auto& t : tokens) {
        out.push_back('/');
        out.append(escape_pointer_token(t));
    }
    return out;
}

std::size_t parse_array_index(std::string_view token, std::size_t size, bool allow_append) {
    if (token == "-") {
        if (allow_append) {
            return size;
        }
        throw std::runtime_error("'-' array index is only allowed for add operations");
    }
    if (token.empty() || (token.size() > 1 && token.front() == '0')) {
        throw std::runtime_error("invalid array index: " + std::string(token));
    }
    for (char c : token) {
        if (c < '0' || c > '9') {
            throw std::runtime_error("invalid array index: " + std::string(token));
        }
    }
    std::size_t idx = 0;
    auto res = std::from_chars(token.data(), token.data() + token.size(), idx);
    if (res.ec != std::errc{} || res.ptr != token.data() + token.size()) {
        throw std::runtime_error("array index out of range: " + std::string(token));
    }
    return idx;
}

const JsonValue& resolve_pointer(const JsonValue& root, std::string_view pointer) {
    const JsonValue* cur = &root;
    for (const auto& token : parse_pointer(pointer)) {
        if (cur->is_object()) {
            const auto& obj = cur->as_object();
            auto it = obj.find(token);
            if (it == obj.end()) {
                throw std::runtime_error("object member not found: " + token);
            }
            cur = &it->second;
        } else if (cur->is_array()) {
            const auto& arr = cur->as_array();
            std::size_t idx = parse_array_index(token, arr.size(), false);
            if (idx >= arr.size()) {
                throw std::runtime_error("array index out of bounds: " + token);
            }
            cur = &arr[idx];
        } else {
            throw std::runtime_error("cannot traverse scalar value at token: " + token);
        }
    }
    return *cur;
}

JsonValue& resolve_pointer_mut(JsonValue& root, std::string_view pointer) {
    JsonValue* cur = &root;
    for (const auto& token : parse_pointer(pointer)) {
        if (cur->is_object()) {
            auto& obj = cur->as_object();
            auto it = obj.find(token);
            if (it == obj.end()) {
                throw std::runtime_error("object member not found: " + token);
            }
            cur = &it->second;
        } else if (cur->is_array()) {
            auto& arr = cur->as_array();
            std::size_t idx = parse_array_index(token, arr.size(), false);
            if (idx >= arr.size()) {
                throw std::runtime_error("array index out of bounds: " + token);
            }
            cur = &arr[idx];
        } else {
            throw std::runtime_error("cannot traverse scalar value at token: " + token);
        }
    }
    return *cur;
}

}  // namespace jdiff
