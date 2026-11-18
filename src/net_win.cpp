/*
 * net_win.cpp —— 阶段13 第二片：fetch 的取字节层（WinHTTP + 本地文件）
 *
 * 只做两件事：把 http(s) 的响应体/状态/头取回来，把本地文件读成字节。
 * 不解析 JSON、不建 Response、不知道调用者是谁——那些在 js_dom.cpp。
 *
 * 体积账（构建前实测）：WinHTTP 是系统 DLL，静态链接只多出导入表与几十行代码，
 * 探针程序 21,504 → 22,016 字节，**+512 字节**。所以不引入 libcurl（那是几百 KB）。
 *
 * 规矩 R12：**同步**请求，没有线程、没有自己的循环。代价是请求期间 UI 冻住，
 * 由调用方给的 timeout_ms 兜底（默认 10 秒）。
 */

#include "net_win.h"
#include "native_win.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <brotli/decode.h>
#include <libdeflate.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>

/* puff.h 没有 extern "C" 守卫，但 puff.c 是按 C 编的，这里补上（与 font_face.cpp 同口径）。 */
extern "C" {
#include "puff.h"
}
#endif

namespace
{
const int kMaxResponseBytes = 8 * 1024 * 1024; /* 单个响应体上限，防止一个坏 URL 把内存吃光 */
const int kMaxFileBytes     = 8 * 1024 * 1024;
const long long kMaxDownloadBytes = 512LL * 1024 * 1024; /* 流式下载上限，防无限写盘 */

/* 阶段42：HTTP 响应的 gzip 解压。puff 是一次性裸 deflate 解压，gzip 的头、尾
 * （10 字节固定头 + 可选字段 + 8 字节 trailer）由这里剥掉；输出长度取 trailer 的 ISIZE。 */
std::string ascii_lower(const std::string &s)
{
    std::string out = s;
    for(auto &c : out)
        if(c >= 'A' && c <= 'Z') c = (char) (c - 'A' + 'a');
    return out;
}

std::string trim_http_space(const std::string &s)
{
    size_t b = 0, e = s.size();
    while(b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    while(e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    return s.substr(b, e - b);
}

/* 从 WinHTTP 的 CRLF 原始头里取某个头的值；同名头出现多次时用逗号拼起来。 */
std::string http_header_value(const std::string &raw_headers, const char *name)
{
    std::string want = ascii_lower(name);
    std::string result;
    size_t      pos = 0;
    while(pos < raw_headers.size())
    {
        size_t eol = raw_headers.find("\r\n", pos);
        if(eol == std::string::npos) eol = raw_headers.size();
        std::string line = raw_headers.substr(pos, eol - pos);
        size_t      colon = line.find(':');
        if(colon != std::string::npos)
        {
            std::string key = ascii_lower(trim_http_space(line.substr(0, colon)));
            if(key == want)
            {
                if(!result.empty()) result += ", ";
                result += trim_http_space(line.substr(colon + 1));
            }
        }
        pos = eol + 2;
    }
    return result;
}

bool request_has_header(const std::string &headers, const char *name)
{
    std::string want = ascii_lower(name);
    size_t      pos  = 0;
    while(pos < headers.size())
    {
        size_t eol = headers.find_first_of("\r\n", pos);
        if(eol == std::string::npos) eol = headers.size();
        std::string line = headers.substr(pos, eol - pos);
        size_t      colon = line.find(':');
        if(colon != std::string::npos && ascii_lower(trim_http_space(line.substr(0, colon))) == want) return true;
        pos = eol + 1;
    }
    return false;
}

bool gunzip_body(const std::string &in, std::string &out, std::string &why)
{
    if(in.size() < 18)
    {
        why = "gzip 数据太短";
        return false;
    }
    if((unsigned char) in[0] != 0x1F || (unsigned char) in[1] != 0x8B || (unsigned char) in[2] != 8)
    {
        why = "不是 gzip 流";
        return false;
    }

    unsigned char flg = (unsigned char) in[3];
    size_t        pos = 10; /* ID1 ID2 CM FLG MTIME(4) XFL OS */
    if(flg & 0x04) /* FEXTRA */
    {
        if(pos + 2 > in.size()) { why = "FEXTRA 截断"; return false; }
        unsigned xlen = ((unsigned) (unsigned char) in[pos] << 8) | (unsigned char) in[pos + 1];
        pos += 2 + xlen;
    }
    if(flg & 0x08) /* FNAME */
    {
        while(pos < in.size() && in[pos] != 0) pos++;
        pos++;
    }
    if(flg & 0x10) /* FCOMMENT */
    {
        while(pos < in.size() && in[pos] != 0) pos++;
        pos++;
    }
    if(flg & 0x02) pos += 2; /* FHCRC */
    if(pos + 8 > in.size())
    {
        why = "gzip 头/尾越界";
        return false;
    }

    size_t payload = in.size() - 8 - pos;
    unsigned long isize = (unsigned long) (unsigned char) in[in.size() - 4] |
                          ((unsigned long) (unsigned char) in[in.size() - 3] << 8) |
                          ((unsigned long) (unsigned char) in[in.size() - 2] << 16) |
                          ((unsigned long) (unsigned char) in[in.size() - 1] << 24);
    if(isize > (unsigned long) kMaxResponseBytes)
    {
        why = "解压后超过 8 MB 上限";
        return false;
    }

    std::vector<unsigned char> dest(isize ? isize : 1);
    unsigned long              dest_len = isize;
    unsigned long              src_len  = (unsigned long) payload;
    const unsigned char       *src      = (const unsigned char *) in.data() + pos;
    int                        rc       = puff(dest.data(), &dest_len, src, &src_len);
    if(rc != 0 || dest_len != isize)
    {
        why = "puff 解压失败";
        return false;
    }
    out.assign((const char *) dest.data(), (size_t) dest_len);
    return true;
}

/* deflate：优先按 zlib 头（CMF/FLG）解；失败再按裸 deflate 解。
 * 阶段47 换成 libdeflate（MIT，比 puff 快且同样纯 C，Windows/Android 通用）。 */
bool inflate_body(const std::string &in, std::string &out, std::string &why)
{
    if(in.size() < 2)
    {
        why = "deflate 数据太短";
        return false;
    }

    bool zlib = false;
    unsigned char cmf = (unsigned char) in[0];
    unsigned char flg = (unsigned char) in[1];
    if((cmf & 0x0Fu) == 8 && ((cmf << 8) | flg) % 31 == 0 && !(flg & 0x20)) zlib = true;

    libdeflate_decompressor *decomp = libdeflate_alloc_decompressor();
    if(!decomp)
    {
        why = "libdeflate 分配解压器失败";
        return false;
    }

    const unsigned char *src = (const unsigned char *) in.data();
    size_t src_len = in.size();
    size_t dest_len = 0;
    std::vector<unsigned char> dest(kMaxResponseBytes);
    libdeflate_result rc = LIBDEFLATE_BAD_DATA;

    if(zlib)
    {
        rc = libdeflate_zlib_decompress(decomp, src, src_len, dest.data(), dest.size(), &dest_len);
    }
    if(rc != LIBDEFLATE_SUCCESS)
    {
        /* 有些服务端把裸 deflate 错标成 zlib，回退一次。 */
        dest_len = 0;
        rc = libdeflate_deflate_decompress(decomp, src, src_len, dest.data(), dest.size(), &dest_len);
    }
    libdeflate_free_decompressor(decomp);

    if(rc == LIBDEFLATE_SUCCESS)
    {
        out.assign((const char *) dest.data(), dest_len);
        return true;
    }
    why = rc == LIBDEFLATE_INSUFFICIENT_SPACE ? "deflate 输出超过 8 MB" : "libdeflate 解压失败";
    return false;
}

bool brotli_body(const std::string &in, std::string &out, std::string &why)
{
    size_t out_size = kMaxResponseBytes;
    std::vector<unsigned char> dest(out_size);
    BrotliDecoderResult r = BrotliDecoderDecompress(
        in.size(), reinterpret_cast<const uint8_t *>(in.data()), &out_size, dest.data());
    if(r != BROTLI_DECODER_RESULT_SUCCESS)
    {
        why = "Brotli 解码失败";
        return false;
    }
    out.assign((const char *) dest.data(), out_size);
    return true;
}

/* Content-Encoding 可能是逗号分隔的多层（按从后往前解）。 */
bool decode_content_encoding(const std::string &encoding, const std::string &in, std::string &out,
                             std::string &why)
{
    std::vector<std::string> layers;
    size_t                   pos = 0;
    while(pos < encoding.size())
    {
        size_t comma = encoding.find(',', pos);
        std::string layer = trim_http_space(encoding.substr(pos, comma == std::string::npos
                                                                      ? std::string::npos
                                                                      : comma - pos));
        if(!layer.empty()) layers.push_back(ascii_lower(layer));
        if(comma == std::string::npos) break;
        pos = comma + 1;
    }
    if(layers.empty()) layers.push_back(ascii_lower(encoding));

    std::string current = in;
    for(size_t i = layers.size(); i > 0; --i)
    {
        const std::string &layer = layers[i - 1];
        std::string        decoded;
        if(layer == "identity") continue;
        if(layer == "gzip" || layer == "x-gzip")
        {
            if(!gunzip_body(current, decoded, why)) return false;
        } else if(layer == "deflate")
        {
            if(!inflate_body(current, decoded, why)) return false;
        } else if(layer == "br")
        {
            if(!brotli_body(current, decoded, why)) return false;
        } else
        {
            why = "不认识的 Content-Encoding：" + layer;
            return false;
        }
        current.swap(decoded);
    }
    out.swap(current);
    return true;
}

/* ---------------- HTTP 内存缓存 ----------------
 * 只缓存 GET 200、可公开缓存且不带 Set-Cookie 的响应。带 ETag / Last-Modified
 * 的资源过期后先发条件请求，304 时复用缓存正文。正文是解压后的字节，所以缓存
 * 头里的 Content-Encoding / Content-Length 必须剥掉。 */
struct http_cache_entry
{
    std::string body;
    std::string headers;
    std::string etag;
    std::string last_modified;
    int         max_age_seconds = 0;
    uint64_t    stored_ms       = 0;
    uint64_t    last_used       = 0;
    size_t      size            = 0;
};

std::mutex                              g_cache_mutex;
std::map<std::string, http_cache_entry> g_cache;
uint64_t                                g_cache_clock = 0;
const size_t                            kMaxCacheEntries = 64;
const size_t                            kMaxCacheBytes   = 32u * 1024u * 1024u;

uint64_t steady_ms()
{
    using namespace std::chrono;
    return (uint64_t) duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::string strip_repr_headers(const std::string &raw)
{
    std::string out;
    size_t      pos = 0;
    while(pos < raw.size())
    {
        size_t eol = raw.find("\r\n", pos);
        if(eol == std::string::npos) eol = raw.size();
        std::string line = raw.substr(pos, eol - pos);
        size_t      colon = line.find(':');
        if(colon == std::string::npos)
        {
            out += line + "\r\n";
        } else
        {
            std::string key = ascii_lower(trim_http_space(line.substr(0, colon)));
            bool drop = key == "content-encoding" || key == "content-length" || key == "transfer-encoding" ||
                        key == "connection" || key == "keep-alive" || key == "set-cookie" ||
                        key == "content-range" || key == "proxy-connection";
            if(!drop) out += line + "\r\n";
        }
        if(eol == std::string::npos) break;
        pos = eol + 2;
    }
    return out;
}

int cache_max_age(const std::string &cache_control)
{
    std::string lower = ascii_lower(cache_control);
    size_t      pos   = 0;
    while(pos < lower.size())
    {
        size_t comma = lower.find(',', pos);
        std::string token = trim_http_space(lower.substr(pos, comma == std::string::npos
                                                                   ? std::string::npos
                                                                   : comma - pos));
        if(token.compare(0, 8, "max-age=") == 0) return atoi(token.c_str() + 8);
        if(comma == std::string::npos) break;
        pos = comma + 1;
    }
    return 0;
}

bool cacheable_response(const std::string &headers, int status, size_t body_size)
{
    if(status != 200 || body_size == 0 || body_size > (size_t) kMaxResponseBytes) return false;
    std::string cc = ascii_lower(http_header_value(headers, "Cache-Control"));
    if(cc.find("no-store") != std::string::npos || cc.find("private") != std::string::npos) return false;
    if(!http_header_value(headers, "Set-Cookie").empty()) return false;
    std::string vary = ascii_lower(http_header_value(headers, "Vary"));
    if(vary == "*" || vary.find("cookie") != std::string::npos) return false;
    /* 缓存键只有 URL；带 Accept-Encoding 之外的 Vary 维度时宁可放弃缓存，
     * 避免把按语言/UA 变体的正文发给另一个上下文。 */
    if(!vary.empty() && vary != "accept-encoding") return false;
    if(!http_header_value(headers, "Content-Range").empty()) return false;
    std::string etag = http_header_value(headers, "ETag");
    std::string lm   = http_header_value(headers, "Last-Modified");
    return cache_max_age(cc) > 0 || !etag.empty() || !lm.empty();
}

bool cache_lookup(const std::string &url, http_cache_entry &out, bool &fresh)
{
    std::lock_guard<std::mutex> lock(g_cache_mutex);
    auto it = g_cache.find(url);
    if(it == g_cache.end()) return false;
    out       = it->second;
    out.last_used = ++g_cache_clock;
    it->second.last_used = out.last_used;
    fresh = out.max_age_seconds > 0 &&
            steady_ms() - out.stored_ms < (uint64_t) out.max_age_seconds * 1000u;
    return true;
}

void cache_store(const std::string &url, const std::string &headers, const std::string &body, int status)
{
    if(!cacheable_response(headers, status, body.size())) return;
    http_cache_entry e;
    e.body            = body;
    e.headers         = strip_repr_headers(headers);
    e.etag            = http_header_value(headers, "ETag");
    e.last_modified   = http_header_value(headers, "Last-Modified");
    e.max_age_seconds = cache_max_age(ascii_lower(http_header_value(headers, "Cache-Control")));
    e.stored_ms       = steady_ms();
    e.size            = body.size();

    std::lock_guard<std::mutex> lock(g_cache_mutex);
    g_cache[url] = std::move(e);
    while(g_cache.size() > kMaxCacheEntries)
    {
        auto oldest = g_cache.begin();
        for(auto it = g_cache.begin(); it != g_cache.end(); ++it)
            if(it->second.last_used < oldest->second.last_used) oldest = it;
        g_cache.erase(oldest);
    }
    size_t total = 0;
    for(auto &kv : g_cache) total += kv.second.size;
    while(total > kMaxCacheBytes && !g_cache.empty())
    {
        auto oldest = g_cache.begin();
        for(auto it = g_cache.begin(); it != g_cache.end(); ++it)
            if(it->second.last_used < oldest->second.last_used) oldest = it;
        total -= oldest->second.size;
        g_cache.erase(oldest);
    }
}

void cache_drop(const std::string &url)
{
    std::lock_guard<std::mutex> lock(g_cache_mutex);
    g_cache.erase(url);
}


#ifdef _WIN32
std::wstring widen(const char *utf8)
{
    if(!utf8 || !utf8[0]) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if(n <= 1) return std::wstring();
    std::wstring w((size_t) n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, &w[0], n);
    return w;
}

std::string narrow(const wchar_t *w, int len)
{
    if(!w || len <= 0) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if(n <= 0) return std::string();
    std::string s((size_t) n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, len, &s[0], n, nullptr, nullptr);
    return s;
}

std::string narrow(const std::wstring &w)
{
    return narrow(w.c_str(), (int) w.size());
}

void set_err(char *err, int cap, const std::string &msg)
{
    if(!err || cap <= 0) return;
    std::snprintf(err, (size_t) cap, "%s", msg.c_str());
}

/* 把 Win32 错误码变成一句话。只翻译最常撞到的几个，其余带码原样给出去——
 * 比"未知错误"有用，也省得为一张完整的错误表付体积。 */
std::string http_error_text(const char *stage, DWORD code)
{
    std::string why;
    switch(code)
    {
    case ERROR_WINHTTP_TIMEOUT: why = "超时"; break;
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: why = "域名解析失败"; break;
    case ERROR_WINHTTP_CANNOT_CONNECT: why = "连不上主机"; break;
    case ERROR_WINHTTP_CONNECTION_ERROR: why = "连接被断开"; break;
    case ERROR_WINHTTP_SECURE_FAILURE: why = "TLS 校验失败"; break;
    case ERROR_WINHTTP_INVALID_URL: why = "URL 不合法"; break;
    case ERROR_WINHTTP_UNRECOGNIZED_SCHEME: why = "不是 http(s) 协议"; break;
    default: break;
    }
    char buf[160];
    if(why.empty()) std::snprintf(buf, sizeof buf, "%s 失败（WinHTTP 错误 %lu）", stage, (unsigned long) code);
    else std::snprintf(buf, sizeof buf, "%s 失败：%s（WinHTTP 错误 %lu）", stage, why.c_str(), (unsigned long) code);
    return std::string(buf);
}

char *dup_bytes(const std::string &s)
{
    char *p = (char *) std::malloc(s.size() + 1);
    if(!p) return nullptr;
    if(!s.empty()) std::memcpy(p, s.data(), s.size());
    p[s.size()] = '\0';
    return p;
}

bool starts_with_ci(const std::string &s, const char *prefix)
{
    size_t n = std::strlen(prefix);
    if(s.size() < n) return false;
    for(size_t i = 0; i < n; ++i)
    {
        char a = (char) ::tolower((unsigned char) s[i]);
        char b = (char) ::tolower((unsigned char) prefix[i]);
        if(a != b) return false;
    }
    return true;
}

/* 下载用的文件名：只保留最后一段，去掉 ?/#，替换 Windows 非法字符。 */
std::string sanitize_filename(std::string name)
{
    size_t q = name.find_first_of("?#");
    if(q != std::string::npos) name.resize(q);
    size_t slash = name.find_last_of("/\\");
    if(slash != std::string::npos) name = name.substr(slash + 1);
    for(auto &c : name)
    {
        if(c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' ||
           c == '*' || (unsigned char) c < 0x20)
            c = '_';
    }
    if(name == "." || name == ".." || name.empty()) name = "download.bin";
    if(name.size() > 120) name.resize(120);
    return name;
}

std::string url_basename(const std::string &url)
{
    std::string u = url;
    return sanitize_filename(u);
}

/* Content-Disposition 的 filename / filename*。 */
std::string decode_percent(const std::string &s)
{
    std::string out;
    for(size_t i = 0; i < s.size(); ++i)
    {
        if(s[i] == '%' && i + 2 < s.size())
        {
            auto hex = [](char c) -> int {
                if(c >= '0' && c <= '9') return c - '0';
                if(c >= 'a' && c <= 'f') return c - 'a' + 10;
                if(c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hex(s[i + 1]), lo = hex(s[i + 2]);
            if(hi >= 0 && lo >= 0)
            {
                out.push_back((char) ((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string filename_from_disposition(const std::wstring &hdr)
{
    std::string h = narrow(hdr);
    std::string lower = h;
    for(auto &c : lower) c = (char) ::tolower((unsigned char) c);
    size_t star = lower.find("filename*=");
    if(star != std::string::npos)
    {
        size_t pos = star + 10; /* filename 8 个字符，再加 `*` 和 `=`，共 10 个 */
        if(lower.compare(pos, 5, "utf-8") == 0 && h.size() > pos + 5 && h[pos + 5] == '\'')
        {
            size_t q1 = h.find('\'', pos);
            size_t q2 = q1 == std::string::npos ? std::string::npos : h.find('\'', q1 + 1);
            if(q2 != std::string::npos)
            {
                size_t end = h.find(';', q2 + 1);
                std::string v = h.substr(q2 + 1, end == std::string::npos ? std::string::npos : end - q2 - 1);
                return sanitize_filename(decode_percent(v));
            }
        }
    }
    size_t plain = lower.find("filename=");
    if(plain != std::string::npos)
    {
        size_t pos = plain + 9; /* 不是 8：`filename=` 本身就有 9 个字符，少一格会把等号当文件名开头 */
        while(pos < h.size() && (h[pos] == ' ' || h[pos] == '\t')) pos++;
        if(pos < h.size() && (h[pos] == '"' || h[pos] == '\''))
        {
            char quote = h[pos++];
            size_t end = h.find(quote, pos);
            if(end != std::string::npos) return sanitize_filename(h.substr(pos, end - pos));
        }
        else
        {
            size_t end = h.find(';', pos);
            return sanitize_filename(h.substr(pos, end == std::string::npos ? std::string::npos : end - pos));
        }
    }
    return std::string();
}

/* 把页面里的相对路径/本地路径折成绝对 Windows 路径；http(s) 不在这里处理。 */
bool resolve_local_path(const char *base_dir, const char *url, std::string &path, std::string &err)
{
    if(!url || !url[0])
    {
        err = "路径为空";
        return false;
    }
    std::string u = url;
    if(starts_with_ci(u, "file://"))
    {
        path = u.substr(7);
        if(path.size() >= 3 && (path[0] == '/' || path[0] == '\\') && path[2] == ':') path = path.substr(1);
        else if(!path.empty() && (path[0] == '/' || path[0] == '\\')) path = path.substr(1);
    }
    else
    {
        path = u;
    }
    for(auto &c : path)
        if(c == '/') c = '\\';

    bool absolute = false;
    if(path.size() >= 2 && ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) &&
       path[1] == ':')
        absolute = true;
    if(!path.empty() && path[0] == '\\')
    {
        if(path.size() >= 2 && path[1] == '\\') absolute = true;
        else path.erase(0, 1);
    }
    if(!absolute)
    {
        std::string dir = base_dir ? base_dir : "";
        if(dir.empty())
        {
            err = "相对路径需要页面目录";
            return false;
        }
        for(auto &c : dir)
            if(c == '/') c = '\\';
        if(!dir.empty() && dir.back() != '\\') dir += '\\';
        path = dir + path;
    }
    return true;
}

struct winhttp_closer
{
    void operator()(HINTERNET h) const
    {
        if(h) WinHttpCloseHandle(h);
    }
};
using winhttp_ptr = std::unique_ptr<void, winhttp_closer>;

struct handle_closer
{
    void operator()(HANDLE h) const
    {
        if(h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
};
using handle_ptr = std::unique_ptr<void, handle_closer>;

/* ------------------------------------------------------------------ WinHTTP */
/* 阶段40：进程级共享 WinHTTP session。WinHTTP 自己维护会话级 cookie jar，
 * 同一 session 内的 302 链和后续请求都会自动带上 Set-Cookie 的结果。
 * 以前每个请求 WinHttpOpen 一次，等于每次把 jar 扔掉，登录态无法跨资源保持。
 * 应用现在有异步导航线程，函数内 static 的初始化由 C++11 magic static 保证线程安全；
 * 这个 handle 不关，随进程退出回收。 */
HINTERNET http_session()
{
    static HINTERNET session = []() {
        HINTERNET s = WinHttpOpen(L"webglance/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if(!s)
            s = WinHttpOpen(L"webglance/0.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        return s;
    }();
    return session;
}

int do_http_once(const char *url, const char *method, const char *headers, const char *body, int body_len,
            int timeout_ms, char **out_body, int *out_len, int *out_status, char **out_headers,
            char **out_final_url, char *err, int errcap,
            int (*is_canceled)(void *ctx), void *cancel_ctx,
            void (*on_progress)(void *ctx, long long received, long long total), void *progress_ctx)
{
    *out_body = nullptr;
    *out_len = 0;
    *out_status = 0;
    *out_headers = nullptr;
    if(out_final_url) *out_final_url = nullptr;
    if(!url || !url[0])
    {
        set_err(err, errcap, "fetch：URL 为空");
        return -1;
    }
    if(is_canceled && is_canceled(cancel_ctx))
    {
        set_err(err, errcap, "fetch：已取消");
        return -2;
    }
    if(timeout_ms <= 0) timeout_ms = 10000;

    std::wstring wurl = widen(url);

    URL_COMPONENTS uc;
    std::memset(&uc, 0, sizeof uc);
    uc.dwStructSize = sizeof uc;
    uc.dwSchemeLength = (DWORD) -1;
    uc.dwHostNameLength = (DWORD) -1;
    uc.dwUrlPathLength = (DWORD) -1;
    uc.dwExtraInfoLength = (DWORD) -1;
    if(!WinHttpCrackUrl(wurl.c_str(), (DWORD) wurl.size(), 0, &uc))
    {
        set_err(err, errcap, http_error_text("URL 解析", GetLastError()));
        return -1;
    }
    if(uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS)
    {
        set_err(err, errcap, "fetch：只支持 http(s)，别的协议交给页面层处理");
        return -1;
    }

    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if(uc.dwExtraInfoLength > 0) path += std::wstring(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if(path.empty()) path = L"/";

    /* 代理：优先"跟随系统代理设置"（AUTO = 用 WinINET/PAC 那一套，和浏览器一致），
     * 老系统上这个类型不被支持时退回 WinHTTP 自己的默认配置。
     * 不能直接用 DEFAULT_PROXY：它读的是 `netsh winhttp` 那套机器级代理，
     * 与用户浏览器的代理设置常常不一致（本机就是"WinHTTP 指着一个死端口、WinINET 直连"，
     * 用 DEFAULT 会把所有 https 请求都撞成 12029）。 */
    HINTERNET session = http_session();
    if(!session)
    {
        set_err(err, errcap, http_error_text("WinHttpOpen", GetLastError()));
        return -1;
    }
    WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    HINTERNET connect = WinHttpConnect(session, host.c_str(), (INTERNET_PORT) uc.nPort, 0);
    if(!connect)
    {
        set_err(err, errcap, http_error_text("WinHttpConnect", GetLastError()));
        return -1;
    }
    if(is_canceled && is_canceled(cancel_ctx))
    {
        set_err(err, errcap, "fetch：已取消");
        WinHttpCloseHandle(connect);
        return -2;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    std::wstring wmethod = widen(method && method[0] ? method : "GET");
    HINTERNET    request = WinHttpOpenRequest(connect, wmethod.c_str(), path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if(!request)
    {
        set_err(err, errcap, http_error_text("WinHttpOpenRequest", GetLastError()));
        WinHttpCloseHandle(connect);
        return -1;
    }

    /* 阶段43：cookie 由本工程的 cookie_jar.cpp 统一管理，WinHTTP 的自动 jar 关掉，
     * 避免“服务端 Set-Cookie 与 document.cookie 两套”。重定向也由 do_http 外层手动
     * 跟随，才能在每一跳正确带上新 cookie。 */
    DWORD disable_features = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disable_features, sizeof disable_features);

    std::wstring wheaders;
    if(headers && headers[0])
    {
        std::string h = headers;
        if(h.size() < 2 || h.compare(h.size() - 2, 2, "\r\n") != 0) h += "\r\n";
        wheaders = widen(h.c_str());
    }
    if(!request_has_header(headers ? headers : "", "Cookie"))
    {
        char* jar_cookie = mini_ele_cookie_header_for(url, 1);
        if(jar_cookie && jar_cookie[0])
        {
            if(!wheaders.empty() && wheaders.compare(wheaders.size() - 2, 2, L"\r\n") != 0) wheaders += L"\r\n";
            wheaders += L"Cookie: " + widen(jar_cookie) + L"\r\n";
        }
        if(jar_cookie) mini_ele_bytes_free(jar_cookie);
    }
    /* 阶段42：没有显式要求编码时向服务器声明 gzip。只影响 do_http（文档 / 脚本 /
     * fetch）；流式下载仍用 identity，避免把 .zip 之类当文本解压。 */
    if(!request_has_header(headers ? headers : "", "Accept-Encoding"))
    {
        if(!wheaders.empty() && wheaders.compare(wheaders.size() - 2, 2, L"\r\n") != 0) wheaders += L"\r\n";
        wheaders += L"Accept-Encoding: gzip, deflate, br\r\n";
    }

    std::string method_upper = method ? method : "GET";
    for(auto &c : method_upper) c = (char) ::toupper((unsigned char) c);

    /* 请求体按**字节**发出去（UTF-8 原样），不转宽字符：WinHTTP 发的是原始字节，
     * 转成 UTF-16 只会把内容发错。头是另一回事——WinHTTP 的头确实要宽字符。 */
    bool        has_body = body && body_len > 0 && method_upper != "GET" && method_upper != "HEAD";
    if(is_canceled && is_canceled(cancel_ctx))
    {
        set_err(err, errcap, "fetch：已取消");
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        return -2;
    }
    BOOL        ok       = WinHttpSendRequest(request,
                                              wheaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : wheaders.c_str(),
                                              wheaders.empty() ? 0 : (DWORD) wheaders.size(),
                                              has_body ? (LPVOID) body : WINHTTP_NO_REQUEST_DATA,
                                              has_body ? (DWORD) body_len : 0,
                                              has_body ? (DWORD) body_len : 0,
                                              0);
    if(!ok)
    {
        set_err(err, errcap, http_error_text("WinHttpSendRequest", GetLastError()));
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        return -1;
    }
    if(!WinHttpReceiveResponse(request, nullptr))
    {
        set_err(err, errcap, http_error_text("WinHttpReceiveResponse", GetLastError()));
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        return -1;
    }
    if(is_canceled && is_canceled(cancel_ctx))
    {
        set_err(err, errcap, "fetch：已取消");
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        return -2;
    }

    DWORD status = 0;
    DWORD status_len = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_len, WINHTTP_NO_HEADER_INDEX);
    *out_status = (int) status;

    /* 原始响应头：先问长度，再取内容 */
    DWORD hdr_len = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &hdr_len,
                        WINHTTP_NO_HEADER_INDEX);
    if(GetLastError() == ERROR_INSUFFICIENT_BUFFER && hdr_len > 0)
    {
        std::vector<wchar_t> buf(hdr_len / sizeof(wchar_t) + 2, 0);
        if(WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, buf.data(),
                               &hdr_len, WINHTTP_NO_HEADER_INDEX))
        {
            *out_headers = dup_bytes(narrow(buf.data(), (int) (hdr_len / sizeof(wchar_t))));
        }
    }

    std::string body_text;
    if(method_upper != "HEAD")
    {
        /* 进度只统计网络层收到的字节；gzip 的 total 是压缩后长度。 */
        DWORD content_length = 0;
        DWORD content_length_size = sizeof content_length;
        WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &content_length, &content_length_size,
                            WINHTTP_NO_HEADER_INDEX);
        long long total = (long long) content_length;
        long long received = 0;
        if(on_progress) on_progress(progress_ctx, 0, total);

        std::vector<char> chunk;
        chunk.resize(64 * 1024);
        while(true)
        {
            if(is_canceled && is_canceled(cancel_ctx))
            {
                set_err(err, errcap, "fetch：已取消");
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                std::free(*out_headers);
                *out_headers = nullptr;
                return -2;
            }
            DWORD read = 0;
            if(!WinHttpReadData(request, chunk.data(), (DWORD) chunk.size(), &read))
            {
                set_err(err, errcap, http_error_text("WinHttpReadData", GetLastError()));
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                std::free(*out_headers);
                *out_headers = nullptr;
                return -1;
            }
            if(read == 0) break;
            received += (long long) read;
            if(on_progress) on_progress(progress_ctx, received, total);
            if(body_text.size() + read > (size_t) kMaxResponseBytes)
            {
                char msg[160];
                std::snprintf(msg, sizeof msg, "fetch：响应体超过 %d 字节上限", kMaxResponseBytes);
                set_err(err, errcap, msg);
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                std::free(*out_headers);
                *out_headers = nullptr;
                return -1;
            }
            body_text.append(chunk.data(), read);
        }
    }

    /* Content-Encoding 可能是 gzip / deflate / br 或多层；先解压，再交给页面层按 charset 解码。 */
    if(!body_text.empty())
    {
        std::string encoding = ascii_lower(http_header_value(*out_headers ? *out_headers : "", "Content-Encoding"));
        if(!encoding.empty() && encoding != "identity")
        {
            std::string decoded;
            std::string why;
            if(!decode_content_encoding(encoding, body_text, decoded, why))
            {
                std::string msg = "fetch：Content-Encoding 解压失败：" + why;
                set_err(err, errcap, msg.c_str());
                WinHttpCloseHandle(request);
                WinHttpCloseHandle(connect);
                std::free(*out_headers);
                *out_headers = nullptr;
                return -1;
            }
            body_text.swap(decoded);
        }
    }

    /* 跟随重定向后的最终 URL。WinHTTP 在 WinHttpReceiveResponse 之后才把
     * WINHTTP_OPTION_URL 更新到最后一跳；失败时留空，调用方退回原始 URL。 */
    if(out_final_url)
    {
        DWORD url_len = 0;
        BOOL  got_len = WinHttpQueryOption(request, WINHTTP_OPTION_URL, nullptr, &url_len);
        if((got_len || GetLastError() == ERROR_INSUFFICIENT_BUFFER) && url_len > 0)
        {
            std::vector<wchar_t> url_buf(url_len / sizeof(wchar_t) + 2, 0);
            if(WinHttpQueryOption(request, WINHTTP_OPTION_URL, url_buf.data(), &url_len))
                *out_final_url = dup_bytes(narrow(url_buf.data(), (int) (url_len / sizeof(wchar_t))));
        }
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);

    *out_body = dup_bytes(body_text);
    *out_len = (int) body_text.size();
    if(!*out_body)
    {
        set_err(err, errcap, "fetch：内存不足");
        std::free(*out_headers);
        *out_headers = nullptr;
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ 重定向 + cookie 外层 */

static std::string normalize_url_path(const std::string &path)
{
    size_t suffix = path.find_first_of("?#");
    std::string p = suffix == std::string::npos ? path : path.substr(0, suffix);
    std::string tail = suffix == std::string::npos ? std::string() : path.substr(suffix);

    std::vector<std::string> segs;
    std::string cur;
    for(size_t i = 0; i <= p.size(); ++i)
    {
        char c = i < p.size() ? p[i] : '/';
        if(c == '/')
        {
            if(cur.empty() || cur == ".")
            {
                /* 跳过 */
            } else if(cur == "..")
            {
                if(!segs.empty()) segs.pop_back();
            } else segs.push_back(cur);
            cur.clear();
        } else cur += c;
    }
    std::string out = "/";
    for(size_t i = 0; i < segs.size(); ++i)
    {
        if(i) out += "/";
        out += segs[i];
    }
    if(!p.empty() && p.back() == '/' && (out.empty() || out.back() != '/')) out += "/";
    return out + tail;
}

static std::string resolve_redirect(const std::string &base, const std::string &location)
{
    std::string loc = trim_http_space(location);
    if(loc.empty()) return {};
    if(starts_with_ci(loc, "http://") || starts_with_ci(loc, "https://")) return loc;

    size_t scheme = base.find("://");
    if(scheme == std::string::npos) return loc;
    size_t origin_end = base.find_first_of("/?#", scheme + 3);
    std::string origin = base.substr(0, origin_end == std::string::npos ? base.size() : origin_end);

    std::string path = "/";
    if(origin_end != std::string::npos && base[origin_end] == '/')
    {
        size_t end = base.find_first_of("?#", origin_end);
        path = base.substr(origin_end, end == std::string::npos ? std::string::npos : end - origin_end);
    }

    if(loc.size() >= 2 && loc[0] == '/' && loc[1] == '/') return base.substr(0, scheme) + ":" + loc;
    if(loc[0] == '/') return origin + normalize_url_path(loc);
    if(loc[0] == '?') return origin + path + loc;
    if(loc[0] == '#')
    {
        size_t hash = base.find('#');
        return (hash == std::string::npos ? base : base.substr(0, hash)) + loc;
    }

    size_t slash = path.rfind('/');
    std::string dir = slash == std::string::npos ? "/" : path.substr(0, slash + 1);
    return origin + normalize_url_path(dir + loc);
}

static void store_response_cookies(const std::string &url, const std::string &raw_headers)
{
    size_t pos = 0;
    while(pos < raw_headers.size())
    {
        size_t eol = raw_headers.find("\r\n", pos);
        if(eol == std::string::npos) eol = raw_headers.size();
        std::string line = raw_headers.substr(pos, eol - pos);
        size_t colon = line.find(':');
        if(colon != std::string::npos && ascii_lower(trim_http_space(line.substr(0, colon))) == "set-cookie")
        {
            std::string value = trim_http_space(line.substr(colon + 1));
            mini_ele_cookie_store(url.c_str(), value.c_str(), 0);
        }
        pos = eol + 2;
    }
}

static bool is_redirect_status(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

int do_http(const char *url, const char *method, const char *headers, const char *body, int body_len,
            int timeout_ms, char **out_body, int *out_len, int *out_status, char **out_headers,
            char **out_final_url, char *err, int errcap,
            int (*is_canceled)(void *ctx), void *cancel_ctx,
            void (*on_progress)(void *ctx, long long received, long long total), void *progress_ctx)
{
    if(!url || !url[0])
    {
        if(out_body) *out_body = nullptr;
        if(out_len) *out_len = 0;
        if(out_status) *out_status = 0;
        if(out_headers) *out_headers = nullptr;
        if(out_final_url) *out_final_url = nullptr;
        set_err(err, errcap, "fetch：URL 为空");
        return -1;
    }

    std::string current = url;
    std::string method_cur = method && method[0] ? method : "GET";
    const char* body_cur = body;
    int         body_len_cur = body_len;

    for(int hop = 0; hop < 10; ++hop)
    {
        std::string m_upper = method_cur;
        for(auto &c : m_upper) c = (char) ::toupper((unsigned char) c);
        bool cache_method = m_upper == "GET" && body_len_cur == 0 &&
                            !request_has_header(headers ? headers : "", "Authorization") &&
                            !request_has_header(headers ? headers : "", "Cookie");
        http_cache_entry cached;
        bool has_cached = false;
        bool fresh      = false;
        if(cache_method) has_cached = cache_lookup(current, cached, fresh);

        if(has_cached && fresh)
        {
            *out_body = dup_bytes(cached.body);
            *out_len  = (int) cached.body.size();
            *out_status = 200;
            *out_headers = dup_bytes(cached.headers);
            if(out_final_url) *out_final_url = dup_bytes(current);
            if(on_progress) on_progress(progress_ctx, (long long) cached.body.size(),
                                        (long long) cached.body.size());
            return 0;
        }

        std::string headers_cur = headers ? headers : "";
        if(has_cached)
        {
            if(!cached.etag.empty() && !request_has_header(headers_cur, "If-None-Match"))
                headers_cur += "If-None-Match: " + cached.etag + "\r\n";
            if(!cached.last_modified.empty() && !request_has_header(headers_cur, "If-Modified-Since"))
                headers_cur += "If-Modified-Since: " + cached.last_modified + "\r\n";
        }

        char* body_out = nullptr;
        int   len_out  = 0;
        int   status   = 0;
        char* head_out = nullptr;
        char* final_out = nullptr;
        int rc = do_http_once(current.c_str(), method_cur.c_str(), headers_cur.c_str(), body_cur, body_len_cur,
                              timeout_ms, &body_out, &len_out, &status, &head_out, &final_out, err, errcap,
                              is_canceled, cancel_ctx, on_progress, progress_ctx);
        if(final_out) std::free(final_out);
        if(rc != 0)
        {
            std::free(body_out);
            std::free(head_out);
            return rc;
        }

        if(status == 304 && has_cached)
        {
            /* 304 也可以带 Set-Cookie（例如续期），先按原始头写 jar，再换回缓存正文。 */
            if(head_out) store_response_cookies(current, head_out);
            std::free(body_out);
            std::free(head_out);
            body_out = dup_bytes(cached.body);
            len_out  = (int) cached.body.size();
            head_out = dup_bytes(cached.headers);
            status   = 200;
        }

        if(head_out) store_response_cookies(current, head_out);

        if(cache_method && status == 200 && body_out && len_out > 0 && head_out)
            cache_store(current, head_out, std::string(body_out, (size_t) len_out), status);
        else if(!cache_method && status >= 200 && status < 300)
            cache_drop(current);

        std::string location = head_out ? http_header_value(head_out, "Location") : std::string();
        bool        redirect = is_redirect_status(status) && !location.empty();
        if(redirect && hop < 9)
        {
            std::string next = resolve_redirect(current, location);
            std::free(body_out);
            std::free(head_out);
            if(next.empty())
            {
                set_err(err, errcap, "fetch：重定向 Location 解析失败");
                return -1;
            }
            /* 303 与 301/302 的 POST 按浏览器语义降成 GET；307/308 保留方法和请求体。 */
            std::string m = method_cur;
            for(auto& c : m) c = (char) ::toupper((unsigned char) c);
            if(status == 303 || ((status == 301 || status == 302) && m != "GET" && m != "HEAD"))
            {
                method_cur = "GET";
                body_cur = nullptr;
                body_len_cur = 0;
            }
            current = next;
            continue;
        }

        if(redirect && hop >= 9)
        {
            std::free(body_out);
            std::free(head_out);
            set_err(err, errcap, "fetch：重定向超过 10 跳");
            return -1;
        }

        *out_body = body_out;
        *out_len = len_out;
        *out_status = status;
        *out_headers = head_out;
        if(out_final_url)
        {
            *out_final_url = dup_bytes(current);
        }
        return 0;
    }

    set_err(err, errcap, "fetch：重定向超过 10 跳");
    return -1;
}
std::string test_download_dir()
{
    wchar_t env[2048];
    DWORD   n = GetEnvironmentVariableW(L"WEBGLANCE_TEST_DOWNLOAD_DIR", env, 2048);
    if(n == 0 || n >= 2048) return std::string();
    return narrow(env, (int) n);
}

int pick_download_path(const std::string &name, char *out_path, int out_cap, char *err, int errcap)
{
    std::string path;
    std::string dir = test_download_dir();
    if(!dir.empty())
    {
        for(auto &c : dir)
            if(c == '/') c = '\\';
        if(!dir.empty() && dir.back() != '\\') dir += '\\';
        path = dir + name;
    }
    else
    {
        char picked[1024] = {0};
        if(!mini_ele_open_file_dialog(1, name.c_str(), picked, (int) sizeof picked)) return 1;
        path = picked;
    }
    if((int) path.size() >= out_cap)
    {
        set_err(err, errcap, "下载：目标路径太长");
        return -1;
    }
    std::snprintf(out_path, (size_t) out_cap, "%s", path.c_str());
    return 0;
}

int do_http_download(const char *url, const char *base_dir, const char *default_name, int timeout_ms,
                     char *out_path, int out_cap, char *err, int errcap)
{
    if(out_path && out_cap > 0) out_path[0] = '\0';
    if(!url || !url[0])
    {
        set_err(err, errcap, "下载：URL 为空");
        return -1;
    }
    if(timeout_ms <= 0) timeout_ms = 30000;

    /* 本地文件也走同一个入口：按页面目录解析，复制到用户选的位置。 */
    if(!starts_with_ci(url, "http://") && !starts_with_ci(url, "https://"))
    {
        std::string src;
        std::string why;
        if(!resolve_local_path(base_dir, url, src, why))
        {
            set_err(err, errcap, "下载：" + why);
            return -1;
        }
        std::string name = default_name && default_name[0] ? sanitize_filename(default_name) : url_basename(src);
        int pick = pick_download_path(name, out_path, out_cap, err, errcap);
        if(pick != 0) return pick;
        if(!CopyFileW(widen(src.c_str()).c_str(), widen(out_path).c_str(), FALSE))
        {
            char msg[600];
            std::snprintf(msg, sizeof msg, "下载：复制 %s 失败（错误 %lu）", src.c_str(),
                          (unsigned long) GetLastError());
            set_err(err, errcap, msg);
            return -1;
        }
        return 0;
    }

    std::wstring wurl = widen(url);
    URL_COMPONENTS uc;
    std::memset(&uc, 0, sizeof uc);
    uc.dwStructSize = sizeof uc;
    uc.dwSchemeLength = (DWORD) -1;
    uc.dwHostNameLength = (DWORD) -1;
    uc.dwUrlPathLength = (DWORD) -1;
    uc.dwExtraInfoLength = (DWORD) -1;
    if(!WinHttpCrackUrl(wurl.c_str(), (DWORD) wurl.size(), 0, &uc))
    {
        set_err(err, errcap, http_error_text("下载 URL 解析", GetLastError()));
        return -1;
    }
    if(uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS)
    {
        set_err(err, errcap, "下载：只支持 http(s) 或本地文件");
        return -1;
    }

    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if(uc.dwExtraInfoLength > 0) path += std::wstring(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    if(path.empty()) path = L"/";

    HINTERNET session = http_session();
    if(!session)
    {
        set_err(err, errcap, http_error_text("WinHttpOpen", GetLastError()));
        return -1;
    }
    WinHttpSetTimeouts(session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    winhttp_ptr connect(WinHttpConnect(session, host.c_str(), (INTERNET_PORT) uc.nPort, 0));
    if(!connect)
    {
        set_err(err, errcap, http_error_text("WinHttpConnect", GetLastError()));
        return -1;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    winhttp_ptr request(WinHttpOpenRequest(connect.get(), L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if(!request)
    {
        set_err(err, errcap, http_error_text("WinHttpOpenRequest", GetLastError()));
        return -1;
    }
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy, sizeof redirect_policy);

    if(!WinHttpSendRequest(request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0))
    {
        set_err(err, errcap, http_error_text("WinHttpSendRequest", GetLastError()));
        return -1;
    }
    if(!WinHttpReceiveResponse(request.get(), nullptr))
    {
        set_err(err, errcap, http_error_text("WinHttpReceiveResponse", GetLastError()));
        return -1;
    }

    DWORD status = 0;
    DWORD status_len = sizeof status;
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_len, WINHTTP_NO_HEADER_INDEX);
    if(status < 200 || status >= 300)
    {
        char msg[160];
        std::snprintf(msg, sizeof msg, "下载：HTTP %lu", (unsigned long) status);
        set_err(err, errcap, msg);
        return -1;
    }

    std::wstring disposition;
    DWORD        disp_len = 0;
    WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_CUSTOM, L"Content-Disposition", nullptr, &disp_len,
                        WINHTTP_NO_HEADER_INDEX);
    if(GetLastError() == ERROR_INSUFFICIENT_BUFFER && disp_len > 0)
    {
        std::vector<wchar_t> buf(disp_len / sizeof(wchar_t) + 2, 0);
        if(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_CUSTOM, L"Content-Disposition", buf.data(), &disp_len,
                               WINHTTP_NO_HEADER_INDEX))
            disposition.assign(buf.data(), disp_len / sizeof(wchar_t));
    }

    std::string name = default_name && default_name[0] ? sanitize_filename(default_name) :
                                                          filename_from_disposition(disposition);
    if(name.empty()) name = url_basename(url);
    int pick = pick_download_path(name, out_path, out_cap, err, errcap);
    if(pick != 0) return pick;

    handle_ptr file(CreateFileW(widen(out_path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr));
    if(!file || file.get() == INVALID_HANDLE_VALUE)
    {
        char msg[600];
        std::snprintf(msg, sizeof msg, "下载：打不开目标文件 %s（错误 %lu）", out_path,
                      (unsigned long) GetLastError());
        set_err(err, errcap, msg);
        return -1;
    }

    std::vector<char> chunk(64 * 1024);
    long long total = 0;
    while(true)
    {
        DWORD read = 0;
        if(!WinHttpReadData(request.get(), chunk.data(), (DWORD) chunk.size(), &read))
        {
            set_err(err, errcap, http_error_text("WinHttpReadData", GetLastError()));
            file.reset();
            DeleteFileW(widen(out_path).c_str());
            return -1;
        }
        if(read == 0) break;
        if(total + (long long) read > kMaxDownloadBytes)
        {
            set_err(err, errcap, "下载：文件超过 512 MB 上限");
            file.reset();
            DeleteFileW(widen(out_path).c_str());
            return -1;
        }
        DWORD written = 0;
        if(!WriteFile(file.get(), chunk.data(), read, &written, nullptr) || written != read)
        {
            char msg[160];
            std::snprintf(msg, sizeof msg, "下载：写文件失败（错误 %lu）", (unsigned long) GetLastError());
            set_err(err, errcap, msg);
            file.reset();
            DeleteFileW(widen(out_path).c_str());
            return -1;
        }
        total += read;
    }
    file.reset();
    return 0;
}

/* --------------------------------------------------------------- 本地文件 */
std::string guess_content_type(const std::string &path)
{
    size_t dot = path.find_last_of('.');
    std::string ext = dot == std::string::npos ? std::string() : path.substr(dot + 1);
    for(auto &c : ext) c = (char) ::tolower((unsigned char) c);
    if(ext == "json") return "application/json";
    if(ext == "html" || ext == "htm") return "text/html";
    if(ext == "css") return "text/css";
    if(ext == "js") return "text/javascript";
    if(ext == "png") return "image/png";
    if(ext == "jpg" || ext == "jpeg") return "image/jpeg";
    return "text/plain";
}

int do_file(const char *base_dir, const char *url, char **out_body, int *out_len, int *out_status,
            char **out_headers, char *err, int errcap)
{
    *out_body = nullptr;
    *out_len = 0;
    *out_status = 0;
    *out_headers = nullptr;
    if(!url || !url[0])
    {
        set_err(err, errcap, "fetch：文件路径为空");
        return -1;
    }

    std::string path;
    std::string why;
    if(!resolve_local_path(base_dir, url, path, why))
    {
        set_err(err, errcap, "fetch：" + why);
        return -1;
    }

    FILE *f = _wfopen(widen(path.c_str()).c_str(), L"rb");
    if(!f)
    {
        char msg[600];
        std::snprintf(msg, sizeof msg, "fetch：打不开本地文件 %s（错误 %lu）", path.c_str(),
                      (unsigned long) GetLastError());
        set_err(err, errcap, msg);
        return -1;
    }
    std::string data;
    char        chunk[32 * 1024];
    size_t      n = 0;
    while((n = std::fread(chunk, 1, sizeof chunk, f)) > 0)
    {
        if(data.size() + n > (size_t) kMaxFileBytes)
        {
            std::fclose(f);
            char msg[160];
            std::snprintf(msg, sizeof msg, "fetch：本地文件超过 %d 字节上限", kMaxFileBytes);
            set_err(err, errcap, msg);
            return -1;
        }
        data.append(chunk, n);
    }
    std::fclose(f);

    std::string ct = "content-type: " + guess_content_type(path) + "\r\n";
    *out_body = dup_bytes(data);
    if(!*out_body)
    {
        set_err(err, errcap, "fetch：内存不足");
        return -1;
    }
    *out_len = (int) data.size();
    *out_status = 200;
    *out_headers = dup_bytes(ct);
    return 0;
}
#endif
} // namespace

extern "C" int mini_ele_http_request(const char *url, const char *method, const char *headers, const char *body,
                                     int body_len, int timeout_ms, char **out_body, int *out_len,
                                     int *out_status, char **out_headers, char **out_final_url, char *err,
                                     int errcap)
{
    if(err && errcap > 0) err[0] = '\0';
#ifdef _WIN32
    return do_http(url, method, headers, body, body_len, timeout_ms, out_body, out_len, out_status, out_headers,
                   out_final_url, err, errcap, nullptr, nullptr, nullptr, nullptr);
#else
    (void) url; (void) method; (void) headers; (void) body; (void) body_len; (void) timeout_ms;
    (void) out_body; (void) out_len; (void) out_status; (void) out_headers; (void) out_final_url;
    if(err && errcap > 0) std::snprintf(err, (size_t) errcap, "HTTP 只支持 Windows");
    return -1;
#endif
}

extern "C" int mini_ele_http_request_cancelable(const char *url, const char *method, const char *headers,
                                                const char *body, int body_len, int timeout_ms,
                                                char **out_body, int *out_len, int *out_status,
                                                char **out_headers, char **out_final_url,
                                                char *err, int errcap,
                                                int (*is_canceled)(void *ctx), void *cancel_ctx,
                                                void (*on_progress)(void *ctx, long long received,
                                                                    long long total),
                                                void *progress_ctx)
{
    if(err && errcap > 0) err[0] = '\0';
#ifdef _WIN32
    return do_http(url, method, headers, body, body_len, timeout_ms, out_body, out_len, out_status, out_headers,
                   out_final_url, err, errcap, is_canceled, cancel_ctx, on_progress, progress_ctx);
#else
    (void) url; (void) method; (void) headers; (void) body; (void) body_len; (void) timeout_ms;
    (void) out_body; (void) out_len; (void) out_status; (void) out_headers; (void) out_final_url;
    (void) is_canceled; (void) cancel_ctx; (void) on_progress; (void) progress_ctx;
    if(err && errcap > 0) std::snprintf(err, (size_t) errcap, "HTTP 只支持 Windows");
    return -1;
#endif
}

extern "C" int mini_ele_file_request(const char *base_dir, const char *url, char **out_body, int *out_len,
                                     int *out_status, char **out_headers, char *err, int errcap)
{
    if(err && errcap > 0) err[0] = '\0';
#ifdef _WIN32
    return do_file(base_dir, url, out_body, out_len, out_status, out_headers, err, errcap);
#else
    (void) base_dir; (void) url; (void) out_body; (void) out_len; (void) out_status; (void) out_headers;
    if(err && errcap > 0) std::snprintf(err, (size_t) errcap, "文件读取只支持 Windows");
    return -1;
#endif
}

extern "C" int mini_ele_http_download(const char *url, const char *base_dir, const char *default_name,
                                      int timeout_ms, char *out_path, int out_cap, char *err, int errcap)
{
    if(err && errcap > 0) err[0] = '\0';
#ifdef _WIN32
    return do_http_download(url, base_dir, default_name, timeout_ms, out_path, out_cap, err, errcap);
#else
    (void) url; (void) base_dir; (void) default_name; (void) timeout_ms; (void) out_path; (void) out_cap;
    if(err && errcap > 0) std::snprintf(err, (size_t) errcap, "下载只支持 Windows");
    return -1;
#endif
}

extern "C" void mini_ele_bytes_free(char *p)
{
    std::free(p);
}
