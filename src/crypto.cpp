// CS Box C++ 版 · 密码学原语实现

#include "crypto.h"

#include <windows.h>
#include <bcrypt.h>

#include <cstring>
#include <algorithm>

#ifndef NT_SUCCESS
#define NT_SUCCESS(s) (((NTSTATUS)(s)) >= 0)
#endif

namespace csbox {

namespace {

// 通用「开算法 -> 建哈希 -> 塞数据 -> 取摘要」流程，SHA-1 / SHA-256 / HMAC 共用。
// key 非空即走 HMAC。
bool hash_any(LPCWSTR alg_id, const std::vector<uint8_t>& data,
              std::vector<uint8_t>& out, const std::vector<uint8_t>* key)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hh = nullptr;
    std::vector<uint8_t> obj;
    DWORD obj_len = 0, hash_len = 0, cb = 0;
    bool good = false;

    ULONG flags = key ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0;
    if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, alg_id, nullptr, flags)))
        return false;
    if (!NT_SUCCESS(BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH,
                                      (PUCHAR)&obj_len, sizeof(obj_len), &cb, 0)))
        goto done;
    if (!NT_SUCCESS(BCryptGetProperty(alg, BCRYPT_HASH_LENGTH,
                                      (PUCHAR)&hash_len, sizeof(hash_len), &cb, 0)))
        goto done;

    obj.resize(obj_len);
    {
        PUCHAR kp = key ? const_cast<PUCHAR>(key->data()) : nullptr;
        ULONG kl = key ? (ULONG)key->size() : 0;
        if (!NT_SUCCESS(BCryptCreateHash(alg, &hh, obj.data(), obj_len, kp, kl, 0)))
            goto done;
    }
    // 空数据也要过一遍，才能得到空串的摘要
    if (!data.empty() &&
        !NT_SUCCESS(BCryptHashData(hh, (PUCHAR)data.data(), (ULONG)data.size(), 0)))
        goto done;
    out.assign(hash_len, 0);
    if (!NT_SUCCESS(BCryptFinishHash(hh, out.data(), hash_len, 0)))
        goto done;
    good = true;

done:
    if (hh) BCryptDestroyHash(hh);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return good;
}

bool aes_crypt(const std::vector<uint8_t>& data, const std::vector<uint8_t>& key,
               std::vector<uint8_t>& out, bool encrypt, bool pkcs7)
{
    if (key.size() != 16 && key.size() != 24 && key.size() != 32) return false;
    if (data.empty()) return false;
    if (!pkcs7 && (data.size() % 16) != 0) return false;

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE k = nullptr;
    std::vector<uint8_t> obj;
    DWORD obj_len = 0, cb = 0, produced = 0;
    bool good = false;

    if (!NT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0)))
        return false;
    if (!NT_SUCCESS(BCryptSetProperty(alg, BCRYPT_CHAINING_MODE,
                                      (PUCHAR)BCRYPT_CHAIN_MODE_ECB,
                                      sizeof(BCRYPT_CHAIN_MODE_ECB), 0)))
        goto done;
    if (!NT_SUCCESS(BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH,
                                      (PUCHAR)&obj_len, sizeof(obj_len), &cb, 0)))
        goto done;

    obj.resize(obj_len);
    if (!NT_SUCCESS(BCryptGenerateSymmetricKey(alg, &k, obj.data(), obj_len,
                                               (PUCHAR)key.data(), (ULONG)key.size(), 0)))
        goto done;

    {
        // 输出缓冲留一块余量，pkcs7 加密时会多出一个整块
        std::vector<uint8_t> tmp(data.size() + 32);
        ULONG pf = pkcs7 ? BCRYPT_BLOCK_PADDING : 0;
        NTSTATUS st = encrypt
            ? BCryptEncrypt(k, (PUCHAR)data.data(), (ULONG)data.size(), nullptr, nullptr, 0,
                            tmp.data(), (ULONG)tmp.size(), &produced, pf)
            : BCryptDecrypt(k, (PUCHAR)data.data(), (ULONG)data.size(), nullptr, nullptr, 0,
                            tmp.data(), (ULONG)tmp.size(), &produced, pf);
        if (!NT_SUCCESS(st)) goto done;
        out.assign(tmp.begin(), tmp.begin() + produced);
        good = true;
    }

done:
    if (k) BCryptDestroyKey(k);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return good;
}

} // namespace

// ------------------------------------------------------------------ 摘要

std::vector<uint8_t> sha1(const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> out;
    hash_any(BCRYPT_SHA1_ALGORITHM, data, out, nullptr);
    return out;
}

std::vector<uint8_t> sha256(const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> out;
    hash_any(BCRYPT_SHA256_ALGORITHM, data, out, nullptr);
    return out;
}

std::vector<uint8_t> hmac_sha256(const std::vector<uint8_t>& key,
                                 const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> out;
    hash_any(BCRYPT_SHA256_ALGORITHM, data, out, &key);
    return out;
}

// ------------------------------------------------------------------ AES

std::vector<uint8_t> aes256_ecb_decrypt(const std::vector<uint8_t>& data,
                                        const std::vector<uint8_t>& key)
{
    std::vector<uint8_t> out;
    aes_crypt(data, key, out, false, false);
    return out;
}

std::vector<uint8_t> aes256_ecb_encrypt(const std::vector<uint8_t>& data,
                                        const std::vector<uint8_t>& key)
{
    std::vector<uint8_t> out;
    aes_crypt(data, key, out, true, false);
    return out;
}

std::vector<uint8_t> aes256_ecb_decrypt_pkcs7(const std::vector<uint8_t>& data,
                                              const std::vector<uint8_t>& key)
{
    std::vector<uint8_t> out;
    aes_crypt(data, key, out, false, true);
    return out;
}

std::vector<uint8_t> aes256_ecb_encrypt_pkcs7(const std::vector<uint8_t>& data,
                                              const std::vector<uint8_t>& key)
{
    std::vector<uint8_t> out;
    aes_crypt(data, key, out, true, true);
    return out;
}

// ------------------------------------------------------------------ Base64

static const char* B64A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64_encode(const std::vector<uint8_t>& v)
{
    std::string out;
    out.reserve((v.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < v.size(); i += 3)
    {
        uint32_t n = ((uint32_t)v[i] << 16) | ((uint32_t)v[i + 1] << 8) | v[i + 2];
        out.push_back(B64A[(n >> 18) & 63]);
        out.push_back(B64A[(n >> 12) & 63]);
        out.push_back(B64A[(n >> 6) & 63]);
        out.push_back(B64A[n & 63]);
    }
    if (i + 1 == v.size())
    {
        uint32_t n = (uint32_t)v[i] << 16;
        out.push_back(B64A[(n >> 18) & 63]);
        out.push_back(B64A[(n >> 12) & 63]);
        out += "==";
    }
    else if (i + 2 == v.size())
    {
        uint32_t n = ((uint32_t)v[i] << 16) | ((uint32_t)v[i + 1] << 8);
        out.push_back(B64A[(n >> 18) & 63]);
        out.push_back(B64A[(n >> 12) & 63]);
        out.push_back(B64A[(n >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

std::vector<uint8_t> base64_decode(const std::string& s)
{
    static int8_t rev[256];
    static bool built = false;
    if (!built)
    {
        std::memset(rev, -1, sizeof(rev));
        for (int i = 0; i < 64; ++i) rev[(uint8_t)B64A[i]] = (int8_t)i;
        built = true;
    }
    std::vector<uint8_t> out;
    uint32_t buf = 0;
    int bits = 0;
    for (char c : s)
    {
        int8_t v = rev[(uint8_t)c];
        if (v < 0) continue;              // 跳过 = 与换行
        buf = (buf << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8)
        {
            out.push_back((uint8_t)((buf >> (bits - 8)) & 0xFF));
            bits -= 8;
        }
    }
    return out;
}

} // namespace csbox
