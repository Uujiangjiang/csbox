// CS Box C++ 版 · 卡密（离线授权）
//
// 两套格式并存，靠字符数自动分派：
//   24 字符 -> v1（Python 版 cardlic.py 的历史格式，老卡继续可用）
//   32 字符 -> v2（重写版，20 字节 payload+mac，Crockford Base32）
//
// v1 与 v2 用两套独立密钥、两套独立设备哈希盐。同一块主板在两版下会
// 算出**不同**的设备码，这是刻意设计，防止跨版本混用。
//
// 设计文档见 docs/license-v2.md
// 权威参照实现见 tools/lic_ref.py（C++ 结果与它不一致就是 C++ 错了）

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace csbox {

// ------------------------------------------------------------------ 常量

inline constexpr int V2_VER      = 0x02;
inline constexpr int V2_DEV_LEN  = 6;    // 设备哈希 6 字节 = 48 bit
inline constexpr int V2_BODY     = 20;   // payload(10) + mac(10)
inline constexpr int V2_CHARS    = 32;   // 20*8/5
inline constexpr int V1_CHARS    = 24;   // 15*8/5

// 临时卡时长。写死 40 分钟：够打完一局 CS，不需要用户填任何参数。
inline constexpr int TEMP_MINUTES  = 40;
inline constexpr int DAY_MINUTES   = 1440;
inline constexpr int MONTH_MINUTES = 30 * DAY_MINUTES;    // 月按 30 天算，避免大小月歧义
inline constexpr int YEAR_MINUTES  = 365 * DAY_MINUTES;

// ------------------------------------------------------------------ 类型

enum class LicVersion { None = 0, V1 = 1, V2 = 2 };

// flags 高 4 位的编号空间（0..15）。0 是旧"永久卡"占用的编号，
// 现在已经不再签发 —— 遇到就拒，正好把历史上可能存在的永久卡全部作废。
enum class LicKind
{
    Retired = 0,   // 旧"永久"编号，已停用，遇到即拒
    Temp    = 1,   // 临时卡：固定 40 分钟，arg 位保留（当前忽略）
    Monthly = 2,   // 月卡：arg = 月数（1..15）
    Annual  = 3,   // 年卡：arg = 年数（1..15）
    Legacy  = 9,   // v1 老卡的"永久"，不属于 flags 编码，仅内部标记
};

struct License
{
    bool        ok       = false;
    LicVersion  version  = LicVersion::None;
    int         serial   = 0;
    uint8_t     flags    = 0;
    LicKind     kind     = LicKind::Retired;
    int         kind_arg = 0;
    int         minutes  = 0;        // 有效时长（分钟）；0 = 不过期（仅 v1 老卡）

    std::string reason;              // 失败原因（中文，可直接显示给用户）
    std::string need_device;         // 卡密绑定的设备码（设备不匹配时填入）
    std::string device_code;         // 本机设备码
};

// ------------------------------------------------------------------ 设备码

// v1 设备码：XXXX-XXXX（8 位十六进制）
std::string device_code_v1(const std::string& serial);

// v2 设备码：XXXXXX-XXXXXX（12 位十六进制）
std::string device_code_v2(const std::string& serial);

// 原始设备哈希（对拍用）
std::vector<uint8_t> device_hash_v1(const std::string& serial);
std::vector<uint8_t> device_hash_v2(const std::string& serial);

// 设备码文本 -> 设备哈希字节。
//
// 卡密的 payload 里存的是**设备哈希**而不是原始序列号，所以发卡器只需要
// 用户报上来的设备码（十六进制），不必知道主板序列号。解析失败返回空。
std::vector<uint8_t> device_from_code(const std::string& code, LicVersion v);

// ------------------------------------------------------------------ 归一化

// v2：丢非字母数字 -> 大写 -> I/L 变 1、O 变 0
std::string normalize_v2(const std::string& text);

// v1：只保留 [A-Za-z2-7] -> 大写
std::string normalize_v1(const std::string& text);

// 插入分隔符：v2 按 8 一组，v1 按 6 一组
std::string format_v2(const std::string& body);
std::string format_v1(const std::string& body);

// ------------------------------------------------------------------ 生成
//
// 发卡器专用。主程序不调用（并且 C++ 主程序里也不应链入这个路径的调用者）。

std::string generate_v1(const std::string& serial, int serial_no);
std::string generate_v2(const std::string& serial, int serial_no, uint8_t flags = 0);

// 直接按设备哈希字节发卡。发卡器走这两个（它只有设备码，拿不到主板序列号）。
std::string key_from_device_v1(const std::vector<uint8_t>& dev, int serial_no);
std::string key_from_device_v2(const std::vector<uint8_t>& dev, int serial_no,
                               uint8_t flags = 0);

// ------------------------------------------------------------------ 校验

// 只验签，不验设备。用于诊断"这张卡到底属于哪台机器"。
License parse(const std::string& key);

// 完整校验：验签 + 设备匹配。
License verify(const std::string& key, const std::string& serial);

// 便捷：直接对当前机器校验
License verify_local(const std::string& key);

// ------------------------------------------------------------------ 描述

const char* version_name(LicVersion v);
const char* kind_name(LicKind k);

// 分钟数说成人话："40 分钟" / "3 小时 20 分钟" / "30 天"
// 传 <= 0 返回"不过期"。
std::string duration_text(int minutes);

// "临时卡 40 分钟" / "月卡 1 个月（30 天）" / "年卡 1 年（365 天）"
std::string license_summary(const License& lic);

} // namespace csbox
