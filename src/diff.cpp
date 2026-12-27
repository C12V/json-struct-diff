#include "jdiff/diff.hpp"

#include "jdiff/pointer.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace jdiff {
namespace {

bool match_segment(std::string_view pat, std::string_view text) noexcept {
    std::size_t pi = 0, ti = 0;
    std::size_t star_p = std::string_view::npos;
    std::size_t star_t = 0;
    while (ti < text.size()) {
        if (pi < pat.size() && (pat[pi] == '?' || pat[pi] == text[ti])) {
            ++pi;
            ++ti;
        } else if (pi < pat.size() && pat[pi] == '*') {
            star_p = pi++;
            star_t = ti;
        } else if (star_p != std::string_view::npos) {
            pi = star_p + 1;
            ti = ++star_t;
        } else {
            return false;
        }
    }
    while (pi < pat.size() && pat[pi] == '*') {
        ++pi;
    }
    return pi == pat.size();
}

std::vector<std::string_view> split_segments(std::string_view path) noexcept {
    std::vector<std::string_view> segs;
    if (path.empty()) {
        return segs;
    }
    std::size_t pos = path.front() == '/' ? 1 : 0;
    while (pos <= path.size()) {
        std::size_t slash = path.find('/', pos);
        if (slash == std::string_view::npos) {
            segs.push_back(path.substr(pos));
            break;
        }
        segs.push_back(path.substr(pos, slash - pos));
        pos = slash + 1;
    }
    return segs;
}

bool match_segments_rec(const std::vector<std::string_view>& pat, std::size_t pi,
                        const std::vector<std::string_view>& path, std::size_t ti) noexcept {
    while (pi < pat.size() && ti < path.size()) {
        if (pat[pi] == "**") {
            for (std::size_t next_ti = ti; next_ti <= path.size(); ++next_ti) {
                if (match_segments_rec(pat, pi + 1, path, next_ti)) {
                    return true;
                }
            }
            return false;
        }
        if (!match_segment(pat[pi], path[ti])) {
            return false;
        }
        ++pi;
        ++ti;
    }
    while (pi < pat.size() && pat[pi] == "**") {
        ++pi;
    }
    return pi == pat.size() && ti == path.size();
}

bool is_ignored(std::string_view path, const DiffOptions& options) noexcept {
    for (const auto& glob : options.ignore_globs) {
        if (glob_match_path(glob, path)) {
            return true;
        }
    }
    return false;
}

JsonValue make_op(const char* op, std::string_view path, const JsonValue* value = nullptr) {
    JsonValue::Object obj;
    obj.emplace("op", JsonValue(std::string(op)));
    obj.emplace("path", JsonValue(std::string(path)));
    if (value != nullptr) {
        obj.emplace("value", *value);
    }
    return JsonValue(std::move(obj));
}

std::string canonical_key(const JsonValue& v) {
    return serialize_json(v, 0);
}

std::optional<std::string> choose_array_key(const JsonValue::Array& a,
                                            const JsonValue::Array& b,
                                            std::string_view path,
                                            const DiffOptions& options) {
    for (const auto& spec : options.array_keys) {
        std::string key_name = spec;
        auto colon = spec.find(':');
        if (colon != std::string::npos && !spec.empty() && spec.front() == '/') {
            std::string_view scope = std::string_view(spec).substr(0, colon);
            if (!glob_match_path(scope, path)) {
                continue;
            }
            key_name = spec.substr(colon + 1);
        }
        if (key_name.empty()) {
            continue;
        }

        auto check_unique = [&key_name](const JsonValue::Array& arr) -> bool {
            std::unordered_set<std::string> seen;
            for (const auto& el : arr) {
                if (!el.is_object()) return false;
                auto it = el.as_object().find(key_name);
                if (it == el.as_object().end()) return false;
                if (it->second.is_object() || it->second.is_array() || it->second.is_null()) {
                    return false;
                }
                if (!seen.insert(canonical_key(it->second)).second) {
                    return false;
                }
            }
            return true;
        };

        if ((!a.empty() || !b.empty()) && check_unique(a) && check_unique(b)) {
            return key_name;
        }
    }
    return std::nullopt;
}

void diff_node(const JsonValue& a,
               const JsonValue& b,
               const std::string& path,
               const DiffOptions& options,
               JsonValue::Array& out);

void diff_arrays_by_key(const JsonValue::Array& a,
                        const JsonValue::Array& b,
                        const std::string& path,
                        const std::string& key_name,
                        const DiffOptions& options,
                        JsonValue::Array& out) {
    auto key_of = [&key_name](const JsonValue& el) {
        return canonical_key(el.as_object().at(key_name));
    };

    std::unordered_set<std::string> b_keys;
    b_keys.reserve(b.size() * 2 + 1);
    for (const auto& el : b) {
        b_keys.insert(key_of(el));
    }

    // Track a mutable copy so emitted RFC 6902 indices always stay valid for apply_patch
    JsonValue::Array work = a;
    for (std::size_t i = work.size(); i-- > 0;) {
        if (!b_keys.contains(key_of(work[i]))) {
            std::string ep = path + "/" + std::to_string(i);
            if (!is_ignored(ep, options)) {
                if (options.emit_test_ops) {
                    out.push_back(make_op("test", ep, &work[i]));
                }
                out.push_back(make_op("remove", ep));
            }
            work.erase(work.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }

    for (std::size_t i = 0; i < b.size(); ++i) {
        const std::string target_key = key_of(b[i]);
        std::size_t found = work.size();
        for (std::size_t j = i; j < work.size(); ++j) {
            if (key_of(work[j]) == target_key) {
                found = j;
                break;
            }
        }
        std::string cur_path = path + "/" + std::to_string(i);
        if (found == work.size()) {
            std::string add_path = (i == work.size()) ? (path + "/-") : cur_path;
            out.push_back(make_op("add", add_path, &b[i]));
            work.insert(work.begin() + static_cast<std::ptrdiff_t>(i), b[i]);
            continue;
        }
        if (found != i) {
            JsonValue moved = work[found];
            std::string rem_path = path + "/" + std::to_string(found);
            if (options.emit_test_ops) {
                out.push_back(make_op("test", rem_path, &moved));
            }
            out.push_back(make_op("remove", rem_path));
            work.erase(work.begin() + static_cast<std::ptrdiff_t>(found));
            out.push_back(make_op("add", cur_path, &moved));
            work.insert(work.begin() + static_cast<std::ptrdiff_t>(i), moved);
        }
        diff_node(work[i], b[i], cur_path, options, out);
        work[i] = b[i];
    }
}

void diff_node(const JsonValue& a,
               const JsonValue& b,
               const std::string& path,
               const DiffOptions& options,
               JsonValue::Array& out) {
    if (!path.empty() && is_ignored(path, options)) {
        return;
    }
    if (a == b) {
        return;
    }
    if (a.type() != b.type()) {
        if (options.emit_test_ops) {
            out.push_back(make_op("test", path, &a));
        }
        out.push_back(make_op("replace", path, &b));
        return;
    }

    if (a.is_object()) {
        const auto& oa = a.as_object();
        const auto& ob = b.as_object();
        for (const auto& [k, va] : oa) {
            std::string child_path = path + "/" + escape_pointer_token(k);
            if (is_ignored(child_path, options)) {
                continue;
            }
            auto it = ob.find(k);
            if (it == ob.end()) {
                if (options.emit_test_ops) {
                    out.push_back(make_op("test", child_path, &va));
                }
                out.push_back(make_op("remove", child_path));
            } else {
                diff_node(va, it->second, child_path, options, out);
            }
        }
        for (const auto& [k, vb] : ob) {
            std::string child_path = path + "/" + escape_pointer_token(k);
            if (is_ignored(child_path, options)) {
                continue;
            }
            if (!oa.contains(k)) {
                out.push_back(make_op("add", child_path, &vb));
            }
        }
        return;
    }

    if (a.is_array()) {
        const auto& aa = a.as_array();
        const auto& ab = b.as_array();
        if (auto key = choose_array_key(aa, ab, path, options)) {
            diff_arrays_by_key(aa, ab, path, *key, options, out);
            return;
        }
        std::size_t common = std::min(aa.size(), ab.size());
        for (std::size_t i = 0; i < common; ++i) {
            diff_node(aa[i], ab[i], path + "/" + std::to_string(i), options, out);
        }
        for (std::size_t i = aa.size(); i-- > common;) {
            std::string ep = path + "/" + std::to_string(i);
            if (!is_ignored(ep, options)) {
                if (options.emit_test_ops) {
                    out.push_back(make_op("test", ep, &aa[i]));
                }
                out.push_back(make_op("remove", ep));
            }
        }
        for (std::size_t i = common; i < ab.size(); ++i) {
            std::string ep = path + "/" + std::to_string(i);
            if (!is_ignored(ep, options)) {
                out.push_back(make_op("add", path + "/-", &ab[i]));
            }
        }
        return;
    }

    if (options.emit_test_ops) {
        out.push_back(make_op("test", path, &a));
    }
    out.push_back(make_op("replace", path, &b));
}

JsonValue& resolve_parent(JsonValue& root, const std::vector<std::string>& tokens) {
    JsonValue* cur = &root;
    for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
        const auto& t = tokens[i];
        if (cur->is_object()) {
            auto& obj = cur->as_object();
            auto it = obj.find(t);
            if (it == obj.end()) {
                throw std::runtime_error("parent object member not found: " + t);
            }
            cur = &it->second;
        } else if (cur->is_array()) {
            auto& arr = cur->as_array();
            std::size_t idx = parse_array_index(t, arr.size(), false);
            if (idx >= arr.size()) {
                throw std::runtime_error("parent array index out of bounds: " + t);
            }
            cur = &arr[idx];
        } else {
            throw std::runtime_error("cannot traverse scalar parent at token: " + t);
        }
    }
    return *cur;
}

}  // namespace

bool glob_match_path(std::string_view pattern, std::string_view path) noexcept {
    if (pattern == path) {
        return true;
    }
    auto p_segs = split_segments(pattern);
    auto t_segs = split_segments(path);
    return match_segments_rec(p_segs, 0, t_segs, 0);
}

JsonValue::Array compute_diff(const JsonValue& source,
                              const JsonValue& target,
                              const DiffOptions& options) {
    JsonValue::Array patch;
    diff_node(source, target, "", options, patch);
    return patch;
}

JsonValue apply_patch(const JsonValue& document, const JsonValue::Array& patch) {
    JsonValue doc = document;
    for (std::size_t i = 0; i < patch.size(); ++i) {
        const auto& entry = patch[i];
        if (!entry.is_object()) {
            throw std::runtime_error("patch entry " + std::to_string(i) + " must be an object");
        }
        const auto& obj = entry.as_object();
        auto op_it = obj.find("op");
        auto path_it = obj.find("path");
        if (op_it == obj.end() || !op_it->second.is_string() ||
            path_it == obj.end() || !path_it->second.is_string()) {
            throw std::runtime_error("patch entry " + std::to_string(i) + " missing string op/path");
        }

        const std::string& op = op_it->second.as_string();
        const std::string& path = path_it->second.as_string();

        if (op == "test") {
            auto val_it = obj.find("value");
            if (val_it == obj.end()) {
                throw std::runtime_error("test op missing 'value'");
            }
            const JsonValue& actual = resolve_pointer(doc, path);
            if (actual != val_it->second) {
                throw std::runtime_error("test op failed at path: " + path);
            }
            continue;
        }

        if (op == "add") {
            auto val_it = obj.find("value");
            if (val_it == obj.end()) {
                throw std::runtime_error("add op missing 'value'");
            }
            auto tokens = parse_pointer(path);
            if (tokens.empty()) {
                doc = val_it->second;
                continue;
            }
            JsonValue& parent = resolve_parent(doc, tokens);
            const std::string& leaf = tokens.back();
            if (parent.is_object()) {
                parent.as_object().insert_or_assign(leaf, val_it->second);
            } else if (parent.is_array()) {
                auto& arr = parent.as_array();
                std::size_t idx = parse_array_index(leaf, arr.size(), true);
                if (idx > arr.size()) {
                    throw std::runtime_error("add array index out of bounds: " + leaf);
                }
                arr.insert(arr.begin() + static_cast<std::ptrdiff_t>(idx), val_it->second);
            } else {
                throw std::runtime_error("cannot add child to scalar at path: " + path);
            }
            continue;
        }

        if (op == "remove") {
            auto tokens = parse_pointer(path);
            if (tokens.empty()) {
                throw std::runtime_error("cannot remove document root");
            }
            JsonValue& parent = resolve_parent(doc, tokens);
            const std::string& leaf = tokens.back();
            if (parent.is_object()) {
                auto& map = parent.as_object();
                auto it = map.find(leaf);
                if (it == map.end()) {
                    throw std::runtime_error("remove target not found: " + path);
                }
                map.erase(it);
            } else if (parent.is_array()) {
                auto& arr = parent.as_array();
                std::size_t idx = parse_array_index(leaf, arr.size(), false);
                if (idx >= arr.size()) {
                    throw std::runtime_error("remove array index out of bounds: " + leaf);
                }
                arr.erase(arr.begin() + static_cast<std::ptrdiff_t>(idx));
            } else {
                throw std::runtime_error("cannot remove child from scalar at path: " + path);
            }
            continue;
        }

        if (op == "replace") {
            auto val_it = obj.find("value");
            if (val_it == obj.end()) {
                throw std::runtime_error("replace op missing 'value'");
            }
            auto tokens = parse_pointer(path);
            if (tokens.empty()) {
                doc = val_it->second;
                continue;
            }
            JsonValue& target = resolve_pointer_mut(doc, path);
            target = val_it->second;
            continue;
        }

        throw std::runtime_error("unsupported patch operation: " + op);
    }
    return doc;
}

}  // namespace jdiff
