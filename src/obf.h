// ===========================================================================
//  obf.h —— 内核常量保护
//
//  目标：`strings CSBox.exe` 不该看见卡密密钥、盐值、签名参数这类材料。
//  做法：常量在编译期就以密文形态进 .rdata，运行时在栈上现解现用。
//  代价：每次求值是一次逐字节异或 —— 只适合低频路径（授权校验、
//        请求签名、启动装配），绝不要放进每帧渲染的热点里。
//
//  这里不做加壳、不改 PE 节属性：那些手段得自己写 loader，
//  在 MinGW 静态链接下收益远不如把材料本身藏起来。
// ===========================================================================

#ifndef CSBOX_OBF_H
#define CSBOX_OBF_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <array>

namespace csbox::obf {

// 逐字节密钥：位置相关，且和这个翻译单元的 seed 混合。
// 单一常数异或能被频率分析一眼看穿，位置相关至少要麻烦得多。
constexpr uint8_t mix(uint8_t seed, size_t i)
{
    return (uint8_t)(seed + (uint8_t)(i * 31u) + (uint8_t)(i >> 1));
}

template <size_t N, uint8_t SEED>
struct Blob
{
    std::array<char, N> b{};

    constexpr explicit Blob(const char* s)
    {
        for (size_t i = 0; i < N; ++i)
            b[i] = (char)((uint8_t)s[i] ^ mix(SEED, i));
    }

    // 解密到调用方给的缓冲区。返回 buf。
    char* dump(char* buf) const
    {
        for (size_t i = 0; i < N; ++i)
            buf[i] = (char)((uint8_t)b[i] ^ mix(SEED, i));
        return buf;
    }

    std::string str() const
    {
        std::string r(N, '\0');
        for (size_t i = 0; i < N; ++i)
            r[i] = (char)((uint8_t)b[i] ^ mix(SEED, i));
        return r;
    }
};

// 字节串（密钥材料）。同一套混合，只是不看 NUL 终止。
template <size_t N, uint8_t SEED>
struct Raw
{
    std::array<uint8_t, N> b{};

    constexpr explicit Raw(const uint8_t* p)
    {
        for (size_t i = 0; i < N; ++i)
            b[i] = (uint8_t)(p[i] ^ mix(SEED, i));
    }

    void dump(uint8_t* out) const
    {
        for (size_t i = 0; i < N; ++i)
            out[i] = (uint8_t)(b[i] ^ mix(SEED, i));
    }

    std::array<uint8_t, N> arr() const
    {
        std::array<uint8_t, N> r{};
        for (size_t i = 0; i < N; ++i)
            r[i] = (uint8_t)(b[i] ^ mix(SEED, i));
        return r;
    }
};

}  // namespace csbox::obf

// ---------------------------------------------------------------------------
//  CS_STR("literal")  ->  std::string
//  密文落在 .rdata，明文只在栈上短暂存在。
//  注意 sizeof 含结尾 NUL，这里刻意只取 sizeof-1 —— 多带一个 0x00
//  会让异或盐和 SHA256 输入都变样（踩过一次，整个设备码全变）。
// ---------------------------------------------------------------------------
#define CS_STR(s)                                                              \
    ([]() {                                                                    \
        constexpr size_t cs_n = sizeof(s) - 1;                                 \
        constexpr uint8_t cs_k = (uint8_t)((__COUNTER__ * 53u + 101u) & 0xFF);  \
        static constexpr csbox::obf::Blob<cs_n, cs_k> cs_b(s);                 \
        return cs_b.str();                                                      \
    }())

// 需要 NUL 结尾的 const char* 时用这个（static 保证生命周期）。
#define CS_CSTR(s)                                                             \
    ([]() -> const char* {                                                     \
        static const std::string cs_s = CS_STR(s);                             \
        return cs_s.c_str();                                                   \
    }())

// ---------------------------------------------------------------------------
//  CS_KEY({0x12, 0x34, ...})  ->  std::array<uint8_t, N>
//  用于 V1_K / V2_K 这类密钥材料。
// ---------------------------------------------------------------------------
#define CS_KEY(...)                                                            \
    ([]() {                                                                    \
        constexpr uint8_t cs_src[] = __VA_ARGS__;                              \
        constexpr size_t cs_n = sizeof(cs_src) / sizeof(cs_src[0]);            \
        constexpr uint8_t cs_k = (uint8_t)((__COUNTER__ * 67u + 23u) & 0xFF);  \
        static constexpr csbox::obf::Raw<cs_n, cs_k> cs_b(cs_src);             \
        return cs_b.arr();                                                      \
    }())

#endif  // CSBOX_OBF_H
