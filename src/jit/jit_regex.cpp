/*
 * 阶段51：把 QuickJS 的 libregexp 解释器包一层，兼容子集走 SLJIT 的
 * Thompson NFA 正则 JIT（deps/sljit/regex_src/regexJIT.c）。
 *
 * 关键点：不改 deps/quickjs/libregexp.c 的任何字节。CMake 只对那一份 TU
 * 定义 lre_compile=lre_compile_interp / lre_exec=lre_exec_interp，本文件
 * 提供原来的公共符号，于是 quickjs.c 的调用会落到这里。
 *
 * 正则 JIT 不是“另一个完整 JS 正则引擎”：只接住 capture_count==1、
 * 8-bit 输入、无 multiline/unicode/named groups/unicode sets 的 ASCII pattern。
 * 在 ASCII 子集内把 \d/\w/\s 和 i flag 改写成 regexJIT 能直接吃的形式；
 * 其余（\b、lookaround、捕获组、反斜杠引用、lazy quantifier）一律回退。
 */

#include "jit_common.h"

#include "libregexp.h"
#include "regexJIT.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" {
uint8_t *lre_compile_interp(int *plen, char *error_msg, int error_msg_size,
                            const char *buf, size_t buf_len, int re_flags,
                            void *opaque);
int lre_exec_interp(uint8_t **capture,
                    const uint8_t *bc_buf, const uint8_t *cbuf, int cindex, int clen,
                    int cbuf_type, void *opaque);
}

namespace {

constexpr size_t kMaxPatternBytes = 4096;
constexpr size_t kMaxJitPatternBytes = 16384;
constexpr size_t kMinPrefixBytes = 2;
constexpr size_t kMaxEntries = 1024;

const char kSpaceClassBody[] = " \t\r\n\f\v";
const char kDigitClass[] = "[0-9]";
const char kWordClass[] = "[A-Za-z0-9_]";
const char kSpaceClass[] = "[ \t\r\n\f\v]";

struct regex_entry
{
    const uint8_t *bc = nullptr;
    size_t total_len = 0;
    uint64_t fingerprint = 0;
    std::string pattern;       /* 已经改写、可直接交给 regexJIT 的 pattern */
    std::string prefix;        /* 匹配起点必须是这个字面量前缀；空表示不用 */
    int flags = 0;
    int capture_count = 1;
    bool jit_compatible = false;
    bool has_begin_anchor = false;
    bool has_end_anchor = false;
    bool space_sensitive = false;
    bool machine_failed = false;
    regex_machine *machine = nullptr;
    regex_match *match = nullptr;
};

std::mutex g_mu;
std::unordered_map<const uint8_t *, std::unique_ptr<regex_entry>> g_entries;

uint32_t read_u32_le(const uint8_t *p)
{
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint64_t fnv1a(const uint8_t *p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for(size_t i = 0; i < n; ++i)
    {
        h ^= (uint64_t) p[i];
        h *= 1099511628211ull;
    }
    return h;
}

size_t bytecode_total(const uint8_t *bc)
{
    if(!bc) return 0;
    uint32_t body = read_u32_le(bc + 4);
    return 8u + (size_t) body;
}

bool is_alpha(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/* 只接受“去掉反斜杠后仍是字面量”的转义，避免把 \n 当 n、把 \d 当 d。 */
bool escaped_literal(unsigned char c)
{
    switch(c)
    {
    case '\\': case '.': case '*': case '+': case '?':
    case '(': case ')': case '[': case ']': case '{':
    case '}': case '|': case '^': case '$': case '-':
    case '/':
        return true;
    default:
        return false;
    }
}

unsigned char control_escape(unsigned char c)
{
    switch(c)
    {
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'f': return '\f';
    case 'v': return '\v';
    default: return 0;
    }
}

void append_escaped_class_char(std::string &out, unsigned char c)
{
    if(c == ']' || c == '\\' || c == '^' || c == '-')
        out.push_back('\\');
    out.push_back((char) c);
}

void append_class_char(std::string &out, unsigned char c, bool ci)
{
    if(ci && is_alpha(c))
    {
        out.push_back((char) (c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c));
        out.push_back((char) (c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c));
        return;
    }
    append_escaped_class_char(out, c);
}

void append_case_ranges(std::string &out, unsigned char a, unsigned char b)
{
    unsigned char lo = a <= b ? a : b;
    unsigned char hi = a <= b ? b : a;

    if(hi >= 'a' && lo <= 'z')
    {
        unsigned char l = lo < 'a' ? 'a' : lo;
        unsigned char h = hi > 'z' ? 'z' : hi;
        out.push_back((char) ('A' + (l - 'a')));
        out.push_back('-');
        out.push_back((char) ('A' + (h - 'a')));
    }
    if(hi >= 'A' && lo <= 'Z')
    {
        unsigned char l = lo < 'A' ? 'A' : lo;
        unsigned char h = hi > 'Z' ? 'Z' : hi;
        out.push_back((char) ('a' + (l - 'A')));
        out.push_back('-');
        out.push_back((char) ('a' + (h - 'A')));
    }
}

struct class_token
{
    enum kind_t { CHAR, RANGE, SET } kind = CHAR;
    unsigned char a = 0;
    unsigned char b = 0;
    std::string text;
};

bool parse_class_atom(const std::string &p, size_t &i, class_token &t)
{
    if(i >= p.size()) return false;

    unsigned char c = (unsigned char) p[i];
    if(c == '\\')
    {
        if(i + 1 >= p.size()) return false;
        unsigned char e = (unsigned char) p[i + 1];
        i += 2;

        if(e == 'd' || e == 'w' || e == 's')
        {
            t.kind = class_token::SET;
            if(e == 'd') t.text = "0-9";
            else if(e == 'w') t.text = "A-Za-z0-9_";
            else t.text = kSpaceClassBody;
            return true;
        }
        if(e == 'b')
        {
            t.kind = class_token::CHAR;
            t.a = '\b';
            return true;
        }
        unsigned char ctrl = control_escape(e);
        if(ctrl)
        {
            t.kind = class_token::CHAR;
            t.a = ctrl;
            return true;
        }
        if(!escaped_literal(e)) return false;
        t.kind = class_token::CHAR;
        t.a = e;
        return true;
    }

    if(c == ']' || c == '[') return false;
    t.kind = class_token::CHAR;
    t.a = c;
    ++i;
    return true;
}

/* 把 [ ... ] 改写成 regexJIT 能解析的 class；同时完成 i 的 ASCII 大小写展开。 */
bool append_class(const std::string &p, size_t &i, std::string &out, bool ci,
                  bool &space_sensitive)
{
    if(i >= p.size() || p[i] != '[') return false;

    out.push_back('[');
    ++i;
    if(i < p.size() && p[i] == '^')
    {
        out.push_back('^');
        ++i;
    }

    std::vector<class_token> tokens;
    bool closed = false;
    while(i < p.size())
    {
        unsigned char c = (unsigned char) p[i];
        if(c == ']')
        {
            closed = true;
            ++i;
            break;
        }

        if(c == '-')
        {
            if(tokens.empty() || i + 1 >= p.size() || p[i + 1] == ']')
            {
                class_token t;
                t.kind = class_token::CHAR;
                t.a = '-';
                tokens.push_back(t);
                ++i;
                continue;
            }

            class_token right;
            size_t j = i + 1;
            if(!parse_class_atom(p, j, right) || right.kind != class_token::CHAR ||
               right.a == '-' || tokens.back().kind != class_token::CHAR)
                return false;

            class_token range;
            range.kind = class_token::RANGE;
            range.a = tokens.back().a;
            range.b = right.a;
            tokens.pop_back();
            tokens.push_back(range);
            i = j;
            continue;
        }

        class_token t;
        if(!parse_class_atom(p, i, t)) return false;
        if(t.kind == class_token::SET && t.text == kSpaceClassBody) space_sensitive = true;
        tokens.push_back(t);
    }

    if(!closed || tokens.empty()) return false;

    for(const class_token &t : tokens)
    {
        if(t.kind == class_token::CHAR)
        {
            append_class_char(out, t.a, ci);
        }
        else if(t.kind == class_token::SET)
        {
            out += t.text;
        }
        else
        {
            append_escaped_class_char(out, t.a);
            out.push_back('-');
            append_escaped_class_char(out, t.b);
            if(ci) append_case_ranges(out, t.a, t.b);
        }
    }
    out.push_back(']');
    return true;
}

/* 处理 class 外的反斜杠转义。 */
bool append_escape(const std::string &p, size_t &i, std::string &out, bool ci,
                   bool &space_sensitive)
{
    if(i + 1 >= p.size()) return false;

    unsigned char e = (unsigned char) p[i + 1];
    i += 2;

    if(e == 'd' || e == 'w' || e == 's')
    {
        if(e == 'd') out += kDigitClass;
        else if(e == 'w') out += kWordClass;
        else { out += kSpaceClass; space_sensitive = true; }
        return true;
    }
    if(e == 'b' || e == 'B') return false;

    unsigned char ctrl = control_escape(e);
    if(ctrl)
    {
        out.push_back((char) ctrl);
        return true;
    }

    if(!escaped_literal(e)) return false;
    if(ci && is_alpha(e))
    {
        out.push_back('[');
        append_class_char(out, e, true);
        out.push_back(']');
    }
    else
    {
        out.push_back('\\');
        out.push_back((char) e);
    }
    return true;
}

struct build_info
{
    std::string pattern;
    bool has_begin = false;
    bool has_end = false;
    bool has_alt = false;
    bool space_sensitive = false;
};

/*
 * 返回 true 表示当前 pattern 可以直接交给 regexJIT；同时把 \d/\w/\s、i flag
 * 展开成 regexJIT 的语法。false 只表示“别冒险”，调用方回退解释器。
 */
bool build_jit_pattern(const std::string &p, int flags, int capture_count,
                       build_info &info)
{
    if(capture_count != 1) return false;
    if(p.empty() || p.size() > kMaxPatternBytes) return false;
    if(flags & (LRE_FLAG_MULTILINE | LRE_FLAG_UNICODE |
                LRE_FLAG_NAMED_GROUPS | LRE_FLAG_UNICODE_SETS))
        return false;

    bool ci = (flags & LRE_FLAG_IGNORECASE) != 0;
    bool dot_outside_class = false;

    for(size_t i = 0; i < p.size();)
    {
        unsigned char c = (unsigned char) p[i];
        if(c >= 0x80 || c == '\0') return false;

        if(c == '\\')
        {
            if(!append_escape(p, i, info.pattern, ci, info.space_sensitive)) return false;
            continue;
        }
        if(c == '[')
        {
            if(!append_class(p, i, info.pattern, ci, info.space_sensitive)) return false;
            continue;
        }
        if(c == ']') return false;

        if(c == '(')
        {
            if(i + 1 < p.size() && p[i + 1] == '?') return false;
            info.pattern.push_back('(');
            ++i;
            continue;
        }
        if(c == '!') return false;

        if(c == '^')
        {
            if(i != 0) return false;
            info.has_begin = true;
            info.pattern.push_back('^');
            ++i;
            continue;
        }
        if(c == '$')
        {
            if(i + 1 != p.size()) return false;
            info.has_end = true;
            info.pattern.push_back('$');
            ++i;
            continue;
        }
        if(c == '.')
        {
            dot_outside_class = true;
            info.pattern.push_back('.');
            ++i;
            continue;
        }
        if(c == '|')
        {
            /* 空分支（开头/结尾、||、(|a)）在 regexJIT 里语义不保证，回退。 */
            if(i == 0 || i + 1 == p.size() || p[i - 1] == '|' ||
               p[i - 1] == '(' || p[i - 1] == '^' ||
               p[i + 1] == '|' || p[i + 1] == ')' || p[i + 1] == '$')
                return false;
            info.has_alt = true;
            info.pattern.push_back('|');
            ++i;
            continue;
        }
        if(c == '*' || c == '+' || c == '?')
        {
            if(i + 1 < p.size() && p[i + 1] == '?') return false;
            info.pattern.push_back((char) c);
            ++i;
            continue;
        }
        if(c == '{')
        {
            size_t j = i + 1;
            bool digit = false;
            while(j < p.size() && p[j] != '}')
            {
                if(p[j] == '!') return false;
                ++j;
            }
            if(j >= p.size()) return false;
            for(size_t k = i + 1; k < j; ++k)
            {
                if(p[k] >= '0' && p[k] <= '9') digit = true;
                else if(p[k] != ',' && p[k] != ' ') return false;
            }
            if(!digit) return false;
            info.pattern.append(p, i, j - i + 1);
            i = j + 1;
            if(i < p.size() && p[i] == '?') return false;
            continue;
        }

        if(ci && is_alpha(c))
        {
            info.pattern.push_back('[');
            append_class_char(info.pattern, c, true);
            info.pattern.push_back(']');
        }
        else
        {
            info.pattern.push_back((char) c);
        }
        ++i;
    }

    if(dot_outside_class && !(flags & LRE_FLAG_DOTALL)) return false;
    if(info.pattern.size() > kMaxJitPatternBytes) return false;
    return true;
}

bool is_literal_meta(unsigned char c)
{
    switch(c)
    {
    case '.': case '^': case '$': case '*': case '+': case '?':
    case '(': case ')': case '[': case ']': case '{': case '}':
    case '|':
        return true;
    default:
        return false;
    }
}

/*
 * 只收“每个匹配起点都必然出现”的连续字面量。分支、分组、class、可选量词
 * 都截断；短于 2 字节不启用，避免 memchr 反而更贵。
 */
std::string collect_prefix(const std::string &p)
{
    std::string prefix;
    size_t i = 0;
    if(i < p.size() && p[i] == '^') ++i;

    while(i < p.size())
    {
        unsigned char c = (unsigned char) p[i];
        if(c == '\\')
        {
            if(i + 1 >= p.size()) break;
            prefix.push_back((char) p[i + 1]);
            i += 2;
        }
        else if(is_literal_meta(c))
        {
            break;
        }
        else
        {
            prefix.push_back((char) c);
            ++i;
        }

        if(i >= p.size()) break;

        if(p[i] == '*' || p[i] == '?')
        {
            if(!prefix.empty()) prefix.pop_back();
            break;
        }
        if(p[i] == '+') break;
        if(p[i] == '{')
        {
            size_t j = i + 1;
            int min = 0;
            bool any = false;
            while(j < p.size() && p[j] != '}')
            {
                if(p[j] >= '0' && p[j] <= '9')
                {
                    min = min * 10 + (p[j] - '0');
                    any = true;
                }
                else if(p[j] != ',' && p[j] != ' ')
                {
                    break;
                }
                ++j;
            }
            if(any && min == 0 && !prefix.empty()) prefix.pop_back();
            break;
        }
        if(p[i] == '|' || p[i] == '(' || p[i] == '[' || p[i] == '.' ||
           p[i] == '^' || p[i] == '$')
            break;
    }
    return prefix;
}

void free_entry(regex_entry &e)
{
    if(e.match) { regex_free_match(e.match); e.match = nullptr; }
    if(e.machine) { regex_free_machine(e.machine); e.machine = nullptr; }
}

void clear_all_locked()
{
    for(auto &kv : g_entries) free_entry(*kv.second);
    g_entries.clear();
}

void note_compile_locked(const uint8_t *bc, size_t total_len, const std::string &pattern,
                         int flags, int capture_count)
{
    if(g_entries.size() >= kMaxEntries) clear_all_locked();
    auto it = g_entries.find(bc);
    if(it != g_entries.end())
    {
        free_entry(*it->second);
        g_entries.erase(it);
    }
    auto e = std::make_unique<regex_entry>();
    e->bc = bc;
    e->total_len = total_len;
    e->fingerprint = fnv1a(bc, total_len);
    e->flags = flags;
    e->capture_count = capture_count;

    build_info info;
    e->jit_compatible = build_jit_pattern(pattern, flags, capture_count, info);
    if(e->jit_compatible)
    {
        e->pattern = std::move(info.pattern);
        e->has_begin_anchor = info.has_begin;
        e->has_end_anchor = info.has_end;
        e->space_sensitive = info.space_sensitive;
        if(!info.has_alt)
        {
            std::string prefix = collect_prefix(e->pattern);
            if(prefix.size() >= kMinPrefixBytes) e->prefix = std::move(prefix);
        }
    }
    g_entries.emplace(bc, std::move(e));
}

regex_entry *find_current_locked(const uint8_t *bc)
{
    auto it = g_entries.find(bc);
    if(it == g_entries.end()) return nullptr;
    regex_entry *e = it->second.get();
    size_t total = bytecode_total(bc);
    if(!total || total != e->total_len) return nullptr;
    if(fnv1a(bc, total) != e->fingerprint) return nullptr;
    return e;
}

bool ensure_machine(regex_entry &e)
{
    if(e.machine) return true;
    if(e.machine_failed) return false;

    int error = 0;
    e.machine = regex_compile(e.pattern.c_str(), (int) e.pattern.size(),
                              (e.flags & LRE_FLAG_STICKY) ? REGEX_MATCH_BEGIN : 0,
                              &error);
    if(!e.machine || error != REGEX_NO_ERROR)
    {
        if(e.machine) { regex_free_machine(e.machine); e.machine = nullptr; }
        e.machine_failed = true;
        return false;
    }
    e.match = regex_begin_match(e.machine);
    if(!e.match)
    {
        regex_free_machine(e.machine);
        e.machine = nullptr;
        e.machine_failed = true;
        return false;
    }
    wg_jit_note_compile(WG_JIT_REGEX);
    return true;
}

int fallback_exec(uint8_t **capture, const uint8_t *bc_buf, const uint8_t *cbuf,
                  int cindex, int clen, int cbuf_type, void *opaque)
{
    return lre_exec_interp(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
}

int no_match(uint8_t **capture)
{
    if(capture)
    {
        capture[0] = nullptr;
        capture[1] = nullptr;
    }
    return 0;
}

const uint8_t *find_prefix(const uint8_t *start, const uint8_t *end,
                           const std::string &prefix)
{
    size_t n = prefix.size();
    if(n == 0 || (size_t) (end - start) < n) return nullptr;
    if(n == 1)
        return (const uint8_t *) std::memchr(start, (unsigned char) prefix[0], (size_t) (end - start));

    const uint8_t *last = end - n;
    const uint8_t *p = start;
    while(p <= last)
    {
        p = (const uint8_t *) std::memchr(p, (unsigned char) prefix[0],
                                          (size_t) (last - p) + 1);
        if(!p) return nullptr;
        if(std::memcmp(p, prefix.data(), n) == 0) return p;
        ++p;
    }
    return nullptr;
}

} // namespace

extern "C" uint8_t *lre_compile(int *plen, char *error_msg, int error_msg_size,
                                const char *buf, size_t buf_len, int re_flags,
                                void *opaque)
{
    uint8_t *bc = lre_compile_interp(plen, error_msg, error_msg_size, buf, buf_len,
                                     re_flags, opaque);
    if(!bc || !wg_jit_enabled())
        return bc;

    std::string pattern;
    if(buf && buf_len) pattern.assign(buf, buf_len);
    size_t total = (*plen > 0) ? (size_t) *plen : bytecode_total(bc);
    if(total < 8) total = bytecode_total(bc);
    if(total < 8) return bc;

    int capture_count = lre_get_capture_count(bc);

    std::lock_guard<std::mutex> lock(g_mu);
    note_compile_locked(bc, total, pattern, re_flags, capture_count);
    return bc;
}

extern "C" int lre_exec(uint8_t **capture,
                        const uint8_t *bc_buf, const uint8_t *cbuf, int cindex, int clen,
                        int cbuf_type, void *opaque)
{
    if(!wg_jit_enabled())
    {
        wg_jit_note_fallback(WG_JIT_REGEX);
        return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
    }

    std::lock_guard<std::mutex> lock(g_mu);
    regex_entry *e = find_current_locked(bc_buf);
    if(!e || !e->jit_compatible || e->capture_count != 1 ||
       cbuf_type != 0 || !cbuf || cindex < 0 || cindex > clen ||
       cindex > 0x7fffffff || clen > 0x7fffffff)
    {
        wg_jit_note_fallback(WG_JIT_REGEX);
        return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
    }

    /* ^ 在 QuickJS 里只认整个输入开头，子串起点不能冒充 ^ 的锚点。 */
    if(e->has_begin_anchor && cindex > 0)
    {
        wg_jit_note_fallback(WG_JIT_REGEX);
        return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
    }
    /* QuickJS 的 $ 还能匹配末尾换行之前；regexJIT 只认绝对末尾。 */
    if(e->has_end_anchor && clen > cindex)
    {
        unsigned char last = cbuf[clen - 1];
        if(last == '\n' || last == '\r')
        {
            wg_jit_note_fallback(WG_JIT_REGEX);
            return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
        }
    }
    /* \s 在 JS 里还包括 U+00A0；regexJIT 的 8-bit class 对高位字节按有符号处理，
       这里直接用 NBSP 探测回退，保证语义。 */
    if(e->space_sensitive && clen > cindex &&
       std::memchr(cbuf + cindex, 0xA0, (size_t) (clen - cindex)) != nullptr)
    {
        wg_jit_note_fallback(WG_JIT_REGEX);
        return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
    }
    if(!ensure_machine(*e))
    {
        wg_jit_note_fallback(WG_JIT_REGEX);
        return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
    }

    const uint8_t *base = cbuf + cindex;
    const uint8_t *end = cbuf + clen;
    const uint8_t *start = base;

    if(!e->prefix.empty())
    {
        /* 锚定/粘滞只能从 cindex 开始，先做一次 memcmp 快速否决。 */
        if(e->has_begin_anchor || (e->flags & LRE_FLAG_STICKY))
        {
            if((size_t) (end - start) < e->prefix.size() ||
               std::memcmp(start, e->prefix.data(), e->prefix.size()) != 0)
                return no_match(capture);
        }
        else
        {
            start = find_prefix(base, end, e->prefix);
            if(!start) return no_match(capture);
        }
    }

    regex_reset_match(e->match);
    regex_continue_match(e->match, (const regex_char_t *) start,
                         (int) (end - start));
    int result_end = -1;
    int id = 0;
    int begin = regex_get_result(e->match, &result_end, &id);
    (void) id;
    if(begin < 0) return no_match(capture);

    wg_jit_note_hit(WG_JIT_REGEX);
    if(capture)
    {
        capture[0] = (uint8_t *) start + begin;
        capture[1] = (uint8_t *) start + result_end;
    }
    return 1;
}
