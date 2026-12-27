#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace jdiff {

class JsonError : public std::runtime_error {
public:
    JsonError(std::string message, std::size_t line = 0, std::size_t column = 0);

    std::size_t line() const noexcept { return line_; }
    std::size_t column() const noexcept { return column_; }

private:
    std::size_t line_ = 0;
    std::size_t column_ = 0;
};

class JsonValue {
public:
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;
    using Storage = std::variant<std::nullptr_t, bool, std::int64_t, double, std::string, Array, Object>;

    enum class Type {
        Null,
        Bool,
        Int,
        Double,
        String,
        Array,
        Object,
    };

    JsonValue() : data_(nullptr) {}
    JsonValue(std::nullptr_t) : data_(nullptr) {}
    JsonValue(bool b) : data_(b) {}
    JsonValue(std::int64_t n) : data_(n) {}
    JsonValue(int n) : data_(static_cast<std::int64_t>(n)) {}
    JsonValue(double d) : data_(d) {}
    JsonValue(std::string s) : data_(std::move(s)) {}
    JsonValue(const char* s) : data_(std::string(s)) {}
    JsonValue(Array arr) : data_(std::move(arr)) {}
    JsonValue(Object obj) : data_(std::move(obj)) {}

    Type type() const noexcept { return static_cast<Type>(data_.index()); }
    bool is_null() const noexcept { return type() == Type::Null; }
    bool is_bool() const noexcept { return type() == Type::Bool; }
    bool is_int() const noexcept { return type() == Type::Int; }
    bool is_double() const noexcept { return type() == Type::Double; }
    bool is_string() const noexcept { return type() == Type::String; }
    bool is_array() const noexcept { return type() == Type::Array; }
    bool is_object() const noexcept { return type() == Type::Object; }

    bool as_bool() const { return std::get<bool>(data_); }
    std::int64_t as_int() const { return std::get<std::int64_t>(data_); }
    double as_double() const { return std::get<double>(data_); }
    const std::string& as_string() const { return std::get<std::string>(data_); }
    const Array& as_array() const { return std::get<Array>(data_); }
    Array& as_array() { return std::get<Array>(data_); }
    const Object& as_object() const { return std::get<Object>(data_); }
    Object& as_object() { return std::get<Object>(data_); }

    const JsonValue& at(const std::string& key) const { return as_object().at(key); }
    const JsonValue& at(std::size_t idx) const { return as_array().at(idx); }
    bool contains(const std::string& key) const { return is_object() && as_object().contains(key); }

    bool operator==(const JsonValue& other) const noexcept;
    bool operator!=(const JsonValue& other) const noexcept { return !(*this == other); }

private:
    Storage data_;
};

JsonValue parse_json(std::string_view input);
std::string serialize_json(const JsonValue& value, int indent = 0);

}  // namespace jdiff
