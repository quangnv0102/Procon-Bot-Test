#pragma once

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// JSON parser/serializer tối giản, tự chứa (máy thi không chắc có sẵn thư viện
// ngoài). Đủ cho wire format HEXUDON: object/array/string/number/bool/null,
// số nguyên giữ chính xác tới 64 bit (index ô, unix time...).
namespace json {

class Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value>;

class Value {
public:
    enum class Type { Null, Bool, Int, Double, String, Array, Object };

    Value() : type_(Type::Null) {}
    Value(std::nullptr_t) : type_(Type::Null) {}
    Value(bool b) : type_(Type::Bool), boolean_(b) {}
    Value(int v) : type_(Type::Int), integer_(v) {}
    Value(long long v) : type_(Type::Int), integer_(v) {}
    Value(size_t v) : type_(Type::Int), integer_(static_cast<long long>(v)) {}
    Value(double v) : type_(Type::Double), number_(v) {}
    Value(const char* s) : type_(Type::String), string_(s) {}
    Value(std::string s) : type_(Type::String), string_(std::move(s)) {}
    Value(Array a) : type_(Type::Array), array_(std::move(a)) {}
    Value(Object o) : type_(Type::Object), object_(std::move(o)) {}

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Int || type_ == Type::Double; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool fallback = false) const { return isBool() ? boolean_ : fallback; }
    long long asInt(long long fallback = 0) const {
        if (type_ == Type::Int) return integer_;
        if (type_ == Type::Double) return static_cast<long long>(number_);
        return fallback;
    }
    double asDouble(double fallback = 0.0) const {
        if (type_ == Type::Double) return number_;
        if (type_ == Type::Int) return static_cast<double>(integer_);
        return fallback;
    }
    const std::string& asString() const {
        static const std::string kEmpty;
        return isString() ? string_ : kEmpty;
    }
    const Array& asArray() const {
        static const Array kEmpty;
        return isArray() ? array_ : kEmpty;
    }
    const Object& asObject() const {
        static const Object kEmpty;
        return isObject() ? object_ : kEmpty;
    }
    Array& array() {
        if (!isArray()) *this = Value(Array{});
        return array_;
    }
    Object& object() {
        if (!isObject()) *this = Value(Object{});
        return object_;
    }

    // Truy cập object[key]; trả Null tĩnh nếu thiếu — tiện cho parse "mềm".
    const Value& operator[](const std::string& key) const {
        static const Value kNull;
        if (!isObject()) return kNull;
        auto it = object_.find(key);
        return it == object_.end() ? kNull : it->second;
    }
    const Value& operator[](size_t index) const {
        static const Value kNull;
        if (!isArray() || index >= array_.size()) return kNull;
        return array_[index];
    }
    bool contains(const std::string& key) const {
        return isObject() && object_.count(key) > 0;
    }
    size_t size() const {
        if (isArray()) return array_.size();
        if (isObject()) return object_.size();
        return 0;
    }

    std::string dump() const {
        std::string out;
        writeTo(out);
        return out;
    }

private:
    void writeTo(std::string& out) const {
        switch (type_) {
            case Type::Null: out += "null"; break;
            case Type::Bool: out += boolean_ ? "true" : "false"; break;
            case Type::Int: out += std::to_string(integer_); break;
            case Type::Double: {
                if (std::isfinite(number_)) {
                    std::ostringstream ss;
                    ss.precision(15);
                    ss << number_;
                    out += ss.str();
                } else {
                    out += "null";
                }
                break;
            }
            case Type::String: writeEscaped(out, string_); break;
            case Type::Array: {
                out += '[';
                for (size_t i = 0; i < array_.size(); ++i) {
                    if (i) out += ',';
                    array_[i].writeTo(out);
                }
                out += ']';
                break;
            }
            case Type::Object: {
                out += '{';
                bool first = true;
                for (const auto& [key, value] : object_) {
                    if (!first) out += ',';
                    first = false;
                    writeEscaped(out, key);
                    out += ':';
                    value.writeTo(out);
                }
                out += '}';
                break;
            }
        }
    }

    static void writeEscaped(std::string& out, const std::string& s) {
        out += '"';
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                        out += buf;
                    } else {
                        out += static_cast<char>(c);
                    }
            }
        }
        out += '"';
    }

    Type type_;
    bool boolean_ = false;
    long long integer_ = 0;
    double number_ = 0.0;
    std::string string_;
    Array array_;
    Object object_;
};

namespace detail {

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    Value parse() {
        Value v = parseValue();
        skipWhitespace();
        if (pos_ != text_.size()) throw std::runtime_error("json: trailing characters");
        return v;
    }

private:
    void skipWhitespace() {
        while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' ||
                                       text_[pos_] == '\n' || text_[pos_] == '\r'))
            ++pos_;
    }
    char peek() {
        skipWhitespace();
        if (pos_ >= text_.size()) throw std::runtime_error("json: unexpected end");
        return text_[pos_];
    }
    char take() {
        char c = peek();
        ++pos_;
        return c;
    }
    void expect(char c) {
        if (take() != c) throw std::runtime_error(std::string("json: expected '") + c + "'");
    }
    bool literal(const char* word) {
        size_t len = std::char_traits<char>::length(word);
        if (text_.compare(pos_, len, word) == 0) {
            pos_ += len;
            return true;
        }
        return false;
    }

    Value parseValue() {
        char c = peek();
        switch (c) {
            case '{': return parseObject();
            case '[': return parseArray();
            case '"': return Value(parseString());
            case 't':
                if (literal("true")) return Value(true);
                break;
            case 'f':
                if (literal("false")) return Value(false);
                break;
            case 'n':
                if (literal("null")) return Value(nullptr);
                break;
            default: return parseNumber();
        }
        throw std::runtime_error("json: invalid literal");
    }

    Value parseObject() {
        expect('{');
        Object obj;
        if (peek() == '}') {
            ++pos_;
            return Value(std::move(obj));
        }
        while (true) {
            std::string key = parseString();
            expect(':');
            obj.emplace(std::move(key), parseValue());
            char c = take();
            if (c == '}') break;
            if (c != ',') throw std::runtime_error("json: expected ',' in object");
        }
        return Value(std::move(obj));
    }

    Value parseArray() {
        expect('[');
        Array arr;
        if (peek() == ']') {
            ++pos_;
            return Value(std::move(arr));
        }
        while (true) {
            arr.push_back(parseValue());
            char c = take();
            if (c == ']') break;
            if (c != ',') throw std::runtime_error("json: expected ',' in array");
        }
        return Value(std::move(arr));
    }

    std::string parseString() {
        if (peek() != '"') throw std::runtime_error("json: expected string");
        ++pos_;
        std::string out;
        while (true) {
            if (pos_ >= text_.size()) throw std::runtime_error("json: unterminated string");
            char c = text_[pos_++];
            if (c == '"') break;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= text_.size()) throw std::runtime_error("json: bad escape");
            char e = text_[pos_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    if (pos_ + 4 > text_.size()) throw std::runtime_error("json: bad \\u");
                    unsigned code = static_cast<unsigned>(
                        std::stoul(text_.substr(pos_, 4), nullptr, 16));
                    pos_ += 4;
                    // UTF-8 hoá; đủ cho BMP (wire format không dùng ký tự ngoài BMP).
                    if (code < 0x80) {
                        out += static_cast<char>(code);
                    } else if (code < 0x800) {
                        out += static_cast<char>(0xC0 | (code >> 6));
                        out += static_cast<char>(0x80 | (code & 0x3F));
                    } else {
                        out += static_cast<char>(0xE0 | (code >> 12));
                        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                        out += static_cast<char>(0x80 | (code & 0x3F));
                    }
                    break;
                }
                default: throw std::runtime_error("json: unknown escape");
            }
        }
        return out;
    }

    Value parseNumber() {
        size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
        bool isDouble = false;
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c >= '0' && c <= '9') {
                ++pos_;
            } else if (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                isDouble = isDouble || c == '.' || c == 'e' || c == 'E';
                ++pos_;
            } else {
                break;
            }
        }
        std::string token = text_.substr(start, pos_ - start);
        if (token.empty() || token == "-") throw std::runtime_error("json: bad number");
        if (isDouble) return Value(std::stod(token));
        return Value(static_cast<long long>(std::stoll(token)));
    }

    const std::string& text_;
    size_t pos_ = 0;
};

}  // namespace detail

inline Value parse(const std::string& text) { return detail::Parser(text).parse(); }

// Parse "mềm": trả Null thay vì ném exception (phản hồi server có thể rác).
inline Value tryParse(const std::string& text, bool* ok = nullptr) {
    try {
        Value v = parse(text);
        if (ok) *ok = true;
        return v;
    } catch (const std::exception&) {
        if (ok) *ok = false;
        return Value();
    }
}

}  // namespace json
