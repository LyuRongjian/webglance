/*
 * 阶段51：把 QuickJS 的 libregexp 解释器包一层，兼容子集走 SLJIT 的
 * Thompson NFA 正则 JIT（deps/sljit/regex_src/regexJIT.c）。
 *
 * 关键点：不改 deps/quickjs/libregexp.c 的任何字节。CMake 只对那一份 TU
 * 定义 lre_compile=lre_compile_interp / lre_exec=lre_exec_interp，本文件
 * 提供原来的公共符号，于是 quickjs.c 的调用会落到这里。
 *
 * 正则 JIT 不是“另一个完整 JS 正则引擎”：只接住 capture_count==1、
 * 8-bit 输入、无 ignorecase/multiline/unicode、无 `(?`/`\d`/`\w`/`\s`/
 * backreference/lazy quantifier 的 ASCII pattern。其余一律回退解释器。
 * 这样 RegExp.prototype.test / exec 的普通用法能吃到机器码，复杂语义
 * 仍由 QuickJS 原文实现兜底。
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
constexpr size_t kMaxEntries = 1024;

struct regex_entry
{
    const uint8_t *bc = nullptr;
    size_t total_len = 0;
    uint64_t fingerprint = 0;
    std::string pattern;
    int flags = 0;
    int capture_count = 1;
    bool jit_compatible = false;
    bool has_begin_anchor = false;
    bool has_end_anchor = false;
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

/*
 * 返回 true 表示当前 pattern 可以交给 regexJIT。false 只表示“别冒险”，
 * 调用方回退解释器，不影响语义。
 */
bool check_compatible(const std::string &p, int flags, int capture_count,
                      bool *has_begin, bool *has_end)
{
    *has_begin = false;
    *has_end = false;
    if(capture_count != 1) return false;
    if(p.empty() || p.size() > kMaxPatternBytes) return false;
    if(flags & (LRE_FLAG_IGNORECASE | LRE_FLAG_MULTILINE | LRE_FLAG_UNICODE |
                LRE_FLAG_NAMED_GROUPS | LRE_FLAG_UNICODE_SETS))
        return false;

    bool in_class = false;
    bool dot_outside_class = false;

    for(size_t i = 0; i < p.size(); ++i)
    {
        unsigned char c = (unsigned char) p[i];
        if(c >= 0x80) return false;
        if(c == '\0') return false;

        if(c == '\\')
        {
            if(i + 1 >= p.size()) return false;
            unsigned char e = (unsigned char) p[++i];
            if(!escaped_literal(e)) return false;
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
        if(c == ']') return false; /* 未配对的 ]，regexJIT 与 JS 都可能报错，直接回退 */

        if(c == '(' && i + 1 < p.size() && p[i + 1] == '?') return false;
        if(c == '!') return false;
        if(c == '^')
        {
            if(i != 0) return false;
            *has_begin = true;
            continue;
        }
        if(c == '$')
        {
            if(i + 1 != p.size()) return false;
            *has_end = true;
            continue;
        }
        if(c == '.') dot_outside_class = true;

        if(c == '|')
        {
            /* 空分支（开头/结尾、||、(|a)）在 regexJIT 里语义不保证，回退。 */
            if(i == 0 || i + 1 == p.size() || p[i - 1] == '|' ||
               p[i - 1] == '(' || p[i - 1] == '^' ||
               p[i + 1] == '|' || p[i + 1] == ')' || p[i + 1] == '$')
                return false;
        }

        if(c == '*' || c == '+' || c == '?' || c == '}')
        {
            if(i + 1 < p.size() && p[i + 1] == '?') return false;
        }

        if(c == '{')
        {
            size_t j = i + 1;
            bool digit = false;
            while(j < p.size() && p[j] != '}') { if(p[j] == '!') return false; ++j; }
            if(j >= p.size()) return false;
            for(size_t k = i + 1; k < j; ++k)
            {
                if(p[k] >= '0' && p[k] <= '9') digit = true;
                else if(p[k] != ',' && p[k] != ' ') return false;
            }
            if(!digit) return false;
            i = j;
            if(i + 1 < p.size() && p[i + 1] == '?') return false;
        }
    }

    if(in_class) return false;
    if(dot_outside_class && !(flags & LRE_FLAG_DOTALL)) return false;
    return true;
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
    e->pattern = pattern;
    e->flags = flags;
    e->capture_count = capture_count;
    e->jit_compatible = check_compatible(e->pattern, flags, capture_count,
                                         &e->has_begin_anchor, &e->has_end_anchor);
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
    if(!ensure_machine(*e))
    {
        wg_jit_note_fallback(WG_JIT_REGEX);
        return fallback_exec(capture, bc_buf, cbuf, cindex, clen, cbuf_type, opaque);
    }

    regex_reset_match(e->match);
    regex_continue_match(e->match, (const regex_char_t *) (cbuf + cindex),
                         clen - cindex);
    int end = -1;
    int id = 0;
    int begin = regex_get_result(e->match, &end, &id);
    (void) id;
    if(begin < 0)
    {
        if(capture)
        {
            capture[0] = nullptr;
            capture[1] = nullptr;
        }
        return 0;
    }

    wg_jit_note_hit(WG_JIT_REGEX);
    if(capture)
    {
        capture[0] = (uint8_t *) (cbuf + cindex + begin);
        capture[1] = (uint8_t *) (cbuf + cindex + end);
    }
    return 1;
}
