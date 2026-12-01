// Phase 25/45: @font-face (interconnected data URI + external URL ]
// Why it is needed: nine icon fonts for eruda (luna-dom-viewer-icon, luna-icon, etc.)
// `<style>` In `@font-face { src: url(data:application/x-font-woff;base64,...) }`.
// When the engine fails to recognize @font-face, the arrows with the `font-family:luna-dom-viewer-icon` turn into
// The tofu block of the system font (real width 6px) is neither good looking nor short of 6px, and does not move trees.
// 范围：data URI 与外部 url(...)（http/https、file:///、相对路径），格式支持
// Ttf/otf (sft), woff (zlib table) and woff2 (phase 44, reuse Google woff2 + Brotli).
// External font press URL cache, DOM Rebuild does not repeat downloads; uncode-range, variant font is not done.
// Always click a stderr after encountering unsupported sources, and never insert a bad byte to stb_truetype.
// 阶段25/45：@font-face（内联 data URI + 外部 URL）的最小实现。
// 为什么需要它：eruda 的九个图标字体（luna-dom-viewer-icon、luna-icon 等）都是
// `<style>` 里的 `@font-face { src: url(data:application/x-font-woff;base64,...) }`。
// 引擎不认 @font-face 时，带 `font-family:luna-dom-viewer-icon` 的箭头就退化成
// 系统字体的豆腐块（实测宽 6px），既不好看、命中区也只剩 6px，点不动树。
// 范围：data URI 与外部 url(...)（http/https、file:///、相对路径），格式支持
// ttf/otf（sfnt 原样）、woff（zlib 表）与 woff2（阶段44，复用 Google woff2 + Brotli）。
// 外部字体按 URL 缓存，DOM 重建不会重复下载；不做 unicode-range、变体字体。
// 遇到不支持的来源一律打一条 stderr 后跳过，绝不把坏字节塞给 stb_truetype。

#include "font_face.h"
#include "net_win.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include <woff2/decode.h>
#include <zlib.h>

namespace {

struct face_entry
{
    // Normalized: lowercase, no quotation marks, no spaces
    // 已归一化：小写、去引号、压空白
    std::string                family;
    // Human-readable source tag: ttf/otf/woff + number of bytes
    // 人看的来源标记：ttf/otf/woff + 字节数
    std::string                source;
    // Sfnt that can directly feed stb_truetype
    // 可直接喂 stb_truetype 的 sfnt
    std::vector<unsigned char> bytes;
};

std::map<std::string, face_entry> g_faces;
// Cache key is the base URL plus the font URL
// 缓存键由 base URL 与字体 URL 组成
std::map<std::string, std::vector<unsigned char>> g_external_cache;
std::set<std::string>                             g_external_failed;
int                                               g_generation = 0;
int                                               g_registered = 0;
int                                               g_skipped    = 0;

std::string lower_ascii(const std::string &in)
{
    std::string out = in;
    for(char &c : out)
    {
        if(c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');
    }
    return out;
}

std::string trim(const std::string &in)
{
    size_t b = 0, e = in.size();
    while(b < e && (in[b] == ' ' || in[b] == '\t' || in[b] == '\n' || in[b] == '\r' || in[b] == '\f')) b++;
    while(e > b && (in[e - 1] == ' ' || in[e - 1] == '\t' || in[e - 1] == '\n' || in[e - 1] == '\r' || in[e - 1] == '\f')) e--;
    return in.substr(b, e - b);
}

// Family normalization: Remove quotation marks, lowercase, and compress consecutive spaces into a single space.
// family 归一化：去引号、小写、把连续空白压成一个空格
std::string normalize_family(const std::string &raw)
{
    std::string s = trim(raw);
    std::string out;
    out.reserve(s.size());
    bool in_quote = false;
    char quote    = 0;
    bool last_space = false;
    for(size_t i = 0; i < s.size(); ++i)
    {
        char c = s[i];
        if(in_quote)
        {
            if(c == quote)
            {
                in_quote = false;
            } else
            {
                out.push_back(c);
            }
            continue;
        }
        if(c == '"' || c == '\'')
        {
            in_quote = true;
            quote    = c;
            continue;
        }
        if(c == ' ' || c == '\t' || c == '\n' || c == '\r')
        {
            if(!out.empty() && !last_space)
            {
                out.push_back(' ');
                last_space = true;
            }
            continue;
        }
        last_space = false;
        out.push_back(c);
    }
    return lower_ascii(trim(out));
}

bool has_prefix_ci(const std::string &s, const char *prefix)
{
    size_t n = strlen(prefix);
    return s.size() >= n && lower_ascii(s.substr(0, n)) == prefix;
}

bool is_http_url(const std::string &s)
{
    return has_prefix_ci(s, "http://") || has_prefix_ci(s, "https://");
}

// Normalize base to a directory: base can be a directory or a HTML/CSS file URL.
// The determination is based solely on whether the last segment contains '.'(style.css/page.html), if it does, take the parent directory.
// This way,<style>transmissions base_dir, import_css complete transmissions CSS URL can all be parsed using the same set.
// 把 base 归一成目录：base 可以是目录，也可以是 HTML/CSS 文件 URL。
// 判断依据只看最后一段是否带 '.'（style.css / page.html），带就取父目录。
// 这样 <style> 传 base_dir、import_css 传完整 CSS URL 都能用同一套解析。
std::string base_directory(const std::string &base)
{
    std::string b = trim(base);
    if(b.empty()) return b;

    size_t cut = b.find_first_of("?#");
    std::string path = cut == std::string::npos ? b : b.substr(0, cut);

    // URL 只有 origin、没有路径（http://host:port）时本身就是目录，
    // A document cannot be determined by the last point, otherwise the point in the port will be considered an extension.
    // URL 只有 origin、没有路径（http://host:port）时本身就是目录，
    // 不能按“最后一段带点”判成文件，否则会把端口里的点当成扩展名。
    if(is_http_url(path))
    {
        size_t scheme_end = path.find("://");
        size_t first_slash = path.find('/', scheme_end + 3);
        if(first_slash == std::string::npos) return path;
    }

    size_t slash = path.find_last_of("/\\");
    if(slash == std::string::npos)
    {
        // No path separator: `style.css`is in the current directory,`fonts`is the current directory itself
        // 没有路径分隔符：`style.css` 在当前目录，`fonts` 是当前目录本身
        return path.find('.') == std::string::npos ? path : std::string();
    }

    if(path.back() == '/' || path.back() == '\\') return path.substr(0, path.size() - 1);

    std::string leaf = path.substr(slash + 1);
    if(leaf.find('.') != std::string::npos) return path.substr(0, slash);
    return path;
}

std::string join_url_path(const std::string &dir, const std::string &rel)
{
    if(dir.empty()) return rel;
    std::string out = dir;
    if(out.back() != '/' && out.back() != '\\') out.push_back('/');
    out += rel;
    return out;
}

// Handle`../`/`./`: Only used for http(s); local paths are handed over to mini_ele_file_request for resolution.
// 处理 `../` / `./`：只对 http(s) 用；本地路径交给 mini_ele_file_request 解析。
std::string normalize_http_path(const std::string &url)
{
    // Query string/fragment retained as is: CDN Font is often distinguished from resources by the ?v=/signature parameter.
    // 查询串/片段原样保留：CDN 字体常靠 ?v= / 签名参数区分资源。
    size_t suffix_at = url.find_first_of("?#");
    std::string url_path = suffix_at == std::string::npos ? url : url.substr(0, suffix_at);
    std::string suffix   = suffix_at == std::string::npos ? std::string() : url.substr(suffix_at);

    size_t scheme = url_path.find("://");
    if(scheme == std::string::npos) return url;
    size_t path_start = url_path.find('/', scheme + 3);
    if(path_start == std::string::npos) return url;

    std::string prefix = url_path.substr(0, path_start);
    std::string rest   = url_path.substr(path_start);
    std::vector<std::string> parts;
    size_t i = 0;
    while(i < rest.size())
    {
        size_t slash = rest.find('/', i);
        std::string seg = rest.substr(i, slash == std::string::npos ? std::string::npos : slash - i);
        if(seg == "..")
        {
            if(!parts.empty()) parts.pop_back();
        } else if(!seg.empty() && seg != ".")
        {
            parts.push_back(seg);
        }
        if(slash == std::string::npos) break;
        i = slash + 1;
    }
    std::string out = prefix;
    for(size_t k = 0; k < parts.size(); ++k)
    {
        out += '/';
        out += parts[k];
    }
    return out + suffix;
}

// External font URL → Requestable absolute URL. The local relative path returns empty and is concatenated with the base by file_request.
// 外部字体 URL → 可请求的绝对 URL。本地相对路径返回空，由 file_request 用 base 拼。
std::string resolve_external_url(const std::string &raw, const std::string &base)
{
    std::string v = trim(raw);
    if(v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front())
        v = v.substr(1, v.size() - 2);
    if(v.empty()) return v;

    if(is_http_url(v)) return normalize_http_path(v);
    if(v.rfind("//", 0) == 0 && is_http_url(base))
    {
        size_t colon = base.find(':');
        return normalize_http_path(base.substr(0, colon + 1) + v);
    }
    if(v[0] == '/' && v.size() > 1 && v[1] != '/' && is_http_url(base))
    {
        // Root relative path: /fonts/a.woff2 Take origin, not append to the current directory.
        // 根相对路径：/fonts/a.woff2 取 origin，不是拼到当前目录。
        size_t scheme = base.find("://");
        size_t host_end = base.find('/', scheme + 3);
        std::string origin = host_end == std::string::npos ? base : base.substr(0, host_end);
        return normalize_http_path(origin + v);
    }
    if(is_http_url(base))
        return normalize_http_path(join_url_path(base_directory(base), v));
    // Resolved local file path
    // 解析后的本地路径
    return std::string();
}

// Base64 → bytes (ignore whitespace; fail on invalid characters)
// base64 → 字节（忽略空白；遇非法字符即失败）
bool base64_decode(const std::string &in, std::vector<unsigned char> &out)
{
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    signed char       rev[256];
    for(int i = 0; i < 256; ++i) rev[i] = -1;
    for(int i = 0; i < 64; ++i) rev[(unsigned char) tbl[i]] = (signed char) i;

    out.clear();
    out.reserve(in.size() / 4 * 3 + 3);

    int      bits = 0;
    uint32_t acc  = 0;
    for(size_t i = 0; i < in.size(); ++i)
    {
        unsigned char c = (unsigned char) in[i];
        if(c == '=') break;
        if(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f') continue;
        signed char v = rev[c];
        if(v < 0) return false;
        acc = (acc << 6) | (uint32_t) v;
        bits += 6;
        if(bits >= 8)
        {
            bits -= 8;
            out.push_back((unsigned char) ((acc >> bits) & 0xFF));
        }
    }
    return true;
}

uint16_t be16(const unsigned char *p) { return (uint16_t) ((p[0] << 8) | p[1]); }
uint32_t be32(const unsigned char *p)
{
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | (uint32_t) p[3];
}

// WOFF 1.0 → sfnt (The zlib stream of each table is handed over to zlib, and then rearranged according to the sfnt directory).
// WOFF Structure: 44-byte header + numTables × 20-byte directory; tables with compLength < origLength are compressed.
// WOFF 1.0 → sfnt（每张表的 zlib 流交给 zlib，再按 sfnt 目录重排）。
// WOFF 结构：44 字节头 + numTables × 20 字节目录；compLength < origLength 的表是压缩的。
bool woff_to_sfnt(const unsigned char *woff, size_t len, std::vector<unsigned char> &out)
{
    if(len < 44 || memcmp(woff, "wOFF", 4) != 0) return false;

    uint32_t flavor     = be32(woff + 4);
    uint16_t num_tables = be16(woff + 12);
    if(num_tables == 0 || num_tables > 4096) return false;

    const unsigned char *dir = woff + 44;
    if(len < 44 + (size_t) num_tables * 20) return false;

    // Decompression results and directory entries for each table
    // 每张表的解压结果与目录项
    struct tbl
    {
        uint32_t tag, checksum, offset, length;
    };
    std::vector<tbl>                   tables(num_tables);
    std::vector<std::vector<unsigned char>> data(num_tables);

    for(uint16_t i = 0; i < num_tables; ++i)
    {
        const unsigned char *e = dir + (size_t) i * 20;
        tables[i].tag      = be32(e + 0);
        uint32_t off       = be32(e + 4);
        uint32_t comp_len  = be32(e + 8);
        uint32_t orig_len  = be32(e + 12);
        tables[i].checksum = be32(e + 16);
        tables[i].length   = orig_len;

        if(off > len || comp_len > len - off) return false;

        data[i].resize(orig_len);
        if(comp_len < orig_len)
        {
            // Stage 47: The WOFF table itself is a complete zlib stream. Use zlib's uncompress directly,
            // No more manually stripping two-byte headers to feed puff.
            // 阶段47：WOFF 表本身是完整的 zlib 流，直接用 zlib 的 uncompress，
            // 不再手工剥两字节头喂 puff。
            unsigned long dest_len = orig_len;
            int           rc       = uncompress(data[i].data(), &dest_len, woff + off, comp_len);
            if(rc != Z_OK || dest_len != orig_len)
            {
                fprintf(stderr, "[font-face] woff 表 %08X 解压失败（zlib rc=%d，%lu/%u 字节）\n",
                        tables[i].tag, rc, dest_len, (unsigned) orig_len);
                return false;
            }
        } else
        {
            // Stored original and different lengths: Corrupted file
            // 存原始又长度不等：坏文件
            if(comp_len != orig_len) return false;
            memcpy(data[i].data(), woff + off, orig_len);
        }
    }

    // Group sfnt: 12-byte header + n×16 directory + 4-byte aligned table data
    // 组 sfnt：12 字节头 + n×16 目录 + 4 字节对齐的表数据
    uint16_t entry_selector = 0;
    while((1u << (entry_selector + 1)) <= num_tables) entry_selector++;
    uint16_t search_range = (uint16_t) ((1u << entry_selector) * 16u);
    uint16_t range_shift  = (uint16_t) (num_tables * 16u - search_range);

    size_t header_size = 12 + (size_t) num_tables * 16;
    size_t total       = header_size;
    for(uint16_t i = 0; i < num_tables; ++i) total += (tables[i].length + 3u) & ~3u;

    out.assign(total, 0);
    unsigned char *p = out.data();
    p[0] = (unsigned char) (flavor >> 24);
    p[1] = (unsigned char) (flavor >> 16);
    p[2] = (unsigned char) (flavor >> 8);
    p[3] = (unsigned char) (flavor);
    // numTables / searchRange / entrySelector / rangeShift
    // 数字表 / 搜索区域 / 条目 选择器 / 范围 Shift
    p[4]  = (unsigned char) (num_tables >> 8);
    p[5]  = (unsigned char) (num_tables);
    p[6]  = (unsigned char) (search_range >> 8);
    p[7]  = (unsigned char) (search_range);
    p[8]  = (unsigned char) (entry_selector >> 8);
    p[9]  = (unsigned char) (entry_selector);
    p[10] = (unsigned char) (range_shift >> 8);
    p[11] = (unsigned char) (range_shift);

    size_t cursor = header_size;
    for(uint16_t i = 0; i < num_tables; ++i)
    {
        unsigned char *rec = p + 12 + (size_t) i * 16;
        rec[0] = (unsigned char) (tables[i].tag >> 24);
        rec[1] = (unsigned char) (tables[i].tag >> 16);
        rec[2] = (unsigned char) (tables[i].tag >> 8);
        rec[3] = (unsigned char) (tables[i].tag);
        rec[4] = (unsigned char) (tables[i].checksum >> 24);
        rec[5] = (unsigned char) (tables[i].checksum >> 16);
        rec[6] = (unsigned char) (tables[i].checksum >> 8);
        rec[7] = (unsigned char) (tables[i].checksum);
        rec[8]  = (unsigned char) (cursor >> 24);
        rec[9]  = (unsigned char) (cursor >> 16);
        rec[10] = (unsigned char) (cursor >> 8);
        rec[11] = (unsigned char) (cursor);
        rec[12] = (unsigned char) (tables[i].length >> 24);
        rec[13] = (unsigned char) (tables[i].length >> 16);
        rec[14] = (unsigned char) (tables[i].length >> 8);
        rec[15] = (unsigned char) (tables[i].length);

        memcpy(p + cursor, data[i].data(), tables[i].length);
        cursor += (tables[i].length + 3u) & ~3u;
    }
    return true;
}

// Stage 44: WOFF2 → sfnt. Using Google's woff2 decoder (Brotli is called internally by it),
// Do not implement woff2's glyf/loca transformation yourself. Maximum 64 MB to prevent compression bombs.
// 阶段44：WOFF2 → sfnt。用 Google woff2 的解码器（Brotli 由它内部调用），
// 不自己实现 woff2 的 glyf/loca 变换。上限 64 MB，防止压缩炸弹。
bool woff2_to_sfnt(const unsigned char *data, size_t len, std::vector<unsigned char> &out)
{
    if(len < 4 || memcmp(data, "wOF2", 4) != 0) return false;

    std::string decoded;
    woff2::WOFF2StringOut writer(&decoded);
    writer.SetMaxSize(64u * 1024u * 1024u);
    if(!woff2::ConvertWOFF2ToTTF(reinterpret_cast<const uint8_t *>(data), len, &writer)) return false;
    if(writer.Size() < 12) return false;

    decoded.resize(writer.Size());
    out.assign(decoded.begin(), decoded.end());
    return true;
}

// Take the bytes of data URI from the value of`url(...)`; return 0=not inline, 1=success, -1=not supported
// 从 `url(...)` 的值里取 data URI 的字节；返回 0=不是内联、1=成功、-1=不支持
int data_uri_to_bytes(const std::string &url_value, std::vector<unsigned char> &bytes, std::string &kind)
{
    std::string v = trim(url_value);
    // Remove the enclosing quotation marks
    // 去掉包裹的引号
    if(v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
    if(v.size() < 5 || lower_ascii(v.substr(0, 5)) != "data:") return 0;

    size_t comma = v.find(',');
    if(comma == std::string::npos) return -1;
    std::string meta = lower_ascii(v.substr(5, comma - 5));
    if(meta.find(";base64") == std::string::npos) return -1;

    size_t slash = meta.find('/');
    std::string subtype = slash == std::string::npos ? std::string() : meta.substr(slash + 1);
    size_t semi = subtype.find(';');
    if(semi != std::string::npos) subtype = subtype.substr(0, semi);

    if(subtype.find("woff2") != std::string::npos)
        kind = "woff2";
    else if(subtype.find("woff") != std::string::npos)
        kind = "woff";
    else if(subtype.find("ttf") != std::string::npos || subtype.find("truetype") != std::string::npos)
        kind = "ttf";
    else if(subtype.find("otf") != std::string::npos || subtype.find("opentype") != std::string::npos)
        kind = "otf";
    else
        kind = "sfnt";

    std::vector<unsigned char> raw;
    if(!base64_decode(v.substr(comma + 1), raw) || raw.empty()) return -1;
    bytes.swap(raw);
    return 1;
}

bool looks_like_sfnt(const std::vector<unsigned char> &b)
{
    if(b.size() < 12) return false;
    uint32_t tag = be32(b.data());
    return tag == 0x00010000u || tag == 0x4F54544Fu /* OTTO */ || tag == 0x74727565u /* true */ ||
           tag == 0x74797031u /* typ1 */;
}

// The format of the external font file is determined by the byte header, regardless of the URL extension (CDN often uses addresses without extensions).
// 外部字体文件的格式以字节头为准，不看 URL 后缀（CDN 经常用无后缀地址）。
std::string font_kind_from_magic(const std::vector<unsigned char> &b)
{
    if(b.size() >= 4 && memcmp(b.data(), "wOF2", 4) == 0) return "woff2";
    if(b.size() >= 4 && memcmp(b.data(), "wOFF", 4) == 0) return "woff";
    if(looks_like_sfnt(b)) return "ttf";
    return std::string();
}

// Fetch external font bytes: http(s) via WinHTTP, and leave the rest to file_request (supports file: ///and relative paths).
// Returns 1 on success; returns 0 and writes why on failure. The results are cached by base|url. DOM Rebuilding will not result in duplicate downloads.
// 取外部字体字节：http(s) 走 WinHTTP，其余交给 file_request（支持 file:/// 与相对路径）。
// 成功返回 1；失败返回 0 并写 why。结果按 base|url 缓存，DOM 重建不会重复下载。
int load_external_font(const std::string &raw, const std::string &base,
                       std::vector<unsigned char> &bytes, std::string &why)
{
    std::string v = trim(raw);
    if(v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front())
        v = v.substr(1, v.size() - 2);
    if(v.empty() || v.rfind("data:", 0) == 0 || lower_ascii(v.substr(0, 5)) == "data:")
    {
        why = "空 URL";
        return 0;
    }

    std::string key = base + "|" + v;
    auto cache = g_external_cache.find(key);
    if(cache != g_external_cache.end())
    {
        bytes = cache->second;
        return 1;
    }
    if(g_external_failed.count(key))
    {
        why = "之前取过但失败";
        return 0;
    }

    std::string absolute = resolve_external_url(v, base);
    char       *body     = nullptr;
    int         len      = 0;
    int         status   = 0;
    char       *headers  = nullptr;
    char        err[256] = {0};
    int         rc       = -1;

    if(!absolute.empty())
    {
        rc = mini_ele_http_request(absolute.c_str(), "GET", nullptr, nullptr, 0, 5000,
                                   &body, &len, &status, &headers, nullptr, err, (int) sizeof(err));
    } else
    {
        std::string local_base;
        if(!is_http_url(base)) local_base = base_directory(base);
        rc = mini_ele_file_request(local_base.c_str(), v.c_str(), &body, &len, &status, &headers,
                                   err, (int) sizeof(err));
    }

    if(rc != 0 || status < 200 || status >= 300 || !body || len <= 0)
    {
        why = err[0] ? err : "取不到字体字节";
        if(body) mini_ele_bytes_free(body);
        if(headers) mini_ele_bytes_free(headers);
        g_external_failed.insert(key);
        return 0;
    }
    if(len > 8 * 1024 * 1024)
    {
        why = "字体超过 8 MB";
        mini_ele_bytes_free(body);
        mini_ele_bytes_free(headers);
        g_external_failed.insert(key);
        return 0;
    }

    bytes.assign((const unsigned char *) body, (const unsigned char *) body + len);
    mini_ele_bytes_free(body);
    mini_ele_bytes_free(headers);
    g_external_cache[key] = bytes;
    return 1;
}

void report_skip(const std::string &family, const std::string &why)
{
    g_skipped++;
    fprintf(stderr, "[font-face] 跳过 %s：%s\n", family.empty() ? "(无 family)" : family.c_str(), why.c_str());
}

} // namespace

extern "C" {

int font_face_scan_css_with_base(const char *css, size_t len, const char *base_url)
{
    if(!css || len == 0) return 0;
    std::string text(css, len);
    std::string base = base_url ? base_url : "";

    int added = 0;
    size_t pos = 0;
    while(true)
    {
        size_t at = lower_ascii(text.substr(pos)).find("@font-face");
        if(at == std::string::npos) break;
        // @font-face"is 10 characters
        // "@font-face" 是 10 个字符
        pos = pos + at + 10;

        // To the '{' with a matching '}' (there will be no nested curly braces in the block of@font-face)
        // 到 '{' 与配对的 '}'（@font-face 的块里不会有嵌套花括号）
        size_t open = text.find('{', pos);
        if(open == std::string::npos) break;
        size_t close = text.find('}', open + 1);
        if(close == std::string::npos) break;

        std::string block = text.substr(open + 1, close - open - 1);
        pos               = close + 1;

        // Take font-family/src from the item-by-item declaration.
        // Note that you cannot press the bare ';': data URI already contains a semicolon (`data: ...;charset=utf-8;base64,`),
        // After one cut, only half of src remains, and url()didn't enter at all. Cut according to the depth of the parentheses.
        // 逐条声明取 font-family / src。
        // 注意不能按裸 ';' 切：data URI 里就带分号（`data:...;charset=utf-8;base64,`），
        // 一刀切下去 src 只剩半截，url() 根本没进去。按括号深度切。
        std::string family_raw, src_raw;
        size_t      d = 0;
        while(d < block.size())
        {
            size_t end      = d;
            int    depth    = 0;
            bool   in_quote = false;
            char   quote    = 0;
            while(end < block.size())
            {
                char c = block[end];
                if(in_quote)
                {
                    if(c == quote) in_quote = false;
                } else if(c == '"' || c == '\'')
                {
                    in_quote = true;
                    quote    = c;
                } else if(c == '(')
                {
                    depth++;
                } else if(c == ')')
                {
                    if(depth > 0) depth--;
                } else if(c == ';' && depth == 0)
                {
                    break;
                }
                end++;
            }
            std::string decl = block.substr(d, end - d);
            d = end < block.size() ? end + 1 : block.size();

            size_t colon = decl.find(':');
            if(colon == std::string::npos) continue;
            std::string key = lower_ascii(trim(decl.substr(0, colon)));
            std::string val = trim(decl.substr(colon + 1));
            if(key == "font-family")
            {
                family_raw = val;
                // `font-family: xxx!important`will also appear in the stylesheet. Remove it.
                // `font-family:xxx!important` 也会出现在样式表里，去掉
                size_t bang = lower_ascii(family_raw).find("!important");
                if(bang != std::string::npos) family_raw = family_raw.substr(0, bang);
                family_raw = trim(family_raw);
            } else if(key == "src")
            {
                src_raw = val;
            }
        }
        if(family_raw.empty())
        {
            report_skip("", "@font-face 没有 font-family");
            continue;
        }

        std::string family = normalize_family(family_raw);
        // Family may be a list, take the first one
        // family 可能是列表，取第一个
        size_t comma = family.find(',');
        if(comma != std::string::npos) family = normalize_family(family.substr(0, comma));

        if(src_raw.empty())
        {
            report_skip(family, "@font-face 没有 src");
            continue;
        }

        // The src may have multiple url(...) candidates (it is common for woff2 to come first and woff to come later), try them one by one.
        // src 可能有多个 url(...) 候选（woff2 在前、woff 在后很常见），逐个试
        bool ok = false;
        size_t u = 0;
        while(!ok)
        {
            size_t u_at = lower_ascii(src_raw.substr(u)).find("url(");
            if(u_at == std::string::npos) break;
            size_t start = u + u_at + 4;
            size_t close_paren = src_raw.find(')', start);
            if(close_paren == std::string::npos) break;
            std::string url_value = src_raw.substr(start, close_paren - start);
            u = close_paren + 1;

            std::vector<unsigned char> bytes;
            std::string                kind;
            int                        rc = data_uri_to_bytes(url_value, bytes, kind);
            if(rc == 0)
            {
                std::string why;
                if(!load_external_font(url_value, base, bytes, why))
                {
                    report_skip(family, "外部字体取不到：" + why);
                    continue;
                }
                kind = font_kind_from_magic(bytes);
                if(kind.empty())
                {
                    report_skip(family, "外部字体不是 ttf/otf/woff/woff2");
                    continue;
                }
            }
            if(rc < 0)
            {
                report_skip(family, kind == "woff2" ? "data URI 里的 woff2 为空或坏" : "data URI 解不开");
                continue;
            }

            std::vector<unsigned char> sfnt;
            if(kind == "woff2")
            {
                if(!woff2_to_sfnt(bytes.data(), bytes.size(), sfnt))
                {
                    report_skip(family, "woff2 解码失败");
                    continue;
                }
            } else if(kind == "woff")
            {
                if(!woff_to_sfnt(bytes.data(), bytes.size(), sfnt))
                {
                    report_skip(family, "woff 解包失败");
                    continue;
                }
            } else
            {
                sfnt.swap(bytes);
            }

            if(!looks_like_sfnt(sfnt))
            {
                report_skip(family, "字节不是 sfnt（缺 TrueType/OTTO 头）");
                continue;
            }

            face_entry e;
            e.family = family;
            e.source = (rc == 0 ? "external " : "") + kind + " " +
                       std::to_string((unsigned long long) sfnt.size()) + " 字节 → sfnt";
            e.bytes.swap(sfnt);

            // The same CSS is scanned again each time it is rebuilt: If the bytes are the same, don't touch the registry.
            // Otherwise, the generation number will increase by one each time it is rebuilt, and the entire font cache will be invalidated.
            // 同一份 CSS 每次重建都会再扫一遍：字节一样就别动注册表，
            // 否则 generation 每重建一次就跳一格，字体缓存全被作废。
            auto prev = g_faces.find(family);
            if(prev != g_faces.end() && prev->second.bytes == e.bytes)
            {
                ok = true;
                break;
            }

            g_faces[family] = std::move(e);
            g_generation++;
            g_registered++;
            added++;
            fprintf(stderr, "[font-face] 登记 %s（%s）\n", family.c_str(), g_faces[family].source.c_str());
            ok = true;
        }
        if(!ok && src_raw.find("url(") == std::string::npos) report_skip(family, "src 里没有 url()");
    }
    return added;
}

int font_face_scan_css(const char *css, size_t len)
{
    return font_face_scan_css_with_base(css, len, nullptr);
}

int font_face_lookup(const char *family, const unsigned char **bytes, int *len)
{
    if(!family || !family[0]) return 0;
    std::string key = normalize_family(family);
    auto        it  = g_faces.find(key);
    if(it == g_faces.end()) return 0;
    if(bytes) *bytes = it->second.bytes.data();
    if(len) *len = (int) it->second.bytes.size();
    return 1;
}

int font_face_generation(void) { return g_generation; }

void font_face_clear(void)
{
    g_faces.clear();
    g_external_cache.clear();
    g_external_failed.clear();
    g_generation++;
    g_registered = 0;
    g_skipped    = 0;
}

void font_face_stats(int *registered, int *skipped)
{
    if(registered) *registered = g_registered;
    if(skipped) *skipped = g_skipped;
}

// End of the extern C linkage block
// extern "C" 链接块结束
}




