# 卡密系统 v2 设计

用户授权重新编写，因此不必再受 v1 的 24 字符格式约束。目标：**更强、更好念、能升级**，
同时**保留对 v1 老卡的验证能力**，已发出去的卡不作废。

---

## 一、v1 的四个问题

| 问题 | v1 现状 | 后果 |
|---|---|---|
| 设备绑定太弱 | `dev` 只有 **4 字节**（2^32） | 碰撞空间偏小 |
| 字母表有毒 | RFC 4648 Base32 的 `I` / `O` / `B` | 手抄卡密时 `0↔O`、`1↔I/l` 必然错 |
| 没有版本位 | 改格式就全废 | 加功能（试用/年卡）无从下手 |
| 只有永久一种 | 无类型概念 | 卖不出时效卡 |

## 二、v2 结构（20 字节 → 32 字符 Crockford Base32）

```
偏移  长度  字段     说明
 0     1    ver      格式版本 = 0x02
 1     6    dev      设备哈希 = SHA256("csbox-lic|" + norm(serial))[:6]      48 bit
 7     2    serial   小端序，同一台设备最多 65536 张卡
 9     1    flags    高 4 位 = 授权类型；低 4 位 = 类型参数
10    10    mac      HMAC-SHA256(secret, payload[0..9])[:10]                80 bit
```

**20 字节 × 8 = 160 bit，正好 32 个 Base32 字符，无填充。**

对比 v1：设备绑定 32 bit → **48 bit**（强 65536 倍），防伪 80 bit 保持不变（已足够：
2^80 ≈ 1.2×10^24，离线暴力不可行）。

## 三、Crockford Base32

字母表：`0123456789ABCDEFGHJKMNPQRSTVWXYZ`

相对 RFC 4648 的关键差别：**去掉了 `I` `L` `O` `U`**。
- 没有 `O` → 不会和 `0` 混
- 没有 `I` `L` → 不会和 `1` 混
- 没有 `U` → 减少脏词

解码时还额外容错（用户手抄时的常见错误）：

```
I i l L  →  1
O o      →  0
```

其余符号（`-` 空格 换行 下划线）一律丢弃，大小写不敏感。

**显示格式**：32 字符按 8 个一组，共 4 组

```
XXXXXXXX-XXXXXXXX-XXXXXXXX-XXXXXXXX
```

## 四、设备码

`dev` 6 字节 → 12 位十六进制大写 → 按 6 位一组

```
A1B2C3-D4E5F6
```

发卡器需要这个（客服从用户界面读到，转给发卡方）。

## 五、授权类型（`flags` 高 4 位）

| 值 | 含义 | 低 4 位含义 | 时长 |
|---|---|---|---|
| `0` | **已停用**（旧"永久"） | — | 遇到即拒 |
| `1` | 临时卡 | 保留（当前忽略） | 固定 **40 分钟** |
| `2` | 月卡 | 月数（1..15） | N × 30 天 |
| `3` | 年卡 | 年数（1..15） | N × 365 天 |
| `4`–`15` | 保留 | — | 遇到即拒 |

时长常量（`license.h` / `lic_ref.py` / `keygen.html` 三处必须逐字一致）：

```
TEMP_MINUTES  = 40
DAY_MINUTES   = 1440
MONTH_MINUTES = 30 * DAY_MINUTES      # 43200   —— 月按 30 天算，避免大小月歧义
YEAR_MINUTES  = 365 * DAY_MINUTES     # 525600
```

### 为什么把 `0` 留着废弃，而不是复用

`0` 是 v2 首发时"永久卡"用掉的编号。**直接复用它会让历史上已经发出去的永久卡
继续有效**，于是把 `0` 标记为停用 —— 老卡自动失效，不需要逐个吊销。

`kind=0` 或月/年卡参数为 0 时，`parse` 直接返回
`此卡密类型已停用（kind=N）`。

### 版本差异

- **v1 老卡**（24 字符）一律映射为 `LicKind::Legacy` / `旧版永久卡`，
  `minutes = 0` 表示不过期 —— 保住"老卡不作废"的承诺。
- **v2 卡**不再有"永久"这个形态。

## 六、密钥（与 v1 完全独立）

```
_SALT = "csbox-lic-v2"                      # 15 字节
_K1 = 1a3ed0edcf9fa9d1
_K2 = 7e2272a6b622956e
_K3 = 93af08ba9ccd55ba
_K4 = 60fa58d4fc4f8b22

secret = SHA256( xor(K1+K2+K3+K4, _SALT) + _SALT )   # 32 字节
```

**⚠ 这四个常量与 `_SALT` 一旦定稿就不能再动** —— 与 v1 同样的规矩，改了等于废掉已发的 v2 卡。

**v1 与 v2 用两套独立密钥、两套独立设备哈希盐**（`"pwa-lic|"` vs `"csbox-lic|"`），
所以：
- v1 卡密无法推出 v2 卡密
- 同一台主板在两个版本下算出**不同的设备码**（这是刻意的，防止跨版本混用）

## 七、验证流程

```
输入 -> 归一化（丢分隔符、大写、I/L→1、O→0）
     -> 字符数判定
          32 字符 -> v2 流程
          24 字符 -> v1 兼容流程
     -> v2: Crockford 解码 20 字节
            ver == 0x02 ?
            HMAC 重算 == mac ?
            dev == 本机 dev6 ?
            flags 解析出类型与参数
            未过期（若有期限）?
```

**双版本共存**是刻意保留的：老用户手里的 24 字符卡继续能用，新发的走 v2。

## 八、本地存储

沿用 `%APPDATA%\pwstat\license.json`，字段扩展：

```json
{
  "app": "CS Box",
  "ver": 2,
  "key": "XXXXXXXX-...",
  "device": "A1B2C3-D4E5F6",
  "serial": 1,
  "flags": 16,
  "edition": "临时卡 40 分钟",
  "activated_at": "2026-09-25 02:25:38",
  "expires_at": "",
  "board_source": "baseboard"
}
```

**仍然只存卡密原文 + 每次启动重新验签** —— 改文件骗不过去。

## 九、主板回退链（不可改）

```
Win32_BaseBoard.SerialNumber
  -> Win32_ComputerSystemProduct.UUID
  -> Win32_BIOS.SerialNumber
  -> Win32_LogicalDisk C: VolumeSerialNumber
```

C++ 侧走 WMI COM，与 Python 侧 PowerShell 取到同一个字符串。

## 九点五、权威测试向量

三处实现（`src/license.cpp`、`tools/lic_ref.py`、`keygen.html`）必须全部通过下列向量，
任何一处漂移都会被 `lic_test.exe` / `lic_ref.py selftest` / `verify_html.py` 拦下来。

设备哈希 `3A00BD857A3C`（serial = `EA67-D504-1A2B`，设备码 `3A00BD-857A3C`），serial 字段 = 1：

| 类型 | flags | 卡密 |
|---|---|---|
| 临时卡 | `0x10` | `08X01FC5-F8Y0200G-SGQTNSK3-B5ADDCV4` |
| 月卡 1 个月 | `0x21` | `08X01FC5-F8Y02011-R5E0Z9Y8-6BK8HWKB` |
| 年卡 1 年 | `0x31` | `08X01FC5-F8Y0201H-Y35QMJ9Q-1STCH9QB` |

本机（baseboard `231230705400760`，v2 设备码 `837E7D-8B79E5`）：

| 类型 | 卡密 |
|---|---|
| 临时卡 40 分钟 | `0A1QWZCB-F7JG200G-R6TPXFFA-0P82QQNQ` |
| 月卡 1 个月 | `0A1QWZCB-F7JG2011-ZHGTBX7S-Y2BKYH20` |
| 年卡 1 年 | `0A1QWZCB-F7JG201H-F1Q0F3EJ-8TP32K54` |

v1 兼容向量：设备码 `EA67-D504` → `5JT5KB-ABHHOR-FAOEEC-ALRS4R`。

**已作废**（`kind=0`，现被拒）：`08X01FC5-F8Y02000-4H3EKK8X-004V7FYT`、
本机 `0A1QWZCB-F7JG2000-MDAEQFXH-Z5DW4DJ3`。

## 十、为什么不用非对称签名

RSA / Ed25519 能彻底消除「密钥内嵌在客户端」的隐患，但：
- MinGW-w64 没带 libsodium / OpenSSL，要引第三方就得再加 ~2 MB 和一套构建依赖
- 私钥留在发卡器、公钥进客户端，**离线场景下单机价值不高** —— 攻击者仍然可以直接
  改客户端内存跳过验证（这是所有纯离线授权的共同边界）

真要上非对称，用 Windows 自带的 **CNG ECDSA P-256** 即可，不引第三方。
留给后续版本，`ver` 字节已经为它留好了位置。
