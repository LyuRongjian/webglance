// Stage 51: Wrap the libregexp interpreter of QuickJS and make the compatible subset use SLJIT
// Thompson NFA regex JIT (deps/sljit/regex_src/regexJIT.c).
// Key point: Do not change any bytes in deps/quickjs/libregexp.c. CMake Only for that one TU
// Definition lre_compile = lre_compile_interp/lre_exec = lre_exec_interp, this document
// Provide the original public symbol, so the call to quickjs.c will land here.
// The regex JIT is not"another complete JS regex engine": only captures capture_count ==1,
// 8-bit input, ASCII pattern without multiline/unicode/named groups/unicode sets.
// In the ASCII subset, rewrite \d/\w/\s and the i flag into a form that regex JIT can directly accept;
// The rest (\b, lookaround, capturing groups, backslash references, lazy quantifiers) are all rolled back.
// 阶段51：把 QuickJS 的 libregexp 解释器包一层，兼容子集走 SLJIT 的
// Thompson NFA 正则 JIT（deps/sljit/regex_src/regexJIT.c）。
// 关键点：不改 deps/quickjs/libregexp.c 的任何字节。CMake 只对那一份 TU
// 定义 lre_compile=lre_compile_interp / lre_exec=lre_exec_interp，本文件
// 提供原来的公共符号，于是 quickjs.c 的调用会落到这里。
// 正则 JIT 不是“另一个完整 JS 正则引擎”：只接住 capture_count==1、
// 8-bit 输入、无 multiline/unicode/named groups/unicode sets 的 ASCII pattern。
// 在 ASCII 子集内把 \d/\w/\s 和 i flag 改写成 regexJIT 能直接吃的形式；
// 其余（\b、lookaround、捕获组、反斜杠引用、lazy quantifier）一律回退。

#include "jit_common.h"

#include "libregexp.h"
#include "regexJIT.h"

#include <algorithm>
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

struct alt_branch
{
    // Rewritten branch, with the leading ^ and trailing $ removed
    // 改写后的分支，已去掉首 ^、尾 $
    std::string pattern;
    // Start of >=2-byte literal for this branch
    // 该分支 >=2 字节字面量起点
    std::string prefix;
    uint64_t mask[4] = {0, 0, 0, 0};
    bool has_mask = false;
    // Branch starts with ^: Only hits when the absolute start point is entered
    // 分支以 ^ 开头：只能在输入绝对起点命中
    bool begin_only = false;
    // Branch ends with $: Force to end with MATCH_END
    // 分支以 $ 结尾：用 MATCH_END 强制到末尾
    bool end_anchor = false;
    bool empty_match = false;
    regex_machine *machine = nullptr;
    regex_match *match = nullptr;
};

struct regex_entry
{
    const uint8_t *bc = nullptr;
    size_t total_len = 0;
    uint64_t fingerprint = 0;
    // Pattern that has been rewritten and can be directly passed to regex JIT
    // 已经改写、可直接交给 regexJIT 的 pattern
    std::string pattern;
    // The matching start point must be this literal prefix; empty indicates not used
    // 匹配起点必须是这个字面量前缀；空表示不用
    std::string prefix;
    // Each top-level branch has a literal prefix of >=2 bytes
    // 顶层分支各有 >=2 字节字面量前缀
    std::vector<std::string> prefix_alts;
    // The first byte to be matched must be one of these bytes
    // 匹配首字节必须是这些字节之一
    uint64_t first_mask[4] = {0, 0, 0, 0};
    bool has_first_mask = false;
    int flags = 0;
    int capture_count = 1;
    bool jit_compatible = false;
    bool has_begin_anchor = false;
    bool has_end_anchor = false;
    bool has_alt = false;
    bool alt_safe = false;
    // The pattern is empty after removing the leading and trailing anchors: /^/,/$/,/^$/
    // 去掉首尾锚点后 pattern 为空：/^/、/$/、/^$/
    bool anchor_only = false;
    bool space_sensitive = false;
    bool machine_failed = false;
    regex_machine *machine = nullptr;
    regex_match *match = nullptr;
    // Compile branch by branch when has_alt && ! alt_safe
    // has_alt && !alt_safe 时逐分支编译
    std::vector<alt_branch> branches;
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

// Only accept escapes that"remain literals after removing the backslash"to avoid treating \n as n and \d as d.
// 只接受“去掉反斜杠后仍是字面量”的转义，避免把 \n 当 n、把 \d 当 d。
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

// Rewrite [...] as a class that regex JIT can parse; at the same time, complete the ASCII case expansion of i.
// 把 [ ... ] 改写成 regexJIT 能解析的 class；同时完成 i 的 ASCII 大小写展开。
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

// Handle backslash escapes outside of classes.
// 处理 class 外的反斜杠转义。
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
    bool alt_safe = false;
    bool space_sensitive = false;
};

// Return true to indicate that the current pattern can be directly passed to regex JIT; at the same time, \d/\w/\s, i flag
// Expand to the syntax of regex JIT. false only means"don't take any chances", and the caller falls back to the interpreter.
// 返回 true 表示当前 pattern 可以直接交给 regexJIT；同时把 \d/\w/\s、i flag
// 展开成 regexJIT 的语法。false 只表示“别冒险”，调用方回退解释器。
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
            // The semantics of empty branches (start/end, ||, (|a)) are not guaranteed in regex JIT. Rollback.
            // 空分支（开头/结尾、||、(|a)）在 regexJIT 里语义不保证，回退。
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

// Only consecutive literals where"each matching start point must appear"are accepted. Branches, groups, classes, optional quantifiers
// All are truncated; if shorter than 2 bytes, it is not enabled to avoid making memchr more expensive.
// 只收“每个匹配起点都必然出现”的连续字面量。分支、分组、class、可选量词
// 都截断；短于 2 字节不启用，避免 memchr 反而更贵。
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

// Top-level`|`split;`|`within class/escape/group does not count.
// 顶层 `|` 切分；class / 转义 / 分组内部的 `|` 不算。
std::vector<std::string> split_top_level_alts(const std::string &p)
{
    std::vector<std::string> alts;
    size_t begin = 0;
    size_t depth = 0;
    bool in_class = false;
    for(size_t i = 0; i < p.size(); ++i)
    {
        unsigned char c = (unsigned char) p[i];
        if(c == '\\')
        {
            ++i;
            continue;
        }
        if(in_class)
        {
            if(c == ']') in_class = false;
            continue;
        }
        if(c == '[')
        {
            in_class = true;
            continue;
        }
        if(c == '(') ++depth;
        else if(c == ')') { if(depth > 0) --depth; }
        else if(c == '|' && depth == 0)
        {
            alts.emplace_back(p.substr(begin, i - begin));
            begin = i + 1;
        }
    }
    alts.emplace_back(p.substr(begin));
    return alts;
}

bool starts_with_caret(const std::string &s)
{
    return !s.empty() && s[0] == '^';
}

bool ends_with_unescaped_dollar(const std::string &s)
{
    if(s.empty() || s.back() != '$') return false;
    size_t bs = 0;
    for(size_t i = s.size() - 1; i > 0 && s[i - 1] == '\\'; --i) ++bs;
    return (bs % 2) == 0;
}

// When the top-level branches are all pure literals and the lengths are not increasing, the"longest first"of regex JIT and that of JS
// The"leftmost branch first"results are consistent (Octane's qqqq|qqq|qq|q is of this shape).
// The remaining branch shapes (class/quantifier/group/i flag) are all not allowed to be taken over by JIT.
// 顶层分支全是纯字面量、且长度非递增时，regexJIT 的“最长优先”与 JS 的
// “最左分支优先”结果一致（Octane 的 qqqq|qqq|qq|q 就是这种形状）。
// 其余分支形状（class/量词/分组/i flag）一律不让 JIT 接手。
bool literal_alts_descending(const std::string &p)
{
    std::vector<std::string> alts = split_top_level_alts(p);
    if(alts.size() < 2) return false;
    size_t prev = (size_t) -1;
    for(const std::string &b : alts)
    {
        if(b.empty()) return false;
        size_t n = 0;
        for(size_t i = 0; i < b.size(); ++i)
        {
            unsigned char c = (unsigned char) b[i];
            if(c == '\\')
            {
                if(i + 1 >= b.size() || !escaped_literal((unsigned char) b[i + 1])) return false;
                ++i;
                ++n;
            }
            else if(is_literal_meta(c)) return false;
            else ++n;
        }
        if(n > prev) return false;
        prev = n;
    }
    return true;
}

void mask_set(uint64_t mask[4], unsigned char c)
{
    mask[c >> 6] |= (uint64_t) 1 << (c & 63);
}

void mask_range(uint64_t mask[4], unsigned char a, unsigned char b)
{
    if(a > b) std::swap(a, b);
    for(unsigned int c = a; c <= b; ++c) mask_set(mask, (unsigned char) c);
}

bool mask_test(const uint64_t mask[4], unsigned char c)
{
    return (mask[c >> 6] >> (c & 63)) & 1u;
}

void mask_not(uint64_t mask[4])
{
    mask[0] = ~mask[0];
    mask[1] = ~mask[1];
    mask[2] = ~mask[2];
    mask[3] = ~mask[3];
}

// Parse the overridden class (only used for first-byte pre-filtering; if it cannot be parsed, abandon this optimization).
// 解析已改写的 class（只用于首字节预过滤；解析不了就放弃该优化）。
bool class_mask(const std::string &p, size_t &i, uint64_t mask[4])
{
    if(i >= p.size() || p[i] != '[') return false;
    ++i;
    bool negate = false;
    if(i < p.size() && p[i] == '^') { negate = true; ++i; }

    uint64_t inner[4] = {0, 0, 0, 0};
    bool have_prev = false;
    unsigned prev = 0;
    bool any = false;
    while(i < p.size())
    {
        unsigned char c = (unsigned char) p[i];
        if(c == ']')
        {
            ++i;
            if(!any) return false;
            if(negate) mask_not(inner);
            for(int k = 0; k < 4; ++k) mask[k] |= inner[k];
            return true;
        }

        unsigned char atom = 0;
        bool is_set = false;
        if(c == '\\')
        {
            if(i + 1 >= p.size()) return false;
            unsigned char e = (unsigned char) p[i + 1];
            i += 2;
            if(e == 'd') { mask_range(inner, '0', '9'); is_set = true; }
            else if(e == 'w')
            {
                mask_range(inner, '0', '9');
                mask_range(inner, 'A', 'Z');
                mask_range(inner, 'a', 'z');
                mask_set(inner, '_');
                is_set = true;
            }
            else if(e == 's')
            {
                for(const char *s = kSpaceClassBody; *s; ++s)
                    mask_set(inner, (unsigned char) *s);
                is_set = true;
            }
            else atom = e;
        }
        else
        {
            atom = c;
            ++i;
        }

        if(is_set)
        {
            any = true;
            have_prev = false;
            continue;
        }

        if(atom == '-' && have_prev && i < p.size() && p[i] != ']')
        {
            unsigned char right = 0;
            if(p[i] == '\\')
            {
                if(i + 1 >= p.size()) return false;
                right = (unsigned char) p[i + 1];
                i += 2;
            }
            else
            {
                right = (unsigned char) p[i];
                ++i;
            }
            mask_range(inner, (unsigned char) prev, right);
            any = true;
            have_prev = false;
            continue;
        }

        mask_set(inner, atom);
        any = true;
        have_prev = true;
        prev = atom;
    }
    return false;
}

// Set of branch leading characters; leading token is optional (*/?/{0,...}), pre-filtering is not possible.
// 分支首字符集合；首 token 可选（* / ? / {0,...}）时无法预过滤。
bool branch_first_mask(const std::string &branch, uint64_t mask[4])
{
    size_t i = 0;
    if(i < branch.size() && branch[i] == '^') ++i;
    if(i >= branch.size()) return false;

    uint64_t local[4] = {0, 0, 0, 0};
    unsigned char c = (unsigned char) branch[i];
    if(c == '[')
    {
        if(!class_mask(branch, i, local)) return false;
    }
    else if(c == '\\')
    {
        if(i + 1 >= branch.size()) return false;
        unsigned char e = (unsigned char) branch[i + 1];
        i += 2;
        if(e == 'd') mask_range(local, '0', '9');
        else if(e == 'w')
        {
            mask_range(local, '0', '9');
            mask_range(local, 'A', 'Z');
            mask_range(local, 'a', 'z');
            mask_set(local, '_');
        }
        else if(e == 's')
        {
            for(const char *s = kSpaceClassBody; *s; ++s) mask_set(local, (unsigned char) *s);
        }
        else mask_set(local, e);
    }
    else if(c == '.' || c == '(' || c == '|')
    {
        return false;
    }
    else
    {
        mask_set(local, c);
        ++i;
    }

    // The first token is followed by * or ? Indicates that it can be omitted; {0,...} is the same.
    // 首 token 后接 * 或 ? 表示可缺席；{0,...} 同理。
    if(i < branch.size())
    {
        if(branch[i] == '*' || branch[i] == '?') return false;
        if(branch[i] == '{')
        {
            size_t j = i + 1;
            int min = 0;
            bool digit = false;
            while(j < branch.size() && branch[j] != '}')
            {
                if(branch[j] >= '0' && branch[j] <= '9')
                {
                    min = min * 10 + (branch[j] - '0');
                    digit = true;
                }
                else if(branch[j] != ',' && branch[j] != ' ') return false;
                ++j;
            }
            if(!digit || min == 0) return false;
        }
    }
    for(int k = 0; k < 4; ++k) mask[k] |= local[k];
    return true;
}

struct start_filter
{
    std::string single;
    std::vector<std::string> alts;
    uint64_t mask[4] = {0, 0, 0, 0};
    bool has_mask = false;
};

void collect_start_filter(const std::string &p, start_filter &f)
{
    std::vector<std::string> alts = split_top_level_alts(p);
    bool all_literals = alts.size() > 1;
    std::vector<std::string> literals;
    uint64_t mask[4] = {0, 0, 0, 0};
    bool all_mask = true;

    for(const std::string &branch : alts)
    {
        std::string lit = collect_prefix(branch);
        if(lit.size() < kMinPrefixBytes) all_literals = false;
        else literals.push_back(lit);

        uint64_t branch_mask[4] = {0, 0, 0, 0};
        if(branch_first_mask(branch, branch_mask))
            for(int k = 0; k < 4; ++k) mask[k] |= branch_mask[k];
        else
            all_mask = false;
    }

    if(alts.size() == 1 && !literals.empty()) f.single = literals.front();
    else if(all_literals && !literals.empty()) f.alts = std::move(literals);
    else if(all_mask) { for(int k = 0; k < 4; ++k) f.mask[k] = mask[k]; f.has_mask = true; }
}


// Organize a top-level branch into a pattern that can be compiled independently: Remove the leading ^ and trailing $, and note the anchor semantics.
// And pre-calculate the start filtering of the branch (>=2-byte literal prefix, or first-byte set).
// 把一个顶层分支整理成可独立编译的 pattern：剥掉首 ^ / 尾 $，记下锚点语义，
// 并预计算该分支的起点过滤（>=2 字节字面量前缀，或首字节集合）。
void prepare_branch(alt_branch &b, const std::string &src)
{
    std::string p = src;
    if(starts_with_caret(p))
    {
        b.begin_only = true;
        p.erase(0, 1);
    }
    if(ends_with_unescaped_dollar(p))
    {
        b.end_anchor = true;
        p.pop_back();
    }
    b.empty_match = p.empty();
    b.pattern = std::move(p);
    if(b.empty_match) return;

    start_filter f;
    collect_start_filter(b.pattern, f);
    if(!f.single.empty()) b.prefix = std::move(f.single);
    else if(!f.alts.empty())
    {
        // There should be no more top-level | (split) within the branch; only the first byte set is taken to be conservative.
        // 分支内部不应再有顶层 |（split 已切开）；保守起见只取首字节集合。
        std::string lit = f.alts.front();
        b.prefix = std::move(lit);
    }
    else if(f.has_mask)
    {
        for(int k = 0; k < 4; ++k) b.mask[k] = f.mask[k];
        b.has_mask = true;
    }
}

void free_entry(regex_entry &e)
{
    if(e.match) { regex_free_match(e.match); e.match = nullptr; }
    if(e.machine) { regex_free_machine(e.machine); e.machine = nullptr; }
    for(alt_branch &b : e.branches)
    {
        if(b.match) { regex_free_match(b.match); b.match = nullptr; }
        if(b.machine) { regex_free_machine(b.machine); b.machine = nullptr; }
    }
    e.branches.clear();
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
        e->has_alt = info.has_alt;
        e->alt_safe = info.has_alt && !(flags & LRE_FLAG_IGNORECASE) &&
                      literal_alts_descending(pattern);
        e->space_sensitive = info.space_sensitive;
        {
            std::string body = e->pattern;
            if(info.has_begin && !body.empty() && body[0] == '^') body.erase(0, 1);
            if(info.has_end && !body.empty() && body.back() == '$') body.pop_back();
            e->anchor_only = body.empty();
        }
        if(!info.has_alt)
        {
            start_filter filter;
            collect_start_filter(e->pattern, filter);
            if(!filter.single.empty()) e->prefix = std::move(filter.single);
            else if(!filter.alts.empty()) e->prefix_alts = std::move(filter.alts);
            else if(filter.has_mask)
            {
                for(int k = 0; k < 4; ++k) e->first_mask[k] = filter.mask[k];
                e->has_first_mask = true;
            }
        }
        else
        {
            // Branch selector list: Pre-filtering is only performed when each branch has a literal start point of >=2 bytes;
            // Otherwise, the first byte set may still cover all branches.
            // 分支选择器列表：只有每条分支都有 >=2 字节字面量起点时才预过滤；
            // 否则首字节集合仍可能覆盖所有分支。
            start_filter filter;
            collect_start_filter(e->pattern, filter);
            if(!filter.alts.empty()) e->prefix_alts = std::move(filter.alts);
            else if(filter.has_mask)
            {
                for(int k = 0; k < 4; ++k) e->first_mask[k] = filter.mask[k];
                e->has_first_mask = true;
            }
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

bool compile_one(regex_machine **machine, regex_match **match, const std::string &p,
                 int flags)
{
    int error = 0;
    *machine = regex_compile(p.c_str(), (int) p.size(), flags, &error);
    if(!*machine || error != REGEX_NO_ERROR)
    {
        if(*machine) { regex_free_machine(*machine); *machine = nullptr; }
        return false;
    }
    *match = regex_begin_match(*machine);
    if(!*match)
    {
        regex_free_machine(*machine);
        *machine = nullptr;
        return false;
    }
    wg_jit_note_compile(WG_JIT_REGEX);
    return true;
}

bool ensure_machine(regex_entry &e)
{
    if(e.machine_failed) return false;
    if(e.has_alt && !e.alt_safe)
    {
        if(!e.branches.empty()) return true;
        std::vector<std::string> alts = split_top_level_alts(e.pattern);
        e.branches.reserve(alts.size());
        for(const std::string &src : alts)
        {
            e.branches.emplace_back();
            alt_branch &b = e.branches.back();
            prepare_branch(b, src);
            if(b.empty_match) continue;
            int flags = REGEX_MATCH_BEGIN;
            if(b.end_anchor) flags |= REGEX_MATCH_END;
            if(!compile_one(&b.machine, &b.match, b.pattern, flags))
            {
                free_entry(e);
                e.machine_failed = true;
                return false;
            }
        }
        return true;
    }

    if(e.machine) return true;
    // Regex JIT When both ^ and $ appear in the pattern, the end constraint is dropped (/^a$/can match"ab").
    // Anchors are never written into the pattern, but are only expressed by compilation flags, and the end point is verified after a hit.
    // regexJIT 在 pattern 里同时出现 ^ 与 $ 时会丢掉末尾约束（/^a$/ 能在 "ab" 上命中）。
    // 锚点一律不写进 pattern，只由编译标志表达，命中后再校验终点。
    std::string p = e.pattern;
    if(e.has_begin_anchor && !p.empty() && p[0] == '^') p.erase(0, 1);
    if(e.has_end_anchor && !p.empty() && p.back() == '$') p.pop_back();
    int flags = 0;
    if(e.has_begin_anchor || (e.flags & LRE_FLAG_STICKY)) flags |= REGEX_MATCH_BEGIN;
    if(e.has_end_anchor) flags |= REGEX_MATCH_END;
    if(!compile_one(&e.machine, &e.match, p, flags))
    {
        e.machine_failed = true;
        return false;
    }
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

const uint8_t *find_prefix_bmh(const uint8_t *start, const uint8_t *end,
                               const std::string &prefix)
{
    size_t n = prefix.size();
    if(n == 0 || (size_t) (end - start) < n) return nullptr;
    if(n == 1)
        return (const uint8_t *) std::memchr(start, (unsigned char) prefix[0], (size_t) (end - start));

    // When n is very small, memchr+memcmp is usually faster; BMH only amortizes the cost of building the table on longer prefixes.
    // n 很小时 memchr+memcmp 通常更快；BMH 只在较长前缀上摊薄建表成本。
    if(n < 4)
    {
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

    unsigned char skip[256];
    std::memset(skip, (int) n, sizeof(skip));
    for(size_t i = 0; i + 1 < n; ++i)
        skip[(unsigned char) prefix[i]] = (unsigned char) (n - 1 - i);

    const uint8_t *p = start;
    const uint8_t *last = end - n;
    while(p <= last)
    {
        unsigned char tail = p[n - 1];
        if(tail == (unsigned char) prefix[n - 1] &&
           std::memcmp(p, prefix.data(), n - 1) == 0)
            return p;
        p += skip[tail] ? skip[tail] : 1;
    }
    return nullptr;
}

const uint8_t *find_mask(const uint8_t *start, const uint8_t *end, const uint64_t mask[4])
{
    for(const uint8_t *p = start; p < end; ++p)
        if(mask_test(mask, *p)) return p;
    return nullptr;
}

const uint8_t *find_any_prefix(const uint8_t *start, const uint8_t *end,
                               const std::vector<std::string> &prefixes)
{
    if(prefixes.empty()) return nullptr;

    uint64_t first[4] = {0, 0, 0, 0};
    for(const std::string &prefix : prefixes)
        if(!prefix.empty()) mask_set(first, (unsigned char) prefix[0]);

    const uint8_t *p = start;
    while(p && p < end)
    {
        p = find_mask(p, end, first);
        if(!p) return nullptr;
        for(const std::string &prefix : prefixes)
        {
            if(prefix.empty()) continue;
            if((size_t) (end - p) >= prefix.size() &&
               std::memcmp(p, prefix.data(), prefix.size()) == 0)
                return p;
        }
        ++p;
    }
    return nullptr;
}

// Left-priority execution of the top-level branch: First find the starting point of the"earliest possible branch hit", and then execute at that point according to
// Try the branches one by one in the order they are written. JS It is precisely this semantic that causes the"longest-first"of regex JIT to no longer apply.
// 顶层分支的左优先执行：先找“最早可能有分支命中”的起点，再在该点按
// 分支书写顺序逐个试。JS 正是这个语义，regexJIT 的“最长优先”不再参与。
int exec_branches(regex_entry &e, uint8_t **capture, const uint8_t *cbuf, int cindex,
                  int clen)
{
    const uint8_t *end = cbuf + clen;
    const uint8_t *pos = cbuf + cindex;
    bool sticky = (e.flags & LRE_FLAG_STICKY) != 0;

    while(pos <= end)
    {
        const uint8_t *best = nullptr;
        for(const alt_branch &b : e.branches)
        {
            if(b.empty_match)
            {
                if(b.begin_only && cindex != 0) continue;
                const uint8_t *cand = b.end_anchor ? end : pos;
                if(cand < pos) continue;
                if(!best || cand < best) best = cand;
                continue;
            }
            if(b.begin_only)
            {
                if(cindex == 0 && pos == cbuf) best = pos;
                continue;
            }
            const uint8_t *cand = nullptr;
            if(!b.prefix.empty()) cand = find_prefix_bmh(pos, end, b.prefix);
            else if(b.has_mask) cand = find_mask(pos, end, b.mask);
            else cand = pos;
            if(cand && (!best || cand < best)) best = cand;
        }
        if(!best) return no_match(capture);

        for(alt_branch &b : e.branches)
        {
            if(b.begin_only && best != cbuf) continue;
            if(b.empty_match)
            {
                if(b.begin_only && best != cbuf) continue;
                if(b.end_anchor && best != end) continue;
                if(capture)
                {
                    capture[0] = (uint8_t *) best;
                    capture[1] = (uint8_t *) best;
                }
                wg_jit_note_hit(WG_JIT_REGEX);
                return 1;
            }
            if(!b.prefix.empty())
            {
                if((size_t) (end - best) < b.prefix.size() ||
                   std::memcmp(best, b.prefix.data(), b.prefix.size()) != 0)
                    continue;
            }
            else if(b.has_mask && (best >= end || !mask_test(b.mask, *best)))
                continue;

            regex_reset_match(b.match);
            regex_continue_match(b.match, (const regex_char_t *) best, (int) (end - best));
            int result_end = -1;
            int id = 0;
            int begin = regex_get_result(b.match, &result_end, &id);
            if(begin == 0 && (!b.end_anchor || best + result_end == end))
            {
                wg_jit_note_hit(WG_JIT_REGEX);
                if(capture)
                {
                    capture[0] = (uint8_t *) best;
                    capture[1] = (uint8_t *) best + result_end;
                }
                return 1;
            }
        }
        if(sticky) return no_match(capture);
        pos = best + 1;
    }
    return no_match(capture);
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

    // $ in JS allows matches before the newline character at the end; MATCH_END only recognizes the absolute end, and this input is rolled back.
    // JS 的 $ 允许命中末尾换行符之前；MATCH_END 只认绝对末尾，这种输入回退。
    if(e->has_end_anchor && clen > cindex &&
       (cbuf[clen - 1] == '\n' || cbuf[clen - 1] == '\r'))
    {
        wg_jit_note_fallback(WG_JIT_REGEX);
        return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
    }
    // Top Level | Simulates the left-precedence semantics of JS using a branch-by-branch machine.
    // 顶层 | 由逐分支 machine 模拟 JS 的左优先语义。
    if(e->has_alt && !e->alt_safe)
    {
        if(!ensure_machine(*e))
        {
            wg_jit_note_fallback(WG_JIT_REGEX);
            return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
        }
        return exec_branches(*e, capture, cbuf, cindex, clen);
    }
    // Pure anchor pattern (/^/,/$/,/^$/): The results of an empty machine are unreliable; directly provide an empty match based on semantics.
    // 纯锚点 pattern（/^/、/$/、/^$/）：空 machine 的结果不可靠，直接按语义给空匹配。
    if(e->anchor_only)
    {
        const uint8_t *target = e->has_end_anchor ? cbuf + clen : cbuf + cindex;
        if(e->has_begin_anchor && target != cbuf) return no_match(capture);
        if(target < cbuf + cindex) return no_match(capture);
        if(e->has_begin_anchor && e->has_end_anchor && clen != 0) return no_match(capture);
        wg_jit_note_hit(WG_JIT_REGEX);
        if(capture)
        {
            capture[0] = (uint8_t *) target;
            capture[1] = (uint8_t *) target;
        }
        return 1;
    }
    // ^ Only recognizes the beginning of the entire input in QuickJS. The start of a substring cannot act as the anchor for ^.
    // ^ 在 QuickJS 里只认整个输入开头，子串起点不能冒充 ^ 的锚点。
    if(e->has_begin_anchor && cindex > 0)
    {
        wg_jit_note_fallback(WG_JIT_REGEX);
        return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
    }
    // \s in JS also includes U+00A0; the 8-bit class of regex JIT treats the high-order byte as signed,
    // Here, NBSP is used directly to detect backtracking, ensuring semantic accuracy.
    // \s 在 JS 里还包括 U+00A0；regexJIT 的 8-bit class 对高位字节按有符号处理，
    // 这里直接用 NBSP 探测回退，保证语义。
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
    bool anchored = e->has_begin_anchor || (e->flags & LRE_FLAG_STICKY);

    if(!e->prefix.empty())
    {
        // Anchoring/stickiness can only start from cindex, with a memcmp quick rejection first.
        // 锚定/粘滞只能从 cindex 开始，先做一次 memcmp 快速否决。
        if(anchored)
        {
            if((size_t) (end - start) < e->prefix.size() ||
               std::memcmp(start, e->prefix.data(), e->prefix.size()) != 0)
                return no_match(capture);
        }
        else
        {
            start = find_prefix_bmh(base, end, e->prefix);
            if(!start) return no_match(capture);
        }
    }
    else if(!e->prefix_alts.empty() && !anchored)
    {
        start = find_any_prefix(base, end, e->prefix_alts);
        if(!start) return no_match(capture);
    }
    else if(e->has_first_mask)
    {
        if(anchored)
        {
            if(start >= end || !mask_test(e->first_mask, *start)) return no_match(capture);
        }
        else
        {
            start = find_mask(base, end, e->first_mask);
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
    // Defense: Double-check the endpoint beyond MATCH_END. The regex JIT is not reliable for the ^...$ combination.
    // 防御：MATCH_END 之外再核一次终点，regexJIT 对 ^...$ 组合并不可靠。
    if(e->has_end_anchor && start + result_end != end) return no_match(capture);

    wg_jit_note_hit(WG_JIT_REGEX);
    if(capture)
    {
        capture[0] = (uint8_t *) start + begin;
        capture[1] = (uint8_t *) start + result_end;
    }
    return 1;
}
