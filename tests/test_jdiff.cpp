#include "jdiff/diff.hpp"
#include "jdiff/json.hpp"
#include "jdiff/pointer.hpp"

#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

int g_passed = 0;
int g_failed = 0;

void require(bool cond, const char* expr, int line) {
    if (!cond) {
        throw std::runtime_error(std::string("line ") + std::to_string(line) + ": failed " + expr);
    }
}

#define CHECK(expr) require((expr), #expr, __LINE__)

void run_test(const char* name, const std::function<void()>& fn) {
    try {
        fn();
        std::cout << "[PASS] " << name << '\n';
        ++g_passed;
    } catch (const std::exception& e) {
        std::cout << "[FAIL] " << name << ": " << e.what() << '\n';
        ++g_failed;
    }
}

void test_parser_rfc8259_primitives_and_containers() {
    auto v = jdiff::parse_json(R"({"n":42,"neg":-7,"f":3.5e2,"b":true,"z":null,"a":[1,"two",false]})");
    CHECK(v.is_object());
    CHECK(v.at("n").is_int() && v.at("n").as_int() == 42);
    CHECK(v.at("neg").as_int() == -7);
    CHECK(v.at("f").is_double() && v.at("f").as_double() == 350.0);
    CHECK(v.at("b").is_bool() && v.at("b").as_bool());
    CHECK(v.at("z").is_null());
    CHECK(v.at("a").as_array().size() == 3);
    CHECK(jdiff::parse_json(jdiff::serialize_json(v, 2)) == v);
}

void test_parser_unicode_and_surrogate_pairs() {
    auto v = jdiff::parse_json(R"({"bmp":"\u00e9","pair":"\uD83D\uDE00","esc":"a\nb\t\"\\"})");
    CHECK(v.at("bmp").as_string() == "\xC3\xA9");
    CHECK(v.at("pair").as_string() == "\xF0\x9F\x98\x80");
    CHECK(v.at("esc").as_string() == "a\nb\t\"\\");
}

void test_parser_error_line_and_column() {
    bool caught = false;
    try {
        (void)jdiff::parse_json("{\n  \"a\": 1,\n  \"b\": [1, 2,]\n}");
    } catch (const jdiff::JsonError& e) {
        caught = (e.line() == 3 && e.column() >= 14);
    }
    CHECK(caught);
}

void test_parser_rejects_leading_zero_and_bad_surrogate() {
    bool t1 = false, t2 = false, t3 = false;
    try { (void)jdiff::parse_json("01"); } catch (const jdiff::JsonError&) { t1 = true; }
    try { (void)jdiff::parse_json(R"("\uD83D")"); } catch (const jdiff::JsonError&) { t2 = true; }
    try { (void)jdiff::parse_json(R"({"a":1} extra)"); } catch (const jdiff::JsonError&) { t3 = true; }
    CHECK(t1 && t2 && t3);
}

void test_equality_ignores_object_key_order() {
    auto a = jdiff::parse_json(R"({"b":2,"a":{"y":true,"x":[1,2]}})");
    auto b = jdiff::parse_json(R"({"a":{"x":[1,2],"y":true},"b":2})");
    CHECK(a == b);
    CHECK(jdiff::compute_diff(a, b).empty());
}

void test_strict_type_distinction() {
    auto i = jdiff::parse_json("1");
    auto s = jdiff::parse_json(R"("1")");
    auto b = jdiff::parse_json("true");
    auto d = jdiff::parse_json("1.0");
    CHECK(i != s);
    CHECK(i != b);
    CHECK(s != b);
    CHECK(i != d);
    CHECK(jdiff::compute_diff(i, s).size() == 1);
    CHECK(jdiff::compute_diff(i, b).size() == 1);
    CHECK(jdiff::apply_patch(i, jdiff::compute_diff(i, b)) == b);
}

void test_pointer_escape_and_resolve_tilde_slash() {
    auto doc = jdiff::parse_json(R"({"a/b":10,"m~n":20,"~0/1":30,"":40})");
    CHECK(jdiff::resolve_pointer(doc, "/a~1b").as_int() == 10);
    CHECK(jdiff::resolve_pointer(doc, "/m~0n").as_int() == 20);
    CHECK(jdiff::resolve_pointer(doc, "/~00~11").as_int() == 30);
    CHECK(jdiff::resolve_pointer(doc, "/").as_int() == 40);
    CHECK(jdiff::escape_pointer_token("a/b~c") == "a~1b~0c");
    CHECK(jdiff::unescape_pointer_token("a~1b~0c") == "a/b~c");
}

void test_pointer_rejects_invalid_syntax_and_indices() {
    auto doc = jdiff::parse_json(R"({"arr":[1,2,3]})");
    int failures = 0;
    for (const char* bad : {"no_leading_slash", "/arr/01", "/arr/-", "/arr/9", "/~2", "/~"}) {
        try {
            (void)jdiff::resolve_pointer(doc, bad);
        } catch (const std::runtime_error&) {
            ++failures;
        }
    }
    CHECK(failures == 6);
}

void test_diff_and_patch_with_escaped_keys() {
    auto a = jdiff::parse_json(R"({"http/status":200,"flag~a":true})");
    auto b = jdiff::parse_json(R"({"http/status":201,"flag~a":false})");
    auto patch = jdiff::compute_diff(a, b);
    CHECK(patch.size() == 2);
    CHECK(patch[0].at("path").as_string() == "/flag~0a");
    CHECK(patch[1].at("path").as_string() == "/http~1status");
    CHECK(jdiff::apply_patch(a, patch) == b);
}

void test_ignore_globs() {
    auto a = jdiff::parse_json(R"({"meta":{"ts":1,"req":"x"},"users":[{"id":1,"updated_at":"t1","name":"ana"}]})");
    auto b = jdiff::parse_json(R"({"meta":{"ts":2,"req":"y"},"users":[{"id":1,"updated_at":"t2","name":"ana"}]})");
    jdiff::DiffOptions opts;
    opts.ignore_globs = {"/meta/*", "**/updated_at"};
    auto patch = jdiff::compute_diff(a, b, opts);
    CHECK(patch.empty());
}

void test_ignore_partial_keeps_real_diff() {
    auto a = jdiff::parse_json(R"({"meta":{"ts":1},"price":10})");
    auto b = jdiff::parse_json(R"({"meta":{"ts":9},"price":15})");
    jdiff::DiffOptions opts;
    opts.ignore_globs = {"/meta/ts"};
    auto patch = jdiff::compute_diff(a, b, opts);
    CHECK(patch.size() == 1);
    CHECK(patch[0].at("path").as_string() == "/price");
}

void test_array_key_matches_and_minimizes_diff() {
    auto a = jdiff::parse_json(R"({"items":[{"id":1,"v":"a"},{"id":2,"v":"b"}]})");
    auto b = jdiff::parse_json(R"({"items":[{"id":1,"v":"a"},{"id":2,"v":"B"},{"id":3,"v":"c"}]})");
    jdiff::DiffOptions opts;
    opts.array_keys = {"id"};
    auto patch = jdiff::compute_diff(a, b, opts);
    CHECK(patch.size() == 2);
    CHECK(patch[0].at("op").as_string() == "replace");
    CHECK(patch[0].at("path").as_string() == "/items/1/v");
    CHECK(patch[1].at("op").as_string() == "add");
    CHECK(jdiff::apply_patch(a, patch) == b);
}

void test_array_key_reorder_and_modify_roundtrip() {
    auto a = jdiff::parse_json(R"({"users":[{"id":"u1","role":"dev"},{"id":"u2","role":"ops"},{"id":"u3","role":"qa"}]})");
    auto b = jdiff::parse_json(R"({"users":[{"id":"u3","role":"lead"},{"id":"u1","role":"dev"},{"id":"u4","role":"pm"}]})");
    jdiff::DiffOptions opts;
    opts.array_keys = {"id"};
    auto patch = jdiff::compute_diff(a, b, opts);
    CHECK(jdiff::apply_patch(a, patch) == b);
}

void test_rfc6902_test_op_success_and_failure() {
    auto doc = jdiff::parse_json(R"({"ver":1,"data":{"ok":true}})");
    auto good_patch = jdiff::parse_json(R"([
        {"op":"test","path":"/ver","value":1},
        {"op":"replace","path":"/ver","value":2}
    ])").as_array();
    CHECK(jdiff::apply_patch(doc, good_patch).at("ver").as_int() == 2);

    auto bad_patch = jdiff::parse_json(R"([
        {"op":"test","path":"/ver","value":"1"},
        {"op":"replace","path":"/ver","value":2}
    ])").as_array();
    bool failed = false;
    try {
        (void)jdiff::apply_patch(doc, bad_patch);
    } catch (const std::runtime_error&) {
        failed = true;
    }
    CHECK(failed);
}

void test_emit_test_ops_option() {
    auto a = jdiff::parse_json(R"({"x":1,"y":2})");
    auto b = jdiff::parse_json(R"({"x":10,"z":3})");
    jdiff::DiffOptions opts;
    opts.emit_test_ops = true;
    auto patch = jdiff::compute_diff(a, b, opts);
    bool saw_test = false;
    for (const auto& op : patch) {
        if (op.at("op").as_string() == "test") saw_test = true;
    }
    CHECK(saw_test);
    CHECK(jdiff::apply_patch(a, patch) == b);
}

void test_apply_diff_property_10_complex_cases() {
    struct Case {
        const char* a;
        const char* b;
        std::vector<std::string> keys;
    };
    const std::vector<Case> cases = {
        {R"({"a":1,"b":2,"c":3})", R"({"b":2,"c":4,"d":5})", {}},
        {R"({"x":[1,2,3,4]})", R"({"x":[1,5,3]})", {}},
        {R"({"x":[1]})", R"({"x":[1,2,3,4,5]})", {}},
        {R"({"deep":{"l1":{"l2":{"val":"old","keep":true}}}})",
         R"({"deep":{"l1":{"l2":{"val":"new","keep":true,"extra":[null,false,1.5]}}}})", {}},
        {R"({"items":[{"id":1,"n":"a"},{"id":2,"n":"b"},{"id":3,"n":"c"}]})",
         R"({"items":[{"id":3,"n":"C"},{"id":1,"n":"a"},{"id":4,"n":"d"}]})", {"id"}},
        {R"({"k/1~2":true,"empty":""})", R"({"k/1~2":"true","empty":null,"new~key/x":42})", {}},
        {R"([{"sku":"A","q":1},{"sku":"B","q":2}])",
         R"([{"sku":"B","q":9},{"sku":"C","q":3},{"sku":"A","q":1}])", {"sku"}},
        {R"({"t1":1,"t2":"1","t3":true,"t4":null})",
         R"({"t1":"1","t2":1,"t3":1,"t4":false})", {}},
        {R"({"matrix":[[1,2],[3,4]]})", R"({"matrix":[[1,2,9],[5]]})", {}},
        {R"({"svc":"api","routes":[{"path":"/v1/a","methods":["GET"]},{"path":"/v1/b","methods":["POST","DELETE"]}]})",
         R"({"svc":"api-v2","routes":[{"path":"/v1/b","methods":["POST","PATCH"]},{"path":"/v1/c","methods":["GET"]}]})",
         {"path"}},
    };
    CHECK(cases.size() == 10);
    for (const auto& c : cases) {
        auto a = jdiff::parse_json(c.a);
        auto b = jdiff::parse_json(c.b);
        jdiff::DiffOptions opts;
        opts.array_keys = c.keys;
        auto patch = jdiff::compute_diff(a, b, opts);
        auto roundtrip = jdiff::apply_patch(a, patch);
        CHECK(roundtrip == b);
    }
}

void test_glob_match_path_rules() {
    CHECK(jdiff::glob_match_path("/meta/*", "/meta/timestamp"));
    CHECK(!jdiff::glob_match_path("/meta/*", "/meta/a/b"));
    CHECK(jdiff::glob_match_path("/users/*/email", "/users/0/email"));
    CHECK(jdiff::glob_match_path("**/updated_at", "/a/b/c/updated_at"));
    CHECK(jdiff::glob_match_path("**/updated_at", "/updated_at"));
    CHECK(!jdiff::glob_match_path("**/updated_at", "/a/b/created_at"));
}

void test_root_replace_patch() {
    auto a = jdiff::parse_json(R"({"a":1})");
    auto b = jdiff::parse_json(R"([1,2,3])");
    auto patch = jdiff::compute_diff(a, b);
    CHECK(patch.size() == 1);
    CHECK(patch[0].at("path").as_string().empty());
    CHECK(jdiff::apply_patch(a, patch) == b);
}

}  // namespace

int main() {
    run_test("parser_rfc8259_primitives_and_containers", test_parser_rfc8259_primitives_and_containers);
    run_test("parser_unicode_and_surrogate_pairs", test_parser_unicode_and_surrogate_pairs);
    run_test("parser_error_line_and_column", test_parser_error_line_and_column);
    run_test("parser_rejects_leading_zero_and_bad_surrogate", test_parser_rejects_leading_zero_and_bad_surrogate);
    run_test("equality_ignores_object_key_order", test_equality_ignores_object_key_order);
    run_test("strict_type_distinction", test_strict_type_distinction);
    run_test("pointer_escape_and_resolve_tilde_slash", test_pointer_escape_and_resolve_tilde_slash);
    run_test("pointer_rejects_invalid_syntax_and_indices", test_pointer_rejects_invalid_syntax_and_indices);
    run_test("diff_and_patch_with_escaped_keys", test_diff_and_patch_with_escaped_keys);
    run_test("ignore_globs", test_ignore_globs);
    run_test("ignore_partial_keeps_real_diff", test_ignore_partial_keeps_real_diff);
    run_test("array_key_matches_and_minimizes_diff", test_array_key_matches_and_minimizes_diff);
    run_test("array_key_reorder_and_modify_roundtrip", test_array_key_reorder_and_modify_roundtrip);
    run_test("rfc6902_test_op_success_and_failure", test_rfc6902_test_op_success_and_failure);
    run_test("emit_test_ops_option", test_emit_test_ops_option);
    run_test("apply_diff_property_10_complex_cases", test_apply_diff_property_10_complex_cases);
    run_test("glob_match_path_rules", test_glob_match_path_rules);
    run_test("root_replace_patch", test_root_replace_patch);

    std::cout << "\nTotal: " << g_passed << " passed, " << g_failed << " failed\n";
    return g_failed == 0 ? 0 : 1;
}
