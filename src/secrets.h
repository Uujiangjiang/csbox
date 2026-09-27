// ===========================================================================
//  secrets.h —— 真实密钥。⚠ 本文件不进版本控制（见 .gitignore）。
//
//  改动这里的任何一个字节 = 废掉所有已发出的对应版本卡密。
// ===========================================================================
#ifndef CSBOX_SECRETS_H
#define CSBOX_SECRETS_H

// ---------------------------------------------------------------- 卡密 v1
#define SEC_LIC_SALT_V1      "cs-pwa-lic-v1"
#define SEC_LIC_DEV_SALT_V1  "pwa-lic|"
#define SEC_LIC_K_V1                                                          \
    0x3f,0x7a,0x91,0xc4,0xe0,0x5b,0x28,0xd6,                                   \
    0xa1,0xd3,0x8b,0x47,0x06,0xfe,0x92,0xc5,                                   \
    0x5c,0x92,0xe6,0xb1,0x30,0x8a,0xf7,0x4d,                                   \
    0x8e,0x04,0xf7,0xa2,0xc6,0x91,0x3b,0x5d

// ---------------------------------------------------------------- 卡密 v2
#define SEC_LIC_SALT_V2      "csbox-lic-v2"
#define SEC_LIC_DEV_SALT_V2  "csbox-lic|"
#define SEC_LIC_K_V2                                                          \
    0x1a,0x3e,0xd0,0xed,0xcf,0x9f,0xa9,0xd1,                                   \
    0x7e,0x22,0x72,0xa6,0xb6,0x22,0x95,0x6e,                                   \
    0x93,0xaf,0x08,0xba,0x9c,0xcd,0x55,0xba,                                   \
    0x60,0xfa,0x58,0xd4,0xfc,0x4f,0x8b,0x22

// ---------------------------------------------------------------- 5E 网关
#define SEC_5E_HMAC_SECRET   "28137ed61f21705e2cddf498e22fae8f"
#define SEC_5E_CA_KEY        "5eplay"
#define SEC_5E_DEFAULT_SEASON "2026s4"

#endif  // CSBOX_SECRETS_H
