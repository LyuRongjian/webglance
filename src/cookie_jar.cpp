/* cookie_jar.cpp —— 进程内 cookie jar（RFC 6265 的最小子集）。
 *
 * 为什么单独一个 TU：WinHTTP 的自动 cookie 只能自己用，页面 JS 的
 * `document.cookie` 看不到它；要让“登录后台 + 接口鉴权”成立，网络层和 JS 必须
 * 共用同一份 jar。这里不碰 DOM/JS，只提供按 URL 读写 Cookie 头的纯数据接口。
 *
 * 范围：host-only / Domain / Path / Expires / Max-Age / Secure / HttpOnly。
 * 不做：SameSite 策略、Public Suffix List、分区 cookie、跨进程并发锁。
 * 持久化文件：%LOCALAPPDATA%\webglance\cookies.dat，字段做百分号转义。
 */

#include "net_win.h"

#include <windows.h>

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
struct cookie_entry
{
    std::string name;
    std::string value;
    std::string domain; /* 小写、无前导点 */
    std::string path;
    bool        host_only = true;
    bool        secure    = false;
    bool        http_only = false;
    long long   expires   = 0; /* 0 = 会话 cookie；否则 epoch 秒 */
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

/* 百分号转义只用于落盘；cookie 名/值本身保持原样。 */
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

/* days from 1970-01-01（Howard Hinnant 的 civil_from_days 逆运算）。 */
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
    /* 常见两种：Wdy, 01 Jan 1970 00:00:00 GMT / Wdy, 01-Jan-1970 00:00:00 GMT */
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

    /* IPv6：[::1]:8080；普通 host:port。 */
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
    wchar_t buf[1024] = {0};
    DWORD   n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, 1024);
    if(n == 0 || n >= 1024) return {};
    std::filesystem::path dir = std::filesystem::path(buf) / L"webglance";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir / L"cookies.dat";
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
        int flags = (c.host_only ? 1 : 0) | (c.secure ? 2 : 0) | (c.http_only ? 4 : 0);
        out << pct_encode(c.domain) << '\t' << pct_encode(c.path) << '\t' << flags << '\t'
            << c.expires << '\t' << pct_encode(c.name) << '\t' << pct_encode(c.value) << '\n';
    }
    out.close();
    MoveFileExW(tmp.wstring().c_str(), path.wstring().c_str(), MOVEFILE_REPLACE_EXISTING);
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

/* 解析 Set-Cookie / document.cookie 的一行。from_script 时忽略 HttpOnly。 */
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
    /* 头注入防线：值里不许有换行。 */
    if(value.find_first_of("\r\n") != std::string::npos) return -1;

    bool        host_only = true;
    bool        secure    = false;
    bool        http_only = false;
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
            /* 没有 PSL，至少拒绝单标签的公共后缀（Domain=com）。 */
            if(av.find('.') == std::string::npos && av != "localhost") return -1;
            if(!domain_match(u.host, av, false)) return -1; /* 不许种到别人域 */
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
        } else if(an == "max-age")
        {
            long long sec = std::atoll(av.c_str());
            if(sec <= 0) expires = 1; /* 过去时间，下面按删除处理 */
            else expires = (long long) std::time(nullptr) + sec;
        } else if(an == "expires")
        {
            long long t = 0;
            if(parse_expires(av, &t)) expires = t;
        }
    }

    /* 按浏览器语义：Secure cookie 不允许从 http 文档写入。 */
    if(from_script && secure && !u.secure) return -1;

    std::lock_guard<std::mutex> lk(g_mu);
    ensure_loaded();
    /* RFC 6265 5.3：脚本不能覆盖/删除同 key 的 HttpOnly cookie。 */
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
    c.expires   = expires;
    c.seq       = ++g_seq;
    g_cookies.push_back(std::move(c));
    save_locked();
    return 0;
}

std::string header_for(const std::string& url, bool include_http_only)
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
    std::string text = header_for(url ? url : "", include_http_only != 0);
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

} /* extern "C" */
