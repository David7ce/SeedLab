#include "core/json.hpp"

#include <charconv>
#include <cmath>
#include <cstdint>

namespace seedlab::core {

const Json* Json::find(std::string_view key) const {
    if (type_ != Type::Object)
        return nullptr;
    const auto it = object_.find(key);
    return it == object_.end() ? nullptr : &it->second;
}

namespace {

constexpr int MAX_DEPTH = 64;

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::optional<Json> parse(std::string& error) {
        skipWhitespace();
        auto value = parseValue(0);
        if (!value) {
            error = error_;
            return std::nullopt;
        }
        skipWhitespace();
        if (pos_ != text_.size()) {
            fail("unexpected trailing characters");
            error = error_;
            return std::nullopt;
        }
        return value;
    }

private:
    [[nodiscard]] bool atEnd() const { return pos_ >= text_.size(); }
    [[nodiscard]] char peek() const { return atEnd() ? '\0' : text_[pos_]; }

    void skipWhitespace() {
        while (!atEnd()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                ++pos_;
            else
                break;
        }
    }

    std::optional<Json> fail(const std::string& message) {
        if (error_.empty())
            error_ = message + " at byte " + std::to_string(pos_);
        return std::nullopt;
    }

    std::nullopt_t failString(const std::string& message) {
        if (error_.empty())
            error_ = message + " at byte " + std::to_string(pos_);
        return std::nullopt;
    }

    std::optional<Json> parseValue(int depth) {
        if (depth > MAX_DEPTH)
            return fail("nesting too deep");
        skipWhitespace();
        if (atEnd())
            return fail("unexpected end of input");
        switch (peek()) {
            case '{': return parseObject(depth);
            case '[': return parseArray(depth);
            case '"': {
                auto s = parseString();
                if (!s)
                    return std::nullopt;
                return Json(std::move(*s));
            }
            case 't':
                if (text_.substr(pos_, 4) == "true") { pos_ += 4; return Json(true); }
                return fail("invalid literal");
            case 'f':
                if (text_.substr(pos_, 5) == "false") { pos_ += 5; return Json(false); }
                return fail("invalid literal");
            case 'n':
                if (text_.substr(pos_, 4) == "null") { pos_ += 4; return Json(); }
                return fail("invalid literal");
            default:
                if (peek() == '-' || (peek() >= '0' && peek() <= '9'))
                    return parseNumber();
                return fail(std::string("unexpected character '") + peek() + "'");
        }
    }

    std::optional<Json> parseObject(int depth) {
        ++pos_; // '{'
        Json result = Json::object();
        skipWhitespace();
        if (peek() == '}') {
            ++pos_;
            return result;
        }
        while (true) {
            skipWhitespace();
            if (peek() != '"')
                return fail("expected string key");
            auto key = parseString();
            if (!key)
                return std::nullopt;
            skipWhitespace();
            if (peek() != ':')
                return fail("expected ':'");
            ++pos_;
            auto value = parseValue(depth + 1);
            if (!value)
                return std::nullopt;
            if (result.asObject().contains(*key))
                return fail("duplicate key \"" + *key + "\"");
            result.asObject().emplace(std::move(*key), std::move(*value));
            skipWhitespace();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == '}') {
                ++pos_;
                return result;
            }
            return fail("expected ',' or '}'");
        }
    }

    std::optional<Json> parseArray(int depth) {
        ++pos_; // '['
        Json result = Json::array();
        skipWhitespace();
        if (peek() == ']') {
            ++pos_;
            return result;
        }
        while (true) {
            auto value = parseValue(depth + 1);
            if (!value)
                return std::nullopt;
            result.asArray().push_back(std::move(*value));
            skipWhitespace();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            if (peek() == ']') {
                ++pos_;
                return result;
            }
            return fail("expected ',' or ']'");
        }
    }

    std::optional<Json> parseNumber() {
        const std::size_t start = pos_;
        if (peek() == '-')
            ++pos_;
        if (peek() == '0') {
            ++pos_;
        } else if (peek() >= '1' && peek() <= '9') {
            while (peek() >= '0' && peek() <= '9')
                ++pos_;
        } else {
            return fail("invalid number");
        }
        if (peek() == '.') {
            ++pos_;
            if (!(peek() >= '0' && peek() <= '9'))
                return fail("invalid number fraction");
            while (peek() >= '0' && peek() <= '9')
                ++pos_;
        }
        if (peek() == 'e' || peek() == 'E') {
            ++pos_;
            if (peek() == '+' || peek() == '-')
                ++pos_;
            if (!(peek() >= '0' && peek() <= '9'))
                return fail("invalid number exponent");
            while (peek() >= '0' && peek() <= '9')
                ++pos_;
        }
        double value = 0.0;
        const char* first = text_.data() + start;
        const char* last = text_.data() + pos_;
        const auto res = std::from_chars(first, last, value);
        if (res.ec != std::errc{} || res.ptr != last || !std::isfinite(value))
            return fail("number out of range");
        return Json(value);
    }

    static void appendUtf8(std::string& out, std::uint32_t cp) {
        if (cp <= 0x7fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7ffu) {
            out.push_back(static_cast<char>(0xc0u | (cp >> 6u)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        } else if (cp <= 0xffffu) {
            out.push_back(static_cast<char>(0xe0u | (cp >> 12u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        } else {
            out.push_back(static_cast<char>(0xf0u | (cp >> 18u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3fu)));
        }
    }

    std::optional<std::uint32_t> parseHex4() {
        if (pos_ + 4 > text_.size())
            return std::nullopt;
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_++];
            value <<= 4u;
            if (c >= '0' && c <= '9') value |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') value |= static_cast<std::uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') value |= static_cast<std::uint32_t>(c - 'A' + 10);
            else return std::nullopt;
        }
        return value;
    }

    std::optional<std::string> parseString() {
        ++pos_; // '"'
        std::string out;
        while (true) {
            if (atEnd())
                return failString("unterminated string");
            const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"')
                return out;
            if (c < 0x20)
                return failString("control character in string");
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (atEnd())
                return failString("unterminated escape");
            const char esc = text_[pos_++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    auto cp = parseHex4();
                    if (!cp)
                        return failString("invalid unicode escape");
                    if (*cp >= 0xd800u && *cp <= 0xdbffu) {
                        if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u')
                            return failString("missing low surrogate");
                        pos_ += 2;
                        auto lo = parseHex4();
                        if (!lo || *lo < 0xdc00u || *lo > 0xdfffu)
                            return failString("invalid low surrogate");
                        *cp = 0x10000u + ((*cp - 0xd800u) << 10u) + (*lo - 0xdc00u);
                    } else if (*cp >= 0xdc00u && *cp <= 0xdfffu) {
                        return failString("unpaired low surrogate");
                    }
                    appendUtf8(out, *cp);
                    break;
                }
                default:
                    return failString("invalid escape sequence");
            }
        }
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    std::string error_;
};

void dumpValue(const Json& value, std::string& out, bool pretty, int indent) {
    const auto newline = [&](int level) {
        if (!pretty)
            return;
        out.push_back('\n');
        out.append(static_cast<std::size_t>(level) * 2, ' ');
    };
    switch (value.type()) {
        case Json::Type::Null: out += "null"; break;
        case Json::Type::Bool: out += value.asBool() ? "true" : "false"; break;
        case Json::Type::Number: out += formatDouble(value.asNumber()); break;
        case Json::Type::String: out += '"'; out += escapeJsonString(value.asString()); out += '"'; break;
        case Json::Type::Array: {
            const auto& items = value.asArray();
            out.push_back('[');
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (i != 0)
                    out.push_back(',');
                if (pretty)
                    newline(indent + 1);
                dumpValue(items[i], out, pretty, indent + 1);
            }
            if (pretty && !items.empty())
                newline(indent);
            out.push_back(']');
            break;
        }
        case Json::Type::Object: {
            const auto& fields = value.asObject();
            out.push_back('{');
            bool first = true;
            for (const auto& [key, item] : fields) {
                if (!first)
                    out.push_back(',');
                first = false;
                if (pretty)
                    newline(indent + 1);
                out.push_back('"');
                out += escapeJsonString(key);
                out += pretty ? "\": " : "\":";
                dumpValue(item, out, pretty, indent + 1);
            }
            if (pretty && !fields.empty())
                newline(indent);
            out.push_back('}');
            break;
        }
    }
}

} // namespace

JsonParseResult parseJson(std::string_view text) {
    Parser parser(text);
    JsonParseResult result;
    result.value = parser.parse(result.error);
    if (!result.value)
        result.error = result.error.empty() ? "invalid JSON" : result.error;
    return result;
}

std::string dumpJson(const Json& value, bool pretty) {
    std::string out;
    dumpValue(value, out, pretty, 0);
    return out;
}

std::string formatFloat(float value) {
    if (value == 0.0f)
        return "0";
    char buffer[64]{};
    const auto res = std::to_chars(buffer, buffer + sizeof buffer, value);
    if (res.ec != std::errc{})
        return "0";
    return std::string(buffer, res.ptr);
}

std::string formatDouble(double value) {
    if (value == 0.0)
        return "0";
    if (std::isnan(value))
        return "null";
    if (std::isinf(value))
        return "null";
    if (value == std::floor(value) && std::fabs(value) < 9e15)
        return std::to_string(static_cast<long long>(value));
    char buffer[64]{};
    const auto res = std::to_chars(buffer, buffer + sizeof buffer, value);
    if (res.ec != std::errc{})
        return "0";
    return std::string(buffer, res.ptr);
}

std::string escapeJsonString(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    constexpr char HEX[] = "0123456789abcdef";
    for (const unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(HEX[c >> 4]);
                    out.push_back(HEX[c & 0x0f]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

} // namespace seedlab::core
