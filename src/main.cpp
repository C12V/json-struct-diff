#include "jdiff/diff.hpp"
#include "jdiff/json.hpp"

#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

std::string read_text(const std::string& path) {
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error("cannot open file: " + path);
    }
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

void print_usage(std::ostream& out) {
    out << "usage:\n"
        << "  json-struct-diff diff <a.json> <b.json> [--ignore glob]... [--array-key key]... [--with-test] [--pretty]\n"
        << "  json-struct-diff check <a.json> <b.json> [--ignore glob]... [--array-key key]...\n"
        << "  json-struct-diff patch <doc.json> <patch.json> [--pretty]\n";
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            print_usage(std::cerr);
            return 2;
        }
        std::string cmd = argv[1];
        if (cmd == "--help" || cmd == "-h") {
            print_usage(std::cout);
            return 0;
        }

        if (cmd == "diff" || cmd == "check") {
            if (argc < 4) {
                throw std::runtime_error(cmd + " requires <a.json> <b.json>");
            }
            std::string path_a = argv[2];
            std::string path_b = argv[3];
            jdiff::DiffOptions opts;
            bool pretty = false;

            for (int i = 4; i < argc; ++i) {
                std::string arg = argv[i];
                if (arg == "--ignore" && i + 1 < argc) {
                    opts.ignore_globs.push_back(argv[++i]);
                } else if (arg == "--array-key" && i + 1 < argc) {
                    opts.array_keys.push_back(argv[++i]);
                } else if (arg == "--with-test") {
                    opts.emit_test_ops = true;
                } else if (arg == "--pretty") {
                    pretty = true;
                } else {
                    throw std::runtime_error("unknown or incomplete option: " + arg);
                }
            }

            auto a = jdiff::parse_json(read_text(path_a));
            auto b = jdiff::parse_json(read_text(path_b));
            auto patch = jdiff::compute_diff(a, b, opts);
            if (cmd == "diff") {
                std::cout << jdiff::serialize_json(jdiff::JsonValue(patch), pretty ? 2 : 0) << '\n';
            }
            return patch.empty() ? 0 : 1;
        }

        if (cmd == "patch") {
            if (argc < 4) {
                throw std::runtime_error("patch requires <doc.json> <patch.json>");
            }
            std::string doc_path = argv[2];
            std::string patch_path = argv[3];
            bool pretty = false;
            for (int i = 4; i < argc; ++i) {
                std::string arg = argv[i];
                if (arg == "--pretty") {
                    pretty = true;
                } else {
                    throw std::runtime_error("unknown option: " + arg);
                }
            }
            auto doc = jdiff::parse_json(read_text(doc_path));
            auto patch_val = jdiff::parse_json(read_text(patch_path));
            if (!patch_val.is_array()) {
                throw std::runtime_error("patch document must be a JSON array");
            }
            jdiff::JsonValue result;
            try {
                result = jdiff::apply_patch(doc, patch_val.as_array());
            } catch (const std::exception& e) {
                std::cerr << "json-struct-diff: " << e.what() << '\n';
                return 1;
            }
            std::cout << jdiff::serialize_json(result, pretty ? 2 : 0) << '\n';
            return 0;
        }

        throw std::runtime_error("unknown subcommand: " + cmd);
    } catch (const std::exception& e) {
        std::cerr << "json-struct-diff: " << e.what() << '\n';
        return 2;
    }
}
