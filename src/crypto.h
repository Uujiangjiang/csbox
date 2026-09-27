// CS Box C++ 版 · 密码学原语
//
// 全部走 Windows CNG（bcrypt），不引任何第三方加密库：
//   SHA-1 / SHA-256 / HMAC / AES-256-ECB  -> bcrypt
//   Base64 / Base32(Crockford & RFC4648)  -> 本文件手写（40 行，比引库省事）
//
// 用法对应关系（移植自 Python 侧）：
//   完美 IPC 缓存解密      aes256_ecb_decrypt
//   完美 HTTP 签名         sha1 / sha256 / hmac_sha256
//   5E cranenew x-ca 签名  hmac_sha256 + base64
//   卡密                   hmac_sha256 + crockford32

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace csbox {

std::vector<uint8_t> sha1(const std::vector<uint8_t>& data);
std::vector<uint8_t> sha256(const std::vector<uint8_t>& data);

inline std::vector<uint8_t> sha256(const std::string& s)
{
    return sha256(std::vector<uint8_t>(s.begin(), s.end()));
}

std::vector<uint8_t> hmac_sha256(const std::vector<uint8_t>& key,
                                 const std::vector<uint8_t>& data);

inline std::vector<uint8_t> hmac_sha256(const std::vector<uint8_t>& key,
                                        const std::string& s)
{
    return hmac_sha256(key, std::vector<uint8_t>(s.begin(), s.end()));
}

// AES-256-ECB。data 长度必须是 16 的倍数，否则返回空。
// 不带 padding 的版本用于完美 IPC 缓存（密文已是整块）；
// 带 pkcs7 的版本用于标准 openssl 产出。
std::vector<uint8_t> aes256_ecb_decrypt(const std::vector<uint8_t>& data,
                                        const std::vector<uint8_t>& key);
std::vector<uint8_t> aes256_ecb_encrypt(const std::vector<uint8_t>& data,
                                        const std::vector<uint8_t>& key);
std::vector<uint8_t> aes256_ecb_decrypt_pkcs7(const std::vector<uint8_t>& data,
                                              const std::vector<uint8_t>& key);
std::vector<uint8_t> aes256_ecb_encrypt_pkcs7(const std::vector<uint8_t>& data,
                                              const std::vector<uint8_t>& key);

// ------------------------------------------------------------------ 编码

std::string hex_encode(const std::vector<uint8_t>& v, bool upper = false);
std::vector<uint8_t> hex_decode(const std::string& s);

std::string base64_encode(const std::vector<uint8_t>& v);
std::vector<uint8_t> base64_decode(const std::string& s);

// RFC 4648 Base32，无填充，字母表 A-Z2-7（5E / 卡密 v1 用）
std::string b32_rfc4648_encode(const std::vector<uint8_t>& v);
std::vector<uint8_t> b32_rfc4648_decode(const std::string& s);

// Crockford Base32，字母表 0123456789ABCDEFGHJKMNPQRSTVWXYZ（卡密 v2 用）
std::string b32_crockford_encode(const std::vector<uint8_t>& v);
// 解码时容错：I L -> 1，O -> 0，其余非法字符丢弃
std::vector<uint8_t> b32_crockford_decode(const std::string& s);

// 常量时间比较，防止时序侧信道
bool ct_equal(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b);
inline bool ct_equal(const std::string& a, const std::string& b)
{
    return ct_equal(std::vector<uint8_t>(a.begin(), a.end()),
                    std::vector<uint8_t>(b.begin(), b.end()));
}

// 生成 n 字节密码学随机数（BCryptGenRandom）
std::vector<uint8_t> random_bytes(size_t n);

} // namespace csbox
