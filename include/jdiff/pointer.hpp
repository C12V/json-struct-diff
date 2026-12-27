#pragma once

#include "jdiff/json.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace jdiff {

std::string escape_pointer_token(std::string_view token);
std::string unescape_pointer_token(std::string_view token);
std::vector<std::string> parse_pointer(std::string_view pointer);
std::string format_pointer(const std::vector<std::string>& tokens);
std::size_t parse_array_index(std::string_view token, std::size_t size, bool allow_append);

const JsonValue& resolve_pointer(const JsonValue& root, std::string_view pointer);
JsonValue& resolve_pointer_mut(JsonValue& root, std::string_view pointer);

}  // namespace jdiff
