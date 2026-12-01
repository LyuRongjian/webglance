// Cookie_jar.cpp —— In-process cookie jar (RFC minimal subset of 6265).
// Why can only a single TU: WinHTTP automatic cookie be used on its own, on page JS ?
// `document.cookie`cannot see it; for"Backend Login + Interface Authentication"to work, the network layer and JS must
// Share the same jar. DOM/JS is not touched here. Only a pure data interface for reading and writing Cookie headers according to URL is provided.
// Scope: Host-Only/Domain/Path/Expires/Max-Age/Secure/HttpOnly.
// Don'ts: SameSite Policies, Public Suffix List, partitioned cookies, cross-process concurrency locks.
// Persistent file: % LOCALAPPDATA %\webglance\ cookies.dat, fields are escaped with percent signs.
// cookie_jar.cpp —— 进程内 cookie jar（RFC 6265 的最小子集）。
// 为什么单独一个 TU：WinHTTP 的自动 cookie 只能自己用，页面 JS 的
// `document.cookie` 看不到它；要让“登录后台 + 接口鉴权”成立，网络层和 JS 必须
// 共用同一份 jar。这里不碰 DOM/JS，只提供按 URL 读写 Cookie 头的纯数据接口。
// 范围：host-only / Domain / Path / Expires / Max-Age / Secure / HttpOnly。
// 不做：SameSite 策略、Public Suffix List、分区 cookie、跨进程并发锁。
// 持久化文件：%LOCALAPPDATA%\webglance\cookies.dat，字段做百分号转义。

#include "net_win.h"

#include <libpsl.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace
{
enum same_site_policy
{
    SAME_SITE_UNSET  = 0,
    SAME_SITE_LAX    = 1,
    SAME_SITE_STRICT = 2,
    SAME_SITE_NONE   = 3
};

struct cookie_entry
{
    std::string name;
    std::string value;
    // Lowercase, no leading dot
    // 小写、无前导点
    std::string domain;
    std::string path;
    bool        host_only = true;
    bool        secure    = false;
    bool        http_only = false;
    // Modern browsers default to Lax
    // 现代浏览器默认 Lax
    int         same_site = SAME_SITE_LAX;
    // 0 = Session cookie; otherwise, epoch seconds
    // 0 = 会话 cookie；否则 epoch 秒
    long long   expires   = 0;
    unsigned long long seq = 0;
};

struct cookie_url
{
    std::string scheme;
    std::string host;
    std::string path;
    bool        secure = false;
};

std::mutex               g_mu;
std::vector<cookie_entry> g_cookies;
bool                     g_loaded = false;
unsigned long long       g_seq    = 0;

// Stage 47: SameSite The"Document Initiating the Request"context is required. The network layer runs on the synchronous call chain,
// Use thread_local to pass, avoiding changing all HTTP C ABI. The asynchronous navigation thread is set by the caller.
// 阶段47：SameSite 需要“发起请求的文档”上下文。网络层在同步调用链上跑，
// 用 thread_local 传递，避免改所有 HTTP C ABI；异步导航线程由调用方设置。
thread_local std::string t_top_level_url;
thread_local std::string t_method = "GET";
thread_local bool        t_is_navigation = false;

std::string lower_ascii(std::string s)
{
    for(auto& c : s) c = (char) std::tolower((unsigned char) c);
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while(a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while(b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

bool ieq(const std::string& a, const char* b)
{
    size_t n = std::strlen(b);
    if(a.size() != n) return false;
    for(size_t i = 0; i < n; ++i)
        if(std::tolower((unsigned char) a[i]) != std::tolower((unsigned char) b[i])) return false;
    return true;
}

// Percent sign escaping is only used for disk writes; the cookie name/value itself remains unchanged.
// 百分号转义只用于落盘；cookie 名/值本身保持原样。
std::string pct_encode(const std::string& s)
{
    std::string out;
    for(unsigned char c : s)
    {
        if(std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char) c;
        else
        {
            char buf[4];
            std::snprintf(buf, sizeof buf, "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

std::string pct_decode(const std::string& s)
{
    std::string out;
    for(size_t i = 0; i < s.size(); ++i)
    {
        if(s[i] == '%' && i + 2 < s.size() && std::isxdigit((unsigned char) s[i + 1]) &&
           std::isxdigit((unsigned char) s[i + 2]))
        {
            int v = std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
            out += (char) v;
            i += 2;
        } else out += s[i];
    }
    return out;
}

// Days from 1970-01-01 (Howard Hinnant's civil_from_days inverse operation).
// days from 1970-01-01（Howard Hinnant 的 civil_from_days 逆运算）。
long long days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned  yoe = (unsigned) (y - era * 400);
    unsigned  doy = (unsigned) ((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    unsigned  doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long) doe - 719468;
}

bool parse_expires(const std::string& raw, long long* out)
{
    int  y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    char mon[16] = {0};
    // Two common formats: Wdy, 01 Jan 1970 00: 00: 00 GMT/Wdy, 01-Jan-1970 00: 00: 00 GMT
    // 常见两种：Wdy, 01 Jan 1970 00:00:00 GMT / Wdy, 01-Jan-1970 00:00:00 GMT
    if(std::sscanf(raw.c_str(), "%*3s, %d %3s %d %d:%d:%d", &d, mon, &y, &hh, &mm, &ss) == 6 ||
       std::sscanf(raw.c_str(), "%*3s, %d-%3s-%d %d:%d:%d", &d, mon, &y, &hh, &mm, &ss) == 6)
    {
        static const char* kMon[] = {"jan","feb","mar","apr","may","jun","jul","aug","sep","oct","nov","dec"};
        int mi = -1;
        for(int i = 0; i < 12; ++i)
            if(ieq(std::string(mon), kMon[i])) { mi = i + 1; break; }
        if(mi > 0)
        {
            *out = days_from_civil(y, mi, d) * 86400 + hh * 3600 + mm * 60 + ss;
            return true;
        }
    }
    return false;
}

bool parse_url(const std::string& raw, cookie_url& u)
{
    std::string s = trim(raw);
    size_t scheme = s.find("://");
    if(scheme == std::string::npos) return false;
    std::string sch = lower_ascii(s.substr(0, scheme));
    if(sch != "http" && sch != "https") return false;

    size_t host_start = scheme + 3;
    size_t host_end   = s.find_first_of("/?#", host_start);
    std::string hostport = s.substr(host_start, host_end == std::string::npos ? std::string::npos : host_end - host_start);
    if(hostport.empty()) return false;

    // IPv6: [: : 1]: 8080; Standard host: port.
    // IPv6：[::1]:8080；普通 host:port。
    std::string host;
    if(hostport[0] == '[')
    {
        size_t close = hostport.find(']');
        if(close == std::string::npos) return false;
        host = hostport.substr(1, close - 1);
    } else
    {
        size_t colon = hostport.rfind(':');
        host = hostport.substr(0, colon == std::string::npos ? std::string::npos : colon);
    }
    host = lower_ascii(trim(host));
    while(!host.empty() && host.back() == '.') host.pop_back();
    if(host.empty()) return false;

    std::string path = "/";
    if(host_end != std::string::npos && s[host_end] == '/')
    {
        size_t end = s.find_first_of("?#", host_end);
        path = s.substr(host_end, end == std::string::npos ? std::string::npos : end - host_end);
    }
    if(path.empty() || path[0] != '/') path = "/";

    u.scheme = sch;
    u.host   = host;
    u.path   = path;
    u.secure = sch == "https";
    return true;
}

std::string default_path(const std::string& path)
{
    size_t last = path.rfind('/');
    if(last == std::string::npos || last == 0) return "/";
    return path.substr(0, last);
}

bool domain_match(const std::string& host, const std::string& domain, bool host_only)
{
    if(host_only) return host == domain;
    if(host == domain) return true;
    return host.size() > domain.size() && host.compare(host.size() - domain.size() - 1, domain.size() + 1,
                                                       "." + domain) == 0;
}

// Stage 47: PSL. The data of libpsl has been compiled into a binary (ENABLE_BUILTIN),
// Windows/Android share the same pure C implementation and do not depend on the system DNS or ICU.
// 阶段47：PSL。libpsl 的数据已编译进二进制（ENABLE_BUILTIN），
// Windows / Android 共用同一份纯 C 实现，不依赖系统 DNS 或 ICU。
const psl_ctx_t* psl_ctx()
{
    static const psl_ctx_t* ctx = psl_builtin();
    return ctx;
}

bool ip_literal(const std::string& host)
{
    if(host.find(':') != std::string::npos) return true; /* IPv6 */
    int dots = 0;
    for(char c : host)
    {
        if(c == '.') ++dots;
        else if(!std::isdigit((unsigned char) c)) return false;
    }
    return dots == 3;
}

bool cookie_domain_ok(const std::string& host, const std::string& domain)
{
    if(domain.empty()) return false;
    if(ip_literal(host)) return host == domain;
    if(domain == "localhost") return host == "localhost";
    // Libpsl rejects both public suffixes (com/com.cn/github.io, etc.) and cross-domain names.
    // libpsl 同时拒绝公共后缀（com / com.cn / github.io 等）和跨站域。
    return psl_is_cookie_domain_acceptable(psl_ctx(), host.c_str(), domain.c_str()) != 0;
}

std::string registrable_site(const std::string& scheme, const std::string& host)
{
    if(host.empty()) return std::string();
    if(ip_literal(host) || host == "localhost") return scheme + "://" + host;
    const char* reg = psl_registrable_domain(psl_ctx(), host.c_str());
    return scheme + "://" + (reg && *reg ? reg : host.c_str());
}

std::string site_of_url(const std::string& raw)
{
    cookie_url u;
    if(!parse_url(raw, u)) return std::string();
    return registrable_site(u.scheme, u.host);
}

// SameSite Only compare"Registrable Sites + Scheme"; keep the old behavior when there is no top-level context,
// Avoid sudden cookie loss from non-browser calls (test host, internal requests).
// SameSite 只按“可注册站点 + scheme”比较；没有 top-level 上下文时保持旧行为，
// 避免非浏览器调用（测试宿主、内部请求）突然丢 cookie。
bool same_site_allow(const cookie_entry& c, const cookie_url& req, const std::string& top_url,
                     const std::string& method, bool is_navigation)
{
    if(top_url.empty()) return true;
    if(c.same_site == SAME_SITE_NONE) return c.secure;
    bool same = site_of_url(top_url) == registrable_site(req.scheme, req.host);
    if(same) return true;
    if(c.same_site == SAME_SITE_STRICT) return false;
    // Lax: Cross-site requests only allow top-level navigation GET/HEAD.
    // Lax：跨站只允许顶层导航的 GET/HEAD。
    return is_navigation && (method == "GET" || method == "HEAD");
}

bool path_match(const std::string& request_path, const std::string& cookie_path)
{
    if(cookie_path.empty()) return true;
    if(request_path == cookie_path) return true;
    if(request_path.size() > cookie_path.size() &&
       request_path.compare(0, cookie_path.size(), cookie_path) == 0)
    {
        return cookie_path.back() == '/' || request_path[cookie_path.size()] == '/';
    }
    return false;
}

bool valid_name(const std::string& name)
{
    if(name.empty()) return false;
    for(unsigned char c : name)
    {
        if(c <= 0x20 || c >= 0x7F) return false;
        switch(c)
        {
            case '(': case ')': case '<': case '>': case '@': case ',': case ';': case ':':
            case '\\': case '"': case '/': case '[': case ']': case '?': case '=': case '{':
            case '}': return false;
            default: break;
        }
    }
    return true;
}

std::filesystem::path cookie_file()
{
    // Storage locations are abstracted by platform:
    // - WEBGLANCE_DATA_DIR Highest priority (Android host/embedded caller can pass filesDir);
    // - LOCALAPPDATA for Windows;
    // - For other platforms, use XDG_DATA_HOME or $ HOME/.local/share.
    // 存储位置按平台抽象：
    // - WEBGLANCE_DATA_DIR 最高优先级（Android 宿主 / 嵌入式调用方可传 filesDir）；
    // - Windows 用 LOCALAPPDATA；
    // - 其他平台用 XDG_DATA_HOME 或 $HOME/.local/share。
    std::filesystem::path dir;
    const char* override_dir = std::getenv("WEBGLANCE_DATA_DIR");
    if(override_dir && *override_dir)
    {
        dir = std::filesystem::path(override_dir);
    }
#ifdef _WIN32
    else
    {
        wchar_t buf[1024] = {0};
        DWORD   n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, 1024);
        if(n == 0 || n >= 1024) return {};
        dir = std::filesystem::path(buf) / L"webglance";
    }
#else
    else
    {
        const char* xdg = std::getenv("XDG_DATA_HOME");
        if(xdg && *xdg) dir = std::filesystem::path(xdg) / "webglance";
        else
        {
            const char* home = std::getenv("HOME");
            if(!home || !*home) return {};
            dir = std::filesystem::path(home) / ".local" / "share" / "webglance";
        }
    }
#endif
    if(dir.empty()) return {};
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir / "cookies.dat";
}

void save_locked()
{
    std::filesystem::path path = cookie_file();
    if(path.empty()) return;
    std::filesystem::path tmp = path;
    tmp += ".tmp";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if(!out) return;
    out << "webglance-cookies 1\n";
    for(const auto& c : g_cookies)
    {
        if(c.expires && c.expires <= (long long) std::time(nullptr)) continue;
        int flags = (c.host_only ? 1 : 0) | (c.secure ? 2 : 0) | (c.http_only ? 4 : 0) |
                    ((c.same_site & 3) << 3);
        out << pct_encode(c.domain) << '\t' << pct_encode(c.path) << '\t' << flags << '\t'
            << c.expires << '\t' << pct_encode(c.name) << '\t' << pct_encode(c.value) << '\n';
    }
    out.close();
#ifdef _WIN32
    MoveFileExW(tmp.wstring().c_str(), path.wstring().c_str(), MOVEFILE_REPLACE_EXISTING);
#else
    std::rename(tmp.string().c_str(), path.string().c_str());
#endif
}

void load_locked()
{
    if(g_loaded) return;
    g_loaded = true;
    std::filesystem::path path = cookie_file();
    if(path.empty()) return;
    std::ifstream in(path, std::ios::binary);
    if(!in) return;
    std::string line;
    std::getline(in, line); /* header */
    while(std::getline(in, line))
    {
        if(line.empty()) continue;
        std::vector<std::string> f;
        size_t start = 0;
        for(size_t i = 0; i <= line.size(); ++i)
        {
            if(i == line.size() || line[i] == '\t')
            {
                f.push_back(line.substr(start, i - start));
                start = i + 1;
            }
        }
        if(f.size() != 6) continue;
        cookie_entry c;
        c.domain = pct_decode(f[0]);
        c.path   = pct_decode(f[1]);
        int flags = std::atoi(f[2].c_str());
        c.host_only = (flags & 1) != 0;
        c.secure    = (flags & 2) != 0;
        c.http_only = (flags & 4) != 0;
        int ss      = (flags >> 3) & 3;
        c.same_site = (ss >= SAME_SITE_LAX && ss <= SAME_SITE_NONE) ? ss : SAME_SITE_LAX;
        c.expires   = std::atoll(f[3].c_str());
        c.name      = pct_decode(f[4]);
        c.value     = pct_decode(f[5]);
        if(!valid_name(c.name) || c.domain.empty()) continue;
        if(c.expires && c.expires <= (long long) std::time(nullptr)) continue;
        c.seq = ++g_seq;
        g_cookies.push_back(std::move(c));
    }
}

void ensure_loaded()
{
    load_locked();
}

void erase_cookie(const std::string& name, const std::string& domain, const std::string& path, bool host_only)
{
    g_cookies.erase(std::remove_if(g_cookies.begin(), g_cookies.end(),
                                   [&](const cookie_entry& c) {
                                       return c.name == name && c.domain == domain && c.path == path &&
                                              c.host_only == host_only;
                                   }),
                    g_cookies.end());
}

// Parse a line of Set-Cookie/document.cookie. Ignore HttpOnly when from_script.
// 解析 Set-Cookie / document.cookie 的一行。from_script 时忽略 HttpOnly。
int store_cookie(const std::string& url, const std::string& raw, bool from_script)
{
    cookie_url u;
    if(!parse_url(url, u)) return -1;

    std::string text = trim(raw);
    if(text.empty()) return -1;
    size_t semi = text.find(';');
    std::string pair = trim(text.substr(0, semi));
    size_t eq = pair.find('=');
    if(eq == std::string::npos) return -1;
    std::string name  = trim(pair.substr(0, eq));
    std::string value = trim(pair.substr(eq + 1));
    if(!valid_name(name)) return -1;
    // Header injection defense: No line breaks allowed in the value.
    // 头注入防线：值里不许有换行。
    if(value.find_first_of("\r\n") != std::string::npos) return -1;

    bool        host_only = true;
    bool        secure    = false;
    bool        http_only = false;
    int         same_site = SAME_SITE_LAX;
    std::string domain    = u.host;
    std::string path      = default_path(u.path);
    long long   expires   = 0;

    size_t pos = semi == std::string::npos ? text.size() : semi + 1;
    while(pos < text.size())
    {
        size_t next = text.find(';', pos);
        std::string attr = trim(text.substr(pos, next == std::string::npos ? std::string::npos : next - pos));
        pos = next == std::string::npos ? text.size() : next + 1;
        if(attr.empty()) continue;

        size_t ae = attr.find('=');
        std::string an = lower_ascii(trim(attr.substr(0, ae)));
        std::string av = ae == std::string::npos ? std::string() : trim(attr.substr(ae + 1));

        if(an == "domain" && !av.empty())
        {
            if(av[0] == '.') av.erase(0, 1);
            av = lower_ascii(av);
            while(!av.empty() && av.back() == '.') av.pop_back();
            // Stage 47: The domain must pass the Public Suffix List validation.
            // Domain=com/Domain= com.cn/Domain= github.io All rejected;
            // At the same time, the cookie domain is still required to be a suffix of the current host.
            // 阶段47：Domain 必须通过 Public Suffix List 校验。
            // Domain=com / Domain=com.cn / Domain=github.io 一律拒绝；
            // 同时仍要求 cookie 域是当前 host 的后缀。
            if(!cookie_domain_ok(u.host, av)) return -1;
            domain    = av;
            host_only = false;
        } else if(an == "path" && !av.empty() && av[0] == '/')
        {
            path = av;
        } else if(an == "secure")
        {
            secure = true;
        } else if(an == "httponly")
        {
            if(!from_script) http_only = true;
        } else if(an == "samesite")
        {
            std::string sv = lower_ascii(av);
            if(sv == "lax") same_site = SAME_SITE_LAX;
            else if(sv == "strict") same_site = SAME_SITE_STRICT;
            else if(sv == "none") same_site = SAME_SITE_NONE;
            // Unknown SameSite value is ignored according to browser semantics, and the default Lax is retained.
            // 未知 SameSite 值按浏览器语义忽略，保留默认 Lax。
        } else if(an == "max-age")
        {
            long long sec = std::atoll(av.c_str());
            // Past time, delete as follows
            // 过去时间，下面按删除处理
            if(sec <= 0) expires = 1;
            else expires = (long long) std::time(nullptr) + sec;
        } else if(an == "expires")
        {
            long long t = 0;
            if(parse_expires(av, &t)) expires = t;
        }
    }

    // SameSite =None must appear at the same time as Secure, otherwise the entire cookie will be rejected according to browser semantics.
    // SameSite=None 必须与 Secure 同时出现，否则按浏览器语义拒绝整条 cookie。
    if(same_site == SAME_SITE_NONE && !secure) return -1;
    // According to browser semantics: Secure cookies are not allowed to be written from http documents.
    // 按浏览器语义：Secure cookie 不允许从 http 文档写入。
    if(from_script && secure && !u.secure) return -1;

    std::lock_guard<std::mutex> lk(g_mu);
    ensure_loaded();
    // RFC 6265 5.3: Scripts cannot overwrite/delete HttpOnly cookies with the same key.
    // RFC 6265 5.3：脚本不能覆盖/删除同 key 的 HttpOnly cookie。
    if(from_script)
    {
        for(const auto& c : g_cookies)
        {
            if(c.name == name && c.domain == domain && c.path == path &&
               c.host_only == host_only && c.http_only)
                return -1;
        }
    }
    erase_cookie(name, domain, path, host_only);
    if(expires && expires <= (long long) std::time(nullptr))
    {
        save_locked();
        return 0;
    }
    cookie_entry c;
    c.name      = name;
    c.value     = value;
    c.domain    = domain;
    c.path      = path;
    c.host_only = host_only;
    c.secure    = secure;
    c.http_only = http_only;
    c.same_site = same_site;
    c.expires   = expires;
    c.seq       = ++g_seq;
    g_cookies.push_back(std::move(c));
    save_locked();
    return 0;
}

std::string header_for(const std::string& url, bool include_http_only, const std::string& top_url,
                       const std::string& method, bool is_navigation)
{
    cookie_url u;
    if(!parse_url(url, u)) return std::string();

    std::lock_guard<std::mutex> lk(g_mu);
    ensure_loaded();
    std::vector<const cookie_entry*> hits;
    long long now = (long long) std::time(nullptr);
    for(const auto& c : g_cookies)
    {
        if(c.expires && c.expires <= now) continue;
        if(c.secure && !u.secure) continue;
        if(c.http_only && !include_http_only) continue;
        if(!domain_match(u.host, c.domain, c.host_only)) continue;
        if(!path_match(u.path, c.path)) continue;
        if(!same_site_allow(c, u, top_url, method, is_navigation)) continue;
        hits.push_back(&c);
    }
    std::sort(hits.begin(), hits.end(), [](const cookie_entry* a, const cookie_entry* b) {
        if(a->path.size() != b->path.size()) return a->path.size() > b->path.size();
        return a->seq < b->seq;
    });

    std::string out;
    for(const auto* c : hits)
    {
        if(!out.empty()) out += "; ";
        out += c->name + "=" + c->value;
    }
    return out;
}
} /* namespace */

extern "C" {

char* mini_ele_cookie_header_for(const char* url, int include_http_only)
{
    std::string text = header_for(url ? url : "", include_http_only != 0, t_top_level_url,
                                  t_method, t_is_navigation);
    char* out = (char*) std::malloc(text.size() + 1);
    if(!out) return nullptr;
    std::memcpy(out, text.c_str(), text.size() + 1);
    return out;
}

void mini_ele_cookie_set_context(const char* top_level_url, const char* method, int is_navigation)
{
    t_top_level_url.assign(top_level_url ? top_level_url : "");
    t_method.assign(method ? method : "GET");
    for(char& c : t_method) c = (char) std::toupper((unsigned char) c);
    t_is_navigation = is_navigation != 0;
}

char* mini_ele_cookie_header_for_ex(const char* url, int include_http_only, const char* top_level_url,
                                    const char* method, int is_navigation)
{
    std::string text = header_for(url ? url : "", include_http_only != 0,
                                  top_level_url ? top_level_url : std::string(),
                                  method ? method : "GET", is_navigation != 0);
    char* out = (char*) std::malloc(text.size() + 1);
    if(!out) return nullptr;
    std::memcpy(out, text.c_str(), text.size() + 1);
    return out;
}

int mini_ele_cookie_store(const char* url, const char* set_cookie, int from_script)
{
    if(!url || !set_cookie) return -1;
    return store_cookie(url, set_cookie, from_script != 0);
}

void mini_ele_cookie_clear(void)
{
    std::lock_guard<std::mutex> lk(g_mu);
    g_cookies.clear();
    g_loaded = true;
    save_locked();
}

// End of the extern C linkage block
// extern "C" 链接块结束
}
