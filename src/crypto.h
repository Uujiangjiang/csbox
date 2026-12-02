// CS Box C++ 版 · 密码学原语
//
// 全部走 Windows CNG（bcrypt），不引任何第三方加密库：
//   SHA-1 / SHA-256 / HMAC / AES-256-ECB  -> bcrypt
//   Base64                                -> 本文件手写
//
// 用法对应关系：
//   完美 IPC 缓存解密      aes256_ecb_decrypt
//   完美 HTTP 签名         sha1 / sha256 / hmac_sha256
//   5E cranenew x-ca 签名  hmac_sha256 + base64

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

std::string base64_encode(const std::vector<uint8_t>& v);
std::vector<uint8_t> base64_decode(const std::string& s);

} // namespace csbox
