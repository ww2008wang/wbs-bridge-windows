/**
 * @file json_lite.h
 * @brief 极简 JSON 读写工具（核心库内部使用，不依赖第三方库）
 *
 * 只覆盖本项目实际用到的子集：对象/数组/字符串/数字/布尔/null。
 * 解析失败一律返回 false，不抛异常（滤波器与核心库都不能因坏 JSON 崩溃）。
 */

#ifndef WBSCORE_JSON_LITE_H
#define WBSCORE_JSON_LITE_H

#include <string>
#include <vector>
#include <map>
#include <cstdint>

namespace wbsbd {
namespace json {

/* ------------------------------ 读取 ------------------------------ */

/**
 * @brief 解析后的 JSON 值
 *
 * 为省依赖，数字统一存 double，整数值用 as_int() 取。
 */
class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Value() = default;

    Type type() const { return type_; }
    bool is_null()   const { return type_ == Type::Null; }
    bool is_object() const { return type_ == Type::Object; }
    bool is_array()  const { return type_ == Type::Array; }

    bool        as_bool(bool def = false) const;
    double      as_double(double def = 0.0) const;
    int         as_int(int def = 0) const;
    int64_t     as_i64(int64_t def = 0) const;
    std::string as_string(const std::string& def = std::string()) const;

    /** 对象取成员，不存在返回 Null 值 */
    const Value& operator[](const std::string& key) const;
    /** 数组取元素，越界返回 Null 值 */
    const Value& at(size_t index) const;

    size_t size() const;
    bool   has(const std::string& key) const;

    const std::vector<Value>& items() const { return array_; }
    const std::map<std::string, Value>& members() const { return object_; }

private:
    friend class Parser;
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<Value> array_;
    std::map<std::string, Value> object_;
    static const Value kNull;
};

/** 解析 UTF-8 JSON 文本。成功返回 true。 */
bool parse(const std::string& text, Value& out);

/**
 * @brief 把 Value 序列化回 JSON 文本（复查修复 2026-12-19 新增）
 *
 * OnLenses 需要把解析出的 lenses 数组原样转发进事件 JSON，
 * 旧版误用字面量 "[...]" 产生非法 JSON。
 */
std::string dump(const Value& v);

/* ------------------------------ 写入 ------------------------------ */

/**
 * @brief 流式 JSON 构建器
 *
 * 用法：
 *   Builder b;
 *   b.begin_object();
 *   b.key("t"); b.value("state");
 *   b.key("link"); b.value("usb");
 *   b.end_object();
 *   std::string s = b.take();
 */
class Builder {
public:
    Builder& begin_object();
    Builder& end_object();
    Builder& begin_array();
    Builder& end_array();

    Builder& key(const std::string& k);

    Builder& value(const std::string& v);
    Builder& value(const char* v);
    Builder& value(bool v);
    Builder& value(int v);
    Builder& value(int64_t v);
    Builder& value(uint32_t v);
    Builder& value(double v);
    Builder& null_value();

    /** 直接塞入已构造好的 JSON 片段（必须是合法对象/数组/标量文本） */
    Builder& raw(const std::string& raw_json);

    std::string take() const { return buffer_; }
    const std::string& str() const { return buffer_; }

private:
    void before_value();
    void after_value();
    void append_escaped(const std::string& s);

    std::string buffer_;
    bool        first_ = true;
    int         depth_ = 0;
    bool        expect_value_ = false;
};

/** 字符串转义（供 Builder 内部与外部复用） */
std::string escape(const std::string& s);

} // namespace json
} // namespace wbsbd

#endif // WBSCORE_JSON_LITE_H
