// Stage 47: Subresource Information.
// The analysis of the base64 constant time is irrelevant to the platform; Hashi backend:
// - Windows: BCrypt (CNG), zero-dependent system library;
// - Android/Other: SHA -256/384/512 (MIT, only Hashi module).
// 阶段47：Subresource Integrity。
// 解析与 base64/常数时间比较是平台无关的；哈希后端：
// - Windows：BCrypt（CNG），零依赖系统库；
// - Android/其它：BearSSL 的 SHA-256/384/512（MIT，只取哈希模块）。
#include "sri.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <bearssl_hash.h>
#endif

namespace
{
struct token
{
    // Supported digest lengths: 256, 384 and 512 bits
    // 支持的摘要长度：256/384/512
    int         bits = 0;
    std::string b64;
};

int hash_bits(const std::string& alg)
{
    if(alg == "sha256") return 256;
    if(alg == "sha384") return 384;
    if(alg == "sha512") return 512;
    return 0;
}

size_t digest_size(int bits)
{
    return (size_t) bits / 8;
}

// Standard Base64 (SRI uses RFC 4648, allows = fill; does not accept URL -safe characters).
// 标准 base64（SRI 使用 RFC 4648，允许 = 填充；不接受 URL-safe 字符）。
bool base64_decode(const std::string& in, std::vector<unsigned char>& out)
{
    static const signed char tbl[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    };
    out.clear();
    if(in.empty()) return false;
    size_t n = in.size();
    // SRI base64 General fill; redundant tail characters ignored
    // SRI 的 base64 一般带填充；多余尾字符忽略
    if(n % 4 != 0) n -= n % 4;
    for(size_t i = 0; i < n; i += 4)
    {
        int v[4] = {0, 0, 0, 0};
        int pad = 0;
        for(int j = 0; j < 4; ++j)
        {
            unsigned char c = (unsigned char) in[i + j];
            if(c == '=')
            {
                ++pad;
                v[j] = 0;
                continue;
            }
            // = No valid words are allowed after Arguments
            // = 之后不允许再有有效字符
            if(pad) return false;
            int d = tbl[c];
            if(d < 0) return false;
            v[j] = d;
        }
        out.push_back((unsigned char) ((v[0] << 2) | (v[1] >> 4)));
        if(pad < 2) out.push_back((unsigned char) (((v[1] & 15) << 4) | (v[2] >> 2)));
        if(pad < 1) out.push_back((unsigned char) (((v[2] & 3) << 6) | v[3]));
    }
    return true;
}

bool digest(int bits, const unsigned char* data, size_t len, std::vector<unsigned char>& out)
{
    out.assign(digest_size(bits), 0);
#ifdef _WIN32
    const wchar_t* alg = bits == 256 ? BCRYPT_SHA256_ALGORITHM
                       : bits == 384 ? BCRYPT_SHA384_ALGORITHM
                                     : BCRYPT_SHA512_ALGORITHM;
    BCRYPT_ALG_HANDLE handle = nullptr;
    if(BCryptOpenAlgorithmProvider(&handle, alg, nullptr, 0) < 0) return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    NTSTATUS st = BCryptCreateHash(handle, &hash, nullptr, 0, nullptr, 0, 0);
    if(st >= 0)
    {
        st = BCryptHashData(hash, (PUCHAR) const_cast<unsigned char*>(data), (ULONG) len, 0);
        if(st >= 0) st = BCryptFinishHash(hash, out.data(), (ULONG) out.size(), 0);
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(handle, 0);
    return st >= 0;
#else
    if(bits == 256)
    {
        br_sha256_context ctx;
        br_sha256_init(&ctx);
        br_sha256_update(&ctx, data, len);
        br_sha256_out(&ctx, out.data());
        return true;
    }
    if(bits == 384)
    {
        br_sha384_context ctx;
        br_sha384_init(&ctx);
        br_sha384_update(&ctx, data, len);
        br_sha384_out(&ctx, out.data());
        return true;
    }
    if(bits == 512)
    {
        br_sha512_context ctx;
        br_sha512_init(&ctx);
        br_sha512_update(&ctx, data, len);
        br_sha512_out(&ctx, out.data());
        return true;
    }
    return false;
#endif
}

bool constant_time_equal(const std::vector<unsigned char>& a, const std::vector<unsigned char>& b)
{
    if(a.size() != b.size()) return false;
    unsigned char diff = 0;
    for(size_t i = 0; i < a.size(); ++i) diff |= (unsigned char) (a[i] ^ b[i]);
    return diff == 0;
}

std::string trim_ascii(const std::string& s)
{
    size_t a = 0, b = s.size();
    while(a < b && std::isspace((unsigned char) s[a])) ++a;
    while(b > a && std::isspace((unsigned char) s[b - 1])) --b;
    return s.substr(a, b - a);
}

} /* namespace */

extern "C" int mini_ele_sri_verify(const char* data, int len, const char* integrity, char* err, int errcap)
{
    if(err && errcap > 0) err[0] = '\0';
    if(!integrity || !*integrity) return 1;

    std::vector<token> tokens;
    std::string text = integrity;
    size_t pos = 0;
    while(pos < text.size())
    {
        while(pos < text.size() && std::isspace((unsigned char) text[pos])) ++pos;
        size_t start = pos;
        while(pos < text.size() && !std::isspace((unsigned char) text[pos])) ++pos;
        std::string item = text.substr(start, pos - start);
        if(item.empty()) continue;
        size_t dash = item.find('-');
        if(dash == std::string::npos || dash == 0 || dash + 1 >= item.size()) continue;
        std::string alg = item.substr(0, dash);
        std::string val = item.substr(dash + 1);
        // Allows ?options (SRI in future).
        // 允许 token 带 ?options（SRI 规范里保留给未来）。
        size_t q = val.find('?');
        if(q != std::string::npos) val.resize(q);
        int bits = hash_bits(alg);
        if(!bits) continue;
        tokens.push_back({bits, val});
    }
    if(tokens.empty())
    {
        if(err && errcap > 0) std::snprintf(err, (size_t) errcap, "integrity 里没有可识别的 sha256/384/512 摘要");
        return 0;
    }

    int best = 0;
    for(const auto& t : tokens) best = std::max(best, t.bits);
    std::vector<unsigned char> actual;
    if(!digest(best, (const unsigned char*) data, (size_t) len, actual))
    {
        if(err && errcap > 0) std::snprintf(err, (size_t) errcap, "SRI 哈希后端不可用");
        return 0;
    }

    for(const auto& t : tokens)
    {
        if(t.bits != best) continue;
        std::vector<unsigned char> expected;
        if(!base64_decode(t.b64, expected)) continue;
        if(constant_time_equal(actual, expected)) return 1;
    }
    if(err && errcap > 0)
        std::snprintf(err, (size_t) errcap, "SRI 校验失败（sha%d）", best);
    return 0;
}
