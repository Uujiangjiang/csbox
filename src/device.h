// CS Box C++ 版 · 设备指纹
//
// 通过 WMI 读取主板序列号，取不到时按固定顺序回退。
//
// ⚠ 回退链顺序不可更改：
//     baseboard -> csproduct(UUID) -> bios -> C: 卷序列号
//   Python 版 cardlic.py 就是这个顺序，改一个字都会让已发出的卡密全部失效。

#pragma once

#include <string>

namespace csbox {

struct DeviceInfo
{
    std::wstring serial;   // 原始序列号（未归一化）
    std::wstring source;   // baseboard / csproduct / bios / volumec / 空=失败

    bool ok() const { return !serial.empty(); }
};

// 走 WMI 探测本机序列号。内部会确保 COM 已初始化（重复调用安全）。
DeviceInfo detect_device();

// 归一化：去掉空白与 - _ 并转大写。做设备哈希前必须过这一步。
std::string norm_serial(const std::string& s);

// 判断一个序列号是否是 OEM 占位（"To be filled by O.E.M." / 整串 0 / 整串 F 等）
bool is_invalid_serial(const std::wstring& s);

} // namespace csbox
