#pragma once

// Tiny zero-dependency JSON value / parser / serializer used by the replay
// codec and the WASM bridge. Parsing never throws; failures are reported by a
// boolean return value plus a human-readable error string.

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace sgs::json {

class Value {
public:
    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<std::string, Value>>;

    enum class Kind { Null, Bool, Int, Double, String, Array, Object };

    Value() : data_(std::monostate{}) {}
    Value(std::nullptr_t) : data_(std::monostate{}) {}
    Value(bool b) : data_(b) {}
    Value(int i) : data_(static_cast<long long>(i)) {}
    Value(unsigned u) : data_(static_cast<long long>(u)) {}
    Value(long long i) : data_(i) {}
    Value(unsigned long long u) : data_(static_cast<long long>(u)) {}
    Value(double d) : data_(d) {}
    Value(const char* s) : data_(std::string(s ? s : "")) {}
    Value(std::string s) : data_(std::move(s)) {}
    Value(std::string_view s) : data_(std::string(s)) {}
    Value(Array a) : data_(std::move(a)) {}
    Value(Object o) : data_(std::move(o)) {}

    static Value array() { return Value(Array{}); }
    static Value object() { return Value(Object{}); }

    Kind kind() const {
        return static_cast<Kind>(data_.index());
    }
    bool isNull() const { return kind() == Kind::Null; }
    bool isBool() const { return kind() == Kind::Bool; }
    bool isInt() const { return kind() == Kind::Int; }
    bool isNumber() const { return isInt() || kind() == Kind::Double; }
    bool isString() const { return kind() == Kind::String; }
    bool isArray() const { return kind() == Kind::Array; }
    bool isObject() const { return kind() == Kind::Object; }

    bool asBool(bool fallback = false) const {
        return isBool() ? std::get<bool>(data_) : fallback;
    }
    long long asInt(long long fallback = 0) const {
        if (isInt()) return std::get<long long>(data_);
        if (kind() == Kind::Double) return static_cast<long long>(std::get<double>(data_));
        return fallback;
    }
    int asInt32(int fallback = 0) const { return static_cast<int>(asInt(fallback)); }
    std::uint32_t asU32(std::uint32_t fallback = 0) const {
        return static_cast<std::uint32_t>(asInt(static_cast<long long>(fallback)));
    }
    const std::string& asString() const {
        static const std::string empty;
        return isString() ? std::get<std::string>(data_) : empty;
    }
    const Array& asArray() const {
        static const Array empty;
        return isArray() ? std::get<Array>(data_) : empty;
    }
    Array& asArray() { return std::get<Array>(data_); }
    const Object& asObject() const {
        static const Object empty;
        return isObject() ? std::get<Object>(data_) : empty;
    }
    Object& asObject() { return std::get<Object>(data_); }

    void push(Value v) {
        if (!isArray()) data_ = Array{};
        std::get<Array>(data_).push_back(std::move(v));
    }
    void set(std::string key, Value v) {
        if (!isObject()) data_ = Object{};
        auto& obj = std::get<Object>(data_);
        for (auto& kv : obj) {
            if (kv.first == key) {
                kv.second = std::move(v);
                return;
            }
        }
        obj.emplace_back(std::move(key), std::move(v));
    }
    const Value* find(std::string_view key) const {
        if (!isObject()) return nullptr;
        for (const auto& kv : std::get<Object>(data_)) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
    const Value& operator[](std::string_view key) const {
        const Value* v = find(key);
        static const Value nullValue;
        return v ? *v : nullValue;
    }

    std::string dump() const {
        std::string out;
        dumpTo(out);
        return out;
    }

private:
    static void appendInt(std::string& out, long long value) {
        char buf[32];
        auto result = std::to_chars(buf, buf + sizeof(buf), value);
        out.append(buf, result.ptr);
    }

    static void appendString(std::string& out, const std::string& s) {
        out.push_back('"');
        for (unsigned char c : s) {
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
                        static constexpr char hex[] = "0123456789abcdef";
                        out += "\\u00";
                        out.push_back(hex[(c >> 4) & 0xF]);
                        out.push_back(hex[c & 0xF]);
                    } else {
                        out.push_back(static_cast<char>(c));
                    }
                    break;
            }
        }
        out.push_back('"');
    }

    void dumpTo(std::string& out) const {
        switch (kind()) {
            case Kind::Null: out += "null"; break;
            case Kind::Bool: out += std::get<bool>(data_) ? "true" : "false"; break;
            case Kind::Int: appendInt(out, std::get<long long>(data_)); break;
            case Kind::Double: {
                char buf[48];
                auto result = std::to_chars(buf, buf + sizeof(buf), std::get<double>(data_));
                out.append(buf, result.ptr);
                break;
            }
            case Kind::String: appendString(out, std::get<std::string>(data_)); break;
            case Kind::Array: {
                out.push_back('[');
                bool first = true;
                for (const auto& v : std::get<Array>(data_)) {
                    if (!first) out.push_back(',');
                    first = false;
                    v.dumpTo(out);
                }
                out.push_back(']');
                break;
            }
            case Kind::Object: {
                out.push_back('{');
                bool first = true;
                for (const auto& kv : std::get<Object>(data_)) {
                    if (!first) out.push_back(',');
                    first = false;
                    appendString(out, kv.first);
                    out.push_back(':');
                    kv.second.dumpTo(out);
                }
                out.push_back('}');
                break;
            }
        }
    }

    std::variant<std::monostate, bool, long long, double, std::string, Array, Object> data_;
};

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    bool parse(Value& out, std::string& error) {
        skipWs();
        if (!parseValue(out, 0)) {
            error = error_.empty() ? "invalid JSON" : error_;
            return false;
        }
        skipWs();
        if (pos_ != text_.size()) {
            error = "unexpected trailing characters";
            return false;
        }
        return true;
    }

private:
    static constexpr int kMaxDepth = 64;

    void skipWs() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool fail(const char* message) {
        if (error_.empty()) error_ = message;
        return false;
    }

    bool consume(char c) {
        if (pos_ < text_.size() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool parseValue(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("JSON nested too deeply");
        skipWs();
        if (pos_ >= text_.size()) return fail("unexpected end of JSON");
        const char c = text_[pos_];
        if (c == '{') return parseObject(out, depth);
        if (c == '[') return parseArray(out, depth);
        if (c == '"') {
            std::string s;
            if (!parseString(s)) return false;
            out = Value(std::move(s));
            return true;
        }
        if (c == 't') {
            if (text_.substr(pos_, 4) == "true") {
                pos_ += 4;
                out = Value(true);
                return true;
            }
            return fail("invalid literal");
        }
        if (c == 'f') {
            if (text_.substr(pos_, 5) == "false") {
                pos_ += 5;
                out = Value(false);
                return true;
            }
            return fail("invalid literal");
        }
        if (c == 'n') {
            if (text_.substr(pos_, 4) == "null") {
                pos_ += 4;
                out = Value(nullptr);
                return true;
            }
            return fail("invalid literal");
        }
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber(out);
        return fail("unexpected character");
    }

    bool parseNumber(Value& out) {
        const std::size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        bool isDouble = false;
        if (pos_ < text_.size() && text_[pos_] == '.') {
            isDouble = true;
            ++pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            isDouble = true;
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        const std::string token(text_.substr(start, pos_ - start));
        if (token.empty() || token == "-") return fail("invalid number");
        if (isDouble) {
            char* end = nullptr;
            const double d = std::strtod(token.c_str(), &end);
            if (!end || *end != '\0') return fail("invalid number");
            out = Value(d);
            return true;
        }
        long long v = 0;
        const auto res = std::from_chars(token.data(), token.data() + token.size(), v);
        if (res.ec != std::errc() || res.ptr != token.data() + token.size()) return fail("invalid integer");
        out = Value(v);
        return true;
    }

    static void appendUtf8(std::string& s, unsigned cp) {
        if (cp <= 0x7F) {
            s.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            s.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            s.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool parseHex4(unsigned& out) {
        if (pos_ + 4 > text_.size()) return fail("bad unicode escape");
        unsigned v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else return fail("bad unicode escape");
        }
        out = v;
        return true;
    }

    bool parseString(std::string& out) {
        if (!consume('"')) return fail("expected string");
        out.clear();
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size()) return fail("unterminated escape");
            const char e = text_[pos_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    unsigned cp = 0;
                    if (!parseHex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 1 < text_.size() && text_[pos_] == '\\' && text_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            unsigned low = 0;
                            if (!parseHex4(low)) return false;
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                            }
                        }
                    }
                    if (cp <= 0xFFFF) {
                        appendUtf8(out, cp);
                    } else {
                        const unsigned v = cp - 0x10000;
                        appendUtf8(out, 0xD800 + (v >> 10));
                        appendUtf8(out, 0xDC00 + (v & 0x3FF));
                    }
                    break;
                }
                default: return fail("invalid escape");
            }
        }
        return fail("unterminated string");
    }

    bool parseArray(Value& out, int depth) {
        consume('[');
        Value::Array arr;
        skipWs();
        if (consume(']')) {
            out = Value(std::move(arr));
            return true;
        }
        while (true) {
            Value item;
            if (!parseValue(item, depth + 1)) return false;
            arr.push_back(std::move(item));
            skipWs();
            if (consume(',')) continue;
            if (consume(']')) break;
            return fail("expected ',' or ']'");
        }
        out = Value(std::move(arr));
        return true;
    }

    bool parseObject(Value& out, int depth) {
        consume('{');
        Value::Object obj;
        skipWs();
        if (consume('}')) {
            out = Value(std::move(obj));
            return true;
        }
        while (true) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (!consume(':')) return fail("expected ':'");
            Value val;
            if (!parseValue(val, depth + 1)) return false;
            obj.emplace_back(std::move(key), std::move(val));
            skipWs();
            if (consume(',')) continue;
            if (consume('}')) break;
            return fail("expected ',' or '}'");
        }
        out = Value(std::move(obj));
        return true;
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    std::string error_;
};

inline bool parse(std::string_view text, Value& out, std::string& error) {
    Parser parser(text);
    return parser.parse(out, error);
}

}  // namespace sgs::json
