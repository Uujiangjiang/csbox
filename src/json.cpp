#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace csbox {

// ================================================================== 构造

Json Json::array()
{
    Json j;
    j.t_ = Type::Array;
    return j;
}

Json Json::object()
{
    Json j;
    j.t_ = Type::Object;
    return j;
}

// ================================================================== 取值

bool Json::as_bool(bool def) const
{
    switch (t_)
    {
        case Type::Bool:   return b_;
        case Type::Number: return n_ != 0.0;
        case Type::String: return (s_ == "true" || s_ == "1");
        default:           return def;
    }
}

double Json::as_double(double def) const
{
    switch (t_)
    {
        case Type::Number: return n_;
        case Type::Bool:   return b_ ? 1.0 : 0.0;
        case Type::String:
        {
            if (s_.empty()) return def;
            const char* p = s_.c_str();
            char* end = nullptr;
            double v = std::strtod(p, &end);
            if (end == p) return def;
            return v;
        }
        default: return def;
    }
}

int64_t Json::as_int(int64_t def) const
{
    switch (t_)
    {
        case Type::Number: return (int64_t)std::llround(n_);
        case Type::Bool:   return b_ ? 1 : 0;
        case Type::String:
        {
            if (s_.empty()) return def;
            const char* p = s_.c_str();
            char* end = nullptr;
            long long v = std::strtoll(p, &end, 10);
            if (end == p)
            {
                // 可能是 "1741.0" 这种
                double d = std::strtod(p, &end);
                if (end == p) return def;
                return (int64_t)std::llround(d);
            }
            return (int64_t)v;
        }
        default: return def;
    }
}

std::string Json::as_str(const std::string& def) const
{
    char buf[64];
    switch (t_)
    {
        case Type::String: return s_;
        case Type::Bool:   return b_ ? "true" : "false";
        case Type::Number:
        {
            // 整数就按整数打，免得 1741 变成 1741.000000
            if (n_ == std::floor(n_) && std::fabs(n_) < 9.0e15)
                snprintf(buf, sizeof(buf), "%lld", (long long)n_);
            else
                snprintf(buf, sizeof(buf), "%g", n_);
            return buf;
        }
        default: return def;
    }
}

// ================================================================== 数组 / 对象

static const Json& null_json()
{
    static const Json n;
    return n;
}

size_t Json::size() const
{
    if (t_ == Type::Array)  return a_.size();
    if (t_ == Type::Object) return o_.size();
    if (t_ == Type::Null)   return 0;
    return 1;
}

const Json& Json::at(size_t i) const
{
    if (t_ == Type::Array && i < a_.size()) return a_[i];
    return null_json();
}

void Json::push_back(const Json& v)
{
    if (t_ != Type::Array)
    {
        t_ = Type::Array;
        a_.clear();
    }
    a_.push_back(v);
}

bool Json::has(const std::string& key) const
{
    return t_ == Type::Object && o_.find(key) != o_.end();
}

const Json& Json::operator[](const std::string& key) const
{
    if (t_ != Type::Object) return null_json();
    auto it = o_.find(key);
    if (it == o_.end()) return null_json();
    return it->second;
}

Json& Json::operator[](const std::string& key)
{
    if (t_ != Type::Object)
    {
        t_ = Type::Object;
        o_.clear();
        ko_.clear();
    }
    if (o_.find(key) == o_.end()) ko_.push_back(key);   // 记插入序
    return o_[key];
}

const Json& Json::get(const std::string& path) const
{
    const Json* cur = this;
    size_t start = 0;
    while (start <= path.size())
    {
        size_t dot = path.find('.', start);
        std::string seg = (dot == std::string::npos)
                        ? path.substr(start)
                        : path.substr(start, dot - start);
        if (!seg.empty())
        {
            // 纯数字段当作数组下标
            bool numeric = !seg.empty();
            for (char c : seg)
                if (c < '0' || c > '9') { numeric = false; break; }

            if (numeric && cur->is_array())
                cur = &cur->at((size_t)std::strtoul(seg.c_str(), nullptr, 10));
            else
                cur = &(*cur)[seg];

            if (cur->is_null() && !numeric) return null_json();
        }
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return *cur;
}

// ================================================================== 解析

namespace {

struct Parser
{
    const char* p;
    const char* end;
    std::string err;

    bool fail(const char* msg)
    {
        if (err.empty())
        {
            char buf[128];
            snprintf(buf, sizeof(buf), "%s（偏移 %d）", msg, (int)(p - begin));
            err = buf;
        }
        return false;
    }

    const char* begin;

    void skip()
    {
        while (p < end)
        {
            char c = *p;
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { ++p; continue; }
            // 有些接口会带 BOM
            if ((unsigned char)c == 0xEF && p + 2 < end &&
                (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
            { p += 3; continue; }
            break;
        }
    }

    bool parse_value(Json& out);

    bool parse_string(std::string& out)
    {
        if (p >= end || *p != '"') return fail("期望字符串");
        ++p;
        out.clear();
        while (p < end)
        {
            unsigned char c = (unsigned char)*p;
            if (c == '"') { ++p; return true; }
            if (c == '\\')
            {
                ++p;
                if (p >= end) return fail("字符串未闭合");
                char e = *p++;
                switch (e)
                {
                    case '"':  out.push_back('"');  break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/');  break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u':
                    {
                        unsigned cp = 0;
                        for (int i = 0; i < 4; ++i)
                        {
                            if (p >= end) return fail("\\u 转义不完整");
                            char h = *p++;
                            cp <<= 4;
                            if (h >= '0' && h <= '9')      cp |= (unsigned)(h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                            else return fail("\\u 转义里出现非十六进制字符");
                        }
                        // 代理对
                        if (cp >= 0xD800 && cp <= 0xDBFF &&
                            p + 1 < end && p[0] == '\\' && p[1] == 'u')
                        {
                            p += 2;
                            unsigned lo = 0;
                            for (int i = 0; i < 4; ++i)
                            {
                                if (p >= end) return fail("代理对不完整");
                                char h = *p++;
                                lo <<= 4;
                                if (h >= '0' && h <= '9')      lo |= (unsigned)(h - '0');
                                else if (h >= 'a' && h <= 'f') lo |= (unsigned)(h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') lo |= (unsigned)(h - 'A' + 10);
                            }
                            if (lo >= 0xDC00 && lo <= 0xDFFF)
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        }
                        // UTF-8 编码
                        if (cp < 0x80) out.push_back((char)cp);
                        else if (cp < 0x800)
                        {
                            out.push_back((char)(0xC0 | (cp >> 6)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        }
                        else if (cp < 0x10000)
                        {
                            out.push_back((char)(0xE0 | (cp >> 12)));
                            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        }
                        else
                        {
                            out.push_back((char)(0xF0 | (cp >> 18)));
                            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
                            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back((char)(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default: return fail("无法识别的转义");
                }
                continue;
            }
            // 原样字节直接抄（UTF-8 中文走这条）
            out.push_back(*p++);
        }
        return fail("字符串未闭合");
    }

    bool parse_number(Json& out)
    {
        const char* s = p;
        if (p < end && (*p == '-' || *p == '+')) ++p;
        bool any = false;
        while (p < end && *p >= '0' && *p <= '9') { ++p; any = true; }
        if (p < end && *p == '.')
        {
            ++p;
            while (p < end && *p >= '0' && *p <= '9') { ++p; any = true; }
        }
        if (p < end && (*p == 'e' || *p == 'E'))
        {
            ++p;
            if (p < end && (*p == '-' || *p == '+')) ++p;
            while (p < end && *p >= '0' && *p <= '9') ++p;
        }
        if (!any) return fail("数字格式不对");

        std::string tok(s, p - s);
        out = Json(std::strtod(tok.c_str(), nullptr));
        return true;
    }
};

bool Parser::parse_value(Json& out)
{
    skip();
    if (p >= end) return fail("内容为空");

    char c = *p;
    switch (c)
    {
        case '{':
        {
            ++p;
            out = Json::object();
            skip();
            if (p < end && *p == '}') { ++p; return true; }
            while (p < end)
            {
                skip();
                std::string key;
                if (!parse_string(key)) return false;
                skip();
                if (p >= end || *p != ':') return fail("对象缺冒号");
                ++p;
                Json v;
                if (!parse_value(v)) return false;
                out[key] = v;
                skip();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; return true; }
                return fail("对象未闭合");
            }
            return fail("对象未闭合");
        }
        case '[':
        {
            ++p;
            out = Json::array();
            skip();
            if (p < end && *p == ']') { ++p; return true; }
            while (p < end)
            {
                Json v;
                if (!parse_value(v)) return false;
                out.push_back(v);
                skip();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; return true; }
                return fail("数组未闭合");
            }
            return fail("数组未闭合");
        }
        case '"':
        {
            std::string s;
            if (!parse_string(s)) return false;
            out = Json(s);
            return true;
        }
        case 't':
            if (end - p >= 4 && std::strncmp(p, "true", 4) == 0)
            { p += 4; out = Json(true); return true; }
            return fail("非法字面量");
        case 'f':
            if (end - p >= 5 && std::strncmp(p, "false", 5) == 0)
            { p += 5; out = Json(false); return true; }
            return fail("非法字面量");
        case 'n':
            if (end - p >= 4 && std::strncmp(p, "null", 4) == 0)
            { p += 4; out = Json(); return true; }
            return fail("非法字面量");
        default:
            return parse_number(out);
    }
}

void dump_string(const std::string& s, std::string& out, bool ascii_only)
{
    out.push_back('"');
    for (unsigned char c : s)
    {
        switch (c)
        {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b";  break;
            case '\f': out += "\\f";  break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20)
                {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04X", c);
                    out += buf;
                }
                else if (ascii_only && c >= 0x80)
                {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04X", c);
                    out += buf;
                }
                else
                {
                    out.push_back((char)c);
                }
        }
    }
    out.push_back('"');
}

void dump_value(const Json& j, std::string& out, int indent, int depth)
{
    bool pretty = indent >= 0;
    std::string pad = pretty ? std::string((size_t)(indent * (depth + 1)), ' ') : std::string();
    std::string pad_end = pretty ? std::string((size_t)(indent * depth), ' ') : std::string();

    switch (j.type())
    {
        case Json::Type::Null:   out += "null"; break;
        case Json::Type::Bool:   out += j.as_bool() ? "true" : "false"; break;
        case Json::Type::Number:
        {
            double d = j.as_double();
            char buf[40];
            if (d == (double)(long long)d && std::fabs(d) < 9.0e15)
                snprintf(buf, sizeof(buf), "%lld", (long long)d);
            else
                snprintf(buf, sizeof(buf), "%.17g", d);
            out += buf;
            break;
        }
        case Json::Type::String:
            dump_string(j.as_str(), out, false);
            break;
        case Json::Type::Array:
        {
            const auto& a = j.elems();
            if (a.empty()) { out += "[]"; break; }
            out.push_back('[');
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (i) out.push_back(',');
                if (pretty) { out.push_back('\n'); out += pad; }
                dump_value(a[i], out, indent, depth + 1);
            }
            if (pretty) { out.push_back('\n'); out += pad_end; }
            out.push_back(']');
            break;
        }
        case Json::Type::Object:
        {
            const auto& o = j.items();
            if (o.empty()) { out += "{}"; break; }
            out.push_back('{');
            bool first = true;
            for (const auto& kv : o)
            {
                if (!first) out.push_back(',');
                first = false;
                if (pretty) { out.push_back('\n'); out += pad; }
                dump_string(kv.first, out, false);
                out.push_back(':');
                if (pretty) out.push_back(' ');
                dump_value(kv.second, out, indent, depth + 1);
            }
            if (pretty) { out.push_back('\n'); out += pad_end; }
            out.push_back('}');
            break;
        }
    }
}

} // namespace

bool Json::parse(const std::string& text, Json& out, std::string& err)
{
    Parser ps;
    ps.begin = text.c_str();
    ps.p     = text.c_str();
    ps.end   = text.c_str() + text.size();

    Json v;
    if (!ps.parse_value(v))
    {
        err = ps.err.empty() ? "解析失败" : ps.err;
        return false;
    }
    ps.skip();
    if (ps.p != ps.end)
    {
        // 容忍尾部空白，但别的字符说明数据被截断或拼接了
        char buf[128];
        snprintf(buf, sizeof(buf), "尾部有多余内容（偏移 %d）", (int)(ps.p - ps.begin));
        err = buf;
        return false;
    }
    out = v;
    err.clear();
    return true;
}

Json Json::parse(const std::string& text)
{
    Json v;
    std::string err;
    if (!parse(text, v, err)) return Json();
    return v;
}

std::string Json::dump(int indent) const
{
    std::string out;
    dump_value(*this, out, indent, 0);
    return out;
}

std::string json_quote(const std::string& s)
{
    std::string out;
    dump_string(s, out, false);
    return out;
}

} // namespace csbox
