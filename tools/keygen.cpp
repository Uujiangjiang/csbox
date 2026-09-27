// CS Box 发卡器（C++ 版）
//
// 卖家专用工具。⚠ 不要把它放进主程序的发布包。
//
// 用法：
//   keygen.exe                              显示本机设备码（v1 / v2）
//   keygen.exe <设备码>                     为该设备发 1 张 v2 永久卡
//   keygen.exe <设备码> -n 5                连发 5 张
//   keygen.exe <设备码> --serial 100        起始序号 100
//   keygen.exe <设备码> --trial 30          30 天试用卡
//   keygen.exe <设备码> --annual 1          1 年年卡
//   keygen.exe <设备码> --v1                发旧版（24 字符）格式
//   keygen.exe --decode <卡密>              只看卡密内容，不校验设备
//   keygen.exe --check  <卡密> <设备码>     校验这张卡属于谁 / 是否有效
//
// 设备码来自主程序「设置」里显示的那串：
//   v2 形如 837E7D-8B79E5（12 位十六进制）
//   v1 形如 EA67-D504     （8 位十六进制）

#include "../src/base.h"
#include "../src/crypto.h"
#include "../src/device.h"
#include "../src/license.h"

#include <cstdio>
#include <clocale>
#include <cstring>
#include <string>
#include <vector>

using namespace csbox;

static void usage()
{
    printf(
        "CS Box 发卡器\n"
        "\n"
        "  keygen.exe                              显示本机设备码\n"
        "  keygen.exe <设备码>                     发 1 张临时卡（40 分钟）\n"
        "  keygen.exe <设备码> --temp              临时卡（40 分钟）\n"
        "  keygen.exe <设备码> --month 1           月卡 N 个月（1..15）\n"
        "  keygen.exe <设备码> --annual 1          年卡 N 年（1..15）\n"
        "  keygen.exe <设备码> -n 5                连发 5 张\n"
        "  keygen.exe <设备码> --serial 100        起始序号 100\n"
        "  keygen.exe <设备码> --v1                发旧版 24 字符格式（永久，仅历史卡）\n"
        "  keygen.exe --decode <卡密>              查看卡密内容\n"
        "  keygen.exe --check <卡密> <设备码>      校验卡密\n"
        "\n"
        "设备码取自主程序「设置」页显示的那一串。\n"
        "永久卡已停止签发。\n");
}

// 把 -n / --serial / --trial 这类需要数值的参数取出来
static bool next_int(int argc, wchar_t** argv, int& i, int& out)
{
    if (i + 1 >= argc) return false;
    out = _wtoi(argv[i + 1]);
    ++i;
    return true;
}

static std::string arg_u8(wchar_t* a)
{
    return w_to_u8(a ? a : L"");
}

int wmain(int argc, wchar_t** argv)
{
    setlocale(LC_ALL, ".UTF8");
    SetConsoleOutputCP(CP_UTF8);

    if (argc < 2)
    {
        // 没有参数：报本机设备码，方便卖家自己核对
        DeviceInfo di = detect_device();
        printf("CS Box 发卡器\n\n");
        if (!di.ok())
        {
            printf("  [!] 读不到本机设备码（WMI 不可用）\n");
            return 1;
        }
        std::string ser = w_to_u8(di.serial);
        printf("  本机序列号   %s（来源 %s）\n", ser.c_str(), w_to_u8(di.source).c_str());
        printf("  v2 设备码    %s\n", device_code_v2(ser).c_str());
        printf("  v1 设备码    %s\n", device_code_v1(ser).c_str());
        printf("\n  用 keygen.exe <设备码> 给客户发卡。\n");
        return 0;
    }

    std::string first = arg_u8(argv[1]);

    // ---------------------------------------------------------- 解码
    if (first == "--decode" || first == "-d")
    {
        if (argc < 3) { usage(); return 2; }
        std::string key = arg_u8(argv[2]);
        License l = parse(key);
        printf("卡密   %s\n", key.c_str());
        if (!l.ok)
        {
            printf("状态   无效 —— %s\n", l.reason.c_str());
            return 1;
        }
        printf("格式   %s\n", version_name(l.version));
        printf("设备码 %s\n", l.need_device.c_str());
        printf("序号   %d\n", l.serial);
        printf("类型   %s\n", license_summary(l).c_str());
        printf("原始   flags=0x%02X  kind=%d arg=%d minutes=%d\n",
               (unsigned)l.flags, (int)l.kind, l.kind_arg, l.minutes);
        return 0;
    }

    // ---------------------------------------------------------- 校验
    if (first == "--check" || first == "-c")
    {
        if (argc < 4) { usage(); return 2; }
        std::string key = arg_u8(argv[2]);
        std::string code = arg_u8(argv[3]);

        License p = parse(key);
        if (!p.ok)
        {
            printf("卡密无效 —— %s\n", p.reason.c_str());
            return 1;
        }
        LicVersion v = p.version;
        printf("卡密   %s\n", key.c_str());
        printf("格式   %s\n", version_name(v));
        printf("归属   设备码 %s\n", p.need_device.c_str());
        printf("类型   %s\n", license_summary(p).c_str());

        std::vector<uint8_t> dev = device_from_code(code, v);
        if (dev.empty())
        {
            printf("给定的设备码 %s 与卡密格式不符（%s 需要 %s 位十六进制）\n",
                   code.c_str(), version_name(v),
                   v == LicVersion::V1 ? "8" : "12");
            return 1;
        }
        std::string h = hex_encode(dev, true);
        std::string norm = (v == LicVersion::V1)
                         ? (h.substr(0, 4) + "-" + h.substr(4, 4))
                         : (h.substr(0, 6) + "-" + h.substr(6, 6));
        printf("比对   %s -> %s\n", code.c_str(), norm.c_str());
        if (norm == p.need_device)
            printf("结果   匹配 ✓\n");
        else
            printf("结果   不匹配 ✗（这张卡绑的是 %s）\n", p.need_device.c_str());
        return norm == p.need_device ? 0 : 1;
    }

    // ---------------------------------------------------------- 发卡
    std::string code = first;
    int count = 1, serial = 1;
    // 默认发临时卡：永久卡已停发，临时卡是最小单位，万一漏指定参数损失也最小
    uint8_t flags = (uint8_t)((int(LicKind::Temp) << 4) | 0x00);
    bool as_v1 = false;
    std::string kind_note = format("临时卡 %d 分钟", TEMP_MINUTES);

    for (int i = 2; i < argc; ++i)
    {
        std::string a = arg_u8(argv[i]);
        if (a == "-n" || a == "--count")
        {
            if (!next_int(argc, argv, i, count)) { usage(); return 2; }
        }
        else if (a == "--serial" || a == "-s")
        {
            if (!next_int(argc, argv, i, serial)) { usage(); return 2; }
        }
        else if (a == "--temp" || a == "--trial")
        {
            // --trial 是旧参数名，保留下来免得已有的脚本/习惯失效
            flags = (uint8_t)((int(LicKind::Temp) << 4) | 0x00);
            kind_note = format("临时卡 %d 分钟", TEMP_MINUTES);
        }
        else if (a == "--month" || a == "--monthly")
        {
            int months = 0;
            if (!next_int(argc, argv, i, months)) { usage(); return 2; }
            if (months < 1 || months > 15)
            {
                printf("月数要在 1..15 之间（flags 只留了 4 bit）\n");
                return 2;
            }
            flags = (uint8_t)((int(LicKind::Monthly) << 4) | (months & 0x0F));
            kind_note = format("月卡 %d 个月", months);
        }
        else if (a == "--annual" || a == "--year")
        {
            int years = 0;
            if (!next_int(argc, argv, i, years)) { usage(); return 2; }
            if (years < 1 || years > 15)
            {
                printf("年数要在 1..15 之间\n");
                return 2;
            }
            flags = (uint8_t)((int(LicKind::Annual) << 4) | (years & 0x0F));
            kind_note = format("年卡 %d 年", years);
        }
        else if (a == "--v1")
        {
            as_v1 = true;
        }
        else if (a == "-h" || a == "--help")
        {
            usage();
            return 0;
        }
        else
        {
            printf("看不懂的参数：%s\n\n", a.c_str());
            usage();
            return 2;
        }
    }

    if (as_v1 && flags != (uint8_t)((int(LicKind::Temp) << 4)))
    {
        printf("旧版格式不带授权类型，--month / --annual 只能配合 v2 使用\n");
        return 2;
    }
    if (count < 1 || count > 5000)
    {
        printf("一次最多发 5000 张\n");
        return 2;
    }
    if (serial < 0 || serial > 65535)
    {
        printf("起始序号要在 0..65535 之间\n");
        return 2;
    }
    if (as_v1 && serial > 255)
    {
        printf("旧版格式序号只有 1 字节（0..255）\n");
        return 2;
    }

    LicVersion v = as_v1 ? LicVersion::V1 : LicVersion::V2;
    std::vector<uint8_t> dev = device_from_code(code, v);
    if (dev.empty())
    {
        printf("设备码格式不对：%s\n", code.c_str());
        printf("  %s 需要 %s 位十六进制（可带分隔符）\n",
               version_name(v), as_v1 ? "8" : "12");
        return 2;
    }

    std::string h = hex_encode(dev, true);
    std::string norm = as_v1 ? (h.substr(0, 4) + "-" + h.substr(4, 4))
                             : (h.substr(0, 6) + "-" + h.substr(6, 6));

    printf("================================================================\n");
    printf("  CS Box 发卡\n");
    printf("================================================================\n");
    printf("  设备码   %s\n", norm.c_str());
    printf("  格式     %s\n", version_name(v));
    printf("  类型     %s\n", kind_note.c_str());
    printf("  数量     %d\n\n", count);

    for (int i = 0; i < count; ++i)
    {
        int sn = serial + i;
        std::string k = as_v1 ? key_from_device_v1(dev, sn)
                              : key_from_device_v2(dev, sn, flags);
        printf("  #%-4d   %s\n", sn, k.c_str());
    }

    printf("\n  以上卡密只对设备码 %s 有效。\n", norm.c_str());
    return 0;
}
