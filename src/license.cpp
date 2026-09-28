#include "license.h"
#include "crypto.h"
#include "device.h"
#include "base.h"
#include "obf.h"
#include "secrets.h"

#include <cstring>
#include <cctype>

namespace csbox {

// ================================================================== 密钥
//
// ⚠⚠ 这四个盐值定稿后不可再动 ⚠⚠
// 改任何一个字节 = 废掉所有已发出的对应版本卡密。
//
// 它们和下面两组 K 都以密文形态存在 exe 里（见 obf.h），
// 明文只在求值那一瞬出现在栈上 —— strings 查不出任何一段。

namespace {

// secret = SHA256( xor(K, SALT 循环异或) + SALT )
std::vector<uint8_t> make_secret(const uint8_t* k, const std::string& salt)
{
    const size_t sl = salt.size();
    std::vector<uint8_t> raw(k, k + 32);
    for (size_t i = 0; i < raw.size(); ++i)
        raw[i] ^= (uint8_t)salt[i % sl];
    for (size_t i = 0; i < sl; ++i)
        raw.push_back((uint8_t)salt[i]);
    return sha256(raw);
}

// v1 签名密钥已随停用一起下线（v1 卡不再有解析分支，留着是死数据）

const std::vector<uint8_t>& secret_v2()
{
    static const std::vector<uint8_t> s = [] {
        const auto k = CS_KEY({SEC_LIC_K_V2});
        return make_secret(k.data(), CS_STR(SEC_LIC_SALT_V2));
    }();
    return s;
}

// HMAC-SHA256 截断到前 n 字节
std::vector<uint8_t> mac_of(const std::vector<uint8_t>& key,
                            const std::vector<uint8_t>& payload, size_t n)
{
    std::vector<uint8_t> m = hmac_sha256(key, payload);
    m.resize(n);
    return m;
}

License fail(const std::string& reason)
{
    License l;
    l.ok = false;
    l.reason = reason;
    return l;
}

} // namespace

// ================================================================== 设备码

// v1 时代的 device_hash_v1 / device_code_v1 / format_v1 已随 v1 停用一并删除：
// 老卡密不再参与校验，也没有任何调用点。
std::vector<uint8_t> device_hash_v2(const std::string& serial)
{
    std::string inp = CS_STR(SEC_LIC_DEV_SALT_V2) + norm_serial(serial);
    std::vector<uint8_t> d = sha256(inp);
    d.resize(V2_DEV_LEN);
    return d;
}

std::string device_code_v2(const std::string& serial)
{
    std::string h = hex_encode(device_hash_v2(serial), true);
    if (h.size() < 12) return "";
    return h.substr(0, 6) + "-" + h.substr(6, 6);
}

// ================================================================== 归一化

std::string normalize_v2(const std::string& text)
{
    std::string s;
    s.reserve(text.size());
    for (unsigned char c : text)
    {
        if (!std::isalnum(c)) continue;
        char u = (char)std::toupper(c);
        if (u == 'I' || u == 'L') u = '1';
        else if (u == 'O')        u = '0';
        s.push_back(u);
    }
    return s;
}

std::string normalize_v1(const std::string& text)
{
    std::string s;
    s.reserve(text.size());
    for (unsigned char c : text)
    {
        char u = (char)std::toupper(c);
        if ((u >= 'A' && u <= 'Z') || (u >= '2' && u <= '7'))
            s.push_back(u);
    }
    return s;
}

std::string format_v2(const std::string& body)
{
    std::string out;
    for (size_t i = 0; i < body.size(); i += 8)
    {
        if (i) out.push_back('-');
        out += body.substr(i, 8);
    }
    return out;
}

// ================================================================== 生成

std::string key_from_device_v2(const std::vector<uint8_t>& dev, int serial_no,
                               uint8_t flags)
{
    if ((int)dev.size() != V2_DEV_LEN) return "";
    std::vector<uint8_t> payload;
    payload.reserve(10);
    payload.push_back((uint8_t)V2_VER);
    payload.insert(payload.end(), dev.begin(), dev.end());
    payload.push_back((uint8_t)(serial_no & 0xFF));
    payload.push_back((uint8_t)((serial_no >> 8) & 0xFF));
    payload.push_back(flags);

    std::vector<uint8_t> mac = mac_of(secret_v2(), payload, 10);
    std::vector<uint8_t> all = payload;
    all.insert(all.end(), mac.begin(), mac.end());

    return format_v2(b32_crockford_encode(all));
}

std::string generate_v2(const std::string& serial, int serial_no, uint8_t flags)
{
    return key_from_device_v2(device_hash_v2(serial), serial_no, flags);
}

// 设备码 -> 原始字节。参数 v 只为兼容老调用点保留：v1 已停用，
// 传 V1 只是要求 8 位长度，不再有任何 v1 校验会走到这里。
std::vector<uint8_t> device_from_code(const std::string& code, LicVersion v)
{
    // 去掉分隔符后必须是纯十六进制，且长度正好够
    std::string h;
    for (unsigned char c : code)
    {
        if (c == '-' || c == ' ' || c == '_' || c == '\t') continue;
        if (!std::isxdigit(c)) return {};
        h.push_back((char)std::toupper(c));
    }
    size_t need = (v == LicVersion::V1) ? 8 : 12;
    if (h.size() != need) return {};

    // 直接按 2 字符一个字节解析（不能用 crypto 的 hex_decode，
    // 那种实现可能会把奇数长度按别的方式处理，这里要严格）
    std::vector<uint8_t> out;
    out.reserve(need / 2);
    for (size_t i = 0; i + 1 < h.size(); i += 2)
    {
        auto nib = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            return c - 'A' + 10;
        };
        out.push_back((uint8_t)((nib(h[i]) << 4) | nib(h[i + 1])));
    }
    return out;
}

// ================================================================== 解析

namespace {

// 从 flags 推导类型 / 参数 / 有效时长（分钟）。
// 返回 false 表示这个类型已经停用 —— 调用方应当直接拒绝这张卡。
bool apply_flags(License& l)
{
    l.kind     = (LicKind)((l.flags >> 4) & 0x0F);
    l.kind_arg = l.flags & 0x0F;
    l.minutes  = 0;

    switch (l.kind)
    {
        case LicKind::Temp:
            // 固定 40 分钟。低 4 位留给以后扩展时长档位，当前忽略。
            l.minutes = TEMP_MINUTES;
            return true;

        case LicKind::Monthly:
            l.minutes = l.kind_arg * MONTH_MINUTES;
            return l.kind_arg >= 1;

        case LicKind::Annual:
            l.minutes = l.kind_arg * YEAR_MINUTES;
            return l.kind_arg >= 1;

        default:
            // 0 是旧的"永久卡"编号，已经不再签发
            return false;
    }
}

License parse_v2(const std::string& key)
{
    std::string body = normalize_v2(key);
    if ((int)body.size() != V2_CHARS)
        return fail(format("卡密长度不对（应为 %d 位字符，实际 %d）",
                           V2_CHARS, (int)body.size()));

    std::vector<uint8_t> raw = b32_crockford_decode(body);
    if ((int)raw.size() != V2_BODY)
        return fail("卡密内容长度异常");

    std::vector<uint8_t> payload(raw.begin(), raw.begin() + 10);
    std::vector<uint8_t> mac(raw.begin() + 10, raw.end());
    std::vector<uint8_t> want = mac_of(secret_v2(), payload, 10);
    if (!ct_equal(want, mac))
        return fail("卡密无效（签名校验不通过）");

    uint8_t ver = payload[0];
    if (ver != V2_VER)
        return fail(format("卡密版本不支持（ver=%d）", (int)ver));

    License l;
    l.ok       = true;
    l.version  = LicVersion::V2;
    l.serial   = (int)payload[7] | ((int)payload[8] << 8);
    l.flags    = payload[9];
    l.reason.clear();

    if (!apply_flags(l))
        return fail(format("此卡密类型已停用（kind=%d）", (int)l.kind));

    // 绑定的设备码，供"此卡属于另一台机器"的提示使用
    {
        std::vector<uint8_t> dev(payload.begin() + 1, payload.begin() + 1 + V2_DEV_LEN);
        std::string h = hex_encode(dev, true);
        if (h.size() >= 12)
            l.need_device = h.substr(0, 6) + "-" + h.substr(6, 6);
    }
    return l;
}

} // namespace

License parse(const std::string& key)
{
    // v1（24 字符）已停用：不再有任何校验分支，遇到就拒，理由单独给，
    // 免得拿老卡的人以为是自己抄错了。
    if (normalize_v2(key).empty() && normalize_v1(key).empty())
        return fail("卡密为空");

    if ((int)normalize_v2(key).size() == V2_CHARS)
        return parse_v2(key);
    if ((int)normalize_v1(key).size() == V1_CHARS)
    {
        // 拒绝的理由写明，同时把版本标成 v1：日志/测试靠它区分「老卡」和「抄错」
        License l = fail("旧版卡密（v1）已停用，请改用新版卡密");
        l.version = LicVersion::V1;
        return l;
    }

    int n2 = (int)normalize_v2(key).size();
    int n1 = (int)normalize_v1(key).size();
    return fail(format("卡密长度不对（识别到 %d/%d 位，新版应为 32 位）", n2, n1));
}

// ================================================================== 校验

License verify(const std::string& key, const std::string& serial)
{
    License l = parse(key);
    if (!l.ok) return l;

    std::string want = device_code_v2(serial);
    l.device_code = want;

    if (!l.need_device.empty() && l.need_device != want)
    {
        l.ok     = false;
        l.reason = format("此卡密绑定的是另一台设备（卡密属于 %s，本机是 %s）",
                          l.need_device.c_str(), want.c_str());
        return l;
    }
    return l;
}

License verify_local(const std::string& key)
{
    DeviceInfo di = detect_device();
    if (!di.ok())
        return fail("读不到本机设备码（WMI 不可用）");

    License l = verify(key, w_to_u8(di.serial));
    if (l.device_code.empty())
        l.device_code = device_code_v2(w_to_u8(di.serial));
    return l;
}

// ================================================================== 描述

const char* version_name(LicVersion v)
{
    switch (v)
    {
        // v1 已于本版停用：枚举值留着是为了让历史 license.json 能被识别并拒绝，
        // 不会再有任何有效的 License 带着这个版本号返回。
        case LicVersion::V1: return "v1（旧版·已停用）";
        case LicVersion::V2: return "v2（新版）";
        default:             return "未知";
    }
}

const char* kind_name(LicKind k)
{
    switch (k)
    {
        case LicKind::Temp:    return "临时卡";
        case LicKind::Monthly: return "月卡";
        case LicKind::Annual:  return "年卡";
        case LicKind::Legacy:  return "旧版永久卡";
        default:               return "已停用";
    }
}

std::string duration_text(int minutes)
{
    if (minutes <= 0)
        return "不过期";

    // 尽量用最大的整单位说人话：40 分钟就说分钟，别写成 0 天
    if (minutes < 60)
        return format("%d 分钟", minutes);

    if (minutes < DAY_MINUTES)
    {
        int h = minutes / 60, m = minutes % 60;
        return m ? format("%d 小时 %d 分钟", h, m) : format("%d 小时", h);
    }

    int d = minutes / DAY_MINUTES;
    int rem = minutes % DAY_MINUTES;
    if (rem == 0)
        return format("%d 天", d);

    int h = rem / 60;
    return h ? format("%d 天 %d 小时", d, h) : format("%d 天", d);
}

std::string license_summary(const License& lic)
{
    if (!lic.ok) return lic.reason;

    switch (lic.kind)
    {
        case LicKind::Temp:
            return format("临时卡 %s", duration_text(lic.minutes).c_str());

        case LicKind::Monthly:
            return format("月卡 %d 个月（%s）",
                          lic.kind_arg, duration_text(lic.minutes).c_str());

        case LicKind::Annual:
            return format("年卡 %d 年（%s）",
                          lic.kind_arg, duration_text(lic.minutes).c_str());

        case LicKind::Legacy:
            return "旧版永久卡（v1）";

        default:
            return format("已停用的类型（flags=0x%02X）", (unsigned)lic.flags);
    }
}

} // namespace csbox
