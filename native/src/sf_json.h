// sf_json.h —— 极简 JSON 值 + 解析器 + 写出器。
//
// 写出器必须与 Python 的 json.dumps(obj, ensure_ascii=False, indent=2) **逐字节一致**，
// 因为 --cli --json 的输出要能和 Python 版做差分比对（除 elapsed_s 等易变字段）。
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sf {
namespace json {

class Value;
using Ptr = std::shared_ptr<Value>;

enum class Kind { Null, Bool, Int, Double, String, Array, Object };

class Value {
  public:
    Kind kind = Kind::Null;
    bool boolean = false;
    int64_t i = 0;
    double d = 0.0;
    std::string s;
    std::vector<Ptr> items;                            // Array
    std::vector<std::pair<std::string, Ptr>> members;  // Object：保持插入顺序

    static Ptr makeNull();
    static Ptr makeBool(bool v);
    static Ptr makeInt(int64_t v);
    static Ptr makeDouble(double v);
    static Ptr makeString(const std::string& v);
    static Ptr makeArray();
    static Ptr makeObject();

    bool isNull() const { return kind == Kind::Null; }
    bool isBool() const { return kind == Kind::Bool; }
    bool isInt() const { return kind == Kind::Int; }
    bool isDouble() const { return kind == Kind::Double; }
    bool isNumber() const { return kind == Kind::Int || kind == Kind::Double; }
    bool isString() const { return kind == Kind::String; }
    bool isArray() const { return kind == Kind::Array; }
    bool isObject() const { return kind == Kind::Object; }

    // 对象取键（不存在返回 nullptr）；数组/对象的大小
    Ptr get(const std::string& key) const;
    bool has(const std::string& key) const;
    size_t size() const;
    void pushBack(const Ptr& v);                       // Array
    void set(const std::string& key, const Ptr& v);    // Object：已存在则原位覆盖值
};

// 与 json.dumps(ensure_ascii=False, indent=2) 对齐；indent<0 表示紧凑模式（无空白）
std::string dump(const Ptr& v, int indent = 2);
// 解析；失败返回 nullptr 并填 error（错误消息里带位置）。允许可选的前后空白，
// 但**尾部多余内容必须报错**（Python json.loads 的行为）。
Ptr parse(const std::string& text, std::string& error);
// 便捷：dump + 结尾换行（Python 那边是 json.dump 后再 write("\n")）
std::string dumpWithTrailingNewline(const Ptr& v, int indent = 2);

}  // namespace json
}  // namespace sf
