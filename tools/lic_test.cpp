// CS Box C++ 版 · 卡密模块对拍测试
//
// 对照权威参照实现 tools/lic_ref.py。任何一项不一致都说明 C++ 侧写错了。
// 用法：  lic_test.exe

#include "../src/base.h"
#include "../src/crypto.h"
#include "../src/device.h"
#include "../src/license.h"

#include <cstdio>
#include <clocale>
#include <string>
#include <vector>

using namespace csbox;

static int g_bad = 0;

static void check(bool ok, const std::string& name, const std::string& detail)
{
    std::string line = (ok ? "  [OK]   " : "  [FAIL] ") + name;
    if (!detail.empty()) line += "  " + detail;
    printf("%s\n", line.c_str());
    if (!ok) ++g_bad;
}

static bool eq(const std::string& a, const std::string& b)
{
    return a == b;
}

// ---------------------------------------------------------------- 向量

struct Vec
{
    const char* serial;
    const char* v1_code;
    const char* v1_key1;
    const char* v2_code;
    const char* v2_key1;
    const char* v2_key2;
};

// 全部来自 `python tools/lic_ref.py --vectors`
static const Vec VECS[] = {
    { "EA67-D504-1A2B",         "D622-4B10", "2YREWE-ABH4N5-42RWSN-54WUKA",
      "3A00BD-857A3C", "08X01FC5-F8Y02000-4H3EKK8X-004V7FYT", "08X01FC5-F8Y04000-75W16P51-T5HZSR4P" },
    { "To be filled by O.E.M.", "9220-E30E", "SIQOGD-QBMJVM-SPO5JQ-FWI7A5",
      "866446-61F1EC", "0A368HK1-Y7P02000-AY47VEKS-RM5PNSXN", "0A368HK1-Y7P04000-MY58AH2D-1YESNG13" },
    { "0x0000000000",           "1A11-D1B7", "DII5DN-YBN4MD-KWSV6W-UQCL4T",
      "1FD333-99DE49", "08FX6CWS-VS4G2000-KNAF5GT2-WJ9KQKAV", "08FX6CWS-VS4G4000-1QB4NFCD-5V5Q9V3Q" },
    { "1234567890",             "5B9A-2380", "LONCHA-ABY6EB-KZ3E4J-RLHCE2",
      "AFA185-462AAB", "0AQT31A6-5ANG2000-65YGAW1Z-X5HZVJTA", "0AQT31A6-5ANG4000-0S5CZ90F-FKQ6PFTF" },
    { "ABCDEF123456",           "EB7B-36FD", "5N5TN7-IBLAKU-JJXD4Q-LXQ2NZ",
      "DDE942-ADDFE5", "0BEYJGND-VZJG2000-1TQ04AM9-ZBRJR4KS", "0BEYJGND-VZJG4000-CVMTY4E7-6V4WJ197" },
    { "default string",         "1747-373B", "C5DTOO-YBJ6Y7-FXKUT2-TOKMRH",
      "4165B6-C57FA3", "090PBDP5-FYHG2000-6JGXGN8E-QS8ZA6M3", "090PBDP5-FYHG4000-H0R2SDJ0-B4Y924WX" },
};

int wmain()
{
    setlocale(LC_ALL, ".UTF8");
    SetConsoleOutputCP(CP_UTF8);

    printf("================================================================\n");
    printf("  卡密模块 · C++ 对拍测试\n");
    printf("================================================================\n\n");

    // ---------------------------------------------------------- 密钥
    printf("[1] 密钥推导（对拍 lic_ref.py 的 secret_hex）\n");
    {
        // 通过公开接口间接验证：v2 生成结果必须逐字符吻合向量
        // 这里直接给出期望的 secret 十六进制，用一条已知 payload 反推
        std::string s = generate_v2("EA67-D504-1A2B", 1, 0x00);
        check(eq(s, "08X01FC5-F8Y02000-4H3EKK8X-004V7FYT"),
              "v2 密钥正确（由卡密#1 反证）", s);
        std::string s2 = generate_v1("EA67-D504-1A2B", 1);
        check(eq(s2, "2YREWE-ABH4N5-42RWSN-54WUKA"),
              "v1 密钥正确（由卡密#1 反证）", s2);
    }

    // ---------------------------------------------------------- Crockford
    printf("\n[2] Crockford Base32\n");
    {
        std::vector<uint8_t> raw;
        for (int i = 0; i < 20; ++i) raw.push_back((uint8_t)i);
        std::string enc = b32_crockford_encode(raw);
        std::vector<uint8_t> dec = b32_crockford_decode(enc);
        check(enc.size() == 32, "20 字节 -> 32 字符", enc);
        check(dec == raw, "往返一致", "");
    }
    {
        // 手抄容错
        check(b32_crockford_decode("O") == b32_crockford_decode("0"),
              "O 视作 0", "");
        check(b32_crockford_decode("I") == b32_crockford_decode("1"),
              "I 视作 1", "");
        check(b32_crockford_decode("L") == b32_crockford_decode("1"),
              "L 视作 1", "");
    }

    // ---------------------------------------------------------- 归一化
    printf("\n[3] 归一化\n");
    {
        struct { const char* in; const char* want; } cases[] = {
            { "o0O0",        "0000"   },
            { "iIlL",        "1111"   },
            { "abc-def",     "ABCDEF" },
            { "  a b _ c ",  "ABC"    },
        };
        for (auto& c : cases)
        {
            std::string got = normalize_v2(c.in);
            check(eq(got, c.want), std::string("v2 归一化 ") + c.in, got);
        }
    }

    // ---------------------------------------------------------- 设备码
    printf("\n[4] 设备码（对拍 lic_ref.py）\n");
    for (const Vec& v : VECS)
    {
        if (v.v2_code[0])
        {
            std::string got = device_code_v2(v.serial);
            check(eq(got, v.v2_code), std::string("v2 ") + v.serial, got);
        }
        if (v.v1_code[0])
        {
            std::string got = device_code_v1(v.serial);
            check(eq(got, v.v1_code), std::string("v1 ") + v.serial, got);
        }
    }

    // ---------------------------------------------------------- 生成
    printf("\n[5] 生成（对拍 lic_ref.py）\n");
    for (const Vec& v : VECS)
    {
        if (v.v2_key1[0])
        {
            std::string got = generate_v2(v.serial, 1, 0x00);
            check(eq(got, v.v2_key1), std::string("v2 卡密#1 ") + v.serial, got);
            std::string got2 = generate_v2(v.serial, 2, 0x00);
            check(eq(got2, v.v2_key2), std::string("v2 卡密#2 ") + v.serial, got2);
        }
        if (v.v1_key1[0])
        {
            std::string got = generate_v1(v.serial, 1);
            check(eq(got, v.v1_key1), std::string("v1 卡密#1 ") + v.serial, got);
        }
    }

    // ---------------------------------------------------------- 校验
    printf("\n[6] 校验路径\n");
    {
        const char* ser = "EA67-D504-1A2B";
        const char* K_TEMP = "08X01FC5-F8Y0200G-SGQTNSK3-B5ADDCV4";

        License l = verify(K_TEMP, ser);
        check(l.ok && l.version == LicVersion::V2 && l.serial == 1,
              "v2 正版卡通过", license_summary(l));
        check(l.kind == LicKind::Temp && l.minutes == TEMP_MINUTES,
              "卡密类型解析为临时卡 40 分钟", license_summary(l));

        License l1 = verify("2YREWE-ABH4N5-42RWSN-54WUKA", ser);
        check(l1.ok && l1.version == LicVersion::V1,
              "v1 老卡通过（向后兼容）", license_summary(l1));
        check(l1.kind == LicKind::Legacy && l1.minutes == 0,
              "v1 老卡标记为旧版永久且不过期", license_summary(l1));

        // 别台设备
        License l2 = verify(K_TEMP, "OTHER-SERIAL-999");
        check(!l2.ok, "别台设备被拒", l2.reason);

        // 改一位
        std::string body = normalize_v2(K_TEMP);
        body[5] = (body[5] == 'A') ? 'B' : 'A';
        License l3 = parse(body);
        check(!l3.ok, "改一位被拒", l3.reason);

        // 小写 + 空格 + 手抄混淆
        License l4 = verify("08x01fc5 f8y0200g sgqt nsk3 b5addcv4", ser);
        check(l4.ok, "小写/空格可识别", license_summary(l4));

        License l5 = verify("08X01FC5-F8Y020OG-SGQTNSK3-B5ADDCV4", ser);
        check(l5.ok, "O 代替 0 可识别", license_summary(l5));

        // 长度不对
        License l6 = parse("ABC");
        check(!l6.ok, "乱输入被拒", l6.reason);
    }

    // ---------------------------------------------------------- 授权类型
    printf("\n[7] 授权类型（flags 高 4 位）\n");
    {
        std::string ser = "EA67-D504-1A2B";
        struct { uint8_t flags; const char* want; int minutes; } cases[] = {
            { (uint8_t)((int(LicKind::Temp)    << 4) | 0x00), "临时卡 40 分钟",
              TEMP_MINUTES },
            { (uint8_t)((int(LicKind::Monthly) << 4) | 0x01), "月卡 1 个月（30 天）",
              MONTH_MINUTES },
            { (uint8_t)((int(LicKind::Annual)  << 4) | 0x01), "年卡 1 年（365 天）",
              YEAR_MINUTES },
            { (uint8_t)((int(LicKind::Monthly) << 4) | 0x0F), "月卡 15 个月（450 天）",
              15 * MONTH_MINUTES },
        };
        for (auto& c : cases)
        {
            std::string k = generate_v2(ser, 7, c.flags);
            License l = verify(k, ser);
            std::string sum = license_summary(l);
            check(l.ok && eq(sum, c.want) && l.minutes == c.minutes,
                  std::string("flags=") + format("0x%02X", c.flags), sum);
        }

        // 永久卡的编号已经被回收，遇到必须拒
        {
            std::string k = generate_v2(ser, 7, 0x00);
            License l = parse(k);
            check(!l.ok, "旧永久卡编号（0x00）被拒", l.reason);
        }
        // 月卡/年卡的参数不能是 0
        {
            std::string k = generate_v2(ser, 7, (uint8_t)(int(LicKind::Monthly) << 4));
            License l = parse(k);
            check(!l.ok, "月卡参数为 0 被拒", l.reason);
        }
    }

    // ---------------------------------------------------------- 本机真机
    printf("\n[8] 本机真实设备\n");
    {
        DeviceInfo di = detect_device();
        if (!di.ok())
        {
            check(false, "读取主板序列号", "失败（WMI 不可用）");
        }
        else
        {
            std::string ser = w_to_u8(di.serial);
            std::string src = w_to_u8(di.source);
            printf("         序列号 = %s   来源 = %s\n", ser.c_str(), src.c_str());

            std::string c1 = device_code_v1(ser);
            std::string c2 = device_code_v2(ser);
            printf("         v1 设备码 = %s\n", c1.c_str());
            printf("         v2 设备码 = %s\n", c2.c_str());

            // Python 版（cardlic.py）在本机算出的就是 EA67-D504
            check(eq(c1, "EA67-D504"), "v1 设备码与 Python 版一致 ✓", c1);

            // 本机 v1 卡密（probe 里验证过的）
            std::string kh = generate_v1(ser, 1);
            check(eq(kh, "5JT5KB-ABHHOR-FAOEEC-ALRS4R"), "v1 卡密与 keygen.py 一致 ✓", kh);

            // 本机 v2 卡密：临时卡（40 分钟）。永久卡已停发，不再作为默认样例。
            std::string k2 = generate_v2(ser, 1, (uint8_t)(int(LicKind::Temp) << 4));
            printf("         v2 临时卡 = %s\n", k2.c_str());
            printf("         v2 月卡   = %s\n",
                   generate_v2(ser, 1, (uint8_t)((int(LicKind::Monthly) << 4) | 1)).c_str());
            printf("         v2 年卡   = %s\n",
                   generate_v2(ser, 1, (uint8_t)((int(LicKind::Annual) << 4) | 1)).c_str());

            License lk = verify_local(k2);
            check(lk.ok && lk.kind == LicKind::Temp && lk.minutes == TEMP_MINUTES,
                  "本机 v2 临时卡自验通过", license_summary(lk));
        }
    }

    printf("\n================================================================\n");
    printf("  RESULT = %s\n", g_bad == 0 ? "ALL PASS" : (format("%d FAILED", g_bad)).c_str());
    printf("================================================================\n");
    return g_bad;
}
