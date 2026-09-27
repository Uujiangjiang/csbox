// CS Box C++ 版 · 轻量 JSON
//
// 完美与 5E 的接口全部返回 JSON，且字段类型很不统一：同一个 score 有时是
// 数字有时是字符串，steamid 一律字符串，date 是毫秒级整数（1.7e12）。
// 所以取值接口统一做成"宽容"的 —— as_int 同时吃 123 和 "123"。
//
// 不引第三方库：这个文件加哥自己的实现也就 500 行，比拉 nlohmann 进来
// 省掉一个 20 MB 的头文件依赖，也避免 C++20 模块化那些麻烦。

#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace csbox {

class Json
{
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() : t_(Type::Null) {}
    Json(bool b) : t_(Type::Bool), b_(b) {}
    Json(double d) : t_(Type::Number), n_(d) {}
    Json(int i) : t_(Type::Number), n_((double)i) {}
    Json(int64_t i) : t_(Type::Number), n_((double)i) {}
    Json(const char* s) : t_(Type::String), s_(s ? s : "") {}
    Json(const std::string& s) : t_(Type::String), s_(s) {}

    static Json array();
    static Json object();

    Type type() const { return t_; }

    bool is_null()   const { return t_ == Type::Null;   }
    bool is_bool()   const { return t_ == Type::Bool;   }
    bool is_number() const { return t_ == Type::Number; }
    bool is_string() const { return t_ == Type::String; }
    bool is_array()  const { return t_ == Type::Array;  }
    bool is_object() const { return t_ == Type::Object; }

    // ---------------------------------------------------------- 取值
    // 全部宽容：类型不对就返回 def，数字/字符串之间自动互转。

    bool        as_bool(bool def = false) const;
    double      as_double(double def = 0.0) const;
    int64_t     as_int(int64_t def = 0) const;
    std::string as_str(const std::string& def = "") const;

    // 数字取不到就试字符串，反之亦然
    std::string text() const { return as_str(); }

    // ---------------------------------------------------------- 数组
    size_t size() const;
    const Json& at(size_t i) const;
    void push_back(const Json& v);

    // ---------------------------------------------------------- 对象
    bool has(const std::string& key) const;

    // 缺键返回一个静态 null，不会抛
    const Json& operator[](const std::string& key) const;

    // 写入用（构建请求体时才需要）
    Json& operator[](const std::string& key);

    // 点号路径取值：j.get("data.score.score")；任意一段缺失即返回 null
    const Json& get(const std::string& path) const;

    // 遍历对象（顺序按 key 字典序，够用）
    const std::map<std::string, Json>& items() const { return o_; }
    const std::vector<Json>&           elems() const { return a_; }

    // ★ 插入序 key 列表。完美接口的 players_info 是个 map，服务端按「自己那队
    //   5 人 + 另一队 5 人」的顺序下发，判断自己在哪一队要靠这个顺序（见
    //   pwapi.cpp 的 ipc_match_players / _ipc_roster）。字典序会让这个假设失效，
    //   所以单另存一份插入序。items() 保持字典序不动，免得影响已有输出。
    const std::vector<std::string>& key_order() const { return ko_; }

    // ---------------------------------------------------------- 解析
    // 成功返回 true 并填 out；失败返回 false 并把出错位置写进 err。
    static bool parse(const std::string& text, Json& out, std::string& err);

    // 只想解析不想管错误时用这个，失败得到 null
    static Json parse(const std::string& text);

    std::string dump(int indent = -1) const;

private:
    Type        t_;
    bool        b_ = false;
    double      n_ = 0.0;
    std::string s_;
    std::vector<Json>           a_;
    std::map<std::string, Json> o_;
    std::vector<std::string>    ko_;    // o_ 的插入序
};

// 字符串转 JSON 字面量（含转义），构建请求体时用
std::string json_quote(const std::string& s);

} // namespace csbox
