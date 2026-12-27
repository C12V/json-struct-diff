#pragma once

#include "jdiff/json.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace jdiff {

struct DiffOptions {
    std::vector<std::string> ignore_globs;
    std::vector<std::string> array_keys;
    bool emit_test_ops = false;
};

bool glob_match_path(std::string_view pattern, std::string_view path) noexcept;
JsonValue::Array compute_diff(const JsonValue& source,
                              const JsonValue& target,
                              const DiffOptions& options = {});
JsonValue apply_patch(const JsonValue& document, const JsonValue::Array& patch);

}  // namespace jdiff
