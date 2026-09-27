# -*- coding: utf-8 -*-
"""
卡密系统参考实现（v1 兼容 + v2 新版）。

这个文件的唯一职责是**生产测试向量**：C++ 侧实现完之后，用它跑出
若干固定输入下的精确输出，再让 C++ 侧逐字符比对。它是权威参照，
C++ 的结果与它不一致，就是 C++ 错了。

    python lic_ref.py            # 跑自检并打印测试向量
    python lic_ref.py --json     # 以 JSON 输出，方便 C++ 侧直接读

设计见 ../docs/license-v2.md
"""

from __future__ import annotations

import base64
import hashlib
import hmac
import json
import re
import sys

sys.stdout.reconfigure(encoding="utf-8", errors="ignore")

# ============================================================ v1（保持不变）
# 与 D:\ds\CS Box\cardlic.py 完全一致，用于验证老卡。

V1_SALT = b"cs-pwa-lic-v1"
V1_K = [
    "3f7a91c4e05b28d6",
    "a1d38b4706fe92c5",
    "5c92e6b1308af74d",
    "8e04f7a2c6913b5d",
]
V1_DEV_SALT = "pwa-lic|"


def v1_secret() -> bytes:
    raw = bytearray(b"".join(bytes.fromhex(x) for x in V1_K))
    for i in range(len(raw)):
        raw[i] ^= V1_SALT[i % len(V1_SALT)]
    return hashlib.sha256(bytes(raw) + V1_SALT).digest()


# ============================================================ v2
# ⚠ 定稿后不可再改：改了等于废掉所有已发的 v2 卡。

V2_SALT = b"csbox-lic-v2"
V2_K = [
    "1a3ed0edcf9fa9d1",
    "7e2272a6b622956e",
    "93af08ba9ccd55ba",
    "60fa58d4fc4f8b22",
]
V2_DEV_SALT = "csbox-lic|"

V2_VER = 0x02
V2_DEV_LEN = 6
V2_BODY = 20          # 20 字节
V2_CHARS = 32         # 20*8/5 = 32

# 时长常量。卡密的 flags 只存类型编号与参数，具体时长由客户端按这套换算。
TEMP_MINUTES = 40
DAY_MINUTES = 1440
MONTH_MINUTES = 30 * DAY_MINUTES
YEAR_MINUTES = 365 * DAY_MINUTES

# flags 高 4 位的类型编号。0 是旧"永久卡"占用的编号，已停发 —— 客户端遇到即拒。
KIND_RETIRED = 0
KIND_TEMP = 1
KIND_MONTHLY = 2
KIND_ANNUAL = 3

# Crockford Base32：去掉 I L O U
CROCK = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"
CROCK_DEC = {c: i for i, c in enumerate(CROCK)}
CROCK_DEC.update({"I": 1, "L": 1, "O": 0})   # 手抄容错


def v2_secret() -> bytes:
    raw = bytearray(b"".join(bytes.fromhex(x) for x in V2_K))
    for i in range(len(raw)):
        raw[i] ^= V2_SALT[i % len(V2_SALT)]
    return hashlib.sha256(bytes(raw) + V2_SALT).digest()


# ------------------------------------------------------------ 编解码


def crock_encode(raw: bytes) -> str:
    out, val, bits = [], 0, 0
    for b in raw:
        val = (val << 8) | b
        bits += 8
        while bits >= 5:
            out.append(CROCK[(val >> (bits - 5)) & 31])
            bits -= 5
    if bits:
        out.append(CROCK[(val << (5 - bits)) & 31])
    return "".join(out)


def crock_decode(text: str) -> bytes:
    out, val, bits = bytearray(), 0, 0
    for c in text:
        v = CROCK_DEC.get(c)
        if v is None:
            continue
        val = (val << 5) | v
        bits += 5
        if bits >= 8:
            out.append((val >> (bits - 8)) & 0xFF)
            bits -= 8
    return bytes(out)


def v2_norm(text: str) -> str:
    """归一化：丢掉一切非字母数字，大写，再做 I/L->1、O->0。"""
    s = re.sub(r"[^0-9A-Za-z]", "", text or "").upper()
    return s.replace("I", "1").replace("L", "1").replace("O", "0")


def v2_fmt(body: str) -> str:
    return "-".join(body[i:i + 8] for i in range(0, len(body), 8))


def v1_norm(text: str) -> str:
    return re.sub(r"[^A-Za-z2-7]", "", text or "").upper()


def v1_fmt(body: str) -> str:
    return "-".join(body[i:i + 6] for i in range(0, len(body), 6))


# ------------------------------------------------------------ 设备哈希


def norm_serial(serial: str) -> str:
    return re.sub(r"[\s\-_]+", "", (serial or "")).upper()


def device_v1(serial: str) -> bytes:
    return hashlib.sha256((V1_DEV_SALT + norm_serial(serial)).encode()).digest()[:4]


def device_v2(serial: str) -> bytes:
    return hashlib.sha256((V2_DEV_SALT + norm_serial(serial)).encode()).digest()[:V2_DEV_LEN]


def code_v1(dev: bytes) -> str:
    h = dev.hex().upper()
    return h[:4] + "-" + h[4:]


def code_v2(dev: bytes) -> str:
    h = dev.hex().upper()
    return h[:6] + "-" + h[6:12]


# ------------------------------------------------------------ 类型（flags 高 4 位）


def kind_of(flags: int) -> int:
    return (flags >> 4) & 0x0F


def kind_arg(flags: int) -> int:
    return flags & 0x0F


def duration_minutes(flags: int) -> int:
    """按 flags 算出有效时长（分钟）。0 表示不过期/无效。"""
    k, a = kind_of(flags), kind_arg(flags)
    if k == KIND_TEMP:
        return TEMP_MINUTES
    if k == KIND_MONTHLY:
        return a * MONTH_MINUTES
    if k == KIND_ANNUAL:
        return a * YEAR_MINUTES
    return 0


def kind_ok(flags: int) -> bool:
    """这个类型编号还能不能签发。0（旧的永久卡）已经停发。"""
    k = kind_of(flags)
    if k == KIND_TEMP:
        return True
    if k in (KIND_MONTHLY, KIND_ANNUAL):
        return kind_arg(flags) >= 1
    return False


def duration_text(minutes: int) -> str:
    if minutes <= 0:
        return "不过期"
    if minutes < 60:
        return f"{minutes} 分钟"
    if minutes < DAY_MINUTES:
        h, m = divmod(minutes, 60)
        return f"{h} 小时 {m} 分钟" if m else f"{h} 小时"
    d, rem = divmod(minutes, DAY_MINUTES)
    if rem == 0:
        return f"{d} 天"
    h = rem // 60
    return f"{d} 天 {h} 小时" if h else f"{d} 天"


def kind_text(flags: int) -> str:
    """与 C++ 侧 license_summary() 逐字对应的说法。"""
    k = kind_of(flags)
    if k == KIND_TEMP:
        return f"临时卡 {TEMP_MINUTES} 分钟"
    if k == KIND_MONTHLY:
        return f"月卡 {kind_arg(flags)} 个月（{duration_text(duration_minutes(flags))}）"
    if k == KIND_ANNUAL:
        return f"年卡 {kind_arg(flags)} 年（{duration_text(duration_minutes(flags))}）"
    return f"已停用的类型（flags=0x{flags:02X}）"


# ------------------------------------------------------------ 生成 / 校验


def v1_generate(dev: bytes, serial: int = 1) -> str:
    payload = bytes(dev) + bytes([serial & 0xFF])
    mac = hmac.new(v1_secret(), payload, hashlib.sha256).digest()[:10]
    return v1_fmt(base64.b32encode(payload + mac).decode().rstrip("="))


def v2_generate(dev: bytes, serial: int = 1, flags: int = 0) -> str:
    assert len(dev) == V2_DEV_LEN
    payload = bytes([V2_VER]) + bytes(dev) + (serial & 0xFFFF).to_bytes(2, "little") \
        + bytes([flags & 0xFF])
    mac = hmac.new(v2_secret(), payload, hashlib.sha256).digest()[:10]
    return v2_fmt(crock_encode(payload + mac))


def v2_parse(text: str) -> dict:
    body = v2_norm(text)
    if len(body) != V2_CHARS:
        return {"ok": False, "reason": f"卡密长度不对（应为 {V2_CHARS} 位字符）"}
    raw = crock_decode(body)
    if len(raw) != V2_BODY:
        return {"ok": False, "reason": "卡密内容长度异常"}
    payload, mac = raw[:10], raw[10:]
    want = hmac.new(v2_secret(), payload, hashlib.sha256).digest()[:10]
    if not hmac.compare_digest(want, mac):
        return {"ok": False, "reason": "卡密无效（签名校验不通过）"}
    ver = payload[0]
    if ver != V2_VER:
        return {"ok": False, "reason": f"卡密版本不支持（ver={ver}）"}
    dev = payload[1:1 + V2_DEV_LEN]
    serial = int.from_bytes(payload[7:9], "little")
    flags = payload[9]
    if not kind_ok(flags):
        return {"ok": False, "reason": f"此卡密类型已停用（kind={kind_of(flags)}）"}
    return {"ok": True, "ver": ver, "dev": dev, "serial": serial, "flags": flags,
            "kind": kind_of(flags), "arg": kind_arg(flags),
            "minutes": duration_minutes(flags), "text": kind_text(flags),
            "reason": ""}


def v2_verify(text: str, dev: bytes) -> dict:
    p = v2_parse(text)
    if not p.get("ok"):
        return p
    if bytes(p["dev"]) != bytes(dev):
        return {"ok": False, "reason": "此卡密绑定的是另一台设备",
                "need": code_v2(bytes(p["dev"]))}
    return p


def v1_verify(text: str, dev: bytes) -> dict:
    body = v1_norm(text)
    if len(body) != 24:
        return {"ok": False, "reason": "长度不对"}
    try:
        raw = base64.b32decode(body + "=" * ((-len(body)) % 8))
    except Exception:
        return {"ok": False, "reason": "含非法字符"}
    payload, mac = raw[:5], raw[5:]
    want = hmac.new(v1_secret(), payload, hashlib.sha256).digest()[:10]
    if not hmac.compare_digest(want, mac):
        return {"ok": False, "reason": "签名不通过"}
    if payload[:4] != bytes(dev):
        return {"ok": False, "reason": "绑定另一台设备"}
    return {"ok": True, "serial": payload[4], "ver": 1}


# ============================================================ 自检 + 向量

TEST_SERIALS = [
    "EA67-D504-1A2B",          # 本机主板序列号的形状
    "To be filled by O.E.M.",  # OEM 占位，应被判无效
    "0x0000000000",
    "1234567890",
    "ABCDEF123456",
    "default string",
]


def selftest() -> int:
    bad = 0

    print("=" * 68)
    print("  卡密 v2 参考实现 · 自检")
    print("=" * 68)

    # --- Crockford 编解码往返
    for n in (20,):
        raw = bytes(range(n))
        enc = crock_encode(raw)
        dec = crock_decode(enc)
        got = (len(enc) == V2_CHARS and dec == raw)
        print(("  [OK]   " if got else "  [FAIL] ") +
              f"Crockford 往返 {n} 字节 -> {len(enc)} 字符")
        bad += 0 if got else 1

    # --- 归一化容错
    cases = [
        ("o0O0", "0000"),
        ("iIlL", "1111"),
        ("abc-def", "ABCDEF"),
        ("  a b _ c ", "ABC"),
    ]
    for src, want in cases:
        got = v2_norm(src) == want
        print(("  [OK]   " if got else "  [FAIL] ") +
              f"归一化 {src!r} -> {v2_norm(src)!r}（期望 {want!r}）")
        bad += 0 if got else 1

    # --- 生成/校验往返
    for s in TEST_SERIALS[:1]:
        d2 = device_v2(s)
        k = v2_generate(d2, 1, KIND_TEMP << 4)
        v = v2_verify(k, d2)
        got = v.get("ok") is True and v.get("serial") == 1
        print(("  [OK]   " if got else "  [FAIL] ") + f"v2 往返 {k}")
        bad += 0 if got else 1

        # 停用的永久卡必须被拒
        kr = v2_generate(d2, 1, 0x00)
        r = v2_parse(kr)
        got = r.get("ok") is False
        print(("  [OK]   " if got else "  [FAIL] ") + f"停用类型被拒：{r.get('reason')}")
        bad += 0 if got else 1

        # 三种类型各自的时长说法
        for flags, want in (((KIND_TEMP << 4), "临时卡 40 分钟"),
                            ((KIND_MONTHLY << 4) | 1, "月卡 1 个月（30 天）"),
                            ((KIND_ANNUAL << 4) | 1, "年卡 1 年（365 天）")):
            kk = v2_generate(d2, 1, flags)
            pp = v2_parse(kk)
            got = pp.get("ok") is True and pp.get("text") == want
            print(("  [OK]   " if got else "  [FAIL] ") +
                  f"类型 flags=0x{flags:02X} -> {pp.get('text')}")
            bad += 0 if got else 1

        # 改成别台设备应被拒
        other = bytes([b ^ 0xFF for b in d2])
        r = v2_verify(k, other)
        got = r.get("ok") is False
        print(("  [OK]   " if got else "  [FAIL] ") + f"v2 别台设备被拒：{r.get('reason')}")
        bad += 0 if got else 1

        # 改一个字符应被拒
        body = v2_norm(k)
        idx = 5
        alt = "A" if body[idx] != "A" else "B"
        broken = body[:idx] + alt + body[idx + 1:]
        r = v2_parse(broken)
        got = r.get("ok") is False
        print(("  [OK]   " if got else "  [FAIL] ") + f"v2 改一位被拒：{r.get('reason')}")
        bad += 0 if got else 1

        # 小写 + 手抄字符容错
        typed = k.lower().replace("-", " ")
        typed = typed.replace("b", "B").replace("o", "0").replace("l", "1")
        r = v2_verify(typed, d2)
        print(("  [OK]   " if r.get("ok") else "  [FAIL] ") +
              f"v2 小写/空格/混淆字符可识别")
        bad += 0 if r.get("ok") else 1

    # --- v1 兼容（用 cardlic.py 已确认的算法）
    dev1 = device_v1("EA67-D504-1A2B")
    print(f"\n  v1 设备码 = {code_v1(dev1)}")
    k1 = v1_generate(dev1, 1)
    r = v1_verify(k1, dev1)
    print(("  [OK]   " if r.get("ok") else "  [FAIL] ") + f"v1 往返 {k1}")
    bad += 0 if r.get("ok") else 1

    print("\n" + "=" * 68)
    print("  RESULT = " + ("ALL PASS" if bad == 0 else f"{bad} FAILED"))
    print("=" * 68)
    return bad


def emit_vectors() -> dict:
    """输出 C++ 侧对拍用的固定向量。"""
    out = {"serials": {}, "crock": [], "secret": {}, "constants": {
        "v2_salt": V2_SALT.decode(),
        "v2_k": V2_K,
        "v2_dev_salt": V2_DEV_SALT,
        "v2_ver": V2_VER,
        "v2_dev_len": V2_DEV_LEN,
        "v2_chars": V2_CHARS,
        "crock_alphabet": CROCK,
        "v1_salt": V1_SALT.decode(),
        "v1_k": V1_K,
        "v1_dev_salt": V1_DEV_SALT,
    }}
    for s in TEST_SERIALS:
        d2 = device_v2(s)
        d1 = device_v1(s)
        out["serials"][s] = {
            "v1_device_hex": d1.hex(),
            "v1_code": code_v1(d1),
            "v1_key_s1": v1_generate(d1, 1),
            "v1_key_s2": v1_generate(d1, 2),
            "v2_device_hex": d2.hex(),
            "v2_code": code_v2(d2),
            "v2_key_s1": v2_generate(d2, 1),
            "v2_key_s2": v2_generate(d2, 2),
            # 三种可签发的类型（永久卡已停发，0x00 只用来验证"遇到即拒"）
            "v2_key_s1_temp":    v2_generate(d2, 1, (KIND_TEMP << 4) | 0x00),
            "v2_key_s1_month1":  v2_generate(d2, 1, (KIND_MONTHLY << 4) | 0x01),
            "v2_key_s1_annual1": v2_generate(d2, 1, (KIND_ANNUAL << 4) | 0x01),
            "v2_key_s1_retired": v2_generate(d2, 1, (KIND_RETIRED << 4) | 0x00),
        }
    out["secret"]["v1_secret_hex"] = v1_secret().hex()
    out["secret"]["v2_secret_hex"] = v2_secret().hex()
    for n in (1, 5, 20):
        raw = bytes((i * 7 + 3) & 0xFF for i in range(n))
        out["crock"].append({"bytes_hex": raw.hex(), "encoded": crock_encode(raw)})
    return out


if __name__ == "__main__":
    if "--json" in sys.argv:
        print(json.dumps(emit_vectors(), ensure_ascii=False, indent=2))
        raise SystemExit(0)
    if "--vectors" in sys.argv:
        v = emit_vectors()
        print("=" * 68)
        print("  测试向量（C++ 侧对拍用）")
        print("=" * 68)
        print(f"  v2_secret = {v['secret']['v2_secret_hex']}")
        print(f"  v1_secret = {v['secret']['v1_secret_hex']}")
        print()
        for s, d in v["serials"].items():
            print(f"  序列号    {s!r}")
            print(f"    v1 设备码 {d['v1_code']}   卡密#1 {d['v1_key_s1']}")
            print(f"    v2 设备码 {d['v2_code']}")
            print(f"      临时卡   {d['v2_key_s1_temp']}")
            print(f"      月卡1    {d['v2_key_s1_month1']}")
            print(f"      年卡1    {d['v2_key_s1_annual1']}")
            print()
        raise SystemExit(0)
    raise SystemExit(selftest())
