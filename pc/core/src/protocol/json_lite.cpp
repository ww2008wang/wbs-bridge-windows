#include "json_lite.h"

#include <cctype>   // 复查二轮 2026-12-19：std::isdigit 需要（旧版靠传递包含，MSVC 不保证）
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>

namespace wbsbd {
namespace json {

const Value Value::kNull;

/* ============================== Value ============================== */

bool Value::as_bool(bool def) const {
    if (type_ == Type::Bool)   return bool_;
    if (type_ == Type::Number) return number_ != 0.0;
    return def;
}

double Value::as_double(double def) const {
    if (type_ == Type::Number) return number_;
    if (type_ == Type::Bool)   return bool_ ? 1.0 : 0.0;
    return def;
}

int Value::as_int(int def) const {
    if (type_ != Type::Number) return def;
    return static_cast<int>(number_);
}

int64_t Value::as_i64(int64_t def) const {
    if (type_ != Type::Number) return def;
    return static_cast<int64_t>(number_);
}

std::string Value::as_string(const std::string& def) const {
    if (type_ == Type::String) return string_;
    return def;
}

const Value& Value::operator[](const std::string& key) const {
    if (type_ != Type::Object) return kNull;
    auto it = object_.find(key);
    return (it == object_.end()) ? kNull : it->second;
}

const Value& Value::at(size_t index) const {
    if (type_ != Type::Array || index >= array_.size()) return kNull;
    return array_[index];
}

size_t Value::size() const {
    if (type_ == Type::Array)  return array_.size();
    if (type_ == Type::Object) return object_.size();
    return 0;
}

bool Value::has(const std::string& key) const {
    return type_ == Type::Object && object_.find(key) != object_.end();
}

/* ============================== Parser ============================== */

class Parser {
public:
    Parser(const std::string& text) : s_(text) {}

    bool run(Value& out) {
        skip_ws();
        if (!parse_value(out, 0)) return false;
        skip_ws();
        return true;
    }

private:
    // 深度上限，防止恶意/损坏输入把栈打穿
    static constexpr int kMaxDepth = 64;

    void skip_ws() {
        while (i_ < s_.size()) {
            char c = s_[i_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++i_; continue; }
            break;
        }
    }

    bool parse_value(Value& out, int depth) {
        if (depth > kMaxDepth) return false;
        if (i_ >= s_.size()) return false;

        char c = s_[i_];
        switch (c) {
            case '{': return parse_object(out, depth);
            case '[': return parse_array(out, depth);
            case '"': {
                std::string str;
                if (!parse_string(str)) return false;
                out.type_ = Value::Type::String;
                out.string_ = std::move(str);
                return true;
            }
            case 't': return parse_literal("true", out, true);
            case 'f': return parse_literal("false", out, false);
            case 'n': {
                if (match("null")) {
                    out.type_ = Value::Type::Null;
                    return true;
                }
                return false;
            }
            default:  return parse_number(out);
        }
    }

    bool match(const char* lit) {
        size_t n = std::strlen(lit);
        if (i_ + n > s_.size()) return false;
        if (s_.compare(i_, n, lit) != 0) return false;
        i_ += n;
        return true;
    }

    bool parse_literal(const char* lit, Value& out, bool b) {
        if (!match(lit)) return false;
        out.type_ = Value::Type::Bool;
        out.bool_ = b;
        return true;
    }

    bool parse_number(Value& out) {
        size_t start = i_;
        if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+')) ++i_;
        bool digits = false;
        while (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) { ++i_; digits = true; }
        if (i_ < s_.size() && s_[i_] == '.') {
            ++i_;
            while (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) { ++i_; digits = true; }
        }
        if (!digits) return false;
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            ++i_;
            if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+')) ++i_;
            bool exp_digits = false;
            while (i_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i_]))) { ++i_; exp_digits = true; }
            if (!exp_digits) return false;
        }
        std::string num = s_.substr(start, i_ - start);
        out.type_ = Value::Type::Number;
        out.number_ = std::atof(num.c_str());
        return true;
    }

    bool parse_string(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        ++i_; // 跳过开头引号
        out.clear();
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c != '\\') { out.push_back(c); continue; }

            if (i_ >= s_.size()) return false;
            char e = s_[i_++];
            switch (e) {
                case '"':  out.push_back('"');  break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/');  break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    if (i_ + 4 > s_.size()) return false;
                    unsigned cp = 0;
                    for (int k = 0; k < 4; ++k) {
                        char h = s_[i_++];
                        cp <<= 4;
                        if (h >= '0' && h <= '9')      cp |= unsigned(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= unsigned(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= unsigned(h - 'A' + 10);
                        else return false;
                    }
                    // 只处理 BMP，代理对按替换符简化（本项目字符串均为中文/ASCII）
                    if (cp < 0x80) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default: return false;
            }
        }
        return false; // 未闭合
    }

    bool parse_object(Value& out, int depth) {
        ++i_; // '{'
        out.type_ = Value::Type::Object;
        out.object_.clear();
        skip_ws();
        if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }

        while (true) {
            skip_ws();
            std::string key;
            if (!parse_string(key)) return false;
            skip_ws();
            if (i_ >= s_.size() || s_[i_] != ':') return false;
            ++i_;
            skip_ws();
            Value v;
            if (!parse_value(v, depth + 1)) return false;
            out.object_[key] = std::move(v);
            skip_ws();
            if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
            if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
            return false;
        }
    }

    bool parse_array(Value& out, int depth) {
        ++i_; // '['
        out.type_ = Value::Type::Array;
        out.array_.clear();
        skip_ws();
        if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }

        while (true) {
            skip_ws();
            Value v;
            if (!parse_value(v, depth + 1)) return false;
            out.array_.push_back(std::move(v));
            skip_ws();
            if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
            if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
            return false;
        }
    }

    const std::string& s_;
    size_t i_ = 0;
};

bool parse(const std::string& text, Value& out) {
    Parser p(text);
    return p.run(out);
}

/* ============================== dump ============================== */

std::string dump(const Value& v) {
    switch (v.type()) {
        case Value::Type::Null:
            return "null";
        case Value::Type::Bool:
            return v.as_bool() ? "true" : "false";
        case Value::Type::Number: {
            double d = v.as_double();
            // 整数值不带小数点，浮点保留 3 位（与 Builder 行为一致）
            char buf[40];
            double int_part = 0;
            if (std::modf(d, &int_part) == 0.0 &&
                d >= -1e15 && d <= 1e15) {
                std::snprintf(buf, sizeof(buf), "%lld",
                              static_cast<long long>(d));
            } else {
                std::snprintf(buf, sizeof(buf), "%.3f", d);
            }
            return buf;
        }
        case Value::Type::String:
            return "\"" + escape(v.as_string()) + "\"";
        case Value::Type::Array: {
            std::string out = "[";
            bool first = true;
            for (const auto& item : v.items()) {
                if (!first) out += ",";
                first = false;
                out += dump(item);
            }
            out += "]";
            return out;
        }
        case Value::Type::Object: {
            std::string out = "{";
            bool first = true;
            for (const auto& kv : v.members()) {
                if (!first) out += ",";
                first = false;
                out += "\"" + escape(kv.first) + "\":" + dump(kv.second);
            }
            out += "}";
            return out;
        }
    }
    return "null";
}

/* ============================== Builder ============================== */

std::string escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    // UTF-8 多字节原样透传
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

void Builder::append_escaped(const std::string& s) {
    buffer_ += '"';
    buffer_ += escape(s);
    buffer_ += '"';
}

void Builder::before_value() {
    if (depth_ > 0) {
        if (!first_) buffer_ += ',';
        first_ = false;
    }
    expect_value_ = false;
}

void Builder::after_value() {
    // 标量写入后，下一次 key()/value() 前需要补逗号，由 before_value 处理
}

Builder& Builder::begin_object() {
    before_value();
    buffer_ += '{';
    ++depth_;
    first_ = true;
    return *this;
}

Builder& Builder::end_object() {
    buffer_ += '}';
    --depth_;
    if (depth_ > 0) first_ = false;
    return *this;
}

Builder& Builder::begin_array() {
    before_value();
    buffer_ += '[';
    ++depth_;
    first_ = true;
    return *this;
}

Builder& Builder::end_array() {
    buffer_ += ']';
    --depth_;
    if (depth_ > 0) first_ = false;
    return *this;
}

Builder& Builder::key(const std::string& k) {
    if (depth_ > 0) {
        if (!first_) buffer_ += ',';
        // 对象内：写一个"键"后紧跟值，值不再加逗号
        buffer_ += '"';
        buffer_ += escape(k);
        buffer_ += "\":";
        first_ = true;   // 让紧接的 value() 不补逗号
        expect_value_ = true;
    }
    return *this;
}

Builder& Builder::value(const std::string& v) {
    if (!expect_value_) before_value();
    append_escaped(v);
    expect_value_ = false;
    first_ = false;
    return *this;
}

Builder& Builder::value(const char* v) {
    return value(std::string(v ? v : ""));
}

Builder& Builder::value(bool v) {
    if (!expect_value_) before_value();
    buffer_ += v ? "true" : "false";
    expect_value_ = false;
    first_ = false;
    return *this;
}

Builder& Builder::value(int v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d", v);
    if (!expect_value_) before_value();
    buffer_ += buf;
    expect_value_ = false;
    first_ = false;
    return *this;
}

Builder& Builder::value(int64_t v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
    if (!expect_value_) before_value();
    buffer_ += buf;
    expect_value_ = false;
    first_ = false;
    return *this;
}

Builder& Builder::value(uint32_t v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%u", v);
    if (!expect_value_) before_value();
    buffer_ += buf;
    expect_value_ = false;
    first_ = false;
    return *this;
}

Builder& Builder::value(double v) {
    char buf[40];
    if (!std::isfinite(v)) {
        std::snprintf(buf, sizeof(buf), "0");
    } else {
        std::snprintf(buf, sizeof(buf), "%.3f", v);
    }
    if (!expect_value_) before_value();
    buffer_ += buf;
    expect_value_ = false;
    first_ = false;
    return *this;
}

Builder& Builder::null_value() {
    if (!expect_value_) before_value();
    buffer_ += "null";
    expect_value_ = false;
    first_ = false;
    return *this;
}

Builder& Builder::raw(const std::string& raw_json) {
    if (!expect_value_) before_value();
    buffer_ += raw_json;
    expect_value_ = false;
    first_ = false;
    return *this;
}

} // namespace json
} // namespace wbsbd
