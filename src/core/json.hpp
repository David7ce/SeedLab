// Minimal JSON DOM, parser and writer. No external dependency; enough for seed files and records.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace seedlab::core {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json, std::less<>>;

    Json() = default;
    explicit Json(bool value) : type_(Type::Bool), bool_(value) {}
    explicit Json(double value) : type_(Type::Number), number_(value) {}
    explicit Json(std::string value) : type_(Type::String), string_(std::move(value)) {}

    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    [[nodiscard]] Type type() const { return type_; }
    [[nodiscard]] bool isNull() const { return type_ == Type::Null; }
    [[nodiscard]] bool isBool() const { return type_ == Type::Bool; }
    [[nodiscard]] bool isNumber() const { return type_ == Type::Number; }
    [[nodiscard]] bool isString() const { return type_ == Type::String; }
    [[nodiscard]] bool isArray() const { return type_ == Type::Array; }
    [[nodiscard]] bool isObject() const { return type_ == Type::Object; }

    [[nodiscard]] bool asBool() const { return bool_; }
    [[nodiscard]] double asNumber() const { return number_; }
    [[nodiscard]] const std::string& asString() const { return string_; }
    [[nodiscard]] const Array& asArray() const { return array_; }
    [[nodiscard]] Array& asArray() { return array_; }
    [[nodiscard]] const Object& asObject() const { return object_; }
    [[nodiscard]] Object& asObject() { return object_; }

    [[nodiscard]] const Json* find(std::string_view key) const;

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    Array array_;
    Object object_;
};

struct JsonParseResult {
    std::optional<Json> value;
    std::string error;
};

[[nodiscard]] JsonParseResult parseJson(std::string_view text);
[[nodiscard]] std::string dumpJson(const Json& value, bool pretty = false);

// Round-trip formatting helpers used by canonical seed serialization.
[[nodiscard]] std::string formatFloat(float value);
[[nodiscard]] std::string formatDouble(double value);
[[nodiscard]] std::string escapeJsonString(std::string_view text);

} // namespace seedlab::core
